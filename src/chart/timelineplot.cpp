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

#include <QPainter>
#include <QPainterPath>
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

TimelineDecorations::TimelineDecorations(TimelinePlot *plot) : PaintedItem(plot), m_plot(plot)
{
    // Above the grid, below the series.
    setZ(0.5);
    setWidth(plot->width());
    setHeight(plot->height());
    connect(plot, &QQuickItem::widthChanged, this, [this] { setWidth(m_plot->width()); });
    connect(plot, &QQuickItem::heightChanged, this, [this] { setHeight(m_plot->height()); });
    connect(plot, &Plot::updated, this, [this] { update(); });
}

void TimelineDecorations::paint(QPainter *painter)
{
    const QRectF area(padding.left, padding.top, pwidth(), pheight());
    if (area.width() <= 0 || area.height() <= 0)
        return;
    const double xMin = m_plot->xAxis()->min();
    const double xMax = m_plot->xAxis()->max();
    const double limit = m_plot->limitDb();
    const bool haveLimit = std::isfinite(limit);
    const qreal limitY = haveLimit ? m_plot->v2y(limit) : 0;

    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setClipRect(area);

    QColor hatchColor = m_plot->palette().textColor();
    hatchColor.setAlphaF(0.22f);
    QColor gapFill = hatchColor;
    gapFill.setAlphaF(0.06f);
    QColor fill = m_plot->effectiveExceedanceColor();
    fill.setAlphaF(fill.alphaF() * 0.35f);
    const bool drawExceedance = haveLimit && m_plot->showExceedance() && m_plot->showA();

    const auto bandAt = [&](double from, double to) {
        if (to <= xMin || from >= xMax)
            return;
        const QRectF band(QPointF(m_plot->v2x(std::max(from, xMin)), area.top()),
                          QPointF(m_plot->v2x(std::min(to, xMax)), area.bottom()));
        painter->fillRect(band, gapFill);
        painter->fillRect(band, QBrush(hatchColor, Qt::BDiagPattern));
    };

    for (const auto &source : m_plot->visibleSources()) {
        const auto points = m_plot->timelinePoints(source.get());
        if (points.isEmpty())
            continue;
        double previousEnd = points.front().startSeconds;
        QPainterPath exceedance;
        QPolygonF run;
        const auto closeRun = [&]() {
            if (run.size() > 1) {
                QPainterPath path;
                path.moveTo(run.front().x(), limitY);
                for (const auto &point : std::as_const(run))
                    path.lineTo(point);
                path.lineTo(run.back().x(), limitY);
                path.closeSubpath();
                exceedance.addPath(path);
            }
            run.clear();
        };
        for (const auto &point : points) {
            if (point.gapBefore && point.startSeconds > previousEnd)
                bandAt(previousEnd, point.startSeconds);
            if (point.invalid)
                bandAt(point.startSeconds, point.endSeconds);
            previousEnd = point.endSeconds;
            if (!drawExceedance)
                continue;
            const double value = point.aDb + m_plot->correctionADb();
            if (point.gapBefore || !point.aAvailable || !std::isfinite(value))
                closeRun();
            if (!point.aAvailable || !std::isfinite(value))
                continue;
            const double x = (point.startSeconds + point.endSeconds) / 2;
            // Keep the runs bounded to the view so long timelines stay cheap.
            if (x < xMin && !run.isEmpty())
                run.clear();
            run.append(QPointF(m_plot->v2x(x), m_plot->v2y(value)));
            if (x > xMax)
                closeRun();
        }
        closeRun();
        if (!exceedance.isEmpty()) {
            painter->save();
            painter->setClipRect(QRectF(area.left(), area.top(), area.width(),
                                        std::clamp(limitY - area.top(), 0.0, area.height())),
                                 Qt::IntersectClip);
            painter->fillPath(exceedance, fill);
            painter->restore();
        }
    }

    if (haveLimit) {
        QPen pen(m_plot->limitColor(), 1.5);
        pen.setStyle(Qt::DashLine);
        painter->setPen(pen);
        painter->drawLine(QPointF(area.left(), limitY), QPointF(area.right(), limitY));
    }
}

TimelinePlot::TimelinePlot(Settings *settings, QQuickItem *parent) : XYPlot(settings, parent),
    m_decorations(this)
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

void TimelinePlot::setLimitColor(const QColor &color)
{
    if (m_limitColor == color)
        return;
    m_limitColor = color;
    emit limitColorChanged();
    if (!m_exceedanceColor.isValid())
        emit exceedanceColorChanged();
    m_decorations.update();
}

void TimelinePlot::setShowExceedance(bool enabled)
{
    if (m_showExceedance == enabled)
        return;
    m_showExceedance = enabled;
    emit showExceedanceChanged(enabled);
    m_decorations.update();
}

void TimelinePlot::setExceedanceColor(const QColor &color)
{
    if (m_exceedanceColor == color)
        return;
    m_exceedanceColor = color;
    emit exceedanceColorChanged();
    m_decorations.update();
}

QColor TimelinePlot::effectiveExceedanceColor() const
{
    return m_exceedanceColor.isValid() ? m_exceedanceColor : m_limitColor;
}

void TimelinePlot::setHomeViewport(double fromSeconds, double toSeconds)
{
    m_homeFrom = fromSeconds;
    m_homeTo = toSeconds;
    setViewport(fromSeconds, toSeconds);
}

void TimelinePlot::resetAxis()
{
    if (std::isfinite(m_homeFrom) && std::isfinite(m_homeTo))
        setViewport(m_homeFrom, m_homeTo);
    else
        setAutoRange(true);
    setAutoScale(true);
    updateAxes();
    update();
}

QList<Shared::Source> TimelinePlot::visibleSources() const
{
    QList<Shared::Source> result;
    for (const auto &source : m_seriesesItem.sources())
        if (source && source->active() && isSelected(source->uuid()))
            result.append(source);
    return result;
}

QString TimelinePlot::timeText(double seconds) const
{
    if (!std::isfinite(seconds))
        return {};
    return Axis::clockText(static_cast<qint64>(std::llround(std::max(seconds, 0.0))));
}

QList<TimelineReading> TimelinePlot::readoutAt(double seconds) const
{
    QList<TimelineReading> result;
    if (!std::isfinite(seconds))
        return result;
    for (const auto &source : visibleSources()) {
        const auto snapshot = source->timelineSnapshot();
        const auto sampleRate = snapshot->sampleRate;
        const auto &intervals = snapshot->intervals;
        if (sampleRate == 0 || intervals.empty())
            continue;
        const double sample = seconds * sampleRate;
        if (sample < double(intervals.front().firstSample) ||
            sample >= double(intervals.back().firstSample + intervals.back().sampleCount))
            continue;
        auto next = std::upper_bound(intervals.begin(), intervals.end(), sample,
                                     [](double value, const soundlevel::EnergyInterval &interval) {
                                         return value < double(interval.firstSample);
                                     });
        TimelineReading entry;
        entry.name = source->name();
        entry.color = source->color();
        const auto &interval = *std::prev(next);
        const bool inside = sample < double(interval.firstSample + interval.sampleCount);
        const auto previousEnd = next - 1 == intervals.begin()
            ? interval.firstSample
            : std::prev(next, 2)->firstSample + std::prev(next, 2)->sampleCount;
        const auto point = pointFromInterval(interval, sampleRate, previousEnd);
        entry.gap = !inside || point.invalid;
        if (!entry.gap && point.aAvailable)
            entry.a = point.aDb + m_correctionADb;
        if (!entry.gap && point.cAvailable)
            entry.c = point.cDb + m_correctionCDb;
        result.append(entry);
    }
    return result;
}

QString TimelinePlot::readoutText(qreal x, qreal y, const QColor &foreground) const
{
    const double seconds = x2v(x);
    QStringList lines{QString::number(y2v(y), 'f', 2) + QLatin1Char(' ') + yLabel(), timeText(seconds)};
    const auto entries = readoutAt(seconds);
    for (const auto &entry : entries) {
        QStringList values;
        if (entry.gap) {
            values << tr("gap");
        } else {
            if (m_showA && std::isfinite(entry.a))
                values << tr("LAeq %1 dB").arg(entry.a, 0, 'f', 1);
            if (m_showC && std::isfinite(entry.c))
                values << tr("LCeq %1 dB").arg(entry.c, 0, 'f', 1);
        }
        if (values.isEmpty())
            continue;
        const bool several = entries.size() > 1;
        const QString prefix = several ? entry.name.toHtmlEscaped() + QStringLiteral(": ") : QString();
        lines << QStringLiteral("<font color=\"%1\">%2%3</font>")
                     .arg((several ? entry.color : foreground).name(), prefix, values.join(QStringLiteral("  ")));
    }
    return lines.join(QStringLiteral("<br>"));
}

void TimelinePlot::updateLegend()
{
    QList<TimelineLegendEntry> sources;
    double interval = 0;
    for (const auto &source : visibleSources()) {
        sources.append({source->name(), source->color()});
        if (interval == 0) {
            const auto snapshot = source->timelineSnapshot();
            if (snapshot->sampleRate == 0)
                continue;
            // The last intervals may be partial; the longest recent one is the raster.
            quint64 longest = 0;
            const auto &intervals = snapshot->intervals;
            const auto count = std::min<std::size_t>(intervals.size(), 16);
            for (auto it = intervals.end() - qsizetype(count); it != intervals.end(); ++it)
                longest = std::max(longest, it->sampleCount);
            interval = double(longest) / snapshot->sampleRate;
        }
    }
    if (sources == m_legendSources && interval == m_intervalSeconds)
        return;
    m_legendSources = sources;
    m_intervalSeconds = interval;
    emit legendChanged();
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
        points.append(pointFromInterval(interval, sampleRate, previousEnd));
        previousEnd = interval.firstSample + interval.sampleCount;
    }
    return points;
}

TimelinePoint TimelinePlot::pointFromInterval(const soundlevel::EnergyInterval &interval,
                                              unsigned int sampleRate, quint64 previousEnd) const
{
    TimelinePoint point;
    point.startSeconds = double(interval.firstSample) / sampleRate;
    point.endSeconds = double(interval.firstSample + interval.sampleCount) / sampleRate;
    point.gapBefore = (interval.quality & soundlevel::EnergyInterval::GapBefore) != 0 ||
                      interval.firstSample != previousEnd;
    point.invalid = interval.sampleCount == 0 || interval.invalidSampleCount != 0 ||
                    (!interval.a.available && !interval.c.available);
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
    return point;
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
    setShowExceedance(m_settings->reactValue<TimelinePlot, bool>("showExceedance", this,
                        &TimelinePlot::showExceedanceChanged, true).toBool());
    setExceedanceColor(QColor(m_settings->value("exceedanceColor", QString()).toString()));
    connect(this, &TimelinePlot::exceedanceColorChanged, m_settings, [this] {
        m_settings->setValue("exceedanceColor", m_exceedanceColor.isValid() ?
                                                    m_exceedanceColor.name(QColor::HexArgb) : QString());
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
    m_settings->setValue("showExceedance", showExceedance());
    m_settings->setValue("exceedanceColor", m_exceedanceColor.isValid() ?
                                                m_exceedanceColor.name(QColor::HexArgb) : QString());
}

void TimelinePlot::connectSource(const Shared::Source &source)
{
    if (!source)
        return;
    connect(source.get(), &Abstract::Source::readyRead, this, &TimelinePlot::updateAxes,
            Qt::UniqueConnection);
    connect(source.get(), &Abstract::Source::activeChanged, this, &TimelinePlot::updateAxes,
            Qt::UniqueConnection);
    connect(source.get(), &Abstract::Source::nameChanged, this, &TimelinePlot::updateLegend,
            Qt::UniqueConnection);
    connect(source.get(), &Abstract::Source::colorChanged, this, &TimelinePlot::updateLegend,
            Qt::UniqueConnection);
}

void TimelinePlot::updateAxes()
{
    updateLegend();
    m_decorations.update();
    QVector<TimelinePoint> points;
    for (const auto &source : visibleSources())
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
