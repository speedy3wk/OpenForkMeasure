#include "sampleblockqueue.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace soundlevel {
namespace {

constexpr std::size_t MaximumSamples = 64 * 1024 * 1024;
static_assert(sizeof(std::size_t) <= sizeof(std::uint64_t));
static_assert(std::atomic<std::uint64_t>::is_always_lock_free,
              "The realtime queue requires lock-free 64-bit atomics.");
static_assert(std::atomic<bool>::is_always_lock_free,
              "The realtime queue requires lock-free boolean atomics.");

} // namespace

SampleBlockQueue::SampleBlockQueue(unsigned int channels, std::size_t maximumFramesPerBlock,
                                 std::size_t capacity)
    : m_channels(channels), m_maximumFrames(maximumFramesPerBlock)
{
    if (channels == 0 || maximumFramesPerBlock == 0 || capacity < 2 ||
        capacity > 65536 || channels > MaximumSamples / maximumFramesPerBlock ||
        maximumFramesPerBlock * channels > MaximumSamples / capacity)
        throw std::invalid_argument("The sample queue needs channels, frames, 2-65536 slots and at most 256 MiB of sample storage.");
    m_slots.resize(capacity);
    for (auto &slot : m_slots)
        slot.samples.resize(maximumFramesPerBlock * channels);
}

void SampleBlockQueue::reject(std::uint64_t frames) noexcept
{
    const auto maximum = std::numeric_limits<std::uint64_t>::max();
    const auto dropped = m_droppedFrames.load(std::memory_order_relaxed);
    m_droppedFrames.store(frames > maximum - dropped ? maximum : dropped + frames,
                         std::memory_order_relaxed);
    const auto rejected = m_rejectedBlocks.load(std::memory_order_relaxed);
    if (rejected == maximum || frames > maximum - dropped)
        m_counterOverflow.store(true, std::memory_order_relaxed);
    else
        m_rejectedBlocks.store(rejected + 1, std::memory_order_relaxed);
    m_rejectedBefore = true;
}

SampleBlockQueue::PushResult SampleBlockQueue::push(const float *samples, std::size_t frames,
                                                  const SampleTiming &timing) noexcept
{
    return enqueue(samples, frames, timing, false);
}

SampleBlockQueue::PushResult SampleBlockQueue::pushSilence(std::size_t frames,
                                                         const SampleTiming &timing) noexcept
{
    return enqueue(nullptr, frames, timing, true);
}

SampleBlockQueue::PushResult SampleBlockQueue::pushBytes(const char *samples, std::size_t frames,
                                                       const SampleTiming &timing) noexcept
{
    return enqueue(samples, frames, timing, false);
}

SampleBlockQueue::PushResult SampleBlockQueue::enqueue(const void *samples, std::size_t frames,
                                                     const SampleTiming &timing, bool silence) noexcept
{
    if (m_counterOverflow.load(std::memory_order_relaxed))
        return PushResult::CounterOverflow;
    const auto first = m_nextFrame.load(std::memory_order_relaxed);
    if (frames > std::numeric_limits<std::uint64_t>::max() - first) {
        m_counterOverflow.store(true, std::memory_order_relaxed);
        reject(frames);
        return PushResult::CounterOverflow;
    }
    m_nextFrame.store(first + frames, std::memory_order_relaxed);
    if (frames == 0 || frames > m_maximumFrames || (!samples && !silence)) {
        reject(frames);
        return PushResult::InvalidBlock;
    }
    const auto head = m_head.load(std::memory_order_relaxed);
    const auto tail = m_tail.load(std::memory_order_acquire);
    if (head - tail >= m_slots.size()) {
        reject(frames);
        return PushResult::Full;
    }
    auto &slot = m_slots[head % m_slots.size()];
    slot.firstFrame = first;
    slot.frameCount = frames;
    slot.timing = timing;
    if (m_rejectedBefore)
        slot.timing.flags |= SampleTiming::InputRejectedBefore;
    const auto count = frames * m_channels;
    if (silence)
        std::fill_n(slot.samples.data(), count, 0.0f);
    else
        std::memcpy(slot.samples.data(), samples, count * sizeof(float));
    m_rejectedBefore = false;
    m_head.store(head + 1, std::memory_order_release);
    return PushResult::Accepted;
}

bool SampleBlockQueue::tryPop(SampleBlock &block)
{
    const auto tail = m_tail.load(std::memory_order_relaxed);
    if (tail == m_head.load(std::memory_order_acquire))
        return false;
    const auto &slot = m_slots[tail % m_slots.size()];
    block.interleaved.resize(slot.frameCount * m_channels);
    std::memcpy(block.interleaved.data(), slot.samples.data(), block.interleaved.size() * sizeof(float));
    block.firstFrame = slot.firstFrame;
    block.frameCount = slot.frameCount;
    block.channelCount = m_channels;
    block.timing = slot.timing;
    m_tail.store(tail + 1, std::memory_order_release);
    return true;
}

SampleQueueStatistics SampleBlockQueue::statistics() const noexcept
{
    // Independent counters are diagnostic snapshots, not a transactional frontier.
    return {m_nextFrame.load(std::memory_order_relaxed), m_droppedFrames.load(std::memory_order_relaxed),
            m_rejectedBlocks.load(std::memory_order_relaxed), m_counterOverflow.load(std::memory_order_relaxed)};
}

} // namespace soundlevel
