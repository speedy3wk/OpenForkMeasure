#pragma once

#include "../inputtiming.h"

#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>

namespace audio {

struct AndroidFrameTimestamp
{
    std::int64_t position = 0;
    std::int64_t monotonicNs = 0;
};

struct AndroidClockObservation
{
    std::int64_t monotonicBeforeNs = 0;
    std::int64_t utcNs = 0;
    std::int64_t monotonicAfterNs = 0;
};

class AndroidInputClock
{
public:
    InputTiming map(std::int64_t firstFrame, unsigned int sampleRate,
                    const std::optional<AndroidFrameTimestamp> &timestamp,
                    const AndroidClockObservation &observation, bool discontinuity)
    {
        InputTiming timing;
        if (discontinuity)
            timing.flags |= InputTiming::DeviceDiscontinuity;
        if (firstFrame < 0) {
            timing.flags |= InputTiming::TimestampError;
            return timing;
        }
        timing.devicePosition = std::uint64_t(firstFrame);
        timing.flags |= InputTiming::DevicePositionValid;
        if (!timestamp || timestamp->position < 0 || timestamp->monotonicNs <= 0 || sampleRate == 0) {
            timing.flags |= InputTiming::TimestampError;
            return timing;
        }

        const bool forward = firstFrame >= timestamp->position;
        const auto frames = std::uint64_t(forward ? firstFrame - timestamp->position :
                                                     timestamp->position - firstFrame);
        const auto maximum = std::uint64_t(std::numeric_limits<std::int64_t>::max());
        const auto seconds = frames / sampleRate;
        if (seconds > maximum / 1000000000ULL) {
            timing.flags |= InputTiming::TimestampError;
            return timing;
        }
        const auto wholeNs = seconds * 1000000000ULL;
        const auto remainderNs = (frames % sampleRate) * 1000000000ULL / sampleRate;
        if (remainderNs > maximum - wholeNs) {
            timing.flags |= InputTiming::TimestampError;
            return timing;
        }
        const auto offsetNs = wholeNs + remainderNs;
        if ((!forward && offsetNs > std::uint64_t(timestamp->monotonicNs)) ||
            (forward && offsetNs > maximum - std::uint64_t(timestamp->monotonicNs))) {
            timing.flags |= InputTiming::TimestampError;
            return timing;
        }
        timing.monotonicStartNs = forward ? timestamp->monotonicNs + std::int64_t(offsetNs) :
                                            timestamp->monotonicNs - std::int64_t(offsetNs);
        timing.flags |= InputTiming::MonotonicTimeValid | InputTiming::UtcFromHostClock;

        const auto before = observation.monotonicBeforeNs;
        const auto after = observation.monotonicAfterNs;
        if (before <= 0 || after < before || observation.utcNs <= 0 ||
            after - before > MaximumObservationSpanNs || timing.monotonicStartNs > after) {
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
        if (m_uncertain) {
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
    static constexpr std::int64_t MaximumObservationSpanNs = 1000000;
    static constexpr std::int64_t ClockStepToleranceNs = 5000000;
    static constexpr long double MaximumClockSlewRate = 500e-6L;
    bool m_anchored = false;
    bool m_uncertain = false;
    std::int64_t m_hostNs = 0;
    std::int64_t m_utcNs = 0;
    std::int64_t m_uncertaintyNs = 0;
    std::int64_t m_lastObservationNs = 0;
    long double m_lastDriftNs = 0;
};

} // namespace audio
