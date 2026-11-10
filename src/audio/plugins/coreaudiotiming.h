#pragma once

#include "../inputtiming.h"

#include <CoreAudio/HostTime.h>
#include <CoreAudio/CoreAudioTypes.h>
#include <cmath>
#include <limits>
#include <ctime>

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

// One instance per native input queue. A detected wall-clock step latches UTC
// uncertainty until that stream is reopened; never silently re-anchor samples.
class CoreAudioUtcClock
{
public:
    struct Observation {
        std::int64_t hostBeforeNs = 0;
        std::int64_t utcNs = 0;
        std::int64_t hostAfterNs = 0;
    };
    static constexpr std::int64_t MaximumObservationSpanNs = 1000000;
    static constexpr std::int64_t ClockStepToleranceNs = 5000000;
    // Host and wall clocks drift apart by tens of ppm, and NTP slews the wall
    // clock by at most 500 ppm. Only deviations beyond that rate are steps.
    static constexpr long double MaximumClockSlewRate = 500e-6L;

    static Observation observe()
    {
        Observation result;
        result.hostBeforeNs = hostNowNs();
        timespec wall{};
        if (clock_gettime(CLOCK_REALTIME, &wall) != 0 ||
            wall.tv_sec < 0 ||
            wall.tv_sec > (std::numeric_limits<std::int64_t>::max() - wall.tv_nsec) / 1000000000)
            return {};
        result.utcNs = std::int64_t(wall.tv_sec) * 1000000000 + wall.tv_nsec;
        result.hostAfterNs = hostNowNs();
        return result;
    }

    InputTiming map(const AudioTimeStamp *timestamp, const Observation &observation)
    {
        auto timing = coreAudioInputTiming(timestamp);
        timing.flags |= InputTiming::UtcFromHostClock;
        const auto before = observation.hostBeforeNs;
        const auto after = observation.hostAfterNs;
        const bool observationValid = before > 0 && after >= before && observation.utcNs > 0 &&
                                      after - before <= MaximumObservationSpanNs;
        if (!observationValid) {
            timing.flags |= InputTiming::TimestampError;
            return timing;
        }
        const auto host = before + (after - before) / 2;
        if (!m_anchored) {
            m_hostNs = host;
            m_utcNs = observation.utcNs;
            m_uncertaintyNs = (after - before + 1) / 2;
            m_anchored = true;
        } else if (host <= m_lastObservationNs) {
            m_uncertain = true;
        } else {
            const long double drift = static_cast<long double>(observation.utcNs - m_utcNs) -
                                      (host - m_hostNs);
            const long double jitter = ClockStepToleranceNs + m_uncertaintyNs + (after - before + 1) / 2;
            if (std::abs(drift) > jitter + MaximumClockSlewRate * (host - m_hostNs) ||
                std::abs(drift - m_lastDriftNs) > jitter + MaximumClockSlewRate * (host - m_lastObservationNs))
                m_uncertain = true;
            m_lastDriftNs = drift;
        }
        m_lastObservationNs = host;
        if (m_uncertain || !(timing.flags & InputTiming::MonotonicTimeValid) ||
            (timing.flags & InputTiming::TimestampError) || timing.monotonicStartNs > after) {
            timing.flags |= InputTiming::TimestampError;
            return timing;
        }
        const auto offset = timing.monotonicStartNs - m_hostNs;
        if ((offset < 0 && m_utcNs <= -offset) ||
            (offset >= 0 && offset > std::numeric_limits<std::int64_t>::max() - m_utcNs)) {
            timing.flags |= InputTiming::TimestampError;
            return timing;
        }
        timing.utcStartMs = (m_utcNs + offset) / 1000000;
        timing.flags |= InputTiming::UtcTimeValid;
        return timing;
    }

private:
    static std::int64_t hostNowNs()
    {
        const auto value = AudioConvertHostTimeToNanos(AudioGetCurrentHostTime());
        return value <= std::uint64_t(std::numeric_limits<std::int64_t>::max()) ?
            static_cast<std::int64_t>(value) : 0;
    }
    bool m_anchored = false;
    bool m_uncertain = false;
    std::int64_t m_hostNs = 0;
    std::int64_t m_utcNs = 0;
    std::int64_t m_uncertaintyNs = 0;
    std::int64_t m_lastObservationNs = 0;
    long double m_lastDriftNs = 0;
};

} // namespace audio
