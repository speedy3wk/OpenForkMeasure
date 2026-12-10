#include "workerserver.h"

#include <QCoreApplication>
#include <QAbstractSocket>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QLockFile>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QTimer>
#include <QUuid>
#include <QSet>
#include <algorithm>
#include <cstring>
#include "common/workingfolder.h"
#ifdef Q_OS_ANDROID
#include <QtCore/private/qandroidextras_p.h>
#include "androidservice.h"
#endif
#ifdef Q_OS_WIN
#include <objbase.h>
#else
#include <csignal>
#endif

namespace worker
{
namespace
{

constexpr int MaximumConnections = 32;
constexpr qint64 MaximumQueuedReplyBytes = 262144;

QString absoluteDirectory(const QString& directory)
{
    const QFileInfo info(directory);
    const auto canonical = info.canonicalFilePath();
    return canonical.isEmpty() ? info.absoluteFilePath() : canonical;
}

QByteArray randomToken()
{
    QByteArray bytes(32, Qt::Uninitialized);
    for (qsizetype offset = 0; offset < bytes.size(); offset += sizeof(quint32)) {
        const auto value = QRandomGenerator::system()->generate();
        std::memcpy(bytes.data() + offset, &value, sizeof(value));
    }
    return bytes.toHex();
}

bool tokenMatches(const QByteArray& expected, const QByteArray& provided)
{
    if (provided.size() != expected.size())
        return false;
    unsigned char difference = 0;
    for (qsizetype index = 0; index < expected.size(); ++index)
        difference |= static_cast<unsigned char>(expected[index]) ^ static_cast<unsigned char>(provided[index]);
    return difference == 0;
}

} // namespace

WorkerServer::WorkerServer(const QString& stateDirectory, QObject* parent)
    : QObject(parent), m_directory(stateDirectory)
{
    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    m_server.setMaxPendingConnections(MaximumConnections);
    connect(&m_server, &QLocalServer::newConnection, this, &WorkerServer::acceptConnections);
    m_checkLockTimer.setInterval(100);
    connect(&m_checkLockTimer, &QTimer::timeout, this, &WorkerServer::releaseCheckLockIfIdle);
    m_exitTimer.setInterval(250);
    connect(&m_exitTimer, &QTimer::timeout, this, &WorkerServer::shutdownIfUnused);
#ifdef Q_OS_ANDROID
    m_androidIdleTimer.setInterval(5000);
    connect(&m_androidIdleTimer, &QTimer::timeout, this, [this]() {
        if (!m_connections.isEmpty() || m_server.hasPendingConnections())
            return;
        if (hasUnfinishedRecording())
            return;
        emit shutdownRequested();
    });
#endif
}

WorkerServer::~WorkerServer()
{
    m_server.close();
    for (auto* socket : m_connections.keys()) {
        m_connections[socket].input.reset();
        disconnect(socket, nullptr, this, nullptr);
        socket->abort();
        delete socket;
    }
    if (m_started && QFileInfo::exists(keyPath(m_directory)) && !QFile::remove(keyPath(m_directory)))
        qWarning() << "Cannot remove the stopped worker's private startup key.";
}

QString WorkerServer::endpointName(const QString& directory)
{
    const auto digest =
        QCryptographicHash::hash(absoluteDirectory(directory).toUtf8(), QCryptographicHash::Sha256).toHex().first(24);
#ifdef Q_OS_IOS
    // iOS sandbox temp paths are ~89 bytes; keep the Unix socket name within sun_path's 104-byte limit.
    return "w" + QString::fromLatin1(digest.first(6));
#else
    return "ofm-worker-" + QString::fromLatin1(digest);
#endif
}

QString WorkerServer::keyPath(const QString& directory)
{
    return QDir(directory).filePath("worker.key");
}

QString WorkerServer::checkPlaybackLockPath(const QString& directory)
{
    return QDir(absoluteDirectory(directory)).filePath("guided-check-playback.lock");
}

QString WorkerServer::lastError() const
{
    return m_lastError;
}

void WorkerServer::setInputOpener(const WorkerInputOpener& opener)
{
    m_inputOpener = opener;
}
void WorkerServer::setInputGainReader(const WorkerInputGainReader& reader)
{
    m_inputGainReader = reader;
}

void WorkerServer::releaseCheckLockIfIdle()
{
    if (m_startingChecks)
        return;
    for (const auto& entry : m_recordings)
        if (entry.second->active() && entry.second->guidedCheck())
            return;
    m_checkLockTimer.stop();
    m_checkPlaybackLock.reset();
}

bool WorkerServer::hasUnfinishedRecording() const
{
    for (const auto& entry : m_recordings) {
        if (entry.second->active() || entry.second->hasUncommittedState())
            return true;
    }
    return false;
}

void WorkerServer::shutdownIfUnused()
{
    if (!m_exitWhenUnused || !m_connections.isEmpty() || m_server.hasPendingConnections()) {
        m_exitTimer.stop();
        return;
    }
    if (hasUnfinishedRecording())
        return;
    m_stopping = true;
    m_exitTimer.stop();
    m_server.close();
    emit shutdownRequested();
}

WorkerServer::StartResult WorkerServer::fail(const QString& message)
{
    m_lastError = message;
    qWarning().noquote() << "Worker:" << message;
    m_server.close();
    m_lock.reset();
    return StartResult::Failed;
}

WorkerServer::StartResult WorkerServer::start()
{
    m_lastError.clear();
    if (m_started)
        return StartResult::Started;
    if (m_directory.isEmpty() || !QDir().mkpath(m_directory))
        return fail(tr("Cannot create the worker state directory."));
    m_directory = absoluteDirectory(m_directory);
    if (!QFile::setPermissions(m_directory, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner))
        return fail(tr("Cannot restrict access to the worker state directory."));
    m_lock = std::make_unique<QLockFile>(QDir(m_directory).filePath("worker.lock"));
    m_lock->setStaleLockTime(0);
    if (!m_lock->tryLock()) {
        if (m_lock->error() == QLockFile::LockFailedError) {
            m_lastError = tr("Another worker owns this state directory.");
            qInfo().noquote() << m_lastError;
            return StartResult::AlreadyRunning;
        }
        return fail(tr("Cannot acquire the worker ownership lock."));
    }
    if (!Recording::recover(QDir(m_directory).filePath("recordings"), m_recoveredRecordings, m_lastError))
        return fail(m_lastError);
    m_token = randomToken();
    if (QFileInfo(keyPath(m_directory)).isSymLink())
        return fail(tr("Refusing to publish the worker key through a symbolic link."));
    if (QFileInfo::exists(keyPath(m_directory)) && !QFile::remove(keyPath(m_directory)))
        return fail(tr("Cannot remove the previous worker startup key."));
    const auto endpoint = endpointName(m_directory);
    if (!m_server.listen(endpoint)) {
        // Only the owner of the process lock may remove a stale local endpoint.
        if (m_server.serverError() != QAbstractSocket::AddressInUseError || !QLocalServer::removeServer(endpoint) ||
            !m_server.listen(endpoint)) {
            if (QFileInfo::exists(keyPath(m_directory)) && !QFile::remove(keyPath(m_directory)))
                qWarning() << "Cannot remove the failed worker's startup key.";
            return fail(tr("Cannot listen on the local worker endpoint: %1").arg(m_server.errorString()));
        }
    }
    QSaveFile key(keyPath(m_directory));
    key.setDirectWriteFallback(false);
    if (!key.open(QIODevice::WriteOnly) || !key.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) ||
        key.write(m_token) != m_token.size() || !key.commit())
        return fail(tr("Cannot publish the private worker startup key: %1").arg(key.errorString()));
    m_instanceId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_startedUtc = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    m_started = true;
#ifdef Q_OS_ANDROID
    m_androidIdleTimer.start();
#endif
    return StartResult::Started;
}

void WorkerServer::acceptConnections()
{
    while (m_server.hasPendingConnections()) {
        auto* socket = m_server.nextPendingConnection();
        if (!socket)
            break;
        if (m_stopping || m_connections.size() >= MaximumConnections) {
            reject(socket, "", "busy", tr("The worker is stopping or has reached its connection limit."));
            socket->deleteLater();
            continue;
        }
        socket->setReadBufferSize(MaximumRequestBytes + 1);
        m_connections.insert(socket, {});
        connect(socket, &QLocalSocket::readyRead, this, [this, socket]() { readRequests(socket); });
        connect(socket, &QLocalSocket::disconnected, this, [this, socket]() {
            const auto input = m_connections.take(socket).input;
            // Socket failure may be emitted from inside this observer's drain().
            if (input)
                QTimer::singleShot(0, this, [input]() {});
            socket->deleteLater();
            if (m_exitWhenUnused)
                m_exitTimer.start();
        });
        connect(socket, &QLocalSocket::errorOccurred, this, [socket](QLocalSocket::LocalSocketError error) {
            if (error != QLocalSocket::PeerClosedError)
                qWarning() << "Worker local connection error:" << socket->errorString();
        });
        QTimer::singleShot(5000, socket, [this, socket]() {
            const auto connection = m_connections.constFind(socket);
            if (connection != m_connections.cend() && !connection->authenticated)
                reject(socket, "", "authentication-timeout", tr("Authenticate before sending worker requests."));
        });
        if (socket->bytesAvailable() > 0)
            readRequests(socket);
    }
}

void WorkerServer::readRequests(QLocalSocket* socket)
{
    auto connection = m_connections.find(socket);
    if (connection == m_connections.end())
        return;
    connection->buffer.append(socket->readAll());
    while (socket->state() == QLocalSocket::ConnectedState) {
        connection = m_connections.find(socket);
        if (connection == m_connections.end())
            return;
        const auto newline = connection->buffer.indexOf('\n');
        if (newline < 0) {
            if (connection->buffer.size() > MaximumRequestBytes)
                reject(socket, "", "request-too-large", tr("The worker request exceeds its size limit."));
            return;
        }
        if (newline > MaximumRequestBytes) {
            reject(socket, "", "request-too-large", tr("The worker request exceeds its size limit."));
            return;
        }
        const auto line = connection->buffer.first(newline);
        connection->buffer.remove(0, newline + 1);
        QJsonParseError error;
        const auto document = QJsonDocument::fromJson(line, &error);
        if (error.error != QJsonParseError::NoError || !document.isObject()) {
            reject(socket, "", "invalid-json", tr("Worker requests must be JSON objects."));
            return;
        }
        dispatch(socket, document.object());
    }
}

bool WorkerServer::reply(QLocalSocket* socket, const QString& id, const QJsonObject& result)
{
    const auto bytes = QJsonDocument(QJsonObject{{"protocol", ProtocolVersion}, {"id", id}, {"result", result}})
                           .toJson(QJsonDocument::Compact) +
                       '\n';
    // Preserve the small control-reply backpressure limit while allowing two
    // bounded timeline snapshots. Small-reply floods cannot consume that headroom.
    const auto queueLimit = std::max<qint64>(MaximumQueuedReplyBytes, 2 * bytes.size());
    if (bytes.size() > MaximumReplyBytes || socket->bytesToWrite() + bytes.size() > queueLimit) {
        qWarning() << "Worker disconnected a client exceeding the reply queue limit.";
        socket->abort();
        return false;
    }
    if (socket->write(bytes) != bytes.size()) {
        qWarning() << "Cannot send worker reply:" << socket->errorString();
        socket->abort();
        return false;
    }
    return true;
}

void WorkerServer::reject(QLocalSocket* socket, const QString& id, const QString& code, const QString& message,
                          bool disconnect)
{
    qWarning().noquote() << "Worker rejected request:" << code;
    const auto bytes = QJsonDocument(QJsonObject{{"protocol", ProtocolVersion},
                                                 {"id", id},
                                                 {"error", QJsonObject{{"code", code}, {"message", message}}}})
                           .toJson(QJsonDocument::Compact) +
                       '\n';
    if (socket->bytesToWrite() + bytes.size() > MaximumQueuedReplyBytes) {
        socket->abort();
        return;
    }
    if (socket->write(bytes) != bytes.size())
        qWarning() << "Cannot send worker error:" << socket->errorString();
    if (disconnect)
        socket->disconnectFromServer();
}

void WorkerServer::dispatch(QLocalSocket* socket, const QJsonObject& request)
{
    const auto id = request.value("id").toString();
    const auto method = request.value("method").toString();
    if (request.value("protocol") != QJsonValue(ProtocolVersion) || id.isEmpty() || id.size() > 128 ||
        method.isEmpty() || method.size() > 64) {
        reject(socket, id.left(128), "invalid-envelope",
               tr("A supported protocol, request ID and method are required."));
        return;
    }
    const auto connection = m_connections.constFind(socket);
    if (connection == m_connections.cend())
        return;
    if (!connection->authenticated) {
        if (method != "authenticate" || !tokenMatches(m_token, request.value("token").toString().toLatin1())) {
            reject(socket, id, "unauthorized", tr("Worker authentication failed."));
            return;
        }
        m_connections[socket].authenticated = true;
        reply(socket, id, {{"authenticated", true}, {"instanceId", m_instanceId}});
        return;
    }
    if (m_stopping) {
        reject(socket, id, "stopping", tr("The worker is shutting down."));
        return;
    }
    if (connection->input) {
        reject(socket, id, "input-observer-only", tr("An input observer connection accepts no further commands."));
        return;
    }
    if (method == "status")
        handleStatus(socket, id);
    else if (method == "measurement-start")
        handleMeasurementStart(socket, id, request);
    else if (method == "measurement-status" || method == "measurement-stop")
        handleMeasurementQuery(socket, id, method, request);
    else if (method == "input-open")
        handleInputOpen(socket, id, request);
    else if (method == "shutdown-when-unused")
        handleShutdownWhenUnused(socket, id);
    else if (method == "shutdown")
        handleShutdown(socket, id);
    else
        reject(socket, id, "unsupported-method", tr("The worker method is not implemented."));
}

void WorkerServer::handleStatus(QLocalSocket* socket, const QString& id)
{
    QSet<QString> devices;
    QJsonArray active;
    QJsonArray activeChecks;
    QJsonArray activeSources;
    for (const auto& entry : m_recordings) {
        if (entry.second->active()) {
            devices.unite(entry.second->devices());
            active.append(entry.first);
            const auto measurement = entry.second->status();
            if (measurement.value("captureKind") != "measurement")
                activeChecks.append(entry.first);
            for (const auto& value : measurement.value("points").toArray()) {
                const auto sourceId = value.toObject().value("sourceId");
                if (!activeSources.contains(sourceId))
                    activeSources.append(sourceId);
            }
        }
    }
    for (const auto& entry : std::as_const(m_connections))
        if (entry.input)
            devices.insert(entry.input->device());
    reply(socket, id,
          {{"instanceId", m_instanceId},
           {"startedUtc", m_startedUtc},
           {"state", active.isEmpty() ? (devices.isEmpty() ? "idle" : "observing") : "recording"},
           {"captureAvailable", false},
           {"measurementRecordingAvailable", bool(m_inputOpener)},
           {"activeMeasurements", int(active.size())},
           {"measurementIds", active},
           {"activeSourceIds", activeSources},
           {"activeCheckIds", activeChecks},
           {"exclusiveCheckPlayback", true},
           {"activeDevices", int(devices.size())},
           {"inputBridgeAvailable", bool(m_inputOpener)}});
}

void WorkerServer::handleMeasurementStart(QLocalSocket* socket, const QString& id, const QJsonObject& request)
{
    for (const auto& entry : std::as_const(m_connections)) {
        if (entry.exitRequested) {
            reject(socket, id, "client-closing",
                   tr("Wait for the closing application to disconnect before starting a capture."), false);
            return;
        }
    }
    int active = 0;
    int activePoints = 0;
    for (const auto& entry : m_recordings) {
        if (entry.second->active()) {
            ++active;
            activePoints += entry.second->status().value("points").toArray().size();
        }
    }
    const auto spec = request.value("measurement").toObject();
    const auto measurementId = spec.value("measurementId").toString();
    if (active >= 4 || activePoints + spec.value("points").toArray().size() > 8 || m_recordings.count(measurementId)) {
        reject(socket, id, "measurement-busy",
               tr("At most four measurements and eight points may record; existing measurements cannot be restarted."),
               false);
        return;
    }
    const bool guidedCheck = spec.contains("fieldCheck") || spec.contains("locationCheck");
    if (guidedCheck && !m_checkPlaybackLock) {
        auto lock = std::make_unique<QLockFile>(checkPlaybackLockPath(m_directory));
        lock->setStaleLockTime(0);
        if (!lock->tryLock(0)) {
            reject(socket, id, "check-playback-conflict",
                   lock->error() == QLockFile::LockFailedError
                       ? tr("Stop event-audio playback before starting a guided check.")
                       : tr("Cannot establish exclusive ownership for the guided check."),
                   false);
            return;
        }
        m_checkPlaybackLock = std::move(lock);
    }
    auto measurement = std::make_unique<Recording>(QDir(m_directory).filePath("recordings"));
    if (guidedCheck)
        ++m_startingChecks;
    const auto started = measurement->start(spec, m_inputOpener, m_inputGainReader);
    if (guidedCheck)
        --m_startingChecks;
    if (!started) {
        reject(socket, id, "measurement-start-failed", measurement->lastError(), false);
        if (measurement->status().value("measurementId") == QJsonValue(measurementId))
            m_recordings.emplace(measurementId, std::move(measurement));
        if (guidedCheck)
            releaseCheckLockIfIdle();
        return;
    }
    const auto status = measurement->status();
    m_recordings.emplace(measurementId, std::move(measurement));
    if (guidedCheck)
        m_checkLockTimer.start();
    reply(socket, id, status);
}

void WorkerServer::handleMeasurementQuery(QLocalSocket* socket, const QString& id, const QString& method,
                                          const QJsonObject& request)
{
    const auto measurementId = request.value("measurementId").toString();
    const auto entry = m_recordings.find(measurementId);
    if (entry == m_recordings.end()) {
        if (method == "measurement-status") {
            for (const auto& value : m_recoveredRecordings) {
                if (value.toObject().value("measurementId") == QJsonValue(measurementId)) {
                    reply(socket, id, value.toObject());
                    return;
                }
            }
        }
        reject(socket, id, "measurement-not-found", tr("The worker does not know this recording."), false);
        return;
    }
    if (method == "measurement-stop") {
        const auto stopped = entry->second->stop();
        releaseCheckLockIfIdle();
        if (!stopped) {
            reject(socket, id, "measurement-stop-failed", entry->second->lastError(), false);
            return;
        }
    }
    reply(socket, id, entry->second->status());
}

void WorkerServer::handleInputOpen(QLocalSocket* socket, const QString& id, const QJsonObject& request)
{
    const auto device = request.value("device").toString();
    const auto rate = request.value("sampleRate").toInt();
    const auto channels = request.value("channels").toInt();
    if (!m_inputOpener || device.isEmpty() || device.size() > 2048 || rate <= 0 || rate > 1536000 || channels <= 0 ||
        channels > int(worker::inputprotocol::MaximumChannels) || request.value("sampleRate") != QJsonValue(rate) ||
        request.value("channels") != QJsonValue(channels)) {
        reject(socket, id, "invalid-input", tr("A supported device and bounded input format are required."));
        return;
    }
    audio::Format format;
    format.sampleRate = rate;
    format.channelCount = channels;
    auto input = std::make_shared<WorkerInput>(socket, format);
    QString error;
    if (!input->open(device, m_inputOpener, error)) {
        reject(socket, id, "input-open-failed", error);
        return;
    }
    m_connections[socket].input = input;
    if (reply(socket, id,
              {{"sampleRate", int(input->format().sampleRate)},
               {"channels", int(input->format().channelCount)},
               {"depth", int(input->depth())},
               {"encoding", "float32-native"},
               {"streamProtocol", 1}}))
        input->start();
}

void WorkerServer::handleShutdownWhenUnused(QLocalSocket* socket, const QString& id)
{
    if (hasUnfinishedRecording()) {
        reject(socket, id, "measurement-busy",
               tr("Recording is active or has an uncommitted state. Resolve it before closing."), false);
        return;
    }
    m_connections[socket].exitRequested = true;
    if (!reply(socket, id, {{"exitWhenUnused", true}})) {
        const auto current = m_connections.find(socket);
        if (current != m_connections.end())
            current->exitRequested = false;
        return;
    }
    m_exitWhenUnused = true;
    if (m_connections.isEmpty())
        m_exitTimer.start();
}

void WorkerServer::handleShutdown(QLocalSocket* socket, const QString& id)
{
    if (hasUnfinishedRecording()) {
        reject(socket, id, "measurement-busy",
               tr("Stop recordings and resolve uncommitted state before shutting down the worker."));
        return;
    }
    for (const auto& entry : std::as_const(m_connections)) {
        if (entry.input) {
            reject(socket, id, "input-busy", tr("Close active input subscriptions before idle shutdown."));
            return;
        }
    }
    if (!reply(socket, id, {{"stopping", true}}))
        return;
    m_stopping = true;
    m_server.close();
    connect(socket, &QLocalSocket::disconnected, this, &WorkerServer::shutdownRequested, Qt::SingleShotConnection);
    socket->disconnectFromServer();
    QTimer::singleShot(1000, this, &WorkerServer::shutdownRequested);
}

int runMeasurementWorker(int argc, char** argv, const WorkerInputOpener& inputOpener,
                         const WorkerInputGainReader& inputGainReader)
{
#ifndef Q_OS_WIN
    // A client killed mid-recording must surface as EPIPE on the worker's next
    // socket write, never as an uncatchable SIGPIPE that silently takes the
    // worker down with it.
    signal(SIGPIPE, SIG_IGN);
#endif
#ifdef Q_OS_WIN
    const auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(com)) {
        qCritical("Cannot initialize COM for the worker's audio backends.");
        return 3;
    }
    struct ComCleanup {
        ~ComCleanup() { CoUninitialize(); }
    } comCleanup;
#endif
#ifdef Q_OS_ANDROID
    QAndroidService app(argc, argv);
    QCoreApplication::processEvents();
#else
    QCoreApplication app(argc, argv);
#endif
    QCoreApplication::setApplicationName("OpenForkMeasure");
    // No organization name: Qt would nest the data under it, and the app keeps
    // everything in one Application Support/OpenForkMeasure directory.
    QCoreApplication::setOrganizationDomain("github.io");
    // The worker shares the host's data directory; --data-dir keeps it in step
    // with a host that overrides the platform default.
    const auto arguments = app.arguments();
    QString dataDirectory;
    for (int i = 2; i < arguments.size(); ++i) {
        if (arguments.at(i) == QLatin1String("--data-dir") && i + 1 < arguments.size()) {
            dataDirectory = arguments.at(++i);
        } else {
            qCritical() << "The worker accepts only --data-dir.";
#ifdef Q_OS_ANDROID
            stopAndroidMeasurementService();
#endif
            return 3;
        }
    }
    if (!dataDirectory.isEmpty())
        workingfolder::setDataDirectory(dataDirectory);
    int exitCode = 3;
    {
        WorkerServer server(QDir(workingfolder::dataDirectory()).filePath("workspace/worker"));
        server.setInputOpener(inputOpener);
        server.setInputGainReader(inputGainReader);
        const auto result = server.start();
        if (result == WorkerServer::StartResult::AlreadyRunning) {
            exitCode = 2;
        } else if (result == WorkerServer::StartResult::Started) {
            QObject::connect(&server, &WorkerServer::shutdownRequested, &app, &QCoreApplication::quit);
            exitCode = app.exec();
        }
    }
#ifdef Q_OS_ANDROID
    stopAndroidMeasurementService();
#endif
    return exitCode;
}

} // namespace worker
