#pragma once

#include "energyaccumulator.h"
#include "math/meter.h"
#include "math/leq.h"
#include "math/dose.h"

namespace soundlevel {

struct LevelResult
{
    EnergyAccumulatorResult energy;
    double fastDb;
    double slowDb;
    double fastMaximumDb;
    double slowMaximumDb;
    bool valid;
    double fastSquaredFullScale;
    double slowSquaredFullScale;
    double fastMaximumSquaredFullScale;
    double slowMaximumSquaredFullScale;
    double sampledPeakFullScale;
    double interpolatedPeakFullScale;
    // Attributed to the look-ahead sample; its estimated peak may be 1.5 samples earlier.
    double blockInterpolatedPeakFullScale;
    std::array<double, 3> blockDosePercent{};
};

// Shared OSM weighting and sampled pressure; no instrument-class claim.
class LevelDetector
{
public:
    static constexpr double fastTimeConstantSeconds = Meter::fastTimeConstantSeconds;
    static constexpr double slowTimeConstantSeconds = Meter::slowTimeConstantSeconds;

    LevelDetector(unsigned int sampleRate, double pascalsPerFullScale, Weighting::Curve curve = Weighting::Z);
    void addSamples(const float *samples, std::size_t count, EnergyAccumulator *intervalEnergy = nullptr);
    LevelResult result() const;
    void markDiscontinuity();
    bool setShortLeqWindowMinutes(unsigned int minutes);
    double shortLeqDb() const;
    double shortLeqMaximumDb() const;
    unsigned int shortLeqWindowMinutes() const;

    // Starts a new, zero-initialized analysis segment, not a recovery over a gap.
    void reset();

private:
    double level(double squaredFullScale) const;

    EnergyAccumulator m_energy;
    Meter m_fast{Weighting::Z, Meter::Fast, Meter::Exponential};
    Meter m_slow{Weighting::Z, Meter::Slow, Meter::Exponential};
    double m_calibrationDb;
    double m_pascalsPerFullScale;
    Weighting::Curve m_curve;
    std::vector<float> m_weightedSamples;
    math::Leq m_shortLeq;
    unsigned int m_shortLeqWindowMinutes = 0;
    double m_interpolatedPeakFullScale = 0.0;
    double m_blockInterpolatedPeakFullScale = 0.0;
    float m_previousPeakSample = 0.0f;
    float m_lastPeakSample = 0.0f;
    unsigned int m_peakHistorySize = 0;
    double m_sampleSeconds;
    std::array<double, 3> m_blockDosePercent{};

    void addPeakSample(float sample);
};

using ZLevelResult = LevelResult;
using ZLevelDetector = LevelDetector;

} // namespace soundlevel
