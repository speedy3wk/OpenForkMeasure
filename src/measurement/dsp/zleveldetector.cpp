#include "zleveldetector.h"

#include <cmath>
#include <limits>

namespace soundlevel {

ZLevelDetector::ZLevelDetector(unsigned int sampleRate, double pascalsPerFullScale)
    : m_energy(sampleRate, pascalsPerFullScale),
      m_calibrationDb(20.0 * (std::log10(pascalsPerFullScale) -
                                std::log10(EnergyAccumulator::referencePressurePa)))
{
    m_fast.setSampleRate(sampleRate);
    m_slow.setSampleRate(sampleRate);
}

void ZLevelDetector::addSamples(const float *samples, std::size_t count)
{
    // Validate the entire input span/count before changing the time response.
    m_energy.addSamples(samples, count);
    for (std::size_t index = 0; index < count; ++index) {
        m_fast.add(samples[index]);
        m_slow.add(samples[index]);
    }
}

double ZLevelDetector::level(double squaredFullScale) const
{
    return squaredFullScale == 0.0 ? -std::numeric_limits<double>::infinity() :
           10.0 * std::log10(squaredFullScale) + m_calibrationDb;
}

void ZLevelDetector::markDiscontinuity()
{
    m_fast.invalidate();
    m_slow.invalidate();
}

ZLevelResult ZLevelDetector::result() const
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

void ZLevelDetector::reset()
{
    m_energy.reset();
    m_fast.reset();
    m_slow.reset();
}

} // namespace soundlevel
