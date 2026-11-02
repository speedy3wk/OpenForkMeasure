#include "workerclient.h"
#include "workerserver.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#if QT_CONFIG(process)
#include <QProcess>
#endif
#include <QUuid>
#include <limits>

namespace soundlevel {

WorkerClient::WorkerClient(const QString &stateDirectory, const QString &workerExecutable,
                           const QStringList &workerArguments, QObject *parent)
    : QObject(parent), m_directory(stateDirectory), m_executable(workerExecutable), m_arguments(workerArguments)
{
    m_retry.setSingleShot(true);
    m_retry.setInterval(100);
    m_heartbeat.setInterval(2000);
    m_replyDeadline.setSingleShot(true);
    m_replyDeadline.setInterval(5000);
    connect(&m_retry, &QTimer::timeout, this, &WorkerClient::attemptConnection);
    connect(&m_heartbeat, &QTimer::timeout, this, [this]() {
        if (m_pendingId.isEmpty())
            send("status");
    });
    connect(&m_replyDeadline, &QTimer::timeout, this, [this]() {
        fail(tr("The measurement worker did not answer its request before the deadline."));
    });
    connect(&m_socket, &QLocalSocket::connected, this, &WorkerClient::onConnected);
    connect(&m_socket, &QLocalSocket::disconnected, this, &WorkerClient::onDisconnected);
    connect(&m_socket, &QLocalSocket::readyRead, this, &WorkerClient::readReplies);
    m_socket.setReadBufferSize(WorkerServer::MaximumRequestBytes + 1);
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
bool WorkerClient::launchSupported() const { return QT_CONFIG(process); }
QVariantMap WorkerClient::recording() const { return m_recording; }
bool WorkerClient::recordingMayBeActive() const { return m_recordingMayBeActive; }

bool WorkerClient::recordingCommand(const QString &method, const QJsonObject &arguments)
{
    if (m_state != "ready" || !m_queuedMethod.isEmpty()) {
        m_lastError = tr("Connect to the worker and wait for the pending session command.");
        emit lastErrorChanged();
        return false;
    }
    if (!m_pendingId.isEmpty()) {
        m_queuedMethod = method;
        m_queuedArguments = arguments;
        return true;
    }
    return send(method, arguments);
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
    m_recording.clear();
    emit recordingChanged();
    emit statusChanged();
}

void WorkerClient::fail(const QString &message)
{
    m_wanted = false;
    m_retry.stop();
    m_heartbeat.stop();
    m_replyDeadline.stop();
    m_pendingId.clear();
    m_pendingMethod.clear();
    m_queuedMethod.clear();
    m_queuedArguments = {};
    m_socket.abort();
    m_buffer.clear();
    clearStatus();
    m_lastError = message;
    qWarning().noquote() << "Sound-level worker client:" << message;
    setState("error");
    emit lastErrorChanged();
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
    m_wanted = false;
    m_retry.stop();
    m_heartbeat.stop();
    m_replyDeadline.stop();
    m_pendingId.clear();
    m_pendingMethod.clear();
    m_queuedMethod.clear();
    m_queuedArguments = {};
    m_socket.abort();
    m_buffer.clear();
    clearStatus();
    setState("disconnected");
}

void WorkerClient::attemptConnection()
{
    if (!m_wanted)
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
#if QT_CONFIG(process)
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
    m_pendingId.clear();
    m_pendingMethod.clear();
    m_queuedMethod.clear();
    m_queuedArguments = {};
    m_buffer.clear();
    clearStatus();
    if (!m_wanted)
        return;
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
        if ((newline < 0 && m_buffer.size() > WorkerServer::MaximumRequestBytes) ||
            newline > WorkerServer::MaximumRequestBytes) {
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
    if (reply.contains("error")) {
        const auto error = reply.value("error").toObject();
        if (m_pendingMethod.startsWith("session-")) {
            m_pendingId.clear();
            m_pendingMethod.clear();
            m_queuedMethod.clear();
            m_queuedArguments = {};
            m_watchedSession.clear();
            m_lastError = tr("Session command rejected (%1): %2")
                              .arg(error.value("code").toString(), error.value("message").toString());
            qWarning().noquote() << m_lastError;
            emit lastErrorChanged();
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
    const auto method = m_pendingMethod;
    m_pendingId.clear();
    m_pendingMethod.clear();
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
        m_status = result.toVariantMap();
        m_recordingMayBeActive = sessions > 0;
        m_lastUpdateUtc = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
        setState("ready");
        emit statusChanged();
        if (!m_wanted)
            return;
        m_heartbeat.start();
        if (!m_queuedMethod.isEmpty()) {
            const auto queued = m_queuedMethod;
            const auto arguments = m_queuedArguments;
            m_queuedMethod.clear();
            m_queuedArguments = {};
            send(queued, arguments);
            return;
        }
        if (m_shutdownRequested) {
            if (devices != 0) {
                m_shutdownRequested = false;
                m_lastError = tr("Close active audio input subscriptions before idle shutdown.");
                emit lastErrorChanged();
            } else {
                send("shutdown");
            }
        } else if (!m_watchedSession.isEmpty()) {
            send("session-status", {{"sessionId", m_watchedSession}});
        }
    } else if (method.startsWith("session-")) {
        const auto sessionId = result.value("sessionId").toString();
        const auto state = result.value("state").toString();
        if (QUuid(sessionId).isNull() ||
            !QStringList{"starting", "recording", "stopped", "incomplete", "failed", "interrupted", "persistence-error"}.contains(state)) {
            fail(tr("The worker returned invalid recording state."));
            return;
        }
        m_recording = result.toVariantMap();
        if (state == "recording" || state == "persistence-error") {
            m_recordingMayBeActive = true;
            emit statusChanged();
        }
        m_watchedSession = state == "recording" ? sessionId : QString();
        m_lastError.clear();
        emit lastErrorChanged();
        emit recordingChanged();
        if (!m_queuedMethod.isEmpty()) {
            const auto queued = m_queuedMethod;
            const auto arguments = m_queuedArguments;
            m_queuedMethod.clear();
            m_queuedArguments = {};
            send(queued, arguments);
        } else if (method == "session-stop") {
            send("status");
        }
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

} // namespace soundlevel
