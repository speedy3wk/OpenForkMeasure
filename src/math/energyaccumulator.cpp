#include "energyaccumulator.h"

#include <cmath>
#include <limits>
#include <stdexcept>

namespace math
{

EnergyAccumulator::EnergyAccumulator(unsigned int sampleRate, double pascalsPerFullScale)
    : sampleRate_(sampleRate), pascalsPerFullScale_(pascalsPerFullScale)
{
    if (sampleRate_ == 0) {
        throw std::invalid_argument("sample rate must be greater than zero");
    }
    if (!std::isfinite(pascalsPerFullScale_) || pascalsPerFullScale_ <= 0.0) {
        throw std::invalid_argument("pascals per full scale must be finite and positive");
    }
}

void EnergyAccumulator::addSamples(const float* samples, std::size_t count)
{
    if (count > 0 && samples == nullptr) {
        throw std::invalid_argument("samples must not be null when count is greater than zero");
    }
    if (count > std::numeric_limits<std::size_t>::max() - sampleCount_) {
        throw std::overflow_error("sample count overflow");
    }

    sampleCount_ += count;
    for (std::size_t index = 0; index < count; ++index) {
        const float sample = samples[index];
        if (!std::isfinite(sample)) {
            ++invalidSampleCount_;
            continue;
        }

        ++finiteSampleCount_;
        const double magnitude = std::fabs(static_cast<double>(sample));
        if (magnitude >= 1.0) {
            ++clippedSampleCount_;
        }
        if (magnitude > peakMagnitude_) {
            peakMagnitude_ = magnitude;
        }

        if (arithmeticValid_) {
            const double square = static_cast<double>(sample) * static_cast<double>(sample);
            const double correctedSquare = square - compensation_;
            const double updatedSum = sumSquares_ + correctedSquare;
            const double updatedCompensation = (updatedSum - sumSquares_) - correctedSquare;
            if (std::isfinite(square) && std::isfinite(updatedSum) && std::isfinite(updatedCompensation)) {
                compensation_ = updatedCompensation;
                sumSquares_ = updatedSum;
            } else {
                arithmeticValid_ = false;
            }
        }
    }
}

void EnergyAccumulator::reset()
{
    sumSquares_ = 0.0;
    compensation_ = 0.0;
    peakMagnitude_ = 0.0;
    arithmeticValid_ = true;
    sampleCount_ = 0;
    finiteSampleCount_ = 0;
    invalidSampleCount_ = 0;
    clippedSampleCount_ = 0;
}

EnergyAccumulatorResult EnergyAccumulator::resultFromTotals(unsigned int sampleRate, double pascalsPerFullScale,
                                                            std::size_t sampleCount, std::size_t invalidSamples,
                                                            std::size_t clippedSamples, double sumSquares,
                                                            double peakMagnitude)
{
    EnergyAccumulator accumulator(sampleRate, pascalsPerFullScale);
    if (invalidSamples > sampleCount || clippedSamples > sampleCount - invalidSamples || !std::isfinite(sumSquares) ||
        sumSquares < 0 || !std::isfinite(peakMagnitude) || peakMagnitude < 0 ||
        peakMagnitude > std::numeric_limits<float>::max() || ((peakMagnitude >= 1.0) != (clippedSamples != 0)) ||
        ((sumSquares == 0) != (peakMagnitude == 0)) ||
        (sampleCount == invalidSamples && (sumSquares != 0 || peakMagnitude != 0)) ||
        peakMagnitude * peakMagnitude > sumSquares * (1.0 + 1e-12) ||
        (sampleCount > invalidSamples &&
         sumSquares / double(sampleCount - invalidSamples) > peakMagnitude * peakMagnitude * (1.0 + 1e-12)))
        throw std::invalid_argument("Invalid aggregate sample statistics.");
    accumulator.sampleCount_ = sampleCount;
    accumulator.finiteSampleCount_ = sampleCount - invalidSamples;
    accumulator.invalidSampleCount_ = invalidSamples;
    accumulator.clippedSampleCount_ = clippedSamples;
    accumulator.sumSquares_ = sumSquares;
    accumulator.peakMagnitude_ = peakMagnitude;
    return accumulator.result();
}

double EnergyAccumulator::levelFromMeanSquare(double meanSquare, double pascalsPerFullScale)
{
    return meanSquare == 0 ? -std::numeric_limits<double>::infinity()
                           : 10.0 * std::log10(meanSquare) +
                                 20.0 * (std::log10(pascalsPerFullScale) - std::log10(referencePressurePa));
}

EnergyAccumulatorResult EnergyAccumulator::result() const
{
    const double unavailable = std::numeric_limits<double>::quiet_NaN();
    double leqDb = unavailable;
    double peakDb = unavailable;

    if (finiteSampleCount_ > 0 && arithmeticValid_) {
        leqDb = levelFromMeanSquare(sumSquares_ / static_cast<double>(finiteSampleCount_), pascalsPerFullScale_);
        peakDb = levelFromMeanSquare(peakMagnitude_ * peakMagnitude_, pascalsPerFullScale_);
    }

    const bool levelsAvailable = (std::isfinite(leqDb) || (std::isinf(leqDb) && leqDb < 0.0)) &&
                                 (std::isfinite(peakDb) || (std::isinf(peakDb) && peakDb < 0.0));

    return {sampleCount_,
            invalidSampleCount_,
            clippedSampleCount_,
            static_cast<double>(sampleCount_) / static_cast<double>(sampleRate_),
            leqDb,
            peakDb,
            sampleCount_ > 0 && invalidSampleCount_ == 0 && arithmeticValid_ && levelsAvailable,
            arithmeticValid_ ? sumSquares_ : unavailable,
            peakMagnitude_};
}

} // namespace math
