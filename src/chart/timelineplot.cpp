/**
 *  OSM
 *  Copyright (C) 2026  OpenForkMeasure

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
#include "timelineplot.h"
#include "abstract/source.h"
#include "common/settings.h"
#include "math/calibration.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <iterator>
#include <vector>

namespace Chart {

namespace {

// Axis::autoLabels spreads ticks over the configured limits, which stay wide so
// the timeline can be panned; the labels must follow the visible range instead.
std::vector<float> visibleLabels(float min, float max, std::initializer_list<double> steps)
{
    std::vector<float> labels;
    const double span = double(max) - double(min);
    if (!std::isfinite(span) || span <= 0)
        return labels;
    double step = *std::prev(steps.end());
    for (const auto candidate : steps) {
        if (span / candidate <= 6) {
            step = candidate;
            break;
        }
    }
    while (span / step > 6)
        step *= 2;
    for (double value = std::ceil(double(min) / step) * step; value <= double(max) + step * 1e-6;
         value += step)
        labels.push_back(float(value));
    return labels;
}

void updateTimeLabels(Axis &axis)
{
    axis.setLabels(visibleLabels(axis.min(), axis.max(),
                                 {1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 900, 1800, 3600,
                                  7200, 10800, 21600, 43200, 86400}));
}

void updateLevelLabels(Axis &axis)
{
    axis.setLabels(visibleLabels(axis.min(), axis.max(), {1, 2, 5, 10, 20, 50}));
}

} // namespace

TimelinePlot::TimelinePlot(Settings *settings, QQuickItem *parent) : XYPlot(settings, parent)
{
    m_x.configure(AxisType::Linear, 0.f, 1.e9f, 6);
    m_x.setMax(1.f);
    m_x.setReset(0.f, 1.f);
    m_x.setUnit(QStringLiteral("s"));
    m_x.setTimeLabels(true);
    m_y.configure(AxisType::Linear, -200.f, 300.f, 6);
    m_y.setMin(40.f);
    m_y.setMax(100.f);
    m_y.setReset(40.f, 100.f);
    m_y.setUnit(QStringLiteral("dB"));
    connect(&m_x, &Axis::minChanged, this, [this] { updateTimeLabels(m_x); });
    connect(&m_x, &Axis::maxChanged, this, [this] { updateTimeLabels(m_x); });
    connect(&m_y, &Axis::minChanged, this, [this] { updateLevelLabels(m_y); });
    connect(&m_y, &Axis::maxChanged, this, [this] { updateLevelLabels(m_y); });
    updateTimeLabels(m_x);
    updateLevelLabels(m_y);
    connect(this, &Plot::selectedChanged, this, &TimelinePlot::updateAxes);
}

void TimelinePlot::setAutoRange(bool enabled)
{
    if (m_autoRange == enabled)
        return;
    m_autoRange = enabled;
    emit autoRangeChanged(enabled);
    updateAxes();
}

void TimelinePlot::setAutoScale(bool enabled)
{
    if (m_autoScale == enabled)
        return;
    m_autoScale = enabled;
    emit autoScaleChanged(enabled);
    updateAxes();
}

void TimelinePlot::setShowA(bool enabled)
{
    if (m_showA == enabled)
        return;
    m_showA = enabled;
    emit curvesChanged();
    updateAxes();
    update();
}

void TimelinePlot::setShowC(bool enabled)
{
    if (m_showC == enabled)
        return;
    m_showC = enabled;
    emit curvesChanged();
    updateAxes();
    update();
}

void TimelinePlot::setViewport(double fromSeconds, double toSeconds)
{
    if (!std::isfinite(fromSeconds) || !std::isfinite(toSeconds) || fromSeconds < 0 ||
        toSeconds <= fromSeconds) {
        qWarning() << "Invalid timeline viewport:" << fromSeconds << toSeconds;
        return;
    }
    setAutoRange(false);
    // Expand before moving either edge so disjoint ranges remain valid.
    m_x.setMax(float(std::max(double(m_x.max()), toSeconds)));
    m_x.setMin(float(fromSeconds));
    m_x.setMax(float(toSeconds));
}

double TimelinePlot::limitDb() const noexcept
{
    return m_limitDb;
}

void TimelinePlot::setLimitDb(double limit)
{
    if (m_limitDb == limit || (std::isnan(m_limitDb) && std::isnan(limit)))
        return;
    m_limitDb = limit;
    updateAxes();
    emit limitDbChanged(limit);
    update();
}

double TimelinePlot::correctionADb() const noexcept
{
    return m_correctionADb;
}

void TimelinePlot::setCorrectionADb(double correction)
{
    if (m_correctionADb == correction)
        return;
    m_correctionADb = correction;
    updateAxes();
    emit correctionChanged();
    update();
}

double TimelinePlot::correctionCDb() const noexcept
{
    return m_correctionCDb;
}

void TimelinePlot::setCorrectionCDb(double correction)
{
    if (m_correctionCDb == correction)
        return;
    m_correctionCDb = correction;
    updateAxes();
    emit correctionChanged();
    update();
}

QString TimelinePlot::unavailableReason() const
{
    return m_unavailableReason;
}

QVector<TimelinePoint> TimelinePlot::timelinePoints(const Abstract::Source *source) const
{
    if (!source)
        return {};

    const auto snapshot = source->timelineSnapshot();
    const auto sampleRate = snapshot->sampleRate;
    if (sampleRate == 0)
        return {};
    const auto &intervals = snapshot->intervals;
    if (intervals.empty())
        return {};

    QVector<TimelinePoint> points;
    points.reserve(qsizetype(intervals.size()));
    quint64 previousEnd = intervals.front().firstSample;
    for (const auto &interval : intervals) {
        TimelinePoint point;
        point.startSeconds = double(interval.firstSample) / sampleRate;
        point.endSeconds =
            double(interval.firstSample + interval.sampleCount) / sampleRate;
        point.gapBefore = (interval.quality & soundlevel::EnergyInterval::GapBefore) != 0 ||
                          interval.firstSample != previousEnd;
        if (interval.sampleCount != 0) {
            const auto level = [&](const soundlevel::WeightedInterval &weighted) {
                if (!weighted.available)
                    return std::numeric_limits<double>::quiet_NaN();
                return 10.0 * std::log10(weighted.sumSquaredFullScale / interval.sampleCount) +
                       math::Calibration::splOffsetDb;
            };
            point.aDb = level(interval.a);
            point.cDb = level(interval.c);
            point.aAvailable = interval.a.available && m_showA && interval.invalidSampleCount == 0;
            point.cAvailable = interval.c.available && m_showC && interval.invalidSampleCount == 0;
        }
        points.append(point);
        previousEnd = interval.firstSample + interval.sampleCount;
    }
    return points;
}

void TimelinePlot::setUnavailableReason(const QString &reason)
{
    if (m_unavailableReason == reason)
        return;
    m_unavailableReason = reason;
    emit unavailableReasonChanged();
}

void TimelinePlot::setSettings(Settings *settings) noexcept
{
    XYPlot::setSettings(settings);
    if (!m_settings)
        return;
    setAutoRange(m_settings->reactValue<TimelinePlot, bool>("autoRange", this,
                   &TimelinePlot::autoRangeChanged, true).toBool());
    setAutoScale(m_settings->reactValue<TimelinePlot, bool>("autoScale", this,
                   &TimelinePlot::autoScaleChanged, true).toBool());
    setShowA(m_settings->value("showA", true).toBool());
    setShowC(m_settings->value("showC", true).toBool());
    connect(this, &TimelinePlot::curvesChanged, m_settings, [this] {
        m_settings->setValue("showA", showA());
        m_settings->setValue("showC", showC());
    });
    setLimitDb(m_settings->reactValue<TimelinePlot, double>("limitDb", this,
                                                            &TimelinePlot::limitDbChanged,
                                                            limitDb()).toDouble());
}

void TimelinePlot::storeSettings() noexcept
{
    XYPlot::storeSettings();
    if (!m_settings)
        return;
    m_settings->setValue("limitDb", limitDb());
    m_settings->setValue("autoRange", autoRange());
    m_settings->setValue("autoScale", autoScale());
    m_settings->setValue("showA", showA());
    m_settings->setValue("showC", showC());
}

void TimelinePlot::connectSource(const Shared::Source &source)
{
    if (source)
        connect(source.get(), &Abstract::Source::readyRead, this, &TimelinePlot::updateAxes,
                Qt::UniqueConnection);
}

void TimelinePlot::updateAxes()
{
    QVector<TimelinePoint> points;
    for (const auto &source : m_seriesesItem.sources())
        if (source->active() && isSelected(source->uuid()))
            points += timelinePoints(source.get());
    double start = std::numeric_limits<double>::infinity();
    double end = -std::numeric_limits<double>::infinity();
    double low = std::numeric_limits<double>::infinity();
    double high = -std::numeric_limits<double>::infinity();
    for (const auto &point : points) {
        start = std::min(start, point.startSeconds);
        end = std::max(end, point.endSeconds);
        if (point.aAvailable && std::isfinite(point.aDb + m_correctionADb)) {
            low = std::min(low, point.aDb + m_correctionADb);
            high = std::max(high, point.aDb + m_correctionADb);
        }
        if (point.cAvailable && std::isfinite(point.cDb + m_correctionCDb)) {
            low = std::min(low, point.cDb + m_correctionCDb);
            high = std::max(high, point.cDb + m_correctionCDb);
        }
    }
    if (!std::isfinite(start) || !std::isfinite(end)) {
        start = 0;
        end = 1;
    } else if (end <= start) {
        end = start + 1;
    }
    if (std::isfinite(m_limitDb)) {
        low = std::min(low, m_limitDb);
        high = std::max(high, m_limitDb);
    }
    if (!std::isfinite(low) || !std::isfinite(high)) {
        low = 40;
        high = 100;
    }
    // Keep a readable span even when the trace is nearly flat.
    if (high - low < 10) {
        const auto middle = (high + low) / 2;
        low = middle - 5;
        high = middle + 5;
    }
    if (m_autoRange) {
        m_x.setMax(float(std::max(double(m_x.max()), end)));
        m_x.setMin(float(start));
        m_x.setMax(float(end));
    }
    if (m_autoScale) {
        m_y.setMax(float(std::max(double(m_y.max()), std::ceil(high + 2))));
        m_y.setMin(float(std::floor(low - 2)));
        m_y.setMax(float(std::ceil(high + 2)));
    }
}

} // namespace Chart
