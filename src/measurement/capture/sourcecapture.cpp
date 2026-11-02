#include "sourcecapture.h"

#include <limits>
#include <stdexcept>

namespace soundlevel {

SourceCapture::SourceCapture(const QUuid &sourceId, const QJsonObject &sourceSnapshot,
                             const audio::Format &format, unsigned int channel,
                             std::size_t maximumFramesPerBlock, std::size_t capacity)
    : m_sourceId(sourceId), m_snapshot(sourceSnapshot), m_format(format), m_channel(channel),
      m_queue(format.channelCount, maximumFramesPerBlock, capacity)
{
    if (sourceId.isNull() || sourceSnapshot.isEmpty() || format.sampleRate == 0 ||
        channel >= format.channelCount)
        throw std::invalid_argument("An existing source, configuration snapshot, input format and physical channel are required.");
}

void SourceCapture::accept(const char *bytes, qint64 byteCount) noexcept
{
    if (state() != State::Running)
        return;
    const auto frameBytes = quint64(m_format.channelCount) * sizeof(float);
    if (byteCount < 0 || quint64(byteCount) > std::numeric_limits<std::size_t>::max()) {
        finish(State::InvalidInput);
        return;
    }
    const auto frames = static_cast<std::size_t>(quint64(byteCount) / frameBytes);
    // The existing QIODevice path has no native timestamps. Never invent them.
    if (quint64(byteCount) % frameBytes != 0) {
        m_queue.pushBytes(nullptr, frames, {});
        finish(State::InvalidInput);
        return;
    }
    const auto result = m_queue.pushBytes(bytes, frames, {});
    if (result == SampleBlockQueue::PushResult::InvalidBlock)
        finish(State::InvalidInput);
    else if (result == SampleBlockQueue::PushResult::CounterOverflow)
        finish(State::CounterOverflow);
}

void SourceCapture::finish(State reason) noexcept
{
    if (reason == State::Running)
        return;
    auto expected = State::Running;
    m_state.compare_exchange_strong(expected, reason, std::memory_order_release);
}

bool SourceCapture::tryPop(SampleBlock &block) { return m_queue.tryPop(block); }
SampleQueueStatistics SourceCapture::statistics() const noexcept { return m_queue.statistics(); }
SourceCapture::State SourceCapture::state() const noexcept { return m_state.load(std::memory_order_acquire); }
QUuid SourceCapture::sourceId() const { return m_sourceId; }
QJsonObject SourceCapture::sourceSnapshot() const { return m_snapshot; }
audio::Format SourceCapture::format() const { return m_format; }
unsigned int SourceCapture::channel() const { return m_channel; }

bool SourceCapture::claimConsumer() noexcept
{
    bool expected = false;
    return m_consumerClaimed.compare_exchange_strong(expected, true);
}

void SourceCapture::releaseConsumer() noexcept { m_consumerClaimed.store(false); }

} // namespace soundlevel
