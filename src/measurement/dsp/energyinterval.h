#ifndef MEASUREMENT_DSP_ENERGYINTERVAL_H
#define MEASUREMENT_DSP_ENERGYINTERVAL_H

#include <QtGlobal>
#include <array>
#include <deque>

namespace soundlevel {

// Weighted energy of one interval for a single weighting curve.
struct WeightedInterval
{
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
struct EnergyInterval
{
    enum Quality : quint32 {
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
    quint32 shortLeqWindowSeconds = 0;
    bool shortLeqAvailable = false;
    double shortLeqADb = 0;
    bool shortLeqMaximumAvailable = false;
    double shortLeqMaximumADb = 0;
    WeightedInterval a;
    WeightedInterval c;
    bool doseAvailable = false;
    std::array<double, 3> dosePercent{};
};

struct EnergyTimeline
{
    unsigned int sampleRate = 0;
    std::deque<EnergyInterval> intervals;
};

} // namespace soundlevel

#endif // MEASUREMENT_DSP_ENERGYINTERVAL_H
