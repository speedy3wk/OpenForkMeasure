#include "zleveldetector.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace soundlevel {

LevelDetector::LevelDetector(unsigned int sampleRate, double pascalsPerFullScale, Weighting::Curve curve)
    : m_energy(sampleRate, pascalsPerFullScale),
      m_fast(curve, Meter::Fast, Meter::Exponential),
      m_slow(curve, Meter::Slow, Meter::Exponential),
      m_calibrationDb(20.0 * (std::log10(pascalsPerFullScale) -
                                std::log10(EnergyAccumulator::referencePressurePa))),
      m_pascalsPerFullScale(pascalsPerFullScale), m_curve(curve), m_sampleSeconds(1.0 / sampleRate)
{
    m_fast.setSampleRate(sampleRate);
    m_slow.setSampleRate(sampleRate);
    m_shortLeq.setSampleRate(sampleRate);
}

void LevelDetector::addSamples(const float *samples, std::size_t count, EnergyAccumulator *intervalEnergy)
{
    if (count && !samples)
        throw std::invalid_argument("samples must not be null when count is greater than zero");
    m_blockInterpolatedPeakFullScale = 0.0;
    std::array<math::NoiseDose, 3> doses{{
        math::NoiseDose(math::occupationalDosimeters[0]),
        math::NoiseDose(math::occupationalDosimeters[1]),
        math::NoiseDose(math::occupationalDosimeters[2])
    }};
    const auto *input = samples;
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
        addPeakSample(samples[index]);
        m_fast.addWeighted(samples[index]);
        m_slow.addWeighted(samples[index]);
        if (m_curve == Weighting::A && m_slow.valid()) {
            const auto las = level(m_slow.value());
            for (auto &dose : doses)
                dose.add(las, m_sampleSeconds);
        }
        if (m_shortLeqWindowMinutes) {
            const auto value = std::isfinite(input[index]) && std::abs(input[index]) < 1.0f ?
                static_cast<float>(samples[index] * m_pascalsPerFullScale /
                                   EnergyAccumulator::referencePressurePa) :
                std::numeric_limits<float>::quiet_NaN();
            m_shortLeq.addSample(value);
        }
    }
    m_interpolatedPeakFullScale = std::max(m_interpolatedPeakFullScale, m_blockInterpolatedPeakFullScale);
    for (std::size_t i = 0; i < doses.size(); ++i)
        m_blockDosePercent[i] = doses[i].percent();
}

void LevelDetector::addPeakSample(float sample)
{
    if (!std::isfinite(sample)) {
        m_peakHistorySize = 0;
        return;
    }

    m_blockInterpolatedPeakFullScale = std::max(m_blockInterpolatedPeakFullScale, std::abs(double(sample)));
    if (m_peakHistorySize == 2) {
        const double direction = m_lastPeakSample < 0.0f ? -1.0 : 1.0;
        const double previous = direction * m_previousPeakSample;
        const double center = direction * m_lastPeakSample;
        const double next = direction * sample;
        if (center >= previous && center >= next) {
            const double curvature = previous - 2.0 * center + next;
            if (curvature < 0.0) {
                const double offset = 0.5 * (previous - next) / curvature;
                if (std::isfinite(offset) && std::abs(offset) <= 0.5) {
                    const double peak = center - 0.25 * (previous - next) * offset;
                    if (std::isfinite(peak) && peak >= center)
                        m_blockInterpolatedPeakFullScale = std::max(m_blockInterpolatedPeakFullScale, peak);
                }
            }
        }
    }

    if (m_peakHistorySize == 0) {
        m_lastPeakSample = sample;
        m_peakHistorySize = 1;
    } else if (m_peakHistorySize == 1) {
        m_previousPeakSample = m_lastPeakSample;
        m_lastPeakSample = sample;
        m_peakHistorySize = 2;
    } else {
        m_previousPeakSample = m_lastPeakSample;
        m_lastPeakSample = sample;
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
    m_shortLeq.reset();
    m_peakHistorySize = 0;
}

bool LevelDetector::setShortLeqWindowMinutes(unsigned int minutes)
{
    if (minutes != 0 && !math::Leq::supportsWindowMinutes(minutes))
        return false;
    m_shortLeqWindowMinutes = minutes;
    m_shortLeq.reset();
    if (minutes) {
        const auto label = QStringLiteral("%1 min").arg(int(minutes), 3);
        m_shortLeq.setTime(label);
        if (m_shortLeq.timeName() != label) {
            m_shortLeqWindowMinutes = 0;
            return false;
        }
    }
    return true;
}

double LevelDetector::shortLeqDb() const
{
    if (!m_shortLeqWindowMinutes)
        return std::numeric_limits<double>::quiet_NaN();
    return m_shortLeq.sampleValue(m_shortLeq.timeName());
}

double LevelDetector::shortLeqMaximumDb() const
{
    return m_shortLeqWindowMinutes ? m_shortLeq.maximumSampleValue() :
        std::numeric_limits<double>::quiet_NaN();
}

unsigned int LevelDetector::shortLeqWindowMinutes() const
{
    return m_shortLeqWindowMinutes;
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
        valid ? m_slow.maximumSquared() : unavailable,
        valid ? energy.peakFullScale : unavailable,
        valid ? m_interpolatedPeakFullScale : unavailable,
        valid ? m_blockInterpolatedPeakFullScale : unavailable,
        m_blockDosePercent
    };
}

void LevelDetector::reset()
{
    m_energy.reset();
    m_fast.reset();
    m_slow.reset();
    m_shortLeq.reset();
    m_interpolatedPeakFullScale = 0.0;
    m_blockInterpolatedPeakFullScale = 0.0;
    m_peakHistorySize = 0;
    m_blockDosePercent = {};
}

} // namespace soundlevel
