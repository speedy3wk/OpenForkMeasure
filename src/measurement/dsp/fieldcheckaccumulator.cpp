#include "fieldcheckaccumulator.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace soundlevel {

FieldCheckAccumulator::FieldCheckAccumulator(unsigned int sampleRate, double pascalsPerFullScale,
                                           const FieldCheckConfiguration &configuration)
    : m_sampleRate(sampleRate), m_configuration(configuration),
      m_energy(sampleRate, pascalsPerFullScale), m_window(sampleRate, pascalsPerFullScale),
      m_minimumWindowDb(std::numeric_limits<double>::infinity()),
      m_maximumWindowDb(-std::numeric_limits<double>::infinity())
{
    if ((configuration.phase != FieldCheckConfiguration::Phase::Pre &&
         configuration.phase != FieldCheckConfiguration::Phase::Post) ||
        !std::isfinite(configuration.referenceDb) ||
        configuration.referenceDb < 0 || configuration.referenceDb > 200 ||
        !std::isfinite(configuration.nominalFrequencyHz) ||
        configuration.nominalFrequencyHz <= 0 ||
        configuration.nominalFrequencyHz >= static_cast<double>(sampleRate) / 2.0)
        throw std::invalid_argument("A pre/post field check requires a finite reference level (0-200 dB) and nominal frequency below Nyquist.");
}

void FieldCheckAccumulator::addSamples(const float *samples, std::size_t count)
{
    // Validate the entire input/count before modifying any window state.
    m_energy.addSamples(samples, count);
    std::size_t offset = 0;
    while (offset < count) {
        const auto length = std::min(count - offset, std::size_t(m_sampleRate) - m_windowSamples);
        m_window.addSamples(samples + offset, length);
        m_windowSamples += length;
        offset += length;
        if (m_windowSamples == m_sampleRate) {
            const auto window = m_window.result();
            if (window.valid && window.clippedSampleCount == 0 && std::isfinite(window.leqDb)) {
                m_minimumWindowDb = std::min(m_minimumWindowDb, window.leqDb);
                m_maximumWindowDb = std::max(m_maximumWindowDb, window.leqDb);
            } else {
                m_windowsUsable = false;
            }
            ++m_completeWindows;
            m_window.reset();
            m_windowSamples = 0;
        }
    }
}

void FieldCheckAccumulator::markDiscontinuity() { m_continuous = false; }

FieldCheckResult FieldCheckAccumulator::result() const
{
    const auto energy = m_energy.result();
    const auto unavailable = std::numeric_limits<double>::quiet_NaN();
    const bool levelsAvailable = m_continuous && energy.valid &&
                                 energy.clippedSampleCount == 0 && std::isfinite(energy.leqDb);
    const bool stabilityAvailable = levelsAvailable && m_windowsUsable && m_completeWindows >= 2;
    return {m_configuration, energy, m_completeWindows, m_windowSamples,
            stabilityAvailable ? m_minimumWindowDb : unavailable,
            stabilityAvailable ? m_maximumWindowDb : unavailable,
            stabilityAvailable ? m_maximumWindowDb - m_minimumWindowDb : unavailable,
            levelsAvailable ? energy.leqDb - m_configuration.referenceDb : unavailable,
            m_continuous, levelsAvailable, stabilityAvailable};
}

} // namespace soundlevel
