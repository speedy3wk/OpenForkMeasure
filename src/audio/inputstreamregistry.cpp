#include "inputstreamregistry.h"
#include "stream.h"
#include "audio/inputdevice.h"

#include <QDebug>
#include <QPointer>
#include <QThread>
#include <QTimer>
#include <algorithm>
#include <atomic>
#include <limits>
#include <mutex>
#include <vector>

namespace audio
{
namespace
{

InputTiming offsetTiming(InputTiming timing, quint64 frames, unsigned int sampleRate)
{
    timing.flags &= ~(InputTiming::DeviceDiscontinuity | InputTiming::InputRejectedBefore);
    if (timing.flags & InputTiming::DevicePositionValid) {
        if (frames > std::numeric_limits<quint64>::max() - timing.devicePosition) {
            timing.flags &= ~InputTiming::DevicePositionValid;
            timing.flags |= InputTiming::TimestampError;
        } else {
            timing.devicePosition += frames;
        }
    }
    const auto shift = [&](std::int64_t& time, quint32 flag, quint64 unitsPerSecond) {
        if (!(timing.flags & flag))
            return;
        const auto maximum = quint64(std::numeric_limits<std::int64_t>::max());
        if (time < 0 || frames > maximum / unitsPerSecond ||
            frames * unitsPerSecond / sampleRate > maximum - quint64(time)) {
            timing.flags &= ~flag;
            timing.flags |= InputTiming::TimestampError;
        } else {
            time += std::int64_t(frames * unitsPerSecond / sampleRate);
        }
    };
    shift(timing.monotonicStartNs, InputTiming::MonotonicTimeValid, 1000000000);
    shift(timing.utcStartMs, InputTiming::UtcTimeValid, 1000);
    return timing;
}

} // namespace

struct InputStreamRegistry::Session {
    struct Subscriber {
        Stream* handle;
        InputDevice* endpoint;
    };

    Session() : input(nullptr)
    {
        input.setPacketCallback([this](const char* bytes, qint64 count, const InputTiming& timing) {
            std::lock_guard<std::mutex> guard(mutex);
            if (formatChanging.load(std::memory_order_acquire) || subscribers.empty())
                return;
            const auto frameBytes = qint64(deliveryFormat.channelCount) * qint64(sizeof(float));
            const bool valid = bytes && count > 0 && count % frameBytes == 0;
            // Native callbacks (including CoreAudio's 8192 frames) need not match IPC blocks.
            for (qint64 offset = 0; offset < count || (!valid && offset == 0);) {
                const auto size =
                    valid ? std::min<qint64>(count - offset, MaximumInputFramesPerPacket * frameBytes) : count;
                const auto packetTiming =
                    offset == 0 ? timing
                                : offsetTiming(timing, quint64(offset / frameBytes), deliveryFormat.sampleRate);
                for (const auto& subscriber : subscribers) {
                    if (subscriber.endpoint->isWritable())
                        subscriber.endpoint->writePacket(bytes ? bytes + offset : nullptr, size, packetTiming);
                }
                if (!valid)
                    break;
                offset += size;
            }
        });
    }

    // Closing a handle waits for any in-flight fanout before its endpoint may die.
    bool detach(Stream* handle)
    {
        std::lock_guard<std::mutex> guard(mutex);
        const auto iterator = std::find_if(subscribers.begin(), subscribers.end(),
                                           [handle](const auto& subscriber) { return subscriber.handle == handle; });
        if (iterator != subscribers.end())
            subscribers.erase(iterator);
        return subscribers.empty();
    }

    void terminate()
    {
        std::vector<Subscriber> detached;
        {
            std::lock_guard<std::mutex> guard(mutex);
            detached.swap(subscribers);
        }
        for (const auto& subscriber : detached) {
            subscriber.endpoint->close();
            subscriber.handle->close();
            subscriber.handle->deleteLater();
        }
    }

    void closeNative()
    {
        if (closing)
            return;
        closing = true;
        terminate();
        if (native && native->active())
            native->close();
    }

    InputDevice input;
    QPointer<Stream> native;
    Format requestedFormat;
    Format deliveryFormat;
    std::mutex mutex;
    std::vector<Subscriber> subscribers;
    bool closing = false;
    std::atomic<bool> formatChanging{false};
};

InputStreamRegistry::InputStreamRegistry(QObject* parent) : QObject(parent) {}

InputStreamRegistry::~InputStreamRegistry()
{
    for (const auto& entry : m_sessions)
        entry.second->closeNative();
}

QString InputStreamRegistry::lastError() const
{
    return m_error;
}

Stream* InputStreamRegistry::fail(const QString& message)
{
    m_error = message;
    qWarning().noquote() << "Shared audio input:" << message;
    return nullptr;
}

Stream* InputStreamRegistry::open(const QString& deviceId, InputDevice* endpoint, const Format& format,
                                  const OpenInput& openNative)
{
    m_error.clear();
    if (QThread::currentThread() != thread() || !endpoint || endpoint->thread() != thread())
        return fail(tr("Input subscriptions must be created on the audio owner's thread."));
    if (deviceId.isEmpty() || !format.isValid() || !openNative)
        return fail(tr("A device, valid input format and native opener are required."));
    if (endpoint->isOpen())
        return fail(tr("The input endpoint must be closed before subscribing."));
    for (const auto& entry : m_sessions) {
        std::lock_guard<std::mutex> guard(entry.second->mutex);
        if (std::any_of(entry.second->subscribers.begin(), entry.second->subscribers.end(),
                        [endpoint](const auto& subscriber) { return subscriber.endpoint == endpoint; }))
            return fail(tr("This input endpoint already has a stream subscription."));
    }
    auto iterator = m_sessions.find(deviceId);
    if (iterator != m_sessions.end() && !iterator->second->native) {
        m_sessions.erase(iterator);
        iterator = m_sessions.end();
    }
    std::shared_ptr<Session> session;
    if (iterator == m_sessions.end()) {
        session = std::make_shared<Session>();
        session->requestedFormat = format;
        session->native = openNative(&session->input, format);
        if (!session->native)
            return fail(tr("Cannot open the native audio input."));
        // The native backend can still be shutting down after its last handle closes.
        // Keep the endpoint alive until the backend actually destroys its stream.
        connect(session->native, &QObject::destroyed, [session]() {
            if (!session->closing)
                qWarning("Native audio input disappeared; all of its subscriptions are being terminated.");
            session->closing = true;
            session->terminate();
        });
        m_sessions.emplace(deviceId, session);
        if (!session->native->active() || !session->native->format().isValid()) {
            session->closeNative();
            return fail(tr("The native audio input returned an inactive or invalid stream."));
        }
        connect(
            session->native, &Stream::sampleRateChanged, this,
            [session]() {
                session->formatChanging.store(true, std::memory_order_release);
                qWarning("Native sample rate changed; input delivery is paused until subscribers are reconfigured.");
            },
            Qt::DirectConnection);
        connect(session->native, &Stream::sampleRateChanged, this, [session]() {
            if (!session->native || session->closing)
                return;
            if (!session->native->format().isValid()) {
                qWarning("Native input format became invalid; all subscriptions are being terminated.");
                session->closeNative();
                return;
            }
            std::vector<QPointer<Stream>> handles;
            {
                std::lock_guard<std::mutex> guard(session->mutex);
                session->deliveryFormat = session->native->format();
                for (const auto& subscriber : session->subscribers)
                    handles.push_back(subscriber.handle);
            }
            const auto rate = session->native->format().sampleRate;
            for (const auto& handle : handles) {
                if (handle)
                    handle->setSampleRate(rate);
            }
            session->formatChanging.store(false, std::memory_order_release);
        });
    } else {
        session = iterator->second;
        if (session->closing || !session->native->active())
            return fail(tr("The audio input is still closing. Retry after shutdown completes."));
        const auto actual = session->native->format();
        const bool sameRequested = format.sampleRate == session->requestedFormat.sampleRate &&
                                   format.channelCount == session->requestedFormat.channelCount;
        const bool sameActual = format.sampleRate == actual.sampleRate && format.channelCount == actual.channelCount;
        if (!sameRequested && !sameActual)
            return fail(tr(
                "This device is already in use with a different input format; existing subscriptions are unchanged."));
    }
    if (!endpoint->open(QIODevice::WriteOnly)) {
        bool empty;
        {
            std::lock_guard<std::mutex> guard(session->mutex);
            empty = session->subscribers.empty();
        }
        if (empty)
            session->closeNative();
        return fail(tr("Cannot open the input subscription endpoint."));
    }
    auto* handle = new Stream(session->native->format());
    handle->setDepth(session->native->depth());
    {
        std::lock_guard<std::mutex> guard(session->mutex);
        session->deliveryFormat = session->native->format();
        session->subscribers.push_back({handle, endpoint});
    }
    connect(handle, &Stream::closeMe, this, [this, session, handle, endpoint]() {
        const bool last = session->detach(handle);
        endpoint->close();
        handle->deleteLater();
        if (last && !session->closing) {
            // Same-turn source reconfiguration may reuse the compatible native input.
            QTimer::singleShot(0, this, [session]() {
                bool empty;
                {
                    std::lock_guard<std::mutex> guard(session->mutex);
                    empty = session->subscribers.empty();
                }
                if (empty)
                    session->closeNative();
            });
        }
    });
    return handle;
}

} // namespace audio
