#include "zleveldetector.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace soundlevel {

ZLevelDetector::ZLevelDetector(unsigned int sampleRate, double pascalsPerFullScale)
    : m_energy(sampleRate, pascalsPerFullScale),
      m_fastGain(-std::expm1(-1.0 / (sampleRate * fastTimeConstantSeconds))),
      m_slowGain(-std::expm1(-1.0 / (sampleRate * slowTimeConstantSeconds))),
      m_calibrationDb(20.0 * (std::log10(pascalsPerFullScale) -
                                std::log10(EnergyAccumulator::referencePressurePa)))
{
}

void ZLevelDetector::addSamples(const float *samples, std::size_t count)
{
    // Validate the entire input span/count before changing the time response.
    m_energy.addSamples(samples, count);
    if (!m_responseValid)
        return;
    for (std::size_t index = 0; index < count; ++index) {
        if (!std::isfinite(samples[index])) {
            m_responseValid = false;
            return;
        }
        const double sample = samples[index];
        const double square = sample * sample;
        m_fast = std::fma(m_fastGain, square - m_fast, m_fast);
        m_slow = std::fma(m_slowGain, square - m_slow, m_slow);
        if (!std::isfinite(m_fast) || !std::isfinite(m_slow) || m_fast < 0.0 || m_slow < 0.0) {
            m_responseValid = false;
            return;
        }
        m_fastMaximum = std::max(m_fastMaximum, m_fast);
        m_slowMaximum = std::max(m_slowMaximum, m_slow);
    }
}

double ZLevelDetector::level(double squaredFullScale) const
{
    return squaredFullScale == 0.0 ? -std::numeric_limits<double>::infinity() :
           10.0 * std::log10(squaredFullScale) + m_calibrationDb;
}

void ZLevelDetector::markDiscontinuity()
{
    m_responseValid = false;
}

ZLevelResult ZLevelDetector::result() const
{
    const auto energy = m_energy.result();
    const bool valid = energy.valid && m_responseValid;
    const double unavailable = std::numeric_limits<double>::quiet_NaN();
    return {
        energy,
        valid ? level(m_fast) : unavailable,
        valid ? level(m_slow) : unavailable,
        valid ? level(m_fastMaximum) : unavailable,
        valid ? level(m_slowMaximum) : unavailable,
        valid,
        valid ? m_fast : unavailable,
        valid ? m_slow : unavailable,
        valid ? m_fastMaximum : unavailable,
        valid ? m_slowMaximum : unavailable
    };
}

void ZLevelDetector::reset()
{
    m_energy.reset();
    m_fast = m_slow = m_fastMaximum = m_slowMaximum = 0.0;
    m_responseValid = true;
}

} // namespace soundlevel
