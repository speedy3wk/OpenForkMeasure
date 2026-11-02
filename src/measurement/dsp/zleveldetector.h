#pragma once

#include "energyaccumulator.h"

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
    static constexpr double fastTimeConstantSeconds = 0.125;
    static constexpr double slowTimeConstantSeconds = 1.0;

    ZLevelDetector(unsigned int sampleRate, double pascalsPerFullScale);
    void addSamples(const float *samples, std::size_t count);
    ZLevelResult result() const;
    void markDiscontinuity();

    // Starts a new, zero-initialized analysis segment, not a recovery over a gap.
    void reset();

private:
    double level(double squaredFullScale) const;

    EnergyAccumulator m_energy;
    double m_fastGain;
    double m_slowGain;
    double m_calibrationDb;
    double m_fast = 0.0;
    double m_slow = 0.0;
    double m_fastMaximum = 0.0;
    double m_slowMaximum = 0.0;
    bool m_responseValid = true;
};

} // namespace soundlevel
