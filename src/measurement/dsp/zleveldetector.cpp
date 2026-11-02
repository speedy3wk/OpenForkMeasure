#include "zleveldetector.h"

#include <cmath>
#include <limits>
#include <stdexcept>

namespace soundlevel {

LevelDetector::LevelDetector(unsigned int sampleRate, double pascalsPerFullScale, Weighting::Curve curve)
    : m_energy(sampleRate, pascalsPerFullScale),
      m_fast(curve, Meter::Fast, Meter::Exponential),
      m_slow(curve, Meter::Slow, Meter::Exponential),
      m_calibrationDb(20.0 * (std::log10(pascalsPerFullScale) -
                                std::log10(EnergyAccumulator::referencePressurePa))), m_curve(curve)
{
    m_fast.setSampleRate(sampleRate);
    m_slow.setSampleRate(sampleRate);
}

void LevelDetector::addSamples(const float *samples, std::size_t count, EnergyAccumulator *intervalEnergy)
{
    if (count && !samples)
        throw std::invalid_argument("samples must not be null when count is greater than zero");
    if (m_curve != Weighting::Z) {
        m_weightedSamples.resize(count);
        for (std::size_t index = 0; index < count; ++index)
            m_weightedSamples[index] = m_fast.filterSample(samples[index]);
        samples = m_weightedSamples.data();
    }
    m_energy.addSamples(samples, count);
    if (intervalEnergy)
        intervalEnergy->addSamples(samples, count);
    for (std::size_t index = 0; index < count; ++index) {
        m_fast.addWeighted(samples[index]);
        m_slow.addWeighted(samples[index]);
    }
}

double LevelDetector::level(double squaredFullScale) const
{
    return squaredFullScale == 0.0 ? -std::numeric_limits<double>::infinity() :
           10.0 * std::log10(squaredFullScale) + m_calibrationDb;
}

void LevelDetector::markDiscontinuity()
{
    m_fast.invalidate();
    m_slow.invalidate();
}

LevelResult LevelDetector::result() const
{
    const auto energy = m_energy.result();
    const bool valid = energy.valid && m_fast.valid() && m_slow.valid();
    const double unavailable = std::numeric_limits<double>::quiet_NaN();
    return {
        energy,
        valid ? level(m_fast.value()) : unavailable,
        valid ? level(m_slow.value()) : unavailable,
        valid ? level(m_fast.maximumSquared()) : unavailable,
        valid ? level(m_slow.maximumSquared()) : unavailable,
        valid,
        valid ? m_fast.value() : unavailable,
        valid ? m_slow.value() : unavailable,
        valid ? m_fast.maximumSquared() : unavailable,
        valid ? m_slow.maximumSquared() : unavailable
    };
}

void LevelDetector::reset()
{
    m_energy.reset();
    m_fast.reset();
    m_slow.reset();
}

} // namespace soundlevel
