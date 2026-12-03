#ifndef ENERGYINTERVAL_H
#define ENERGYINTERVAL_H

#include <QtGlobal>
#include <array>
#include <deque>
#include <limits>

#include "math/dose.h"

namespace math
{

// Weighted energy of one interval for a single weighting curve.
struct WeightedInterval {
    bool available = false;
    double sumSquaredFullScale = 0;
    double peakFullScale = 0;
    double fastSquaredFullScale = 0;
    double slowSquaredFullScale = 0;
    double fastMaximumSquaredFullScale = 0;
    double slowMaximumSquaredFullScale = 0;
    bool interpolatedPeakAvailable = false;
    // The estimated peak can be up to 1.5 samples before its look-ahead sample.
    double interpolatedPeakFullScale = 0;
};

// Energy of one interval, shared by the live analysis timeline and the
// recording archive so both describe the same measurement the same way.
struct EnergyInterval {
    enum Quality : quint32 {
        None = 0,
        GapBefore = 1,
        ClockUncertain = 2,
        DeviceDiscontinuity = 4,
        // Informational provenance; not a quality failure.
        UtcFromHostClock = 8
    };

    quint64 firstSample = 0;
    quint64 sampleCount = 0;
    quint64 invalidSampleCount = 0;
    quint64 clippedSampleCount = 0;
    double sumSquaredFullScale = 0;
    double peakFullScale = 0;
    qint64 utcStartMs = 0;
    qint64 monotonicStartNs = 0;
    quint32 quality = 0;
    bool zTimeResponseAvailable = false;
    double zFastSquaredFullScale = 0;
    double zSlowSquaredFullScale = 0;
    double zFastMaximumSquaredFullScale = 0;
    double zSlowMaximumSquaredFullScale = 0;
    WeightedInterval a;
    WeightedInterval c;
    bool doseAvailable = false;
    math::DosePercents dosePercent{};
};

// Assessment quantities of a recording at the end of the last whole interval
// in a display bucket: running values over the recording so far, except the
// bucket's own LCpeak. NaN where a value is unavailable; levels in dB SPL.
struct TimelineCurveValues {
    //! Rolling Leq windows of the running values, in minutes (math::Leq::supportedWindowMinutes).
    static constexpr std::array<unsigned int, 7> rollingMinutes{{1, 5, 10, 15, 30, 60, 120}};
    enum Value : std::size_t {
        ClockA,
        ClockC,
        ClockStartSeconds,
        SlowMaximumA,
        FastMaximumA,
        Lex8hA,
        LaeA,
        // Time-weighted levels at the end of the interval.
        FastA,
        SlowA,
        FastC,
        SlowC,
        // Rolling Leq of a full valid window ending there, one entry per rollingMinutes: A, then C.
        RollingAFirst,
        RollingCFirst = RollingAFirst + rollingMinutes.size(),
        // One TWA and one dose per entry of math::occupationalDoses, in table order.
        TwaFirst = RollingCFirst + rollingMinutes.size(),
        DoseFirst = TwaFirst + math::occupationalDoseCount,
        PeakC = DoseFirst + math::occupationalDoseCount,
        Count
    };
    static constexpr double unavailable = std::numeric_limits<double>::quiet_NaN();

    //! Elapsed time the running values belong to.
    double seconds = unavailable;
    std::array<double, Count> values = filled();

    //! Dose and TWA of one entry of math::occupationalDoses.
    void setDose(std::size_t index, double dosePercent)
    {
        values[DoseFirst + index] = dosePercent;
        values[TwaFirst + index] = math::occupationalDoses[index].settings.twaDb(dosePercent);
    }

    static std::array<double, Count> filled()
    {
        std::array<double, Count> result{};
        result.fill(unavailable);
        return result;
    }
};

struct EnergyTimeline {
    unsigned int sampleRate = 0;
    std::deque<EnergyInterval> intervals;
    //! Empty, or one entry per interval when the producer supplies curve values.
    std::deque<TimelineCurveValues> curves;
};

} // namespace math

#endif // ENERGYINTERVAL_H
