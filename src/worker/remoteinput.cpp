#include "remoteinput.h"
#include "workerserver.h"
#include "audio/inputdevice.h"

#include <QDebug>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QThread>
#include <memory>
#include <limits>
#ifdef Q_OS_ANDROID
#include "androidservice.h"
#endif
#if QT_CONFIG(process)
#include <QProcess>
#endif

namespace worker
{

RemoteInput::RemoteInput(InputDevice* endpoint, const audio::Format& format) : Stream(format), m_endpoint(endpoint)
{
    m_socket.setReadBufferSize(worker::inputprotocol::MaximumPayload + 4);
    m_deadline.setSingleShot(true);
    m_deadline.setInterval(5000);
    connect(&m_deadline, &QTimer::timeout, this, [this]() { lose(tr("Worker input stopped delivering packets.")); });
    connect(this, &Stream::closeMe, this, [this]() {
        stop();
        deleteLater();
    });
}

RemoteInput::~RemoteInput()
{
    stop();
}

void RemoteInput::stop()
{
    m_deadline.stop();
    disconnect(&m_socket, nullptr, this, nullptr);
    m_socket.abort();
    m_endpoint->close();
}

audio::Stream* RemoteInput::open(const QString& directory, const QString& executable, const QStringList& arguments,
                                 const QString& device, InputDevice* endpoint, const audio::Format& format,
                                 QString& error)
{
    if (!endpoint || endpoint->isOpen() || !format.isValid() ||
        format.channelCount > worker::inputprotocol::MaximumChannels) {
        error = tr("A closed endpoint and supported input format are required.");
        return nullptr;
    }
    auto input = std::unique_ptr<RemoteInput>(new RemoteInput(endpoint, format));
    if (!input->initialize(directory, executable, arguments, device, error))
        return nullptr;
    return input.release();
}

bool RemoteInput::exchange(const QString& method, const QJsonObject& arguments, QJsonObject& result, QString& error)
{
    auto request = arguments;
    const auto id = QString::number(++m_requestId);
    request["protocol"] = WorkerServer::ProtocolVersion;
    request["id"] = id;
    request["method"] = method;
    const auto bytes = QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n';
    if (bytes.size() > WorkerServer::MaximumRequestBytes || m_socket.write(bytes) != bytes.size()) {
        error = tr("Cannot send the worker input request.");
        return false;
    }
    QElapsedTimer deadline;
    deadline.start();
    while (!m_socket.canReadLine()) {
        if (m_socket.bytesAvailable() > WorkerServer::MaximumRequestBytes || deadline.elapsed() >= 5000 ||
            !m_socket.waitForReadyRead(int(5000 - deadline.elapsed()))) {
            error =
                tr("The worker input request timed out or exceeded its reply limit: %1").arg(m_socket.errorString());
            return false;
        }
    }
    const auto line = m_socket.readLine(WorkerServer::MaximumRequestBytes + 1);
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(line, &parseError);
    const auto reply = document.object();
    if (parseError.error != QJsonParseError::NoError || !document.isObject() ||
        reply.value("protocol") != QJsonValue(WorkerServer::ProtocolVersion) || reply.value("id") != QJsonValue(id) ||
        reply.contains("result") == reply.contains("error")) {
        error = tr("Invalid worker input reply.");
        return false;
    }
    if (reply.contains("error")) {
        error =
            tr("Worker input request rejected: %1").arg(reply.value("error").toObject().value("message").toString());
        return false;
    }
    if (!reply.value("result").isObject()) {
        error = tr("Invalid worker input result.");
        return false;
    }
    result = reply.value("result").toObject();
    return true;
}

bool RemoteInput::initialize(const QString& directory, const QString& executable, const QStringList& arguments,
                             const QString& device, QString& error)
{
    m_directory = directory;
    m_executable = executable;
    m_arguments = arguments;
    m_device = device;
    return subscribe(error);
}

bool RemoteInput::subscribe(QString& error)
{
    const auto& directory = m_directory;
    const auto& executable = m_executable;
    const auto& arguments = m_arguments;
    const auto& device = m_device;
    m_socket.connectToServer(WorkerServer::endpointName(directory));
    if (!m_socket.waitForConnected(200)) {
#ifdef Q_OS_ANDROID
        m_socket.abort();
        if (!startAndroidMeasurementService(error))
            return false;
        Q_UNUSED(executable);
        Q_UNUSED(arguments);
#elif QT_CONFIG(process)
        m_socket.abort();
        QProcess process;
        process.setProgram(executable);
        process.setArguments(arguments);
        if (executable.isEmpty() || !process.startDetached()) {
            error = tr("Cannot start the shared audio worker: %1").arg(process.errorString());
            return false;
        }
#else
        Q_UNUSED(executable);
        Q_UNUSED(arguments);
        error = tr("This platform cannot start a shared audio worker.");
        return false;
#endif
#if defined(Q_OS_ANDROID) || QT_CONFIG(process)
        QElapsedTimer deadline;
        deadline.start();
        do {
            m_socket.connectToServer(WorkerServer::endpointName(directory));
            if (m_socket.waitForConnected(100))
                break;
            m_socket.abort();
            QThread::msleep(25);
        } while (deadline.elapsed() < 10000);
#endif
    }
    if (m_socket.state() != QLocalSocket::ConnectedState) {
        error = tr("Cannot connect to the shared audio worker: %1").arg(m_socket.errorString());
        return false;
    }
    QFile key(WorkerServer::keyPath(directory));
    QElapsedTimer keyDeadline;
    keyDeadline.start();
    while (!key.open(QIODevice::ReadOnly)) {
        if (QFileInfo::exists(key.fileName()) || keyDeadline.elapsed() >= 2000) {
            error = tr("Cannot read the worker input authentication key: %1").arg(key.errorString());
            return false;
        }
        QThread::msleep(10);
    }
    const auto token = key.read(65);
    bool valid = token.size() == 64 && key.atEnd();
    for (const auto c : token)
        valid &= (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    if (!valid) {
        error = tr("Malformed worker input authentication key.");
        return false;
    }
    QJsonObject result;
    if (!exchange("authenticate", {{"token", QString::fromLatin1(token)}}, result, error))
        return false;
    if (result.value("authenticated") != QJsonValue(true)) {
        error = tr("Worker input authentication was not confirmed.");
        return false;
    }
    if (!exchange("status", {}, result, error))
        return false;
    if (result.value("inputBridgeAvailable") != QJsonValue(true)) {
        error = tr(
            "The running companion does not support shared audio inputs. Stop the idle companion and retry with this application version.");
        return false;
    }
    if (!exchange(
            "input-open",
            {{"device", device}, {"sampleRate", int(format().sampleRate)}, {"channels", int(format().channelCount)}},
            result, error))
        return false;
    const int rate = result.value("sampleRate").toInt();
    const int depth = result.value("depth").toInt();
    if (result.value("encoding") != QJsonValue("float32-native") || result.value("streamProtocol") != QJsonValue(1) ||
        result.value("channels") != QJsonValue(int(format().channelCount)) ||
        result.value("sampleRate") != QJsonValue(rate) || result.value("depth") != QJsonValue(depth) || rate <= 0 ||
        rate > 1536000 || depth < 1 || depth > 64) {
        error = tr("Unsupported worker input stream format.");
        return false;
    }
    if (rate != int(format().sampleRate))
        setSampleRate(rate);
    setDepth(depth);
    if (!m_endpoint->isOpen() && !m_endpoint->open(QIODevice::WriteOnly)) {
        error = tr("Cannot open the remote input endpoint.");
        return false;
    }
    connect(&m_socket, &QLocalSocket::readyRead, this, &RemoteInput::readPackets);
    connect(&m_socket, &QLocalSocket::disconnected, this,
            [this]() { lose(tr("The shared audio worker input disconnected; continuity is lost.")); });
    connect(&m_socket, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError) {
        lose(tr("Shared audio input connection failed: %1").arg(m_socket.errorString()));
    });
    m_deadline.start();
    QTimer::singleShot(0, this, &RemoteInput::readPackets);
    return true;
}

void RemoteInput::fail(const QString& message)
{
    if (!active())
        return;
    qWarning().noquote() << "Shared audio worker input:" << message;
    close();
}

// The worker drops slow observers without stopping capture, so a transport loss gets one fresh subscription.
void RemoteInput::lose(const QString& message)
{
    if (!active())
        return;
    if (m_resubscriptionAge.isValid() && m_resubscriptionAge.elapsed() < 5000) {
        fail(message);
        return;
    }
    qWarning().noquote() << "Shared audio worker input:" << message << "Resubscribing.";
    m_deadline.stop();
    disconnect(&m_socket, nullptr, this, nullptr);
    m_socket.abort();
    m_buffer.clear();
    QTimer::singleShot(0, this, &RemoteInput::resubscribe);
}

void RemoteInput::resubscribe()
{
    if (!active())
        return;
    m_resubscriptionAge.start();
    m_nextFrame = 0;
    m_gapPending = true;
    QString error;
    if (!subscribe(error)) {
        disconnect(&m_socket, nullptr, this, nullptr);
        m_socket.abort();
        fail(error);
    }
}

void RemoteInput::readPackets()
{
    while (active()) {
        if (m_socket.bytesAvailable() > 0) {
            const auto capacity = qint64(worker::inputprotocol::MaximumPayload) + 4 - m_buffer.size();
            m_buffer += m_socket.read(capacity);
        }
        QString error;
        const auto size = worker::inputprotocol::messageSize(m_buffer, error);
        if (size < 0) {
            fail(error);
            return;
        }
        if (size == 0 || m_buffer.size() < size)
            return;
        worker::inputprotocol::Message message;
        if (!worker::inputprotocol::decode(m_buffer.first(size), message, error)) {
            fail(error);
            return;
        }
        m_buffer.remove(0, size);
        if (message.type == worker::inputprotocol::Type::Rate) {
            setSampleRate(message.sampleRate);
        } else {
            auto& block = message.block;
            if (block.channelCount != format().channelCount || block.firstFrame < m_nextFrame ||
                block.firstFrame > std::numeric_limits<quint64>::max() - block.frameCount) {
                fail(tr("Worker input sequence or channel configuration changed unexpectedly."));
                return;
            }
            if (block.firstFrame != m_nextFrame || m_gapPending)
                block.timing.flags |= audio::InputTiming::InputRejectedBefore;
            m_gapPending = false;
            m_nextFrame = block.firstFrame + block.frameCount;
            if (m_endpoint->writePacket(reinterpret_cast<const char*>(block.interleaved.data()),
                                        block.interleaved.size() * sizeof(float), block.timing) < 0) {
                fail(tr("Cannot deliver the worker input packet."));
                return;
            }
        }
        m_deadline.start();
        if (m_socket.bytesAvailable() == 0 && m_buffer.isEmpty())
            return;
    }
}

} // namespace worker
