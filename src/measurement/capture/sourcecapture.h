#pragma once

#include "sampleblockqueue.h"
#include "audio/format.h"

#include <QJsonObject>
#include <QUuid>
#include <memory>
#include <vector>

namespace soundlevel {

// Producer operations require the source's existing input mutex.
// The consumer owns its shared handle and may drain queued blocks after closure.
class SourceCapture
{
public:
    enum class State { Running, Stopped, SourceChanged, InvalidInput, CounterOverflow };

    SourceCapture(const QUuid &sourceId, const QJsonObject &sourceSnapshot, const audio::Format &format,
                  unsigned int channel, std::size_t maximumFramesPerBlock, std::size_t capacity);

    void accept(const char *bytes, qint64 byteCount, const SampleTiming &timing = {}) noexcept;
    void finish(State reason) noexcept;
    bool tryPop(SampleBlock &block);
    SampleQueueStatistics statistics() const noexcept;
    State state() const noexcept;
    QUuid sourceId() const;
    QJsonObject sourceSnapshot() const;
    audio::Format format() const;
    unsigned int channel() const;
    bool claimConsumer() noexcept;
    void releaseConsumer() noexcept;

private:
    const QUuid m_sourceId;
    const QJsonObject m_snapshot;
    const audio::Format m_format;
    const unsigned int m_channel;
    SampleBlockQueue m_queue;
    std::atomic<State> m_state{State::Running};
    std::atomic<bool> m_consumerClaimed{false};
};

// Serialize calls with the source's capture mutex; stop the producer before destruction.
// Each attachment retains its own SPSC queue; this never opens an input.
class SourceCaptureGroup
{
public:
    ~SourceCaptureGroup();
    SourceCaptureGroup() = default;
    SourceCaptureGroup(const SourceCaptureGroup &) = delete;
    SourceCaptureGroup &operator=(const SourceCaptureGroup &) = delete;

    std::shared_ptr<SourceCapture> begin(const QUuid &sourceId, const QJsonObject &sourceSnapshot,
                                        const audio::Format &format, unsigned int channel,
                                        std::size_t maximumFramesPerBlock, std::size_t capacity);
    bool end(const std::shared_ptr<SourceCapture> &capture);
    void accept(const char *bytes, qint64 byteCount, const SampleTiming &timing = {}) noexcept;
    void finishAll(SourceCapture::State reason) noexcept;

private:
    std::vector<std::weak_ptr<SourceCapture>> m_captures;
};

} // namespace soundlevel
