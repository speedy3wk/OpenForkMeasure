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
#include <algorithm>
#include <limits>

namespace math {

Leq::LiveValue::Budget Leq::LiveValue::budget(double limitDb) const
{
    if (std::isnan(minimumEndDb) || !std::isfinite(limitDb))
        return Unknown;
    if (minimumEndDb >= limitDb)
        return Exhausted;
    if (!windowValid || std::isnan(projectedEndDb))
        return Unknown;
    if (projectedEndDb >= limitDb)
        return Reduce;
    return windowCovered ? Safe : Unknown;
}

Leq::Leq() : m_integration((*m_timeMap.rbegin()).first, 13),
    m_secondEnergy(m_sampleRate, math::EnergyAccumulator::referencePressurePa),
    m_intervalEnergy(m_sampleRate, math::EnergyAccumulator::referencePressurePa),
    m_totalEnergy(m_sampleRate, math::EnergyAccumulator::referencePressurePa)
{
    for (std::size_t i = 0; i < m_windows.size(); ++i)
        m_windows[i] = math::ClockWindow(supportedWindowMinutes[i]);
    resetStatistics();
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

bool Leq::addSample(float value)
{
    if (m_sampleRate == 0)
        return false;
    bool closed = false;
    ++m_samplePosition;
    m_secondEnergy.addSamples(&value, 1);
    m_totalEnergy.addSamples(&value, 1);
    m_peakInterpolator.add(value, m_intervalInterpolatedPeak);
    if (m_clockUtcMs) {
        m_intervalEnergy.addSamples(&value, 1);
        if (++m_clockSamples == m_intervalEndClockSample) {
            closeInterval();
            startInterval();
            closed = true;
        }
    }
    if (++m_secondSamples < m_sampleRate)
        return closed;

    const auto energy = m_secondEnergy.result();
    m_integration.add_value(energy.valid ? energy.sumSquaredFullScale / m_sampleRate : 0.0);
    m_completeSeconds = std::min(m_completeSeconds + 1, m_integration.size());
    m_validSeconds = energy.valid ? std::min(m_validSeconds + 1, m_integration.size()) : 0;
    updateSampleMaximum();
    m_secondSamples = 0;
    m_secondEnergy.reset();
    return closed;
}

void Leq::startInterval()
{
    m_interpolatedPeak = std::max(m_interpolatedPeak, m_intervalInterpolatedPeak);
    m_intervalInterpolatedPeak = 0.0;
    m_intervalEnergy.reset();
    m_intervalUtcStartMs = m_clockUtcMs + qint64(m_clockSamples * 1000 / m_sampleRate);
    // Intervals last one second from the clock start and also end at every local
    // minute, so no interval crosses a clock window; the boundary frame is the
    // one the recording uses to split its intervals.
    const auto nextSecond = (m_clockSamples / m_sampleRate + 1) * m_sampleRate;
    const auto nextMinute = math::ClockWindow::startUtcMs(m_intervalUtcStartMs, m_clockZone, 1) + 60000;
    const auto minuteSample = (quint64(nextMinute - m_clockUtcMs) * m_sampleRate + 999) / 1000;
    m_intervalEndClockSample = std::max(m_clockSamples + 1, std::min(nextSecond, minuteSample));
}

math::EnergyInterval Leq::openInterval() const
{
    const auto energy = m_intervalEnergy.result();
    math::EnergyInterval interval;
    interval.firstSample = m_samplePosition - energy.sampleCount;
    interval.utcStartMs = m_intervalUtcStartMs;
    interval.sampleCount = energy.sampleCount;
    interval.invalidSampleCount = energy.invalidSampleCount;
    interval.clippedSampleCount = energy.clippedSampleCount;
    interval.sumSquaredFullScale = energy.sumSquaredFullScale;
    interval.peakFullScale = energy.peakFullScale;
    return interval;
}

void Leq::addToWindow(math::ClockWindow &window, const math::EnergyInterval &interval,
                      const QTimeZone &zone, bool timingBad, unsigned int sampleRate)
{
    const auto start = math::ClockWindow::startUtcMs(interval.utcStartMs, zone, window.minutes());
    if (window.startsNew(start))
        window.begin(start, interval);
    window.add(interval, interval.sumSquaredFullScale, std::isfinite(interval.sumSquaredFullScale),
               timingBad, sampleRate);
}

void Leq::closeInterval()
{
    auto interval = openInterval();
    if (!interval.sampleCount)
        return;
    const auto *previous = m_previousInterval ? &*m_previousInterval : nullptr;
    const bool timingBad = math::intervalHasUncertainClock(interval, previous, m_sampleRate);
    for (std::size_t i = 0; i < m_windows.size(); ++i) {
        auto &window = m_windows[i];
        if (window.startsNew(math::ClockWindow::startUtcMs(interval.utcStartMs, m_clockZone, window.minutes())))
            recordWindowMaximum(i, window);
        addToWindow(window, interval, m_clockZone, timingBad, m_sampleRate);
    }
    m_previousInterval = interval;
    if (timingBad && previous)
        interval.quality |= math::EnergyInterval::GapBefore;
    m_timeline.push_back(interval);
    m_running.push_back(running(interval));
    const auto end = [this](const math::EnergyInterval &value) {
        return value.utcStartMs + qint64(value.sampleCount * 1000 / m_sampleRate);
    };
    while (m_timeline.size() > 1 && (m_timeline.size() > 4096 ||
           end(m_timeline.back()) - m_timeline.front().utcStartMs > 1800000)) {
        m_timeline.pop_front();
        m_running.pop_front();
    }
}

Leq::Running Leq::running(const math::EnergyInterval &interval) const
{
    Running result;
    result.endSample = interval.firstSample + interval.sampleCount;
    const auto &clock = m_windows[windowIndex(30)];
    if (clock.samples()) {
        result.clockDb = 10.0 * std::log10(clock.meanSquare());
        result.clockFirstSample = clock.firstFrame();
    }
    const auto statistic = total();
    if (statistic.valid) {
        result.totalDb = statistic.db;
        result.totalSeconds = statistic.seconds;
        result.dosePercent = m_dose.percents();
    }
    if (interval.invalidSampleCount < interval.sampleCount)
        result.peakDb = 20.0 * std::log10(m_intervalInterpolatedPeak);
    return result;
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
    m_secondEnergy = math::EnergyAccumulator(
        sampleRate, math::EnergyAccumulator::referencePressurePa);
    m_intervalEnergy = math::EnergyAccumulator(
        sampleRate, math::EnergyAccumulator::referencePressurePa);
    m_totalEnergy = math::EnergyAccumulator(
        sampleRate, math::EnergyAccumulator::referencePressurePa);
    reset();
}

void Leq::reset()
{
    m_timeline.clear();
    m_running.clear();
    m_integration.reset();
    m_secondEnergy.reset();
    m_secondSamples = 0;
    m_samplePosition = 0;
    m_completeSeconds = 0;
    m_validSeconds = 0;
    m_clockUtcMs = 0;
    m_clockSamples = 0;
    m_intervalEnergy.reset();
    m_intervalUtcStartMs = 0;
    m_intervalEndClockSample = 0;
    m_previousInterval.reset();
    for (std::size_t i = 0; i < m_windows.size(); ++i)
        m_windows[i] = math::ClockWindow(supportedWindowMinutes[i]);
    resetStatistics();
}

void Leq::resetStatistics()
{
    m_maximumSampleValue = std::numeric_limits<float>::quiet_NaN();
    m_totalEnergy.reset();
    m_dose.reset();
    m_peakInterpolator.reset();
    m_interpolatedPeak = 0.0;
    m_intervalInterpolatedPeak = 0.0;
    m_rollingMaxima.fill(std::numeric_limits<float>::quiet_NaN());
    m_windowMaximaComplete.fill(std::numeric_limits<double>::quiet_NaN());
    m_windowMaximaObserved.fill(std::numeric_limits<double>::quiet_NaN());
}

std::size_t Leq::windowIndex(unsigned int minutes)
{
    return std::size_t(std::find(supportedWindowMinutes.begin(), supportedWindowMinutes.end(), minutes) -
                       supportedWindowMinutes.begin());
}

void Leq::recordWindowMaximum(std::size_t index, const math::ClockWindow &window)
{
    if (!window.samples() || !window.valid())
        return;
    const auto db = 10.0 * std::log10(window.meanSquare());
    auto &maximum = window.complete(m_sampleRate) ? m_windowMaximaComplete[index] : m_windowMaximaObserved[index];
    if (std::isnan(maximum) || db > maximum)
        maximum = db;
}

Leq::Statistic Leq::total() const
{
    Statistic result;
    const auto energy = m_totalEnergy.result();
    if (!energy.sampleCount || m_sampleRate == 0)
        return result;
    result.seconds = double(energy.sampleCount) / m_sampleRate;
    result.valid = energy.invalidSampleCount == 0;
    const auto finite = energy.sampleCount - energy.invalidSampleCount;
    if (finite)
        result.db = 10.0 * std::log10(energy.sumSquaredFullScale / double(finite));
    return result;
}

Leq::Statistic Leq::sampledPeak() const
{
    auto result = total();
    const auto energy = m_totalEnergy.result();
    result.db = energy.sampleCount > energy.invalidSampleCount ?
        20.0 * std::log10(energy.peakFullScale) : std::numeric_limits<double>::quiet_NaN();
    return result;
}

Leq::Statistic Leq::interpolatedPeak() const
{
    auto result = sampledPeak();
    if (!std::isnan(result.db))
        result.db = 20.0 * std::log10(std::max(m_interpolatedPeak, m_intervalInterpolatedPeak));
    return result;
}

Leq::Statistic Leq::rollingMaximum(const QString &time) const
{
    Statistic result;
    const auto it = std::find_if(m_timeMap.begin(), m_timeMap.end(), [&time](const auto &entry) {
        return entry.second == time;
    });
    if (it == m_timeMap.end() || it->first > m_integration.size())
        return result;
    const auto index = windowIndex(unsigned(it->first / 60));
    result.db = m_rollingMaxima[index];
    result.seconds = double(std::min(m_validSeconds, it->first));
    result.complete = !std::isnan(result.db);
    if (!result.complete && m_validSeconds < it->first) {
        // Before the first full window the level so far is shown, marked as not complete.
        const auto observed = liveValue(time);
        if (!std::isnan(observed.db)) {
            result.db = observed.db;
            result.seconds = observed.seconds;
        }
    }
    return result;
}

Leq::Statistic Leq::windowMaximum(unsigned int minutes) const
{
    Statistic result;
    const auto index = windowIndex(minutes);
    if (index >= supportedWindowMinutes.size())
        return result;
    // A partial window counts as well: its level over the observed time is shown when it is the
    // highest, marked as not complete.
    result.db = m_windowMaximaObserved[index];
    const auto current = liveWindow(minutes);
    if (current.windowValid && !std::isnan(current.windowDb) && !current.windowComplete &&
        (std::isnan(result.db) || current.windowDb > result.db))
        result.db = current.windowDb;
    const auto complete = m_windowMaximaComplete[index];
    if (!std::isnan(complete) && (std::isnan(result.db) || complete >= result.db)) {
        result.db = complete;
        result.complete = true;
        return result;
    }
    result.seconds = current.windowSeconds;
    return result;
}

void Leq::updateSampleMaximum()
{
    for (std::size_t i = 0; i < supportedWindowMinutes.size(); ++i) {
        const std::size_t seconds = supportedWindowMinutes[i] * 60;
        if (seconds > m_integration.size() || m_validSeconds < seconds || m_completeSeconds < seconds)
            continue;
        const float value = 10.0 * std::log10(m_integration.lastValue(seconds) / seconds);
        if (std::isnan(m_rollingMaxima[i]) || value > m_rollingMaxima[i])
            m_rollingMaxima[i] = value;
    }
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
        closeInterval();
        m_intervalEnergy.reset();
        m_clockUtcMs = 0;
        return;
    }
    const auto expected = m_clockUtcMs + qint64(m_clockSamples * 1000 / m_sampleRate);
    if (m_clockUtcMs && m_clockZone == zone && std::abs(utcStartMs - expected) <= 1000)
        return;
    if (m_clockUtcMs)
        qWarning() << "Live Leq preview restarted after a clock or time-zone discontinuity.";
    closeInterval();
    m_clockUtcMs = utcStartMs;
    m_clockSamples = 0;
    m_clockZone = zone;
    startInterval();
}

Leq::LiveValue Leq::livePreview(const QString &time) const
{
    auto result = liveValue(time);
    const auto window = liveWindow(30);
    result.windowStartUtcMs = window.windowStartUtcMs;
    result.windowEndUtcMs = window.windowEndUtcMs;
    result.sampleUtcMs = window.sampleUtcMs;
    result.minimumEndDb = window.minimumEndDb;
    result.projectedEndDb = window.projectedEndDb;
    result.windowDb = window.windowDb;
    result.windowSeconds = window.windowSeconds;
    result.windowCovered = window.windowCovered;
    result.windowValid = window.windowValid;
    result.windowComplete = window.windowComplete;
    return result;
}

Leq::LiveValue Leq::liveWindow(unsigned int minutes) const
{
    LiveValue result;
    const auto index = std::find(supportedWindowMinutes.begin(), supportedWindowMinutes.end(), minutes);
    if (!m_clockUtcMs || m_sampleRate == 0 || index == supportedWindowMinutes.end())
        return result;

    auto window = m_windows[std::size_t(index - supportedWindowMinutes.begin())];
    const auto open = openInterval();
    if (open.sampleCount) {
        const auto *previous = m_previousInterval ? &*m_previousInterval : nullptr;
        addToWindow(window, open, m_clockZone,
                    math::intervalHasUncertainClock(open, previous, m_sampleRate), m_sampleRate);
    }
    const auto sampleUtcMs = m_clockUtcMs + qint64(m_clockSamples * 1000 / m_sampleRate);
    result.sampleUtcMs = sampleUtcMs;
    const auto currentStart = math::ClockWindow::startUtcMs(sampleUtcMs, m_clockZone, minutes);
    if (window.start() != currentStart || !window.samples()) {
        // The current window has no samples yet.
        result.windowStartUtcMs = currentStart;
        result.windowEndUtcMs = currentStart + qint64(minutes) * 60000;
        return result;
    }

    result.windowStartUtcMs = window.start();
    result.windowEndUtcMs = window.endUtcMs();
    result.windowSeconds = double(window.samples()) / m_sampleRate;
    result.windowCovered = window.startsAtBoundary() && window.continuous();
    result.windowValid = window.valid();
    result.windowComplete = window.complete(m_sampleRate);
    const auto meanSquare = window.meanSquare();
    result.windowDb = 10.0 * std::log10(meanSquare);
    const auto validSamples = window.samples() - std::min(window.samples(), window.invalidSamples());
    const auto energySeconds = meanSquare * double(validSamples) / m_sampleRate;
    const auto windowSeconds = double(minutes) * 60.0;
    result.minimumEndDb = 10.0 * std::log10(window.lowerBoundMeanSquare(m_sampleRate));
    const auto recent = liveValue("  1 min");
    if (!std::isnan(recent.db)) {
        const auto remaining = std::max(0.0, double(result.windowEndUtcMs - sampleUtcMs) / 1000.0);
        result.projectedEndDb = projectedWindowDb(energySeconds, recent.db, remaining, windowSeconds);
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

QStringList Leq::availableTimes()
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
        times.emplace(minutes * 60, windowTimeName(minutes));
    return times;
}();

} // namespace math
