#pragma once

#include "../inputtiming.h"

#include <cstdint>
#include <limits>
#include <optional>

namespace audio {

// Timing for one ALSA capture transfer. devicePosition counts the frames delivered since
// the stream started; timestampNs is the CLOCK_MONOTONIC snd_pcm_htimestamp() taken right
// after the read, at which availableAfterRead frames were still waiting in the ring buffer.
inline InputTiming alsaInputTiming(std::uint64_t devicePosition, std::uint64_t framesRead,
                                   std::uint64_t availableAfterRead, unsigned int sampleRate,
                                   std::optional<std::int64_t> timestampNs, bool timestampError,
                                   bool discontinuity)
{
    InputTiming timing;
    timing.devicePosition = devicePosition;
    timing.flags |= InputTiming::DevicePositionValid;
    if (discontinuity)
        timing.flags |= InputTiming::DeviceDiscontinuity;
    if (timestampError) {
        timing.flags |= InputTiming::TimestampError;
        return timing;
    }
    if (!timestampNs)
        return timing;

    const auto maximumFrames = std::numeric_limits<std::uint64_t>::max() / 1000000000ULL;
    const auto backlog = framesRead + availableAfterRead;
    if (*timestampNs <= 0 || sampleRate == 0 || backlog < framesRead || backlog > maximumFrames) {
        timing.flags |= InputTiming::TimestampError;
        return timing;
    }
    const auto offsetNs = backlog * 1000000000ULL / sampleRate;
    if (offsetNs > static_cast<std::uint64_t>(*timestampNs)) {
        timing.flags |= InputTiming::TimestampError;
        return timing;
    }
    timing.monotonicStartNs = *timestampNs - static_cast<std::int64_t>(offsetNs);
    timing.flags |= InputTiming::MonotonicTimeValid;
    return timing;
}

} // namespace audio
