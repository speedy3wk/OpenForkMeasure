#include "workerclient.h"
#include "workerserver.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#ifdef Q_OS_ANDROID
#include "androidservice.h"
#endif
#if QT_CONFIG(process)
#include <QProcess>
#endif
#include <QUuid>
#include <algorithm>
#include <limits>
#include <utility>

namespace soundlevel {

WorkerClient::WorkerClient(const QString &stateDirectory, const QString &workerExecutable,
                           const QStringList &workerArguments, QObject *parent)
    : QObject(parent), m_directory(stateDirectory), m_executable(workerExecutable), m_arguments(workerArguments)
{
    m_retry.setSingleShot(true);
    m_retry.setInterval(100);
    m_heartbeat.setInterval(250);
    m_pollAge.start();
    m_replyDeadline.setSingleShot(true);
    m_replyDeadline.setInterval(5000);
    connect(&m_retry, &QTimer::timeout, this, &WorkerClient::attemptConnection);
    connect(&m_heartbeat, &QTimer::timeout, this, &WorkerClient::dispatch);
    connect(&m_replyDeadline, &QTimer::timeout, this, [this]() {
        if (m_applicationSuspended)
            return;
        const bool exiting = m_exitPreparationPending;
        fail(tr("The measurement worker did not answer its request before the deadline."));
        // The worker records on its own; a missed reply must not leave the state unconfirmed for good.
        if (!exiting)
            QTimer::singleShot(1000, this, [this]() {
                if (!m_wanted && m_state == "error")
                    connectToWorker(false);
            });
    });
    connect(&m_socket, &QLocalSocket::connected, this, &WorkerClient::onConnected);
    connect(&m_socket, &QLocalSocket::disconnected, this, &WorkerClient::onDisconnected);
    connect(&m_socket, &QLocalSocket::readyRead, this, &WorkerClient::readReplies);
    m_socket.setReadBufferSize(WorkerServer::MaximumReplyBytes + 1);
    connect(&m_socket, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError error) {
        if (!m_wanted)
            return;
        if (error == QLocalSocket::PeerClosedError) {
            if (m_socket.bytesAvailable() > 0)
                readReplies();
            if (m_wanted)
                onDisconnected();
            return;
        }
        if (m_state == "connecting" || m_state == "reconnecting") {
            m_retry.start();
        } else if (m_socket.state() == QLocalSocket::UnconnectedState) {
            onDisconnected();
        } else {
            fail(tr("Measurement worker connection failed: %1").arg(m_socket.errorString()));
        }
    });
}

WorkerClient::~WorkerClient()
{
    disconnectFromWorker();
}

QString WorkerClient::connectionState() const { return m_state; }
QString WorkerClient::lastError() const { return m_lastError; }
QVariantMap WorkerClient::status() const { return m_status; }
QString WorkerClient::lastUpdateUtc() const { return m_lastUpdateUtc; }
bool WorkerClient::statusFresh() const
{
    return m_state == "ready" && m_statusAge.isValid() && m_statusAge.elapsed() < 5000;
}
bool WorkerClient::launchSupported() const
{
#ifdef Q_OS_ANDROID
    return true;
#else
    return QT_CONFIG(process);
#endif
}
QVariantMap WorkerClient::recording() const { return m_recording; }
QVariantMap WorkerClient::recordings() const { return m_recordings; }
QVariantMap WorkerClient::recordingFor(QString sessionId) const
{
    return m_recordings.value(sessionId).toMap();
}
qint64 WorkerClient::recordingAgeMs(const QString &sessionId) const
{
    const auto age = m_recordingAges.constFind(sessionId);
    return age == m_recordingAges.cend() || !age->isValid() ? -1 : age->elapsed();
}
bool WorkerClient::recordingMayBeActive() const { return m_recordingMayBeActive; }

int WorkerClient::activeCheckCount() const
{
    if (!statusFresh() || !m_status.contains("activeCheckIds"))
        return -1;
    return static_cast<int>(m_status.value("activeCheckIds").toList().size());
}

int WorkerClient::activeRecordingCount() const
{
    const auto checks = activeCheckCount();
    if (checks < 0 || !m_status.contains("activeSessions"))
        return -1;
    return m_status.value("activeSessions").toInt() - checks;
}

bool WorkerClient::guidedCheckMayBeActive() const
{
    for (const auto &id : m_startingSessions) {
        const auto request = recordingFor(id).value("request").toMap();
        if (request.isEmpty() || request.contains("fieldCheck") || request.contains("locationCheck"))
            return true;
    }
    if (m_state != "ready")
        return m_recordingMayBeActive || QFileInfo::exists(WorkerServer::keyPath(m_directory));
    if (!m_statusAge.isValid() || m_statusAge.elapsed() >= 5000)
        return true;
    if (!m_status.contains("activeCheckIds"))
        return m_status.value("activeSessions").toInt() > 0;
    return !m_status.value("activeCheckIds").toList().isEmpty();
}

void WorkerClient::setGuidedCheckStartGuard(const GuidedCheckStartGuard &guard)
{
    m_guidedCheckStartGuard = guard;
}

void WorkerClient::setApplicationSuspended(bool suspended)
{
    if (m_applicationSuspended == suspended)
        return;
    m_applicationSuspended = suspended;
    if (suspended) {
        m_retry.stop();
        m_heartbeat.stop();
        m_replyDeadline.stop();
        return;
    }
    // A deadline may already have expired before the suspension was delivered.
    if (!m_wanted) {
        if (m_state == "error")
            connectToWorker(m_launchIfNeeded);
        return;
    }
    // Replies read after the pause may describe an outdated worker state, so start a fresh session.
    m_connectDeadline.restart();
    m_socket.abort();
    if (m_wanted && !m_retry.isActive())
        m_retry.start();
}

bool WorkerClient::sourceMayBeRecording(const QString &sourceId) const
{
    if (m_state != "ready")
        return m_recordingMayBeActive || !m_startingSessions.isEmpty() || QFileInfo::exists(WorkerServer::keyPath(m_directory));
    if (!m_recordingMayBeActive && m_startingSessions.isEmpty())
        return false;
    if (m_state != "ready" || !m_statusAge.isValid() || m_statusAge.elapsed() >= 5000 ||
        !m_status.contains("activeSourceIds"))
        return true;
    if (m_status.value("activeSourceIds").toList().contains(sourceId))
        return true;
    for (const auto &value : m_recordings) {
        const auto recording = value.toMap();
        if (!QStringList{"recording", "persistence-error"}.contains(recording.value("state").toString()))
            continue;
        const auto points = recording.value("points").toList();
        if (points.isEmpty())
            return true;
        for (const auto &point : points) {
            const auto capturedSource = point.toMap().value("sourceId").toString();
            if (QUuid(capturedSource).isNull() || capturedSource == sourceId)
                return true;
        }
    }
    for (const auto &id : m_startingSessions) {
        const auto snapshot = m_recordings.value(id).toMap();
        const auto points = snapshot.value("request").toMap().value("points").toList();
        if (points.isEmpty())
            return true;
        for (const auto &point : points)
            if (point.toMap().value("sourceId").toString() == sourceId)
                return true;
    }
    return false;
}

QString WorkerClient::requestSession(const QString &method, const QJsonObject &arguments) const
{
    return method == "session-start" ? arguments.value("session").toObject().value("sessionId").toString()
                                     : arguments.value("sessionId").toString();
}

QString WorkerClient::pendingCommandFor(const QString &sessionId) const
{
    if (m_pendingSession == sessionId)
        return m_pendingMethod;
    for (const auto &command : m_commands) {
        if (requestSession(command.method, command.arguments) == sessionId)
            return command.method;
    }
    return {};
}

void WorkerClient::publishRecording(const QString &sessionId, QVariantMap snapshot)
{
    m_recordings.insert(sessionId, snapshot);
    if (sessionId == m_legacySession) {
        m_recording = snapshot;
        m_legacyRecordingDirty = true;
    }
    // One reply publishes several snapshots; every notification re-evaluates the
    // QML bindings on the whole snapshot, so they are merged per event-loop turn.
    if (m_recordingsNotifyPending)
        return;
    m_recordingsNotifyPending = true;
    QMetaObject::invokeMethod(this, [this]() {
        m_recordingsNotifyPending = false;
        if (std::exchange(m_legacyRecordingDirty, false))
            emit recordingChanged();
        emit recordingsChanged();
    }, Qt::QueuedConnection);
}

void WorkerClient::updateObservation(const QString &sessionId)
{
    if (sessionId.isEmpty())
        return;
    auto snapshot = recordingFor(sessionId);
    snapshot.insert("sessionId", sessionId);
    if (!snapshot.contains("fresh"))
        snapshot.insert("fresh", false);
    if (!snapshot.contains("lastUpdateUtc"))
        snapshot.insert("lastUpdateUtc", QString());
    if (!snapshot.contains("lastError"))
        snapshot.insert("lastError", QString());
    if (!snapshot.contains("pendingCommand"))
        snapshot.insert("pendingCommand", QString());
    const int owners = static_cast<int>(m_observers.value(sessionId).size()) + int(m_legacySession == sessionId)
                       + int(m_startedSessions.contains(sessionId));
    snapshot.insert("observerCount", owners);
    snapshot.insert("observing", owners > 0);
    publishRecording(sessionId, snapshot);
}

bool WorkerClient::rejectRecording(const QString &sessionId, const QString &message)
{
    m_lastError = message;
    emit lastErrorChanged();
    if (!sessionId.isEmpty()) {
        updateObservation(sessionId);
        auto snapshot = recordingFor(sessionId);
        snapshot.insert("lastError", message);
        publishRecording(sessionId, snapshot);
    }
    return false;
}

bool WorkerClient::observeRecording(QString sessionId, QString observerId)
{
    if (QUuid(sessionId).isNull() || observerId.trimmed().isEmpty())
        return rejectRecording(sessionId, tr("A valid session ID and observer ID are required."));
    m_observers[sessionId].insert(observerId);
    updateObservation(sessionId);
    dispatch();
    return true;
}

void WorkerClient::releaseRecording(QString sessionId, QString observerId)
{
    if (!m_observers.contains(sessionId) || !m_observers[sessionId].remove(observerId))
        return;
    if (m_observers[sessionId].isEmpty())
        m_observers.remove(sessionId);
    updateObservation(sessionId);
}

void WorkerClient::focusRecording(const QString &sessionId)
{
    const auto previous = m_legacySession;
    m_legacySession = sessionId;
    updateObservation(previous);
    updateObservation(sessionId);
}

bool WorkerClient::recordingCommand(const QString &method, const QJsonObject &arguments)
{
    const auto sessionId = requestSession(method, arguments);
    if (QUuid(sessionId).isNull())
        return rejectRecording(sessionId, tr("A valid recording session ID is required."));
    if (m_state != "ready" || m_shutdownRequested || m_exitPreparationPending || m_exitPrepared ||
        m_commands.size() >= 32)
        return rejectRecording(sessionId, tr("Connect to the worker and wait for the pending session commands."));
    if (method == "session-start") {
        const auto state = recordingFor(sessionId).value("state").toString();
        if (m_startingSessions.contains(sessionId) ||
            m_status.value("sessionIds").toList().contains(sessionId) ||
            QStringList{"starting", "recording", "persistence-error"}.contains(state))
            return rejectRecording(sessionId, tr("This recording session already has a pending or active start."));
        const auto request = arguments.value("session").toObject();
        if ((request.contains("fieldCheck") || request.contains("locationCheck")) && m_guidedCheckStartGuard) {
            QString error;
            if (!m_guidedCheckStartGuard(error))
                return rejectRecording(sessionId, error.isEmpty() ?
                    tr("Cannot stop event-audio playback before starting the guided check.") : error);
        }
        m_startingSessions.insert(sessionId);
        m_recordingMayBeActive = true;
        emit statusChanged();
    }
    m_commands.enqueue({method, arguments});
    focusRecording(sessionId);
    auto snapshot = recordingFor(sessionId);
    if (method == "session-start")
        snapshot.insert("request", arguments.value("session").toObject().toVariantMap());
    snapshot.insert("pendingCommand", pendingCommandFor(sessionId));
    snapshot.insert("lastError", QString());
    publishRecording(sessionId, snapshot);
    dispatch();
    return true;
}

bool WorkerClient::startRecording(const QVariantMap &session)
{
    return recordingCommand("session-start", {{"session", QJsonObject::fromVariantMap(session)}});
}

bool WorkerClient::stopRecording(const QString &sessionId)
{
    return recordingCommand("session-stop", {{"sessionId", sessionId}});
}

bool WorkerClient::watchRecording(const QString &sessionId)
{
    return recordingCommand("session-status", {{"sessionId", sessionId}});
}

void WorkerClient::dispatch()
{
    if (m_statusWasFresh && !statusFresh()) {
        m_statusWasFresh = false;
        emit statusChanged();
    }
    for (auto it = m_recordingAges.cbegin(); it != m_recordingAges.cend(); ++it) {
        auto snapshot = recordingFor(it.key());
        if (it.value().elapsed() >= 5000 && snapshot.value("fresh").toBool()) {
            snapshot.insert("fresh", false);
            publishRecording(it.key(), snapshot);
        }
    }
    if (!m_wanted || m_applicationSuspended || m_state != "ready" || !m_pendingId.isEmpty())
        return;
    if (m_shutdownRequested || m_exitPreparationPending || !m_statusAge.isValid() || m_statusAge.elapsed() >= 2000) {
        send("status");
        return;
    }
    if ((!m_pollAge.isValid() || m_pollAge.elapsed() >= 250) &&
        (m_commands.isEmpty() ||
         (!m_lastRequestWasPoll && m_commands.head().method != "session-start"))) {
        QStringList sessions;
        for (auto it = m_recordings.cbegin(); it != m_recordings.cend(); ++it) {
            if (it.value().toMap().value("observing").toBool() &&
                !m_startingSessions.contains(it.key()))
                sessions.append(it.key());
        }
        if (!sessions.isEmpty()) {
            sessions.sort();
            auto next = std::upper_bound(sessions.cbegin(), sessions.cend(), m_lastPolledSession);
            m_lastPolledSession = next == sessions.cend() ? sessions.first() : *next;
            m_pollAge.start();
            m_lastRequestWasPoll = true;
            send("session-status", {{"sessionId", m_lastPolledSession}});
            return;
        }
    }
    if (!m_commands.isEmpty()) {
        const auto command = m_commands.dequeue();
        m_lastRequestWasPoll = false;
        send(command.method, command.arguments);
    }
}

void WorkerClient::clearRequests()
{
    m_pendingId.clear();
    m_pendingMethod.clear();
    m_pendingSession.clear();
    m_commands.clear();
    m_startingSessions.clear();
}

void WorkerClient::setState(const QString &state)
{
    if (m_state == state)
        return;
    m_state = state;
    emit connectionStateChanged();
}

void WorkerClient::clearStatus()
{
    m_status.clear();
    m_instanceId.clear();
    m_lastUpdateUtc.clear();
    m_statusAge.invalidate();
    m_statusWasFresh = false;
    const auto sessionIds = m_recordings.keys();
    for (const auto &sessionId : sessionIds) {
        auto snapshot = recordingFor(sessionId);
        snapshot.insert("fresh", false);
        snapshot.insert("pendingCommand", QString());
        snapshot.insert("lastError", tr("The measurement worker is disconnected."));
        publishRecording(sessionId, snapshot);
    }
    emit statusChanged();
}

void WorkerClient::fail(const QString &message)
{
    const bool exitPending = m_exitPreparationPending;
    m_exitPreparationPending = false;
    m_wanted = false;
    m_retry.stop();
    m_heartbeat.stop();
    m_replyDeadline.stop();
    clearRequests();
    m_socket.abort();
    m_buffer.clear();
    clearStatus();
    const auto sessionIds = m_recordings.keys();
    for (const auto &sessionId : sessionIds) {
        auto snapshot = recordingFor(sessionId);
        snapshot.insert("lastError", message);
        publishRecording(sessionId, snapshot);
    }
    m_lastError = message;
    qWarning().noquote() << "Sound-level worker client:" << message;
    setState("error");
    emit lastErrorChanged();
    if (exitPending)
        emit exitPreparationFinished(false, message);
}

void WorkerClient::connectToWorker(bool launchIfNeeded)
{
    if (m_wanted)
        return;
    if (launchIfNeeded && !launchSupported()) {
        fail(tr("This platform does not support starting a measurement companion process."));
        return;
    }
    m_lastError.clear();
    emit lastErrorChanged();
    m_shutdownRequested = false;
    m_wanted = true;
    m_launchIfNeeded = launchIfNeeded;
    m_launched = false;
    m_connectDeadline.start();
    setState("connecting");
    attemptConnection();
}

void WorkerClient::disconnectFromWorker()
{
    const bool exitPending = m_exitPreparationPending;
    m_exitPreparationPending = false;
    m_wanted = false;
    m_retry.stop();
    m_heartbeat.stop();
    m_replyDeadline.stop();
    clearRequests();
    m_socket.abort();
    m_buffer.clear();
    clearStatus();
    setState("disconnected");
    if (exitPending)
        emit exitPreparationFinished(false, tr("The worker disconnected before application exit was confirmed."));
}

void WorkerClient::attemptConnection()
{
    if (!m_wanted || m_applicationSuspended)
        return;
    if (m_connectDeadline.elapsed() > 10000) {
        fail(tr("Cannot connect to the measurement worker: %1").arg(m_socket.errorString()));
        return;
    }
    if (m_socket.state() != QLocalSocket::UnconnectedState) {
        m_retry.start();
        return;
    }
    if (m_directory.isEmpty() || !QDir().mkpath(m_directory)) {
        fail(tr("Cannot create the worker state directory."));
        return;
    }
    if (!QFile::setPermissions(m_directory, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                           QFileDevice::ExeOwner)) {
        fail(tr("Cannot restrict access to the worker state directory."));
        return;
    }
    // Try the existing owner first. Spawn at most once in this connection attempt.
    if (m_launchIfNeeded && !m_launched && m_connectDeadline.elapsed() >= 100) {
#ifdef Q_OS_ANDROID
        QString error;
        if (!startAndroidMeasurementService(error)) {
            fail(error);
            return;
        }
        m_launched = true;
#elif QT_CONFIG(process)
        QProcess process;
        process.setProgram(m_executable);
        process.setArguments(m_arguments);
        qint64 processId = 0;
        if (!process.startDetached(&processId)) {
            fail(tr("Cannot start the measurement companion: %1").arg(process.errorString()));
            return;
        }
        m_launched = true;
        emit workerLaunched(processId);
#else
        fail(tr("This platform does not support starting a measurement companion process."));
        return;
#endif
    }
    m_retry.start();
    m_socket.connectToServer(WorkerServer::endpointName(m_directory));
}

void WorkerClient::onConnected()
{
    m_retry.stop();
    QFile key(WorkerServer::keyPath(m_directory));
    if (!key.open(QIODevice::ReadOnly)) {
        if (!QFileInfo::exists(key.fileName()) && m_connectDeadline.elapsed() <= 10000) {
            m_socket.abort();
            m_retry.start();
            return;
        }
        fail(tr("Cannot read the local measurement worker key: %1").arg(key.errorString()));
        return;
    }
    const auto token = key.read(65);
    bool valid = token.size() == 64;
    for (const auto character : token)
        valid &= (character >= '0' && character <= '9') || (character >= 'a' && character <= 'f');
    if (!valid || !key.atEnd()) {
        fail(tr("The local measurement worker key is malformed."));
        return;
    }
    send("authenticate", {{"token", QString::fromLatin1(token)}});
}

void WorkerClient::onDisconnected()
{
    m_replyDeadline.stop();
    m_heartbeat.stop();
    clearRequests();
    m_buffer.clear();
    clearStatus();
    if (!m_wanted)
        return;
    if (m_exitPreparationPending) {
        fail(tr("The worker disconnected before application exit was confirmed."));
        return;
    }
    if (m_shutdownRequested) {
        fail(tr("The connection was lost before idle shutdown was confirmed. Reconnect to check the worker state."));
        return;
    }
    if (m_state == "ready" || m_state == "authenticating") {
        qWarning() << "Sound-level worker connection lost; clearing live status and reconnecting.";
        if (m_state == "ready") {
            m_connectDeadline.restart();
            m_launched = false;
        }
        setState("reconnecting");
    }
    m_retry.start();
}

bool WorkerClient::send(const QString &method, const QJsonObject &arguments)
{
    if (m_socket.state() != QLocalSocket::ConnectedState || !m_pendingId.isEmpty() ||
        m_nextRequest == std::numeric_limits<quint64>::max()) {
        fail(tr("Cannot send a worker request in the current connection state."));
        return false;
    }
    auto request = arguments;
    m_pendingId = QString::number(++m_nextRequest);
    m_pendingMethod = method;
    m_pendingSession = requestSession(method, arguments);
    request["protocol"] = WorkerServer::ProtocolVersion;
    request["id"] = m_pendingId;
    request["method"] = method;
    const auto bytes = QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n';
    if (bytes.size() > WorkerServer::MaximumRequestBytes) {
        fail(tr("The session configuration exceeds the worker request size limit."));
        return false;
    }
    if (method == "session-start") {
        m_recordingMayBeActive = true;
        emit statusChanged();
    }
    if (m_socket.write(bytes) != bytes.size()) {
        fail(tr("Cannot send the measurement worker request: %1").arg(m_socket.errorString()));
        return false;
    }
    if (!m_pendingSession.isEmpty()) {
        auto snapshot = recordingFor(m_pendingSession);
        snapshot.insert("pendingCommand", method);
        publishRecording(m_pendingSession, snapshot);
    }
    if (method == "authenticate")
        setState("authenticating");
    if (m_wanted)
        m_replyDeadline.start();
    return m_wanted;
}

void WorkerClient::readReplies()
{
    m_buffer.append(m_socket.readAll());
    while (m_wanted) {
        const auto newline = m_buffer.indexOf('\n');
        if ((newline < 0 && m_buffer.size() > WorkerServer::MaximumReplyBytes) ||
            newline > WorkerServer::MaximumReplyBytes) {
            fail(tr("The measurement worker reply exceeds the protocol size limit."));
            return;
        }
        if (newline < 0)
            return;
        const auto line = m_buffer.first(newline);
        m_buffer.remove(0, newline + 1);
        QJsonParseError error;
        const auto document = QJsonDocument::fromJson(line, &error);
        if (error.error != QJsonParseError::NoError || !document.isObject()) {
            fail(tr("The measurement worker returned malformed JSON."));
            return;
        }
        handleReply(document.object());
    }
}

void WorkerClient::handleReply(const QJsonObject &reply)
{
    if (reply.value("protocol") != QJsonValue(WorkerServer::ProtocolVersion) ||
        m_pendingId.isEmpty() || reply.value("id").toString() != m_pendingId ||
        reply.contains("result") == reply.contains("error")) {
        fail(tr("The measurement worker returned an unexpected protocol envelope."));
        return;
    }
    m_replyDeadline.stop();
    const auto method = m_pendingMethod;
    const auto requestedSession = m_pendingSession;
    if (reply.contains("error")) {
        const auto error = reply.value("error").toObject();
        if (method == "shutdown-when-unused") {
            m_pendingId.clear();
            m_pendingMethod.clear();
            m_pendingSession.clear();
            if (error.value("code") == QJsonValue("session-busy")) {
                m_recordingMayBeActive = true;
                emit statusChanged();
            }
            const auto message = tr("Cannot prepare the worker for application exit: %1")
                                     .arg(error.value("message").toString());
            m_lastError = message;
            emit lastErrorChanged();
            finishExitPreparation(message);
            dispatch();
            return;
        }
        if (method.startsWith("session-")) {
            m_pendingId.clear();
            m_pendingMethod.clear();
            m_pendingSession.clear();
            if (method == "session-start")
                m_startingSessions.remove(requestedSession);
            auto snapshot = recordingFor(requestedSession);
            snapshot.insert("fresh", false);
            snapshot.insert("pendingCommand", pendingCommandFor(requestedSession));
            publishRecording(requestedSession, snapshot);
            rejectRecording(requestedSession, tr("Session command rejected (%1): %2")
                .arg(error.value("code").toString(), error.value("message").toString()));
            dispatch();
            return;
        }
        fail(tr("Measurement worker rejected the request (%1): %2")
                 .arg(error.value("code").toString(), error.value("message").toString()));
        return;
    }
    if (!reply.value("result").isObject()) {
        fail(tr("The measurement worker returned an invalid result."));
        return;
    }
    const auto result = reply.value("result").toObject();
    m_pendingId.clear();
    m_pendingMethod.clear();
    m_pendingSession.clear();
    if (method == "authenticate") {
        if (result.value("authenticated") != QJsonValue(true) ||
            QUuid(result.value("instanceId").toString()).isNull()) {
            fail(tr("The measurement worker did not confirm authentication."));
            return;
        }
        m_instanceId = result.value("instanceId").toString();
        send("status");
    } else if (method == "status") {
        const auto devices = result.value("activeDevices").toInt(-1);
        const auto state = result.value("state").toString();
        const auto sessions = result.value("activeSessions").toInt(-1);
        if (result.value("instanceId").toString() != m_instanceId ||
            (state != "idle" && state != "observing" && state != "recording") || devices < 0 ||
            result.value("activeDevices") != QJsonValue(devices) ||
            (state == "idle") != (devices == 0) ||
            result.value("captureAvailable") != QJsonValue(false) ||
            sessions < 0 || sessions > 4 || result.value("activeSessions") != QJsonValue(sessions) ||
            (state == "recording") != (sessions > 0)) {
            fail(tr("The worker returned unsupported or invalid acquisition status."));
            return;
        }
        if (result.contains("activeSourceIds")) {
            const auto sources = result.value("activeSourceIds").toArray();
            QSet<QString> known;
            bool invalid = !result.value("activeSourceIds").isArray() || sources.size() > 8 ||
                (sessions > 0 && sources.isEmpty());
            for (const auto &source : sources) {
                const auto id = source.toString();
                invalid |= QUuid(id).isNull() || QUuid(id).toString(QUuid::WithoutBraces) != id || known.contains(id);
                known.insert(id);
            }
            if (invalid) {
                fail(tr("The worker returned invalid active source identifiers."));
                return;
            }
        }
        if (result.contains("activeCheckIds")) {
            const auto checks = result.value("activeCheckIds").toArray();
            const auto activeIds = result.value("sessionIds").toArray();
            QSet<QString> known;
            bool invalid = !result.value("activeCheckIds").isArray() ||
                           !result.value("sessionIds").isArray() || checks.size() > sessions;
            for (const auto &value : checks) {
                const auto id = value.toString();
                invalid |= QUuid(id).isNull() || QUuid(id).toString(QUuid::WithoutBraces) != id ||
                           known.contains(id) || !activeIds.contains(id);
                known.insert(id);
            }
            if (invalid) {
                fail(tr("The worker returned invalid active guided-check identifiers."));
                return;
            }
        }
        m_status = result.toVariantMap();
        m_recordingMayBeActive = sessions > 0 || !m_startingSessions.isEmpty();
        m_lastUpdateUtc = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
        m_statusAge.start();
        setState("ready");
        m_statusWasFresh = true;
        emit statusChanged();
        if (!m_wanted)
            return;
        m_heartbeat.start();
        if (m_exitPreparationPending) {
            if (sessions > 0 || !m_startingSessions.isEmpty()) {
                finishExitPreparation(tr("A recording or check is active. Stop it before closing."));
                dispatch();
            } else {
                send("shutdown-when-unused");
            }
        } else if (m_shutdownRequested) {
            if (devices != 0) {
                m_shutdownRequested = false;
                m_lastError = tr("Close active audio input subscriptions before idle shutdown.");
                emit lastErrorChanged();
            } else {
                send("shutdown");
            }
        } else
            dispatch();
    } else if (method.startsWith("session-")) {
        const auto sessionId = result.value("sessionId").toString();
        const auto state = result.value("state").toString();
        if (QUuid(sessionId).isNull() || sessionId != requestedSession ||
            !QStringList{"starting", "recording", "stopped", "incomplete", "failed", "interrupted", "persistence-error"}.contains(state)) {
            fail(tr("The worker returned invalid recording state."));
            return;
        }
        if (method == "session-start") {
            m_startingSessions.remove(sessionId);
            m_startedSessions.insert(sessionId);
            m_statusAge.invalidate();
        }
        if (state == "starting" || state == "recording" || state == "persistence-error") {
            m_recordingMayBeActive = true;
            emit statusChanged();
        } else
            m_startedSessions.remove(sessionId);
        auto snapshot = result.toVariantMap();
        m_recordingAges[sessionId].start();
        snapshot.insert("fresh", true);
        snapshot.insert("lastUpdateUtc", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
        snapshot.insert("lastError", QString());
        snapshot.insert("pendingCommand", pendingCommandFor(sessionId));
        publishRecording(sessionId, snapshot);
        updateObservation(sessionId);
        m_lastError.clear();
        emit lastErrorChanged();
        if (method == "session-stop")
            m_statusAge.invalidate();
        dispatch();
    } else if (method == "shutdown-when-unused") {
        if (result.value("exitWhenUnused") != QJsonValue(true)) {
            fail(tr("The worker did not confirm application exit."));
            return;
        }
        finishExitPreparation();
    } else if (method == "shutdown") {
        if (result.value("stopping") != QJsonValue(true)) {
            fail(tr("The worker did not confirm idle shutdown."));
            return;
        }
        disconnectFromWorker();
    }
}

bool WorkerClient::shutdownIdleWorker()
{
    if (m_state != "ready") {
        fail(tr("Connect to the worker before requesting idle shutdown."));
        return false;
    }
    m_shutdownRequested = true;
    m_heartbeat.stop();
    if (m_pendingId.isEmpty())
        return send("status");
    return true;
}

void WorkerClient::finishExitPreparation(const QString &error)
{
    if (!m_exitPreparationPending)
        return;
    m_exitPreparationPending = false;
    m_exitPrepared = error.isEmpty();
    emit exitPreparationFinished(error.isEmpty(), error);
}

void WorkerClient::prepareForAppExit()
{
    if (m_exitPreparationPending)
        return;
    m_exitPreparationPending = true;
    if (m_applicationSuspended || m_shutdownRequested) {
        finishExitPreparation(tr("The worker is not available to confirm application exit."));
        return;
    }
    if (m_recordingMayBeActive || !m_startingSessions.isEmpty()) {
        finishExitPreparation(tr("A recording or check is active or unconfirmed. Stop it before closing."));
        return;
    }
    if (!m_wanted && !QFileInfo::exists(WorkerServer::keyPath(m_directory))) {
        QTimer::singleShot(0, this, [this]() {
            if (!m_exitPreparationPending || m_wanted)
                return;
            if (QFileInfo::exists(WorkerServer::keyPath(m_directory)))
                connectToWorker(false);
            else
                finishExitPreparation();
        });
        return;
    }
    if (m_state == "ready") {
        if (m_pendingId.isEmpty())
            send("status");
    } else if (!m_wanted) {
        connectToWorker(false);
    }
}

} // namespace soundlevel
