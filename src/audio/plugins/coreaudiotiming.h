#pragma once

#include "../inputtiming.h"

#include <CoreAudio/HostTime.h>
#include <CoreAudio/CoreAudioTypes.h>
#include <cmath>
#include <limits>

namespace audio {

inline InputTiming coreAudioInputTiming(const AudioTimeStamp *timestamp)
{
    InputTiming timing;
    if (!timestamp) {
        timing.flags = InputTiming::TimestampError;
        return timing;
    }
    if (timestamp->mFlags & kAudioTimeStampSampleTimeValid) {
        const double position = timestamp->mSampleTime;
        // Beyond 2^53, successive frame indices cannot be represented by Float64.
        if (std::isfinite(position) && position >= 0 && position < 9007199254740992.0 &&
            std::floor(position) == position) {
            timing.devicePosition = static_cast<std::uint64_t>(position);
            timing.flags |= InputTiming::DevicePositionValid;
        } else {
            timing.flags |= InputTiming::TimestampError;
        }
    }
    if (timestamp->mFlags & kAudioTimeStampHostTimeValid) {
        const auto nanos = AudioConvertHostTimeToNanos(timestamp->mHostTime);
        if (nanos <= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
            timing.monotonicStartNs = static_cast<std::int64_t>(nanos);
            timing.flags |= InputTiming::MonotonicTimeValid;
        } else {
            timing.flags |= InputTiming::TimestampError;
        }
    }
    return timing;
}

} // namespace audio
