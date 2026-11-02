#pragma once

#include "energyaccumulator.h"
#include "math/meter.h"

namespace soundlevel {

struct ZLevelResult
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
};

// Unweighted sampled pressure only; no A/C weighting or instrument-class claim.
class ZLevelDetector
{
public:
    static constexpr double fastTimeConstantSeconds = Meter::fastTimeConstantSeconds;
    static constexpr double slowTimeConstantSeconds = Meter::slowTimeConstantSeconds;

    ZLevelDetector(unsigned int sampleRate, double pascalsPerFullScale);
    void addSamples(const float *samples, std::size_t count);
    ZLevelResult result() const;
    void markDiscontinuity();

    // Starts a new, zero-initialized analysis segment, not a recovery over a gap.
    void reset();

private:
    double level(double squaredFullScale) const;

    EnergyAccumulator m_energy;
    Meter m_fast{Weighting::Z, Meter::Fast, Meter::Exponential};
    Meter m_slow{Weighting::Z, Meter::Slow, Meter::Exponential};
    double m_calibrationDb;
};

} // namespace soundlevel
