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
#include "common/settings.h"

#include <QVariantMap>
#include <algorithm>
#include <cmath>

namespace Chart {

TimelinePlot::TimelinePlot(Settings *settings, QQuickItem *parent) : XYPlot(settings, parent)
{
    m_x.setType(AxisType::Linear);
    m_x.setUnit(QStringLiteral("s"));
    m_y.setType(AxisType::Linear);
    m_y.setUnit(QStringLiteral("dB"));
    m_y.setReset(40.f, 100.f);
    updateAxes();
}

double TimelinePlot::limitDb() const noexcept
{
    return m_limitDb;
}

void TimelinePlot::setLimitDb(double limit)
{
    if (m_limitDb == limit)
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
    emit correctionChanged();
    update();
}

QString TimelinePlot::unavailableReason() const
{
    return m_unavailableReason;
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
}

void TimelinePlot::updateAxes()
{
    double end = 1;
    double low = std::numeric_limits<double>::infinity();
    double high = -std::numeric_limits<double>::infinity();
    // The source owns the timeline; the plot only derives its axes from it.
    for (const auto &source : m_seriesesItem.sources()) {
        const auto &timeline = source->sampleTimeline();
        if (timeline.empty())
            continue;
        const auto start = timeline.front().utcStartMs;
        for (const auto &interval : timeline) {
            end = std::max(end, double(interval.utcStartMs + 1000 - start) / 1000.0);
            if (interval.invalidSampleCount != 0)
                continue;
            const auto aDb = 10.0 * std::log10(interval.sumSquaredFullScale / interval.sampleCount);
            if (std::isfinite(aDb)) {
                low = std::min(low, aDb + m_correctionADb);
                high = std::max(high, aDb + m_correctionADb);
            }
        }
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
    setXMin(0);
    setXMax(float(end));
    setYMin(float(std::floor(low - 2)));
    setYMax(float(std::ceil(high + 2)));
}

} // namespace Chart
