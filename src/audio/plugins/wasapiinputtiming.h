#pragma once

#include "../inputtiming.h"

#include <limits>

namespace audio
{

inline InputTiming wasapiInputTiming(std::uint64_t devicePosition, std::uint64_t qpc100ns, bool discontinuity,
                                     bool timestampError)
{
    InputTiming timing;
    if (discontinuity)
        timing.flags |= InputTiming::DeviceDiscontinuity;
    // WASAPI marks both position outputs unreliable with TIMESTAMP_ERROR.
    if (timestampError) {
        timing.flags |= InputTiming::TimestampError;
        return timing;
    }
    timing.devicePosition = devicePosition;
    timing.flags |= InputTiming::DevicePositionValid;
    if (qpc100ns <= static_cast<std::uint64_t>((std::numeric_limits<std::int64_t>::max)()) / 100) {
        timing.monotonicStartNs = static_cast<std::int64_t>(qpc100ns * 100);
        timing.flags |= InputTiming::MonotonicTimeValid;
    } else {
        timing.flags |= InputTiming::TimestampError;
    }
    return timing;
}

} // namespace audio
