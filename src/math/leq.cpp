/**
 *  OSM
 *  Copyright (C) 2023  Pavel Smokotnin

 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.

 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.

 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
#include "leq.h"
#include <QDebug>
#include <limits>

namespace math {

Leq::LiveValue::Budget Leq::LiveValue::budget(double limitDb) const
{
    if (std::isnan(minimumEndDb) || !std::isfinite(limitDb))
        return Unknown;
    if (minimumEndDb >= limitDb)
        return Exhausted;
    if (std::isnan(projectedEndDb))
        return Unknown;
    if (projectedEndDb >= limitDb)
        return Reduce;
    return windowCovered ? Safe : Unknown;
}

Leq::Leq() : m_integration((*m_timeMap.rbegin()).first, 13),
    m_secondEnergy(m_sampleRate, soundlevel::EnergyAccumulator::referencePressurePa)
{

}

void Leq::addOneSecondValue(const float value)
{
    const bool valid = std::isfinite(value) || value == -std::numeric_limits<float>::infinity();
    if (!valid)
        qWarning() << "Invalid one-second Leq input:" << value;
    m_integration.add_value(valid ? std::pow(10.0, value / 10.0) : 0.0);
    m_completeSeconds = std::min(m_completeSeconds + 1, m_integration.size());
    m_validSeconds = valid ? std::min(m_validSeconds + 1, m_integration.size()) : 0;
    updateSampleMaximum();
}

void Leq::addSample(float value)
{
    if (m_sampleRate == 0)
        return;
    ++m_samplePosition;
    m_secondEnergy.addSamples(&value, 1);
    if (m_clockUtcMs) {
        ++m_clockSamples;
        ++m_windowObservedSamples;
        m_windowValid &= std::isfinite(value);
        if (--m_windowSamplesRemaining == 0) {
            m_windowStartUtcMs = m_windowEndUtcMs;
            m_windowEndUtcMs += 1800000;
            m_windowSamplesRemaining = quint64(m_sampleRate) * 1800;
            m_windowObservedSamples = 0;
            m_windowSquaredSum = m_windowCompensation = 0;
            m_secondBaseline = m_secondEnergy.result().sumSquaredFullScale;
            m_windowCovered = true;
            m_windowValid = true;
        }
    }
    if (++m_secondSamples < m_sampleRate)
        return;

    const auto energy = m_secondEnergy.result();
    if (m_clockUtcMs && !m_timelinePartial) {
        const auto end = m_clockUtcMs + qint64(m_clockSamples * 1000 / m_sampleRate);
        soundlevel::EnergyInterval interval;
        interval.firstSample = m_samplePosition - m_sampleRate;
        interval.utcStartMs = end - 1000;
        interval.sampleCount = m_sampleRate;
        interval.invalidSampleCount = energy.valid ? 0 : m_sampleRate;
        interval.sumSquaredFullScale = energy.sumSquaredFullScale;
        interval.peakFullScale = energy.peakFullScale;
        m_timeline.push_back(interval);
        if (m_timeline.size() > 1800)
            m_timeline.pop_front();
    }
    m_timelinePartial = false;
    if (m_clockUtcMs) {
        const auto corrected = energy.sumSquaredFullScale - m_secondBaseline - m_windowCompensation;
        const auto sum = m_windowSquaredSum + corrected;
        m_windowCompensation = (sum - m_windowSquaredSum) - corrected;
        m_windowSquaredSum = sum;
        m_secondBaseline = 0;
    }
    m_integration.add_value(energy.valid ? energy.sumSquaredFullScale / m_sampleRate : 0.0);
    m_completeSeconds = std::min(m_completeSeconds + 1, m_integration.size());
    m_validSeconds = energy.valid ? std::min(m_validSeconds + 1, m_integration.size()) : 0;
    updateSampleMaximum();
    m_secondSamples = 0;
    m_secondEnergy.reset();
}

void Leq::setSampleRate(unsigned int sampleRate)
{
    if (sampleRate == 0) {
        qWarning() << "Leq requires a positive sample rate.";
        m_sampleRate = 0;
        reset();
        return;
    }
    m_sampleRate = sampleRate;
    m_secondEnergy = soundlevel::EnergyAccumulator(
        sampleRate, soundlevel::EnergyAccumulator::referencePressurePa);
    reset();
}

void Leq::reset()
{
    m_timeline.clear();
    m_timelinePartial = false;
    m_integration.reset();
    m_secondEnergy.reset();
    m_secondSamples = 0;
    m_samplePosition = 0;
    m_completeSeconds = 0;
    m_validSeconds = 0;
    m_clockUtcMs = 0;
    m_clockSamples = 0;
    m_windowStartUtcMs = m_windowEndUtcMs = 0;
    m_windowSamplesRemaining = 0;
    m_windowObservedSamples = 0;
    m_windowSquaredSum = m_windowCompensation = m_secondBaseline = 0;
    m_windowCovered = false;
    m_windowValid = true;
    m_maximumSampleValue = std::numeric_limits<float>::quiet_NaN();
}

void Leq::updateSampleMaximum()
{
    if (m_validSeconds < m_integration.size())
        return;
    const auto mean = m_integration.value() / m_integration.size();
    if (!std::isfinite(mean) || mean < 0)
        return;
    const auto value = static_cast<float>(10.0 * std::log10(mean));
    if (std::isnan(m_maximumSampleValue) || value > m_maximumSampleValue)
        m_maximumSampleValue = value;
}

float Leq::maximumSampleValue() const
{
    return m_maximumSampleValue;
}

Leq::LiveValue Leq::liveValue(const QString &time) const
{
    LiveValue result;
    const auto it = std::find_if(m_timeMap.begin(), m_timeMap.end(), [&time](const auto &entry) {
        return entry.second == time;
    });
    if (it == m_timeMap.end() || m_sampleRate == 0) {
        qWarning() << "Unsupported live Leq time or sample rate:" << time << m_sampleRate;
        return result;
    }
    const auto partial = m_secondEnergy.result();
    if (partial.invalidSampleCount != 0)
        return result;
    if (m_validSeconds >= it->first) {
        result.db = sampleValue(time);
        result.seconds = it->first;
        result.complete = true;
        return result;
    }
    const auto seconds = std::min(m_validSeconds, it->first);
    result.seconds = seconds + double(m_secondSamples) / m_sampleRate;
    if (result.seconds > 0) {
        const auto energy = m_integration.lastValue(seconds) +
                            partial.sumSquaredFullScale / m_sampleRate;
        result.db = 10.0 * std::log10(energy / result.seconds);
    }
    return result;
}

void Leq::beginBlock(qint64 utcStartMs, const QTimeZone &zone)
{
    if (utcStartMs <= 0 || !zone.isValid() || m_sampleRate == 0) {
        qWarning() << "Live Leq preview needs a valid clock, time zone and sample rate.";
        m_clockUtcMs = 0;
        return;
    }
    const auto expected = m_clockUtcMs + qint64(m_clockSamples * 1000 / m_sampleRate);
    if (m_clockUtcMs && m_clockZone == zone && std::abs(utcStartMs - expected) <= 1000)
        return;
    if (m_clockUtcMs)
        qWarning() << "Live Leq preview restarted after a clock or time-zone discontinuity.";
    m_timelinePartial = m_secondSamples != 0;
    m_clockUtcMs = utcStartMs;
    m_clockSamples = 0;
    m_clockZone = zone;
    m_windowStartUtcMs = clockWindowStartUtcMs(utcStartMs, zone, 30);
    m_windowEndUtcMs = m_windowStartUtcMs + 1800000;
    m_windowSamplesRemaining = (quint64(m_windowEndUtcMs - utcStartMs) * m_sampleRate + 999) / 1000;
    m_windowObservedSamples = 0;
    m_windowSquaredSum = m_windowCompensation = 0;
    m_secondBaseline = m_secondEnergy.result().sumSquaredFullScale;
    m_windowCovered = utcStartMs == m_windowStartUtcMs;
    m_windowValid = true;
}

Leq::LiveValue Leq::livePreview(const QString &time) const
{
    auto result = liveValue(time);
    if (!m_clockUtcMs || !m_windowValid || !m_clockSamples)
        return result;
    const auto partial = m_secondEnergy.result();
    if (partial.invalidSampleCount)
        return result;
    result.windowStartUtcMs = m_windowStartUtcMs;
    result.windowEndUtcMs = m_windowEndUtcMs;
    result.sampleUtcMs = m_clockUtcMs + qint64(m_clockSamples * 1000 / m_sampleRate);
    result.windowCovered = m_windowCovered;
    const auto energySeconds = std::max(0.0, m_windowSquaredSum +
        partial.sumSquaredFullScale - m_secondBaseline) / m_sampleRate;
    result.windowSeconds = double(m_windowObservedSamples) / m_sampleRate;
    if (result.windowSeconds > 0)
        result.windowDb = 10.0 * std::log10(energySeconds / result.windowSeconds);
    result.minimumEndDb = 10.0 * std::log10(energySeconds / 1800);
    const auto recent = liveValue("  1 min");
    if (!std::isnan(recent.db)) {
        const auto remaining = double(m_windowSamplesRemaining) / m_sampleRate;
        result.projectedEndDb = 10.0 * std::log10(
            (energySeconds + std::pow(10.0, recent.db / 10.0) * remaining) / 1800);
    }
    return result;
}

Leq::LiveValue Leq::liveWindow(unsigned int minutes) const
{
    LiveValue result;
    if (!m_clockUtcMs || !m_windowValid || !m_clockSamples || minutes == 0)
        return result;
    const auto partial = m_secondEnergy.result();
    if (partial.invalidSampleCount)
        return result;

    const auto windowMs = qint64(minutes) * 60000;
    const auto sampleUtcMs = m_clockUtcMs + qint64(m_clockSamples * 1000 / m_sampleRate);
    const auto windowStart = clockWindowStartUtcMs(sampleUtcMs, m_clockZone, minutes);

    // Sum the completed one-second intervals that fall inside the clock-aligned window,
    // then add the partial second that is still accumulating.
    double energySeconds = 0;
    double observedSeconds = 0;
    bool continuous = true;
    qint64 expectedStart = windowStart;
    for (const auto &interval : m_timeline) {
        const auto intervalEnd = interval.utcStartMs + 1000;
        if (intervalEnd <= windowStart || interval.utcStartMs >= sampleUtcMs)
            continue;
        if (interval.utcStartMs != expectedStart)
            continuous = false;
        expectedStart = intervalEnd;
        if (interval.invalidSampleCount != 0) {
            continuous = false;
            continue;
        }
        const auto seconds = double(intervalEnd - interval.utcStartMs) / 1000.0;
        energySeconds += interval.sumSquaredFullScale / m_sampleRate * seconds;
        observedSeconds += seconds;
    }
    const auto partialSeconds = double(m_secondSamples) / m_sampleRate;
    if (partialSeconds > 0) {
        energySeconds += partial.sumSquaredFullScale / m_sampleRate;
        observedSeconds += partialSeconds;
    }

    result.windowStartUtcMs = windowStart;
    result.windowEndUtcMs = windowStart + windowMs;
    result.sampleUtcMs = sampleUtcMs;
    result.windowSeconds = observedSeconds;
    // Covered means the window was observed from its very start, so the elapsed time
    // equals the observed time. A gap inside the window also breaks coverage.
    result.windowCovered = continuous && !m_timeline.empty() &&
        windowStart >= m_timeline.front().utcStartMs;
    if (observedSeconds > 0)
        result.windowDb = 10.0 * std::log10(energySeconds / observedSeconds);
    const auto windowSeconds = double(minutes) * 60.0;
    result.minimumEndDb = 10.0 * std::log10(energySeconds / windowSeconds);
    const auto recent = liveValue("  1 min");
    if (!std::isnan(recent.db)) {
        const auto remaining = std::max(0.0, double(result.windowEndUtcMs - sampleUtcMs) / 1000.0);
        result.projectedEndDb = 10.0 * std::log10(
            (energySeconds + std::pow(10.0, recent.db / 10.0) * remaining) / windowSeconds);
    }
    return result;
}

float Leq::sampleValue(const QString &time) const
{
    const auto it = std::find_if(m_timeMap.begin(), m_timeMap.end(), [&time](const auto &entry) {
        return entry.second == time;
    });
    if (it == m_timeMap.end()) {
        qWarning() << "Unsupported Leq integration time:" << time;
        return std::numeric_limits<float>::quiet_NaN();
    }
    if (m_completeSeconds < it->first || m_validSeconds < it->first)
        return std::numeric_limits<float>::quiet_NaN();
    return 10.0 * std::log10(m_integration.lastValue(it->first) / it->first);
}

QVariant Leq::availableTimes()
{
    QStringList typeList;
    for (const auto &type : m_timeMap) {
        typeList << type.second;
    }
    typeList.sort();
    return typeList;
}

QString Leq::timeName() const
{
    return m_timeMap.at(m_integration.size());
}

void Leq::setTime(const QString &time)
{
    auto it = std::find_if(m_timeMap.begin(), m_timeMap.end(), [time](const auto & el) {
        return el.second == time;
    });

    if (it != m_timeMap.end()) {
        m_integration.setSize(it->first);
        reset();
    }
}

float Leq::value() const
{
    return 10.f * std::log10(m_integration.value() / m_integration.size());
}

const std::map<std::size_t, QString> Leq::m_timeMap = [] {
    std::map<std::size_t, QString> times;
    for (const auto minutes : supportedWindowMinutes)
        times.emplace(minutes * 60, QStringLiteral("%1 min").arg(int(minutes), 3));
    return times;
}();

} // namespace math
