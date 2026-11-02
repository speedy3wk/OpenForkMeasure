#pragma once

#include "energyaccumulator.h"

namespace soundlevel {

struct FieldCheckConfiguration
{
    enum class Phase { Pre, Post };

    Phase phase = Phase::Pre;
    double referenceDb = 94.0;
    // Declared calibrator frequency, not a frequency measured or verified here.
    double nominalFrequencyHz = 1000.0;

    bool isValid(unsigned int sampleRate) const;
};

struct FieldCheckResult
{
    FieldCheckConfiguration configuration;
    EnergyAccumulatorResult energy;
    std::size_t completeWindows;
    std::size_t partialWindowSamples;
    double minimumWindowDb;
    double maximumWindowDb;
    double stabilityRangeDb;
    double deviationDb;
    bool continuous;
    bool levelsAvailable;
    bool stabilityAvailable;
};

// Unweighted observation, not an acceptance test or an automatic adjustment.
// One-second energy windows are independent of device packet boundaries.
class FieldCheckAccumulator
{
public:
    FieldCheckAccumulator(unsigned int sampleRate, double pascalsPerFullScale,
                          const FieldCheckConfiguration &configuration);

    void addSamples(const float *samples, std::size_t count);
    void markDiscontinuity();
    FieldCheckResult result() const;

private:
    const unsigned int m_sampleRate;
    const FieldCheckConfiguration m_configuration;
    EnergyAccumulator m_energy;
    EnergyAccumulator m_window;
    std::size_t m_windowSamples = 0;
    std::size_t m_completeWindows = 0;
    double m_minimumWindowDb;
    double m_maximumWindowDb;
    bool m_continuous = true;
    bool m_windowsUsable = true;
};

} // namespace soundlevel
