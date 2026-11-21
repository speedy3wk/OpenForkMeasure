#pragma once

#include "energyaccumulator.h"
#include "math/meter.h"
#include "math/dose.h"
#include "math/peakinterpolator.h"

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
    math::DosePercents blockDosePercent{};
};

// Shared OFM weighting and sampled pressure; no instrument-class claim.
class LevelDetector
{
public:
    static constexpr double fastTimeConstantSeconds = Meter::fastTimeConstantSeconds;
    static constexpr double slowTimeConstantSeconds = Meter::slowTimeConstantSeconds;

    LevelDetector(unsigned int sampleRate, double pascalsPerFullScale, Weighting::Curve curve = Weighting::Z);
    void addSamples(const float *samples, std::size_t count, EnergyAccumulator *intervalEnergy = nullptr);
    LevelResult result() const;
    void markDiscontinuity();

    // Starts a new, zero-initialized analysis segment, not a recovery over a gap.
    void reset();

private:
    double level(double squaredFullScale) const;

    EnergyAccumulator m_energy;
    Meter m_fast{Weighting::Z, Meter::Fast, Meter::Exponential};
    Meter m_slow{Weighting::Z, Meter::Slow, Meter::Exponential};
    double m_calibrationDb;
    Weighting::Curve m_curve;
    std::vector<float> m_weightedSamples;
    double m_interpolatedPeakFullScale = 0.0;
    double m_blockInterpolatedPeakFullScale = 0.0;
    math::PeakInterpolator m_peakInterpolator;
    double m_sampleSeconds;
    math::DosePercents m_blockDosePercent{};
};

using ZLevelResult = LevelResult;
using ZLevelDetector = LevelDetector;

} // namespace soundlevel
