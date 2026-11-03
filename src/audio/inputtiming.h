#pragma once

#include <cstdint>
#include <cstddef>

namespace audio {

constexpr std::size_t MaximumInputFramesPerPacket = 4096;

struct InputTiming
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

} // namespace audio
