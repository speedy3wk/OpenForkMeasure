#ifndef SOUNDLEVEL_SAMPLEBLOCKQUEUE_H
#define SOUNDLEVEL_SAMPLEBLOCKQUEUE_H

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace soundlevel {

struct SampleTiming
{
    enum Flag : std::uint32_t {
        DevicePositionValid = 1,
        MonotonicTimeValid = 2,
        UtcTimeValid = 4,
        DeviceDiscontinuity = 8,
        TimestampError = 16,
        InputRejectedBefore = 32
    };

    std::uint64_t devicePosition = 0;
    std::int64_t monotonicStartNs = 0;
    std::int64_t utcStartMs = 0;
    std::uint32_t flags = 0;
};

struct SampleBlock
{
    std::uint64_t firstFrame = 0;
    std::size_t frameCount = 0;
    unsigned int channelCount = 0;
    SampleTiming timing;
    std::vector<float> interleaved;
};

struct SampleQueueStatistics
{
    std::uint64_t nextFrame = 0;
    std::uint64_t droppedFrames = 0;
    std::uint64_t rejectedBlocks = 0;
    bool counterOverflow = false;
};

// Exactly one producer and one consumer; configuration and lifetime are external.
class SampleBlockQueue
{
public:
    enum class PushResult { Accepted, Full, InvalidBlock, CounterOverflow };

    SampleBlockQueue(unsigned int channels, std::size_t maximumFramesPerBlock, std::size_t capacity);
    SampleBlockQueue(const SampleBlockQueue &) = delete;
    SampleBlockQueue &operator=(const SampleBlockQueue &) = delete;

    PushResult push(const float *interleaved, std::size_t frameCount, const SampleTiming &timing) noexcept;
    // Copies complete Float32 frames from a possibly unaligned native byte buffer.
    PushResult pushBytes(const char *interleaved, std::size_t frameCount, const SampleTiming &timing) noexcept;
    PushResult pushSilence(std::size_t frameCount, const SampleTiming &timing) noexcept;
    bool tryPop(SampleBlock &block);
    SampleQueueStatistics statistics() const noexcept;

private:
    struct Slot
    {
        std::uint64_t firstFrame = 0;
        std::size_t frameCount = 0;
        SampleTiming timing;
        std::vector<float> samples;
    };

    PushResult enqueue(const void *samples, std::size_t frames, const SampleTiming &timing,
                       bool silence) noexcept;
    void reject(std::uint64_t frames) noexcept;

    unsigned int m_channels;
    std::size_t m_maximumFrames;
    std::vector<Slot> m_slots;
    std::atomic<std::uint64_t> m_head{0};
    std::atomic<std::uint64_t> m_tail{0};
    std::atomic<std::uint64_t> m_nextFrame{0};
    std::atomic<std::uint64_t> m_droppedFrames{0};
    std::atomic<std::uint64_t> m_rejectedBlocks{0};
    std::atomic<bool> m_counterOverflow{false};
    bool m_rejectedBefore = false;
};

} // namespace soundlevel

#endif
