#ifndef MATH_CLOCKWINDOW_H
#define MATH_CLOCKWINDOW_H

#include <QDateTime>
#include <QTimeZone>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include "energyinterval.h"

namespace math {

constexpr quint32 InvalidProfileQuality = EnergyInterval::GapBefore | EnergyInterval::ClockUncertain |
                                          EnergyInterval::DeviceDiscontinuity;
// utcStartMs is truncated to milliseconds by the host clock mapping, packet shifts
// and interval splits, so adjacent intervals can disagree by more than 1 ms without
// any clock step. Same step tolerance as the CoreAudio and Android UTC clocks.
constexpr long double ClockStepToleranceMs = 5.0L;
// Largest deviation of a window's sample count from its nominal count (1000 ppm, far above device clock drift).
constexpr long double ClockRateToleranceRatio = 0.001L;

inline bool intervalHasUncertainClock(const EnergyInterval &interval, const EnergyInterval *previous,
                                      quint32 sampleRate)
{
    if (!sampleRate || interval.utcStartMs <= 0 || (interval.quality & InvalidProfileQuality))
        return true;
    if (!previous)
        return false;
    const auto previousDurationMs = static_cast<long double>(previous->sampleCount) * 1000 / sampleRate;
    if (previous->sampleCount > std::numeric_limits<quint64>::max() - previous->firstSample ||
        interval.firstSample != previous->firstSample + previous->sampleCount ||
        std::abs(interval.utcStartMs - static_cast<long double>(previous->utcStartMs) -
                 previousDurationMs) > ClockStepToleranceMs)
        return true;
    // UTC has millisecond precision; native host timestamps follow the hardware clock.
    return previous->monotonicStartNs && interval.monotonicStartNs &&
        (interval.monotonicStartNs <= previous->monotonicStartNs ||
         std::abs((static_cast<long double>(interval.monotonicStartNs) - previous->monotonicStartNs) / 1000000 -
                  (static_cast<long double>(interval.utcStartMs) - previous->utcStartMs)) > ClockStepToleranceMs);
}

//! Energy average over one local wall-clock window (for example 10:30-11:00).
//! The live Leq raster and the recording's profile levels both aggregate their
//! windows here, from intervals that never cross a window boundary.
class ClockWindow
{
public:
    explicit ClockWindow(unsigned int minutes = 30) : m_minutes(minutes) {}

    static qint64 startUtcMs(qint64 utcMs, const QTimeZone &zone, unsigned int minutes)
    {
        const auto local = QDateTime::fromMSecsSinceEpoch(utcMs, zone).time();
        const auto minuteOfDay = qint64(local.hour()) * 60 + local.minute();
        return utcMs - (minuteOfDay % qint64(minutes)) * 60000 -
               qint64(local.second()) * 1000 - local.msec();
    }

    //! Frames from utcMs to the next window boundary, at least one.
    static quint64 framesUntilBoundary(qint64 utcMs, quint32 sampleRate, const QTimeZone &zone,
                                       unsigned int minutes, qint64 &millisecondsUntilBoundary)
    {
        millisecondsUntilBoundary = startUtcMs(utcMs, zone, minutes) + qint64(minutes) * 60000 - utcMs;
        const quint64 frames = quint64(millisecondsUntilBoundary) * sampleRate;
        return std::max<quint64>(1, (frames + 999) / 1000);
    }

    unsigned int minutes() const { return m_minutes; }
    qint64 start() const { return m_start; }
    qint64 endUtcMs() const { return m_start ? m_start + qint64(m_minutes) * 60000 : 0; }
    quint64 samples() const { return m_samples; }
    quint64 firstFrame() const { return m_firstFrame; }
    quint64 endFrame() const { return m_endFrame; }
    quint64 invalidSamples() const { return m_invalidSamples; }
    quint64 clippedSamples() const { return m_clippedSamples; }
    quint32 quality() const { return m_quality; }
    bool startsAtBoundary() const { return m_startsAtBoundary; }
    bool continuous() const { return m_continuous; }
    //! Largest interpolated C peak of the window's intervals (full scale); only meaningful when
    //! peakAvailable(), that is when every interval of the window carries one.
    double peakFullScale() const { return m_peakFullScale; }
    bool peakAvailable() const { return m_samples && m_peakAvailable; }
    //! UTC start of the interval that holds the peak, 0 when its timing is uncertain.
    qint64 peakUtcMs() const { return m_peakUtcMs; }
    //! UTC end of the last observed interval, 0 without timing.
    qint64 observedEndUtcMs() const { return m_observedEndUtcMs; }

    //! Whether an interval of the window starting at windowStartUtcMs begins a new window.
    bool startsNew(qint64 windowStartUtcMs) const { return !m_samples || m_start != windowStartUtcMs; }

    void begin(qint64 windowStartUtcMs, const EnergyInterval &first)
    {
        *this = ClockWindow(m_minutes);
        m_start = windowStartUtcMs;
        m_firstFrame = first.firstSample;
        m_startsAtBoundary = first.utcStartMs == windowStartUtcMs;
    }

    //! energy is the curve's sum of squares over the interval's valid samples;
    //! available is false when the interval holds no such energy.
    void add(const EnergyInterval &interval, double energy, bool available, bool timingBad, quint32 sampleRate)
    {
        const long double durationMs = static_cast<long double>(interval.sampleCount) * 1000 / sampleRate;
        m_samples += interval.sampleCount;
        m_endFrame = interval.firstSample + interval.sampleCount;
        m_invalidSamples += interval.invalidSampleCount;
        m_clippedSamples += interval.clippedSampleCount;
        m_quality |= interval.quality;
        if (timingBad)
            m_quality |= EnergyInterval::ClockUncertain;
        m_continuous &= !timingBad;
        m_timed &= !timingBad && m_start > 0 &&
            interval.utcStartMs + durationMs <= m_start + qint64(m_minutes) * 60000 + 1000.0L / sampleRate;
        m_available &= available;
        m_peakAvailable &= interval.c.available && interval.c.interpolatedPeakAvailable;
        if (interval.c.interpolatedPeakAvailable && interval.c.interpolatedPeakFullScale > m_peakFullScale) {
            m_peakFullScale = interval.c.interpolatedPeakFullScale;
            m_peakUtcMs = timingBad ? 0 : interval.utcStartMs;
        }
        if (interval.utcStartMs > 0)
            m_observedEndUtcMs = std::max(m_observedEndUtcMs, interval.utcStartMs + qint64(std::llround(durationMs)));
        const long double value = energy;
        const auto sum = m_energy + value;
        m_compensation += std::abs(m_energy) >= std::abs(value) ?
            (m_energy - sum) + value : (value - sum) + m_energy;
        m_energy = sum;
    }

    //! Valid: correctly timed, every interval inside the window and no invalid samples.
    bool valid() const { return m_samples && m_timed && m_available && !m_invalidSamples; }

    //! Mean square over the valid samples. A window with invalid samples keeps
    //! this value but is not valid; uncertain timing leaves no value.
    double meanSquare() const
    {
        const auto validSamples = m_samples - std::min(m_samples, m_invalidSamples);
        return m_timed && m_available && validSamples ?
            static_cast<double>((m_energy + m_compensation) / validSamples) :
            std::numeric_limits<double>::quiet_NaN();
    }

    //! Level-equivalent mean square of the observed valid energy spread over
    //! the whole window: a certain lower bound of the window level, because
    //! unobserved and invalid samples can only add energy.
    double lowerBoundMeanSquare(quint32 sampleRate) const
    {
        const auto validSamples = m_samples - std::min(m_samples, m_invalidSamples);
        const double observed = meanSquare();
        // Same operation order as the live Leq raster's minimum end level.
        return validSamples ? observed * double(validSamples) / sampleRate / (double(m_minutes) * 60.0) :
            std::numeric_limits<double>::quiet_NaN();
    }

    //! The whole window, observed from its boundary to its end without gaps and valid. A device
    //! clock runs a little off its nominal rate, so the sample count matches the nominal count
    //! only within ClockRateToleranceRatio; the end is judged by the UTC end of the last interval.
    bool complete(quint32 sampleRate) const
    {
        const long double nominal = static_cast<long double>(sampleRate) * m_minutes * 60;
        return valid() && m_startsAtBoundary && m_continuous && m_start > 0 &&
               m_observedEndUtcMs >= endUtcMs() - static_cast<qint64>(ClockStepToleranceMs) &&
               std::abs(static_cast<long double>(m_samples) - nominal) <= nominal * ClockRateToleranceRatio;
    }

private:
    unsigned int m_minutes;
    qint64 m_start = 0;
    long double m_energy = 0;
    long double m_compensation = 0;
    quint64 m_samples = 0;
    quint64 m_firstFrame = 0;
    quint64 m_endFrame = 0;
    quint64 m_invalidSamples = 0;
    quint64 m_clippedSamples = 0;
    qint64 m_observedEndUtcMs = 0;
    double m_peakFullScale = 0;
    qint64 m_peakUtcMs = 0;
    bool m_peakAvailable = true;
    quint32 m_quality = 0;
    bool m_timed = true;
    bool m_available = true;
    bool m_continuous = true;
    bool m_startsAtBoundary = false;
};

} // namespace math

#endif // MATH_CLOCKWINDOW_H
