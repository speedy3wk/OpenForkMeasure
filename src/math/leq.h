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
#include "peakinterpolator.h"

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
        //! Recording time a History cursor selected the window value at; NaN otherwise.
        double atSeconds = std::numeric_limits<double>::quiet_NaN();

        Budget budget(double limitDb) const;
    };

    //! Running values after a closed timeline interval, in dB re full scale,
    //! read from the same state as the live statistics.
    struct Running {
        //! End of the interval, in samples since the reset.
        quint64 endSample = 0;
        //! Current 30 min clock window; kept for display even with invalid samples.
        double clockDb = std::numeric_limits<double>::quiet_NaN();
        quint64 clockFirstSample = 0;
        //! Total since the start or last statistics reset; NaN with invalid input.
        double totalDb = std::numeric_limits<double>::quiet_NaN();
        double totalSeconds = 0;
        //! Interpolated peak of this interval.
        double peakDb = std::numeric_limits<double>::quiet_NaN();
        //! Filled by the owner of the meters, in squared full scale.
        double slowMaximumSquared = std::numeric_limits<double>::quiet_NaN();
        double fastMaximumSquared = std::numeric_limits<double>::quiet_NaN();
        //! Occupational doses since the start or last statistics reset; filled with
        //! the total, so valid exactly when totalDb is.
        math::DosePercents dosePercent{};
    };

    //! A level statistic since the last reset, in dB re full scale.
    struct Statistic {
        double db = std::numeric_limits<double>::quiet_NaN();
        double seconds = 0;
        //! Based on complete windows; false for a total or a window that is still open.
        bool complete = false;
        //! False when invalid input contributed; the value is still reported.
        bool valid = true;
    };

    Leq();

    void addOneSecondValue(const float value);
    // Alternative to snapshot input: complete sample-aligned seconds, with full window coverage required.
    //! Returns true when the sample closed a timeline interval.
    bool addSample(float value);
    void setSampleRate(unsigned int sampleRate);
    void reset();
    float sampleValue(const QString &time) const;
    float maximumSampleValue() const;

    // Sample input only: energy, sampled and interpolated peak of all samples
    // since the last reset, the same statistics the recorder reports.
    Statistic total() const;
    Statistic sampledPeak() const;
    Statistic interpolatedPeak() const;
    //! Highest full rolling window of the given time since the last reset.
    Statistic rollingMaximum(const QString &time) const;
    //! Highest clock-aligned window; complete windows take precedence.
    Statistic windowMaximum(unsigned int minutes) const;
    //! Restarts totals and maxima, keeping the running windows.
    void resetStatistics();
    //! Adds the A-weighted Slow level (dB SPL) held for the given time to the
    //! occupational doses of this Leq's statistics.
    void addDoseLevel(double levelDb, double seconds) { m_dose.add(levelDb, seconds); }

    //! Window level at its end if the recent level continues for the remaining time.
    static double projectedWindowDb(double energySeconds, double recentDb, double remainingSeconds,
                                    double windowSeconds)
    {
        return 10.0 * std::log10((energySeconds + std::pow(10.0, recentDb / 10.0) * remainingSeconds) /
                                 windowSeconds);
    }
    static double exposureLevel(double leqDb, double seconds)
    {
        return leqDb + 10.0 * std::log10(seconds);
    }
    static double normalizedExposureLevel(double leqDb, double seconds, double referenceSeconds)
    {
        return leqDb + 10.0 * (std::log10(seconds) - std::log10(referenceSeconds));
    }
    //! Exposure level normalised to the 8-hour working day (28800 s).
    static double lex8h(double leqDb, double seconds)
    {
        return normalizedExposureLevel(leqDb, seconds, 28800.0);
    }
    LiveValue liveValue(const QString &time) const;
    void beginBlock(qint64 utcStartMs, const QTimeZone &zone);
    LiveValue livePreview(const QString &time) const;
    //! Clock-aligned window of a supported length, aggregated by the same
    //! math::ClockWindow as the recording's profile levels.
    LiveValue liveWindow(unsigned int minutes) const;
    // The live timeline uses the same interval the recording archive stores, so
    // both describe a measurement the same way. Intervals end at every local
    // minute, so no interval crosses a window boundary.
    const std::deque<math::EnergyInterval> &sampleTimeline() const { return m_timeline; }
    //! One entry per sampleTimeline() interval.
    const std::deque<Running> &runningTimeline() const { return m_running; }
    //! Running meter maxima at the end of the latest closed interval.
    void setRunningMaxima(double slowSquared, double fastSquared)
    {
        if (!m_running.empty()) {
            m_running.back().slowMaximumSquared = slowSquared;
            m_running.back().fastMaximumSquared = fastSquared;
        }
    }

    static QStringList availableTimes();
    //! Meter time naming the Leq since the start or last reset instead of a rolling window.
    static QString totalTimeName() { return QStringLiteral("since start"); }
    static QString windowTimeName(unsigned int minutes) { return QStringLiteral("%1 min").arg(int(minutes), 3); }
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
    math::EnergyAccumulator m_secondEnergy;
    unsigned int m_secondSamples = 0;
    std::size_t m_completeSeconds = 0;
    std::size_t m_validSeconds = 0;
    qint64 m_clockUtcMs = 0;
    quint64 m_clockSamples = 0;
    QTimeZone m_clockZone;
    math::EnergyAccumulator m_intervalEnergy;
    qint64 m_intervalUtcStartMs = 0;
    quint64 m_intervalEndClockSample = 0;
    std::optional<math::EnergyInterval> m_previousInterval;
    std::array<math::ClockWindow, supportedWindowMinutes.size()> m_windows;
    float m_maximumSampleValue = std::numeric_limits<float>::quiet_NaN();
    math::EnergyAccumulator m_totalEnergy;
    math::DoseBank m_dose;
    PeakInterpolator m_peakInterpolator;
    double m_interpolatedPeak = 0.0;
    double m_intervalInterpolatedPeak = 0.0;
    std::array<float, supportedWindowMinutes.size()> m_rollingMaxima;
    std::array<double, supportedWindowMinutes.size()> m_windowMaximaComplete;
    std::array<double, supportedWindowMinutes.size()> m_windowMaximaObserved;
    std::deque<math::EnergyInterval> m_timeline;
    std::deque<Running> m_running;

    void updateSampleMaximum();
    void recordWindowMaximum(std::size_t index, const math::ClockWindow &window);
    static std::size_t windowIndex(unsigned int minutes);
    void startInterval();
    math::EnergyInterval openInterval() const;
    void closeInterval();
    Running running(const math::EnergyInterval &interval) const;
    static void addToWindow(math::ClockWindow &window, const math::EnergyInterval &interval,
                            const QTimeZone &zone, bool timingBad, unsigned int sampleRate);
    static const std::map<std::size_t, QString> m_timeMap;
};

} // namespace math

#endif // MATH_LEQ_H
