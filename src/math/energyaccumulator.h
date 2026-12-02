#pragma once

#include <cstddef>
#include "math/calibration.h"

namespace math
{

struct EnergyAccumulatorResult {
    // Counts include invalid sample positions. Duration is sampleCount / rate.
    std::size_t sampleCount;
    std::size_t invalidSampleCount;
    std::size_t clippedSampleCount;
    double durationSeconds;
    // Levels use finite samples only; when none are available these are NaN.
    // Silence among finite samples has a level of negative infinity.
    double leqDb;
    double peakDb;
    // False for no samples or if any input sample was non-finite.
    bool valid;
    double sumSquaredFullScale;
    double peakFullScale;
};

class EnergyAccumulator
{
public:
    static constexpr double referencePressurePa = math::Calibration::referencePressurePa;

    // pascalsPerFullScale maps an input magnitude of 1.0 to physical pressure.
    // The peak is a sampled peak, not an intersample or IEC true-peak estimate.
    EnergyAccumulator(unsigned int sampleRate, double pascalsPerFullScale);

    // Finite samples contribute to the energy and sampled peak. Non-finite
    // samples are counted as invalid and included in duration, but not replaced.
    // A non-null buffer is required when count is greater than zero.
    void addSamples(const float* samples, std::size_t count);

    void reset();
    EnergyAccumulatorResult result() const;
    static EnergyAccumulatorResult resultFromTotals(unsigned int sampleRate, double pascalsPerFullScale,
                                                    std::size_t sampleCount, std::size_t invalidSamples,
                                                    std::size_t clippedSamples, double sumSquares,
                                                    double peakMagnitude);
    static double levelFromMeanSquare(double meanSquare, double pascalsPerFullScale);

private:
    unsigned int sampleRate_;
    double pascalsPerFullScale_;
    double sumSquares_ = 0.0;
    double compensation_ = 0.0;
    double peakMagnitude_ = 0.0;
    bool arithmeticValid_ = true;
    std::size_t sampleCount_ = 0;
    std::size_t finiteSampleCount_ = 0;
    std::size_t invalidSampleCount_ = 0;
    std::size_t clippedSampleCount_ = 0;
};

} // namespace math
