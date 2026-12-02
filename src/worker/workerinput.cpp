#include "workerinput.h"
#include "audio/stream.h"

#include <QLocalSocket>
#include <QDebug>

namespace worker
{

WorkerInput::WorkerInput(QLocalSocket* socket, const audio::Format& format)
    : m_socket(socket), m_requested(format), m_endpoint(nullptr),
      m_queue(format.channelCount, worker::inputprotocol::MaximumFrames, 16)
{
    m_endpoint.setPacketCallback(
        [this, channels = format.channelCount](const char* bytes, qint64 count, const audio::InputTiming& timing) {
            const auto frameBytes = quint64(channels) * sizeof(float);
            if (count < 0 || quint64(count) % frameBytes != 0) {
                m_invalid.store(true, std::memory_order_release);
                return;
            }
            const auto result = m_queue.pushBytes(bytes, quint64(count) / frameBytes, timing);
            if (result == audio::SampleBlockQueue::PushResult::InvalidBlock ||
                result == audio::SampleBlockQueue::PushResult::CounterOverflow)
                m_invalid.store(true, std::memory_order_release);
        });
    m_timer.setInterval(5);
    connect(&m_timer, &QTimer::timeout, this, &WorkerInput::drain);
}

WorkerInput::~WorkerInput()
{
    stop();
}

void WorkerInput::stop()
{
    m_timer.stop();
    if (m_stream) {
        disconnect(m_stream, nullptr, this, nullptr);
        m_stream->close();
        m_stream = nullptr;
    }
    m_endpoint.close();
}

bool WorkerInput::open(const QString& device, const WorkerInputOpener& opener, QString& error)
{
    m_stream = opener(device, &m_endpoint, m_requested);
    if (!m_stream || !m_stream->active() || !m_stream->format().isValid() ||
        m_stream->format().channelCount != m_requested.channelCount) {
        error = tr("Cannot open a compatible worker-owned input.");
        stop();
        return false;
    }
    m_device = device;
    connect(m_stream, &QObject::destroyed, this, [this]() {
        m_stream = nullptr;
        fail(tr("The native input disappeared."));
    });
    connect(m_stream, &audio::Stream::sampleRateChanged, this, [this]() {
        // The shared registry pauses native delivery during this notification.
        drain();
        if (m_stream)
            send(worker::inputprotocol::rate(m_stream->format().sampleRate));
    });
    return true;
}

void WorkerInput::start()
{
    m_timer.start();
}
audio::Format WorkerInput::format() const
{
    return m_stream ? m_stream->format() : audio::Format{};
}
size_t WorkerInput::depth() const
{
    return m_stream ? m_stream->depth() : 0;
}
QString WorkerInput::device() const
{
    return m_device;
}

void WorkerInput::fail(const QString& message)
{
    qWarning().noquote() << "Worker input observer:" << message;
    stop();
    m_socket->abort();
}

bool WorkerInput::send(const QByteArray& bytes)
{
    if (m_socket->state() != QLocalSocket::ConnectedState)
        return false;
    if (m_socket->bytesToWrite() + bytes.size() > worker::inputprotocol::MaximumQueuedBytes) {
        fail(tr("A slow input observer exceeded its bounded transport queue; its subscription was closed."));
        return false;
    }
    if (m_socket->write(bytes) != bytes.size()) {
        fail(tr("Cannot write an input packet: %1").arg(m_socket->errorString()));
        return false;
    }
    return true;
}

void WorkerInput::drain()
{
    if (m_invalid.load(std::memory_order_acquire)) {
        fail(tr("The input backend returned an invalid or oversized packet."));
        return;
    }
    audio::SampleBlock block;
    for (int i = 0; i < 16 && m_queue.tryPop(block); ++i) {
        if (!send(worker::inputprotocol::samples(block)))
            return;
    }
}

} // namespace worker
