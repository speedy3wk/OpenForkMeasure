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
#ifndef MATH_LEQ_H
#define MATH_LEQ_H

#include <unordered_map>
#include <QVariant>
#include <QDateTime>
#include <QTimeZone>
#include <limits>
#include <array>
#include <deque>
#include <optional>
#include "math/integration_tree.h"
#include "energyaccumulator.h"
#include "clockwindow.h"
#include "energyinterval.h"

namespace math {

class Leq
{
public:
    struct LiveValue {
        enum Budget { Unknown, Safe, Reduce, Exhausted };
        double db = std::numeric_limits<double>::quiet_NaN();
        double seconds = 0;
        bool complete = false;
        qint64 windowStartUtcMs = 0;
        qint64 windowEndUtcMs = 0;
        qint64 sampleUtcMs = 0;
        double minimumEndDb = std::numeric_limits<double>::quiet_NaN();
        double projectedEndDb = std::numeric_limits<double>::quiet_NaN();
        double windowDb = std::numeric_limits<double>::quiet_NaN();
        double windowSeconds = 0;
        //! Observed from the window boundary without gaps.
        bool windowCovered = false;
        //! No invalid samples and certain timing; invalid windows keep a value.
        bool windowValid = false;
        bool windowComplete = false;

        Budget budget(double limitDb) const;
    };

    Leq();

    void addOneSecondValue(const float value);
    // Alternative to snapshot input: complete sample-aligned seconds, with full window coverage required.
    void addSample(float value);
    void setSampleRate(unsigned int sampleRate);
    void reset();
    float sampleValue(const QString &time) const;
    float maximumSampleValue() const;
    LiveValue liveValue(const QString &time) const;
    void beginBlock(qint64 utcStartMs, const QTimeZone &zone);
    LiveValue livePreview(const QString &time) const;
    //! Clock-aligned window of a supported length, aggregated by the same
    //! soundlevel::ClockWindow as the recording's profile levels.
    LiveValue liveWindow(unsigned int minutes) const;
    // The live timeline uses the same interval the recording archive stores, so
    // both describe a measurement the same way. Intervals end at every local
    // minute, so no interval crosses a window boundary.
    const std::deque<soundlevel::EnergyInterval> &sampleTimeline() const { return m_timeline; }

    static QVariant availableTimes();
    inline static constexpr std::array<unsigned int, 7> supportedWindowMinutes{{1, 5, 10, 15, 30, 60, 120}};
    static constexpr bool supportsWindowMinutes(unsigned int minutes)
    {
        for (const auto candidate : supportedWindowMinutes)
            if (candidate == minutes)
                return true;
        return false;
    }
    QString timeName() const;
    void setTime(const QString &time);

    float value() const;

private:
    integration_tree m_integration;
    unsigned int m_sampleRate = 48000;
    quint64 m_samplePosition = 0;
    soundlevel::EnergyAccumulator m_secondEnergy;
    unsigned int m_secondSamples = 0;
    std::size_t m_completeSeconds = 0;
    std::size_t m_validSeconds = 0;
    qint64 m_clockUtcMs = 0;
    quint64 m_clockSamples = 0;
    QTimeZone m_clockZone;
    soundlevel::EnergyAccumulator m_intervalEnergy;
    qint64 m_intervalUtcStartMs = 0;
    quint64 m_intervalEndClockSample = 0;
    std::optional<soundlevel::EnergyInterval> m_previousInterval;
    std::array<soundlevel::ClockWindow, supportedWindowMinutes.size()> m_windows;
    float m_maximumSampleValue = std::numeric_limits<float>::quiet_NaN();
    std::deque<soundlevel::EnergyInterval> m_timeline;

    void updateSampleMaximum();
    void startInterval();
    soundlevel::EnergyInterval openInterval() const;
    void closeInterval();
    static void addToWindow(soundlevel::ClockWindow &window, const soundlevel::EnergyInterval &interval,
                            const QTimeZone &zone, bool timingBad, unsigned int sampleRate);
    static const std::map<std::size_t, QString> m_timeMap;
};

} // namespace math

#endif // MATH_LEQ_H
