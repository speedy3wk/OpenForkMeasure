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

namespace worker
{

WorkerClient::WorkerClient(const QString& stateDirectory, const QString& workerExecutable,
                           const QStringList& workerArguments, QObject* parent)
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
        fail(tr("The measurement worker is not responding."));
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

QString WorkerClient::connectionState() const
{
    return m_state;
}
ConnectionState::State WorkerClient::connectionStateValue() const
{
    return ConnectionState::fromString(m_state);
}
QString WorkerClient::lastError() const
{
    return m_lastError;
}
QVariantMap WorkerClient::status() const
{
    return m_status;
}
workspace::WorkerStatus WorkerClient::statusSnapshot() const
{
    return workspace::WorkerStatus::fromVariantMap(m_status);
}
QString WorkerClient::lastUpdateUtc() const
{
    return m_lastUpdateUtc;
}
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
QVariantMap WorkerClient::recording() const
{
    return m_recording;
}
workspace::Recording WorkerClient::recordingSnapshot() const
{
    if (m_legacyMeasurement.isEmpty())
        return {};
    return recordingSnapshots().forMeasurement(m_legacyMeasurement);
}
QVariantMap WorkerClient::recordings() const
{
    return m_recordings;
}
workspace::Recordings WorkerClient::recordingSnapshots() const
{
    if (m_recordingSnapshotsDirty) {
        for (const auto& id : m_dirtyRecordingIds) {
            const auto it = m_recordings.constFind(id);
            if (it == m_recordings.cend())
                m_cachedRecordingsById.remove(id);
            else
                m_cachedRecordingsById.insert(id, workspace::Recording::fromVariantMap(id, it.value().toMap()));
        }
        m_dirtyRecordingIds.clear();
        m_cachedRecordingSnapshots = {};
        m_cachedRecordingSnapshots.count = static_cast<int>(m_cachedRecordingsById.size());
        m_cachedRecordingSnapshots.entries.reserve(m_cachedRecordingsById.size());
        for (auto it = m_cachedRecordingsById.cbegin(); it != m_cachedRecordingsById.cend(); ++it)
            m_cachedRecordingSnapshots.entries.append(it.value());
        m_recordingSnapshotsDirty = false;
    }
    return m_cachedRecordingSnapshots;
}
QVariantMap WorkerClient::recordingFor(QString measurementId) const
{
    return m_recordings.value(measurementId).toMap();
}
qint64 WorkerClient::recordingAgeMs(const QString& measurementId) const
{
    const auto age = m_recordingAges.constFind(measurementId);
    return age == m_recordingAges.cend() || !age->isValid() ? -1 : age->elapsed();
}
bool WorkerClient::recordingMayBeActive() const
{
    return m_recordingMayBeActive;
}

int WorkerClient::activeCheckCount() const
{
    if (!statusFresh() || !m_status.contains("activeCheckIds"))
        return -1;
    return static_cast<int>(m_status.value("activeCheckIds").toList().size());
}

int WorkerClient::activeRecordingCount() const
{
    const auto checks = activeCheckCount();
    if (checks < 0 || !m_status.contains("activeMeasurements"))
        return -1;
    return m_status.value("activeMeasurements").toInt() - checks;
}

bool WorkerClient::guidedCheckMayBeActive() const
{
    for (const auto& id : m_startingMeasurements) {
        const auto request = recordingFor(id).value("request").toMap();
        if (request.isEmpty() || request.contains("fieldCheck") || request.contains("locationCheck"))
            return true;
    }
    if (m_state != "ready")
        return m_recordingMayBeActive || QFileInfo::exists(WorkerServer::keyPath(m_directory));
    if (!m_statusAge.isValid() || m_statusAge.elapsed() >= 5000)
        return true;
    if (!m_status.contains("activeCheckIds"))
        return m_status.value("activeMeasurements").toInt() > 0;
    return !m_status.value("activeCheckIds").toList().isEmpty();
}

void WorkerClient::setGuidedCheckStartGuard(const GuidedCheckStartGuard& guard)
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
    // Replies read after the pause may describe an outdated worker state, so start a fresh measurement.
    m_connectDeadline.restart();
    m_socket.abort();
    if (m_wanted && !m_retry.isActive())
        m_retry.start();
}

bool WorkerClient::sourceMayBeRecording(const QString& sourceId) const
{
    if (m_state != "ready")
        return m_recordingMayBeActive || !m_startingMeasurements.isEmpty() ||
               QFileInfo::exists(WorkerServer::keyPath(m_directory));
    if (!m_recordingMayBeActive && m_startingMeasurements.isEmpty())
        return false;
    if (m_state != "ready" || !m_statusAge.isValid() || m_statusAge.elapsed() >= 5000 ||
        !m_status.contains("activeSourceIds"))
        return true;
    if (m_status.value("activeSourceIds").toList().contains(sourceId))
        return true;
    for (const auto& value : m_recordings) {
        const auto recording = value.toMap();
        if (!QStringList{"recording", "persistence-error"}.contains(recording.value("state").toString()))
            continue;
        const auto points = recording.value("points").toList();
        if (points.isEmpty())
            return true;
        for (const auto& point : points) {
            const auto capturedSource = point.toMap().value("sourceId").toString();
            if (QUuid(capturedSource).isNull() || capturedSource == sourceId)
                return true;
        }
    }
    for (const auto& id : m_startingMeasurements) {
        const auto snapshot = m_recordings.value(id).toMap();
        const auto points = snapshot.value("request").toMap().value("points").toList();
        if (points.isEmpty())
            return true;
        for (const auto& point : points)
            if (point.toMap().value("sourceId").toString() == sourceId)
                return true;
    }
    return false;
}

QString WorkerClient::requestMeasurement(const QString& method, const QJsonObject& arguments) const
{
    return method == "measurement-start" ? arguments.value("measurement").toObject().value("measurementId").toString()
                                         : arguments.value("measurementId").toString();
}

QString WorkerClient::pendingCommandFor(const QString& measurementId) const
{
    if (m_pendingMeasurement == measurementId)
        return m_pendingMethod;
    for (const auto& command : m_commands) {
        if (requestMeasurement(command.method, command.arguments) == measurementId)
            return command.method;
    }
    return {};
}

void WorkerClient::publishRecording(const QString& measurementId, QVariantMap snapshot,
                                    std::optional<workspace::Recording> typedSnapshot)
{
    m_recordings.insert(measurementId, snapshot);
    if (typedSnapshot.has_value()) {
        m_cachedRecordingsById.insert(measurementId, std::move(*typedSnapshot));
        m_dirtyRecordingIds.remove(measurementId);
    } else {
        m_dirtyRecordingIds.insert(measurementId);
    }
    m_recordingSnapshotsDirty = true;
    if (measurementId == m_legacyMeasurement) {
        m_recording = snapshot;
        m_legacyRecordingDirty = true;
    }
    // One reply publishes several snapshots; every notification re-evaluates the
    // QML bindings on the whole snapshot, so they are merged per event-loop turn.
    if (m_recordingsNotifyPending)
        return;
    m_recordingsNotifyPending = true;
    QMetaObject::invokeMethod(
        this,
        [this]() {
            m_recordingsNotifyPending = false;
            if (std::exchange(m_legacyRecordingDirty, false))
                emit recordingChanged();
            emit recordingsChanged();
        },
        Qt::QueuedConnection);
}

void WorkerClient::updateObservation(const QString& measurementId)
{
    if (measurementId.isEmpty())
        return;
    auto snapshot = recordingFor(measurementId);
    snapshot.insert("measurementId", measurementId);
    if (!snapshot.contains("fresh"))
        snapshot.insert("fresh", false);
    if (!snapshot.contains("lastUpdateUtc"))
        snapshot.insert("lastUpdateUtc", QString());
    if (!snapshot.contains("lastError"))
        snapshot.insert("lastError", QString());
    if (!snapshot.contains("pendingCommand"))
        snapshot.insert("pendingCommand", QString());
    const int owners = static_cast<int>(m_observers.value(measurementId).size()) +
                       int(m_legacyMeasurement == measurementId) + int(m_startedMeasurements.contains(measurementId));
    snapshot.insert("observerCount", owners);
    snapshot.insert("observing", owners > 0);
    publishRecording(measurementId, snapshot);
}

bool WorkerClient::rejectRecording(const QString& measurementId, const QString& message)
{
    m_lastError = message;
    emit lastErrorChanged();
    if (!measurementId.isEmpty()) {
        updateObservation(measurementId);
        auto snapshot = recordingFor(measurementId);
        snapshot.insert("lastError", message);
        publishRecording(measurementId, snapshot);
    }
    return false;
}

bool WorkerClient::observeRecording(QString measurementId, QString observerId)
{
    if (QUuid(measurementId).isNull() || observerId.trimmed().isEmpty())
        return rejectRecording(measurementId, tr("A valid measurement ID and observer ID are required."));
    m_observers[measurementId].insert(observerId);
    updateObservation(measurementId);
    dispatch();
    return true;
}

void WorkerClient::releaseRecording(QString measurementId, QString observerId)
{
    if (!m_observers.contains(measurementId) || !m_observers[measurementId].remove(observerId))
        return;
    if (m_observers[measurementId].isEmpty())
        m_observers.remove(measurementId);
    updateObservation(measurementId);
}

void WorkerClient::focusRecording(const QString& measurementId)
{
    const auto previous = m_legacyMeasurement;
    m_legacyMeasurement = measurementId;
    updateObservation(previous);
    updateObservation(measurementId);
}

bool WorkerClient::recordingCommand(const QString& method, const QJsonObject& arguments)
{
    const auto measurementId = requestMeasurement(method, arguments);
    if (QUuid(measurementId).isNull())
        return rejectRecording(measurementId, tr("A valid recording ID is required."));
    if (m_state != "ready" || m_shutdownRequested || m_exitPreparationPending || m_exitPrepared ||
        m_commands.size() >= 32)
        return rejectRecording(measurementId,
                               tr("Connect to the worker and wait for the pending measurement commands."));
    if (method == "measurement-start") {
        const auto state = recordingFor(measurementId).value("state").toString();
        if (m_startingMeasurements.contains(measurementId) ||
            m_status.value("measurementIds").toList().contains(measurementId) ||
            QStringList{"starting", "recording", "persistence-error"}.contains(state))
            return rejectRecording(measurementId, tr("This recording already has a pending or active start."));
        const auto request = arguments.value("measurement").toObject();
        if ((request.contains("fieldCheck") || request.contains("locationCheck")) && m_guidedCheckStartGuard) {
            QString error;
            if (!m_guidedCheckStartGuard(error))
                return rejectRecording(
                    measurementId,
                    error.isEmpty() ? tr("Cannot stop event-audio playback before starting the guided check.") : error);
        }
        m_startingMeasurements.insert(measurementId);
        m_recordingMayBeActive = true;
        emit statusChanged();
    }
    m_commands.enqueue({method, arguments});
    focusRecording(measurementId);
    auto snapshot = recordingFor(measurementId);
    if (method == "measurement-start")
        snapshot.insert("request", arguments.value("measurement").toObject().toVariantMap());
    snapshot.insert("pendingCommand", pendingCommandFor(measurementId));
    snapshot.insert("lastError", QString());
    publishRecording(measurementId, snapshot);
    dispatch();
    return true;
}

bool WorkerClient::startRecording(const QVariantMap& measurement)
{
    return recordingCommand("measurement-start", {{"measurement", QJsonObject::fromVariantMap(measurement)}});
}

bool WorkerClient::stopRecording(const QString& measurementId)
{
    return recordingCommand("measurement-stop", {{"measurementId", measurementId}});
}

bool WorkerClient::watchRecording(const QString& measurementId)
{
    return recordingCommand("measurement-status", {{"measurementId", measurementId}});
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
        (m_commands.isEmpty() || (!m_lastRequestWasPoll && m_commands.head().method != "measurement-start"))) {
        QStringList measurements;
        for (auto it = m_recordings.cbegin(); it != m_recordings.cend(); ++it) {
            if (it.value().toMap().value("observing").toBool() && !m_startingMeasurements.contains(it.key()))
                measurements.append(it.key());
        }
        if (!measurements.isEmpty()) {
            measurements.sort();
            auto next = std::upper_bound(measurements.cbegin(), measurements.cend(), m_lastPolledMeasurement);
            m_lastPolledMeasurement = next == measurements.cend() ? measurements.first() : *next;
            m_pollAge.start();
            m_lastRequestWasPoll = true;
            send("measurement-status", {{"measurementId", m_lastPolledMeasurement}});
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
    m_pendingMeasurement.clear();
    m_commands.clear();
    m_startingMeasurements.clear();
}

void WorkerClient::setState(const QString& state)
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
    const auto measurementIds = m_recordings.keys();
    for (const auto& measurementId : measurementIds) {
        auto snapshot = recordingFor(measurementId);
        snapshot.insert("fresh", false);
        snapshot.insert("pendingCommand", QString());
        snapshot.insert("lastError", tr("The measurement worker is disconnected."));
        publishRecording(measurementId, snapshot);
    }
    emit statusChanged();
}

void WorkerClient::fail(const QString& message)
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
    const auto measurementIds = m_recordings.keys();
    for (const auto& measurementId : measurementIds) {
        auto snapshot = recordingFor(measurementId);
        snapshot.insert("lastError", message);
        publishRecording(measurementId, snapshot);
    }
    m_lastError = message;
    qWarning().noquote() << "Measurement worker client:" << message;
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
    if (!QFile::setPermissions(m_directory, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner)) {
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
        qWarning() << "Measurement worker connection lost; clearing live status and reconnecting.";
        if (m_state == "ready") {
            m_connectDeadline.restart();
            m_launched = false;
        }
        setState("reconnecting");
    }
    m_retry.start();
}

bool WorkerClient::send(const QString& method, const QJsonObject& arguments)
{
    if (m_socket.state() != QLocalSocket::ConnectedState || !m_pendingId.isEmpty() ||
        m_nextRequest == std::numeric_limits<quint64>::max()) {
        fail(tr("The measurement worker is not connected."));
        return false;
    }
    auto request = arguments;
    m_pendingId = QString::number(++m_nextRequest);
    m_pendingMethod = method;
    m_pendingMeasurement = requestMeasurement(method, arguments);
    request["protocol"] = WorkerServer::ProtocolVersion;
    request["id"] = m_pendingId;
    request["method"] = method;
    const auto bytes = QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n';
    if (bytes.size() > WorkerServer::MaximumRequestBytes) {
        fail(tr("The measurement configuration exceeds the worker request size limit."));
        return false;
    }
    if (method == "measurement-start") {
        m_recordingMayBeActive = true;
        emit statusChanged();
    }
    if (m_socket.write(bytes) != bytes.size()) {
        fail(tr("Cannot send the measurement worker request: %1").arg(m_socket.errorString()));
        return false;
    }
    if (!m_pendingMeasurement.isEmpty() && !m_lastRequestWasPoll) {
        auto snapshot = recordingFor(m_pendingMeasurement);
        snapshot.insert("pendingCommand", method);
        publishRecording(m_pendingMeasurement, snapshot);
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

void WorkerClient::handleReply(const QJsonObject& reply)
{
    if (reply.value("protocol") != QJsonValue(WorkerServer::ProtocolVersion) || m_pendingId.isEmpty() ||
        reply.value("id").toString() != m_pendingId || reply.contains("result") == reply.contains("error")) {
        fail(tr("The measurement worker returned an unexpected protocol envelope."));
        return;
    }
    m_replyDeadline.stop();
    const auto method = m_pendingMethod;
    const auto requestedMeasurement = m_pendingMeasurement;
    if (reply.contains("error")) {
        handleErrorReply(method, requestedMeasurement, reply.value("error").toObject());
        return;
    }
    if (!reply.value("result").isObject()) {
        fail(tr("The measurement worker returned an invalid result."));
        return;
    }
    const auto result = reply.value("result").toObject();
    m_pendingId.clear();
    m_pendingMethod.clear();
    m_pendingMeasurement.clear();
    if (method == "authenticate") {
        handleAuthenticateResult(result);
    } else if (method == "status") {
        if (validStatusResult(result))
            applyStatusResult(result);
    } else if (method.startsWith("measurement-")) {
        handleMeasurementResult(method, requestedMeasurement, result);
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

void WorkerClient::handleErrorReply(const QString& method, const QString& requestedMeasurement,
                                    const QJsonObject& error)
{
    if (method == "shutdown-when-unused") {
        m_pendingId.clear();
        m_pendingMethod.clear();
        m_pendingMeasurement.clear();
        if (error.value("code") == QJsonValue("measurement-busy")) {
            m_recordingMayBeActive = true;
            emit statusChanged();
        }
        const auto message =
            tr("Cannot prepare the worker for application exit: %1").arg(error.value("message").toString());
        m_lastError = message;
        emit lastErrorChanged();
        finishExitPreparation(message);
        dispatch();
        return;
    }
    if (method.startsWith("measurement-")) {
        m_pendingId.clear();
        m_pendingMethod.clear();
        m_pendingMeasurement.clear();
        if (method == "measurement-start")
            m_startingMeasurements.remove(requestedMeasurement);
        auto snapshot = recordingFor(requestedMeasurement);
        snapshot.insert("fresh", false);
        snapshot.insert("pendingCommand", pendingCommandFor(requestedMeasurement));
        publishRecording(requestedMeasurement, snapshot);
        qWarning().noquote() << "Measurement worker rejected" << method << "for" << requestedMeasurement << "("
                             << error.value("code").toString() << ")";
        rejectRecording(requestedMeasurement, error.value("message").toString());
        dispatch();
        return;
    }
    fail(tr("Measurement worker rejected the request (%1): %2")
             .arg(error.value("code").toString(), error.value("message").toString()));
}

void WorkerClient::handleAuthenticateResult(const QJsonObject& result)
{
    if (result.value("authenticated") != QJsonValue(true) || QUuid(result.value("instanceId").toString()).isNull()) {
        fail(tr("The measurement worker did not confirm authentication."));
        return;
    }
    m_instanceId = result.value("instanceId").toString();
    send("status");
}

bool WorkerClient::validStatusResult(const QJsonObject& result)
{
    const auto devices = result.value("activeDevices").toInt(-1);
    const auto state = result.value("state").toString();
    const auto measurements = result.value("activeMeasurements").toInt(-1);
    if (result.value("instanceId").toString() != m_instanceId ||
        (state != "idle" && state != "observing" && state != "recording") || devices < 0 ||
        result.value("activeDevices") != QJsonValue(devices) || (state == "idle") != (devices == 0) ||
        result.value("captureAvailable") != QJsonValue(false) || measurements < 0 || measurements > 4 ||
        result.value("activeMeasurements") != QJsonValue(measurements) ||
        (state == "recording") != (measurements > 0)) {
        fail(tr("The worker returned unsupported or invalid acquisition status."));
        return false;
    }
    if (result.contains("activeSourceIds")) {
        const auto sources = result.value("activeSourceIds").toArray();
        QSet<QString> known;
        bool invalid =
            !result.value("activeSourceIds").isArray() || sources.size() > 8 || (measurements > 0 && sources.isEmpty());
        for (const auto& source : sources) {
            const auto id = source.toString();
            invalid |= QUuid(id).isNull() || QUuid(id).toString(QUuid::WithoutBraces) != id || known.contains(id);
            known.insert(id);
        }
        if (invalid) {
            fail(tr("The worker returned invalid active source identifiers."));
            return false;
        }
    }
    if (result.contains("activeCheckIds")) {
        const auto checks = result.value("activeCheckIds").toArray();
        const auto activeIds = result.value("measurementIds").toArray();
        QSet<QString> known;
        bool invalid = !result.value("activeCheckIds").isArray() || !result.value("measurementIds").isArray() ||
                       checks.size() > measurements;
        for (const auto& value : checks) {
            const auto id = value.toString();
            invalid |= QUuid(id).isNull() || QUuid(id).toString(QUuid::WithoutBraces) != id || known.contains(id) ||
                       !activeIds.contains(id);
            known.insert(id);
        }
        if (invalid) {
            fail(tr("The worker returned invalid active guided-check identifiers."));
            return false;
        }
    }
    return true;
}

void WorkerClient::applyStatusResult(const QJsonObject& result)
{
    const auto devices = result.value("activeDevices").toInt(-1);
    const auto measurements = result.value("activeMeasurements").toInt(-1);
    m_status = result.toVariantMap();
    m_recordingMayBeActive = measurements > 0 || !m_startingMeasurements.isEmpty();
    m_lastUpdateUtc = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    m_statusAge.start();
    setState("ready");
    m_statusWasFresh = true;
    emit statusChanged();
    if (!m_wanted)
        return;
    m_heartbeat.start();
    if (m_exitPreparationPending) {
        if (measurements > 0 || !m_startingMeasurements.isEmpty()) {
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
}

void WorkerClient::handleMeasurementResult(const QString& method, const QString& requestedMeasurement,
                                           const QJsonObject& result)
{
    const auto measurementId = result.value("measurementId").toString();
    const auto state = result.value("state").toString();
    if (QUuid(measurementId).isNull() || measurementId != requestedMeasurement ||
        !QStringList{"starting", "recording", "stopped", "incomplete", "failed", "interrupted", "persistence-error"}
             .contains(state)) {
        fail(tr("The worker returned invalid recording state."));
        return;
    }
    if (method == "measurement-start") {
        m_startingMeasurements.remove(measurementId);
        m_startedMeasurements.insert(measurementId);
        m_statusAge.invalidate();
    }
    if (state == "starting" || state == "recording" || state == "persistence-error") {
        m_recordingMayBeActive = true;
        emit statusChanged();
    } else
        m_startedMeasurements.remove(measurementId);
    auto snapshot = result.toVariantMap();
    m_recordingAges[measurementId].start();
    const auto nowUtc = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    const auto pendingCommand = pendingCommandFor(measurementId);
    const int owners = static_cast<int>(m_observers.value(measurementId).size()) +
                       int(m_legacyMeasurement == measurementId) + int(m_startedMeasurements.contains(measurementId));
    snapshot.insert("fresh", true);
    snapshot.insert("lastUpdateUtc", nowUtc);
    snapshot.insert("lastError", QString());
    snapshot.insert("pendingCommand", pendingCommand);
    snapshot.insert("observerCount", owners);
    snapshot.insert("observing", owners > 0);
    auto typed = workspace::Recording::fromJsonObject(measurementId, result);
    typed.fresh = true;
    typed.lastUpdateUtc = nowUtc;
    typed.lastError.clear();
    typed.pendingCommand = pendingCommand;
    typed.observerCount = owners;
    typed.observing = owners > 0;
    publishRecording(measurementId, std::move(snapshot), std::move(typed));
    m_lastError.clear();
    emit lastErrorChanged();
    if (method == "measurement-stop")
        m_statusAge.invalidate();
    dispatch();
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

void WorkerClient::finishExitPreparation(const QString& error)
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
    if (m_recordingMayBeActive || !m_startingMeasurements.isEmpty()) {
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

} // namespace worker
