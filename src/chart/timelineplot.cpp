/**
 *  OFM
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
#include "common/clockformat.h"
#include "common/settings.h"
#include "math/calibration.h"
#include "math/energyinterval.h"

#include <QDateTime>
#include <QFontMetricsF>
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
// The labels are multiples of the step of value + shift, so a clock axis can
// place them on whole minutes or hours of its zone.
std::vector<float> visibleLabels(float min, float max, std::initializer_list<double> steps, double shift = 0)
{
    std::vector<float> labels;
    const double span = double(max) - double(min);
    if (!std::isfinite(span) || span <= 0)
        return labels;
    // The axis limits are float, so a span that is exactly six steps wide rounds a
    // hair above or below it on every update. Without the tolerance the label step
    // flips between the two candidates and the grid changes on each refresh.
    constexpr double maxSteps = 6.0 * (1.0 + 1e-6);
    double step = *std::prev(steps.end());
    for (const auto candidate : steps) {
        if (span / candidate <= maxSteps) {
            step = candidate;
            break;
        }
    }
    while (span / step > maxSteps)
        step *= 2;
    for (double value = std::ceil((double(min) + shift) / step) * step - shift;
         value <= double(max) + step * 1e-6; value += step)
        labels.push_back(float(value));
    return labels;
}

void updateTimeLabels(Axis &axis)
{
    double shift = 0;
    if (axis.clockLabels()) {
        const double middle = axis.clockOrigin() + (double(axis.min()) + double(axis.max())) / 2;
        const auto zoneOffset = axis.clockZone().offsetFromUtc(
            QDateTime::fromSecsSinceEpoch(qint64(std::llround(middle)), QTimeZone::UTC));
        shift = axis.clockOrigin() + zoneOffset;
    }
    axis.setLabels(visibleLabels(axis.min(), axis.max(),
                                 {1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 900, 1800, 3600,
                                  7200, 10800, 21600, 43200, 86400}, shift));
}

//! Wall-clock time of the elapsed second 0 in ms since the epoch, from the first interval with
//! a trustworthy clock; NaN without one.
double clockOriginMs(const math::EnergyTimeline &timeline)
{
    if (timeline.sampleRate == 0)
        return ClockFormat::unavailable;
    for (const auto &interval : timeline.intervals) {
        if (interval.utcStartMs > 0 && !(interval.quality & math::EnergyInterval::ClockUncertain))
            return double(interval.utcStartMs) - double(interval.firstSample) * 1000.0 / timeline.sampleRate;
    }
    return ClockFormat::unavailable;
}

void updateLevelLabels(Axis &axis)
{
    axis.setLabels(visibleLabels(axis.min(), axis.max(), {1, 2, 5, 10, 20, 50}));
}


struct CurveInfo
{
    const char *id;
    const char *metric;
    const char *doseId;
    QRgb color; // 0: the source color
    char family; // 'A', 'C', 'D' (C - A) or 0 (unweighted)
    bool running;
};

constexpr CurveInfo curveInfo[TimelineCurveCount] = {
    {"LeqA", "leqADb", nullptr, 0, 'A', false},
    {"LeqC", "leqCDb", nullptr, 0, 'C', false},
    {"DifferenceCA", nullptr, nullptr, 0xFFB388FF, 'D', false},
    {"ClockA", "clock30mA", nullptr, 0xFFFFB300, 'A', true},
    {"ClockC", "clock30mC", nullptr, 0xFFFF7043, 'C', true},
    {"PeakC", "lcpeakInterpolatedEstimateDb", nullptr, 0xFF26C6DA, 'C', false},
    {"SlowMaximumA", "slowMaximumADb", nullptr, 0xFF66BB6A, 'A', true},
    {"FastMaximumA", "fastMaximumADb", nullptr, 0xFF9CCC65, 'A', true},
    {"Lex8h", "lex8hDb", nullptr, 0xFF5C6BC0, 'A', true},
    {"Lae", "laeDb", nullptr, 0xFF7E57C2, 'A', true},
    // The stored curve ids of the dose curves, in the order of math::occupationalDoses.
    {"TwaNiosh", "twaDb", "niosh", 0xFF42A5F5, 0, true},
    {"TwaOshaPel", "twaDb", "oshaPel", 0xFF1E88E5, 0, true},
    {"TwaOshaHca", "twaDb", "oshaHca", 0xFF90CAF9, 0, true},
    {"TwaNr15", "twaDb", "nr15", 0xFF4DD0E1, 0, true},
};

constexpr bool sameText(const char *a, const char *b)
{
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

constexpr bool doseCurvesFollowTable()
{
    for (std::size_t i = 0; i < math::occupationalDoseCount; ++i)
        if (!sameText(curveInfo[TwaFirst + int(i)].doseId, math::occupationalDoses[i].id))
            return false;
    return true;
}
static_assert(doseCurvesFollowTable(), "Timeline dose curves must follow math::occupationalDoses.");

constexpr float cTraceOpacity = 0.45f;

// Value of each running curve in math::TimelineCurveValues.
constexpr std::size_t curveValue(int curve)
{
    using Value = math::TimelineCurveValues;
    switch (curve) {
    case ClockA: return Value::ClockA;
    case ClockC: return Value::ClockC;
    case PeakC: return Value::PeakC;
    case SlowMaximumA: return Value::SlowMaximumA;
    case FastMaximumA: return Value::FastMaximumA;
    case Lex8h: return Value::Lex8hA;
    case Lae: return Value::LaeA;
    default: return curve >= TwaFirst ? Value::TwaFirst + std::size_t(curve - TwaFirst) : 0;
    }
}

bool clockCurve(int curve)
{
    return curve == ClockA || curve == ClockC;
}

double number(const QVariant &value)
{
    bool ok = false;
    const double result = value.toDouble(&ok);
    return ok && value.isValid() && !value.isNull() ? result : std::numeric_limits<double>::quiet_NaN();
}

QString dbText(double value)
{
    return QString::number(value, 'f', 1);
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

    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setClipRect(area);

    QColor hatchColor = m_plot->palette().textColor();
    hatchColor.setAlphaF(0.22f);
    QColor gapFill = hatchColor;
    gapFill.setAlphaF(0.06f);
    QColor boundaryColor = m_plot->palette().textColor();
    boundaryColor.setAlphaF(0.35f);
    QColor fill = m_plot->effectiveExceedanceColor();
    fill.setAlphaF(fill.alphaF() * 0.35f);

    // The lowest limit of a curve decides its exceedance; action values and
    // warning levels are drawn only.
    std::array<double, TimelineCurveCount> fillLimit{};
    fillLimit.fill(std::numeric_limits<double>::quiet_NaN());
    const auto limits = m_plot->limits();
    for (const auto &limit : limits) {
        if (limit.secondary || !m_plot->curveDrawn(limit.curve))
            continue;
        auto &lowest = fillLimit[std::size_t(limit.curve)];
        if (!std::isfinite(lowest) || limit.limitDb < lowest)
            lowest = limit.limitDb;
    }
    const bool blocks = m_plot->curveDrawn(ClockA) || m_plot->curveDrawn(ClockC);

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
        double previousBlock = std::numeric_limits<double>::quiet_NaN();
        QPen boundaryPen(boundaryColor, 1);
        boundaryPen.setStyle(Qt::DotLine);
        for (const auto &point : points) {
            if (point.gapBefore && point.startSeconds > previousEnd)
                bandAt(previousEnd, point.startSeconds);
            if (point.invalid)
                bandAt(point.startSeconds, point.endSeconds);
            previousEnd = point.endSeconds;
            // A new raster window starts: its running value restarts here.
            if (blocks && std::isfinite(point.clockStartSeconds)) {
                if (std::isfinite(previousBlock) && point.clockStartSeconds != previousBlock &&
                    point.clockStartSeconds >= xMin && point.clockStartSeconds <= xMax) {
                    const qreal x = m_plot->v2x(point.clockStartSeconds);
                    painter->setPen(boundaryPen);
                    painter->drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
                }
                previousBlock = point.clockStartSeconds;
            }
        }
        if (!m_plot->showExceedance())
            continue;
        const auto traces = m_plot->timelineTraces(points, source->color());
        for (const auto &trace : traces) {
            const double limit = fillLimit[std::size_t(trace.curve)];
            if (!std::isfinite(limit))
                continue;
            const qreal limitY = m_plot->v2y(limit);
            QPainterPath exceedance;
            for (const auto &run : trace.runs) {
                // Keep the paths bounded to the view so long timelines stay cheap.
                QPolygonF visible;
                for (qsizetype i = 0; i < run.size(); ++i) {
                    const auto &point = run[i];
                    const bool before = i + 1 < run.size() && run[i + 1].x() < xMin;
                    const bool after = i > 0 && run[i - 1].x() > xMax;
                    if (before || after)
                        continue;
                    visible.append(QPointF(m_plot->v2x(point.x()), m_plot->v2y(point.y())));
                }
                if (visible.size() < 2)
                    continue;
                QPainterPath path;
                path.moveTo(visible.front().x(), limitY);
                for (const auto &point : std::as_const(visible))
                    path.lineTo(point);
                path.lineTo(visible.back().x(), limitY);
                path.closeSubpath();
                exceedance.addPath(path);
            }
            if (exceedance.isEmpty())
                continue;
            painter->save();
            painter->setClipRect(QRectF(area.left(), area.top(), area.width(),
                                        std::clamp(limitY - area.top(), 0.0, area.height())),
                                 Qt::IntersectClip);
            painter->fillPath(exceedance, fill);
            painter->restore();
        }
    }

    QFont font = painter->font();
    font.setPixelSize(10);
    painter->setFont(font);
    const QFontMetricsF metrics(font);
    const auto firstSource = m_plot->visibleSources().value(0);
    const QColor sourceColor = firstSource ? firstSource->color() : m_plot->palette().textColor();
    for (const auto &limit : limits) {
        if (!m_plot->curveDrawn(limit.curve))
            continue;
        const qreal y = m_plot->v2y(limit.limitDb);
        if (y < area.top() || y > area.bottom())
            continue;
        // Level curves keep the familiar limit color; others draw in their own color.
        QColor color = limit.curve == LeqA || limit.curve == LeqC ? m_plot->limitColor() :
                       m_plot->curveColor(limit.curve, sourceColor);
        color.setAlphaF(1.f);
        QPen pen(color, limit.secondary ? 1.0 : 1.5);
        pen.setStyle(limit.secondary ? Qt::DotLine : Qt::DashLine);
        painter->setPen(pen);
        painter->drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
        const QString text = limit.label + QLatin1Char(' ') + dbText(limit.limitDb);
        const qreal width = metrics.horizontalAdvance(text);
        painter->drawText(QPointF(area.right() - width - 4, y - 3), text);
    }

    const auto provision = m_plot->provisionRule();
    if (!provision.isEmpty()) {
        const int curve = TimelinePlot::ruleCurve(provision);
        const double remaining = number(provision.value(QStringLiteral("window")).toMap()
                                            .value(QStringLiteral("currentRemainingSeconds")));
        const double budget = number(provision.value(QStringLiteral("remainingBudgetDb")));
        QStringList parts{provision.value(QStringLiteral("label")).toString()};
        if (parts.front().isEmpty())
            parts.front() = TimelinePlot::curveName(curve);
        if (std::isfinite(remaining))
            parts << TimelinePlot::tr("%1 min left").arg(std::ceil(remaining / 60.0), 0, 'f', 0);
        if (std::isfinite(budget))
            parts << TimelinePlot::tr("rest ≤ %1 dB").arg(dbText(budget));
        else if (std::isfinite(remaining))
            parts << TimelinePlot::tr("no budget left");
        const QString text = parts.join(QStringLiteral(" · "));
        const QRectF box(area.left() + 6, area.top() + 6, metrics.horizontalAdvance(text) + 12,
                         metrics.height() + 8);
        QColor background = m_plot->palette().backgroundColor();
        background.setAlphaF(0.85f);
        QColor border = m_plot->curveColor(curve, sourceColor);
        border.setAlphaF(1.f);
        painter->setPen(QPen(border, 1));
        painter->setBrush(background);
        painter->drawRoundedRect(box, 3, 3);
        painter->setPen(m_plot->palette().textColor());
        painter->drawText(box, Qt::AlignCenter, text);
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
    connect(&m_x, &Axis::minChanged, this, [this] { updateClock(); });
    connect(&m_x, &Axis::maxChanged, this, [this] { updateClock(); });
    connect(&m_y, &Axis::minChanged, this, [this] { updateLevelLabels(m_y); });
    connect(&m_y, &Axis::maxChanged, this, [this] { updateLevelLabels(m_y); });
    updateClock();
    updateLevelLabels(m_y);
    connect(this, &Plot::selectedChanged, this, &TimelinePlot::updateAxes);
    m_shown = profileCurves();
    updateCurveEntries();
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

//! Wall-clock time of the earliest start among the shown live inputs; NaN without one.
double TimelinePlot::liveOriginMs() const
{
    double origin = ClockFormat::unavailable;
    for (const auto &source : visibleSources()) {
        if (!source->liveInputTimeline())
            continue;
        const double sourceOrigin = clockOriginMs(*source->timelineSnapshot());
        if (std::isfinite(sourceOrigin) && (!std::isfinite(origin) || sourceOrigin < origin))
            origin = sourceOrigin;
    }
    return origin;
}

//! Live inputs count from their own start; a later one is shifted onto the earliest one's clock.
double TimelinePlot::sourceOffsetSeconds(const Abstract::Source *source) const
{
    if (!source || !source->liveInputTimeline())
        return 0;
    const double sourceOrigin = clockOriginMs(*source->timelineSnapshot());
    const double origin = liveOriginMs();
    if (!std::isfinite(sourceOrigin) || !std::isfinite(origin))
        return 0;
    return (sourceOrigin - origin) / 1000.0;
}

QString TimelinePlot::timeText(double seconds) const
{
    if (!std::isfinite(seconds))
        return {};
    const auto elapsed = Axis::clockText(static_cast<qint64>(std::llround(std::max(seconds, 0.0))));
    if (!m_x.clockLabels())
        return elapsed;
    const auto clock = ClockFormat::text(static_cast<qint64>(std::llround(m_x.clockOrigin() + seconds)),
                                         m_x.clockZone());
    return clock + QStringLiteral(" (+") + elapsed + QLatin1Char(')');
}

void TimelinePlot::setTimeAxis(TimeAxisMode mode)
{
    if (m_timeAxis == mode)
        return;
    m_timeAxis = mode;
    emit timeAxisChanged(int(mode));
    updateClock();
    update();
}

void TimelinePlot::updateClock()
{
    double origin = ClockFormat::unavailable;
    QByteArray zoneId;
    bool live = false;
    bool shared = true;
    bool first = true;
    const double liveOrigin = liveOriginMs();
    for (const auto &source : visibleSources()) {
        const auto sourceOrigin = clockOriginMs(*source->timelineSnapshot());
        // Sources count from their own start; only a common clock can label them together.
        const double effectiveOrigin = source->liveInputTimeline() ? liveOrigin : sourceOrigin;
        if (!std::isfinite(sourceOrigin) || (!first && std::abs(effectiveOrigin - origin) > 1000)) {
            shared = false;
            break;
        }
        if (first) {
            origin = source->liveInputTimeline() ? liveOrigin : sourceOrigin;
            zoneId = source->timelineTimeZoneId();
            live = source->liveInputTimeline();
            first = false;
        }
    }
    const bool available = shared && !first;
    const double span = double(m_x.max()) - double(m_x.min());
    const bool active = available && (m_timeAxis == Clock ||
                                      (m_timeAxis == Automatic && (!live || span >= liveClockSpanSeconds)));
    const bool changed = available != m_clockAvailable || active != m_clockActive;
    m_clockAvailable = available;
    m_clockActive = active;
    m_x.setClock(active ? origin / 1000.0 : ClockFormat::unavailable, ClockFormat::zone(zoneId));
    updateTimeLabels(m_x);
    if (changed)
        emit clockChanged();
}

QString TimelinePlot::curveName(int curve)
{
    switch (curve) {
    case LeqA: return tr("LAeq");
    case LeqC: return tr("LCeq");
    case DifferenceCA: return tr("LCeq − LAeq");
    case ClockA: return tr("LAeq 30 min");
    case ClockC: return tr("LCeq 30 min");
    case PeakC: return tr("LCpeak");
    case SlowMaximumA: return tr("LAS max");
    case FastMaximumA: return tr("LAF max");
    case Lex8h: return tr("LEX,8h");
    case Lae: return tr("LAE");
    default:
        return curve >= TwaFirst && curve < TimelineCurveCount ?
            tr("TWA %1").arg(QString::fromLatin1(math::occupationalDoses[std::size_t(curve - TwaFirst)].label)) :
            QString();
    }
}

int TimelinePlot::ruleCurve(const QVariantMap &rule)
{
    const auto metric = rule.value(QStringLiteral("metric")).toString();
    if (metric == QLatin1StringView("rollingLeqADb"))
        return LeqA;
    if (metric == QLatin1StringView("rollingLeqCDb"))
        return LeqC;
    const auto dose = rule.value(QStringLiteral("doseId")).toString();
    for (int curve = 0; curve < TimelineCurveCount; ++curve) {
        const auto &info = curveInfo[curve];
        if (info.metric && metric == QLatin1StringView(info.metric) &&
            (!info.doseId || dose == QLatin1StringView(info.doseId)))
            return curve;
    }
    return -1;
}

bool TimelinePlot::runningCurve(int curve)
{
    return curve >= 0 && curve < TimelineCurveCount && curveInfo[curve].running;
}

QColor TimelinePlot::curveColor(int curve, const QColor &sourceColor) const
{
    if (curve < 0 || curve >= TimelineCurveCount)
        return {};
    QColor color = curveInfo[curve].color ? QColor::fromRgba(curveInfo[curve].color) : sourceColor;
    color.setAlphaF(curveOpacity(curve));
    return color;
}

float TimelinePlot::curveOpacity(int curve)
{
    return curve == LeqC ? cTraceOpacity : 1.f;
}

double TimelinePlot::curveCorrection(int curve) const
{
    if (curve < 0 || curve >= TimelineCurveCount)
        return 0;
    switch (curveInfo[curve].family) {
    case 'A': return m_correctionDb.value(int(Weighting::A));
    case 'C': return m_correctionDb.value(int(Weighting::C));
    case 'D': return m_correctionDb.value(int(Weighting::C)) - m_correctionDb.value(int(Weighting::A));
    default: return 0;
    }
}

bool TimelinePlot::curveShown(int curve) const
{
    return curve >= 0 && curve < TimelineCurveCount && m_shown[std::size_t(curve)];
}

bool TimelinePlot::curveDrawn(int curve) const
{
    return curveShown(curve) && m_available[std::size_t(curve)];
}

void TimelinePlot::setCurveShown(int curve, bool shown)
{
    if (curve < 0 || curve >= TimelineCurveCount || m_shown[std::size_t(curve)] == shown)
        return;
    m_shown[std::size_t(curve)] = shown;
    QStringList ids;
    for (int i = 0; i < TimelineCurveCount; ++i)
        if (m_shown[std::size_t(i)])
            ids << QString::fromLatin1(curveInfo[i].id);
    m_storedCurves = ids.isEmpty() ? QStringLiteral("none") : ids.join(QLatin1Char(','));
    if (m_settings)
        m_settings->setValue(QStringLiteral("curves_") + m_profileKey, m_storedCurves);
    updateCurves();
}

void TimelinePlot::resetCurves()
{
    m_storedCurves.clear();
    if (m_settings)
        m_settings->setValue(QStringLiteral("curves_") + m_profileKey, QString());
    m_shown = profileCurves();
    updateCurves();
}

std::array<bool, TimelineCurveCount> TimelinePlot::profileCurves() const
{
    std::array<bool, TimelineCurveCount> shown{};
    shown[LeqA] = true;
    bool rules = false;
    for (const auto &value : m_rules) {
        const int curve = ruleCurve(value.toMap());
        if (curve >= 0) {
            shown[std::size_t(curve)] = true;
            rules = true;
        }
    }
    if (!rules)
        shown[LeqC] = true;
    return shown;
}

QString TimelinePlot::profileKey() const
{
    QStringList metrics;
    for (const auto &value : m_rules) {
        const auto rule = value.toMap();
        if (ruleCurve(rule) >= 0)
            metrics << QString::fromLatin1(curveInfo[ruleCurve(rule)].id);
    }
    metrics.sort();
    metrics.removeDuplicates();
    return metrics.isEmpty() ? QStringLiteral("default") : metrics.join(QLatin1Char('_'));
}

void TimelinePlot::loadCurves()
{
    m_storedCurves = m_settings ? m_settings->value(QStringLiteral("curves_") + m_profileKey, QString())
                                      .toString() : QString();
    if (m_storedCurves.isEmpty()) {
        m_shown = profileCurves();
        return;
    }
    m_shown = {};
    const auto ids = m_storedCurves.split(QLatin1Char(','), Qt::SkipEmptyParts);
    for (int curve = 0; curve < TimelineCurveCount; ++curve)
        m_shown[std::size_t(curve)] = ids.contains(QLatin1StringView(curveInfo[curve].id));
}

QList<workspace::ProfileRule> TimelinePlot::ruleEntries() const
{
    QList<workspace::ProfileRule> result;
    result.reserve(m_rules.size());
    for (const auto &entry : m_rules)
        result.append(workspace::ProfileRule::fromVariantMap(entry.toMap()));
    return result;
}

void TimelinePlot::setRuleEntries(const QList<workspace::ProfileRule> &rules)
{
    QVariantList result;
    result.reserve(rules.size());
    for (const auto &rule : rules)
        result.append(rule.toVariantMap());
    setRules(result);
}

void TimelinePlot::setRules(const QVariantList &rules)
{
    if (m_rules == rules)
        return;
    m_rules = rules;
    m_limits.clear();
    for (const auto &value : std::as_const(m_rules)) {
        const auto rule = value.toMap();
        const int curve = ruleCurve(rule);
        if (curve < 0)
            continue;
        const QString label = rule.value(QStringLiteral("label")).toString().isEmpty() ?
            curveName(curve) : rule.value(QStringLiteral("label")).toString();
        const double limit = number(rule.value(QStringLiteral("limitDb")));
        if (std::isfinite(limit))
            m_limits.append({curve, limit, rule.value(QStringLiteral("action")).toBool(), label});
        const double warning = number(rule.value(QStringLiteral("warningDb")));
        if (std::isfinite(warning))
            m_limits.append({curve, warning, true, tr("%1 warning").arg(label)});
    }
    const auto key = profileKey();
    if (key != m_profileKey) {
        m_profileKey = key;
        loadCurves();
    }
    emit rulesChanged();
    updateCurves();
}

QVariantMap TimelinePlot::provisionRule() const
{
    for (const auto &value : m_rules) {
        const auto rule = value.toMap();
        if (clockCurve(ruleCurve(rule)) && curveDrawn(ruleCurve(rule)) &&
            rule.value(QStringLiteral("provisional")).toBool())
            return rule;
    }
    return {};
}

// Interval levels are always offered; a running curve once any shown source has a value for it.
std::array<bool, TimelineCurveCount> TimelinePlot::availableCurves() const
{
    std::array<bool, TimelineCurveCount> result{};
    result[LeqA] = result[LeqC] = result[DifferenceCA] = true;
    for (const auto &source : visibleSources()) {
        const auto snapshot = source->timelineSnapshot();
        if (snapshot->curves.size() != snapshot->intervals.size())
            continue;
        for (int curve = ClockA; curve < TimelineCurveCount; ++curve) {
            const auto value = curveValue(curve);
            result[std::size_t(curve)] = result[std::size_t(curve)] ||
                std::any_of(snapshot->curves.crbegin(), snapshot->curves.crend(),
                            [value](const math::TimelineCurveValues &entry) {
                                return !std::isnan(entry.values[value]);
                            });
        }
    }
    return result;
}

void TimelinePlot::updateCurveEntries()
{
    m_available = availableCurves();
    const auto &available = m_available;
    const auto firstSource = visibleSources().value(0);
    const QColor sourceColor = firstSource ? firstSource->color() : palette().textColor();
    QList<TimelineCurveEntry> entries;
    for (int curve = 0; curve < TimelineCurveCount; ++curve) {
        if (!available[std::size_t(curve)])
            continue;
        TimelineCurveEntry entry;
        entry.curve = curve;
        entry.name = curveName(curve);
        entry.color = curveColor(curve, sourceColor);
        entry.shown = curveShown(curve);
        entry.running = runningCurve(curve);
        QStringList limits;
        for (const auto &limit : std::as_const(m_limits))
            if (limit.curve == curve && !limit.secondary)
                limits << dbText(limit.limitDb);
        if (!limits.isEmpty())
            entry.limitText = tr("limit %1 dB").arg(limits.join(QStringLiteral(" / ")));
        entries.append(entry);
    }
    const bool defaults = defaultCurves();
    const bool limits = hasLimits();
    if (entries == m_curveEntries && defaults == m_entriesDefault && limits == m_entriesHaveLimits)
        return;
    m_curveEntries = entries;
    m_entriesDefault = defaults;
    m_entriesHaveLimits = limits;
    emit curvesChanged();
}

void TimelinePlot::updateCurves()
{
    updateAxes();
    m_decorations.update();
    update();
}

QString TimelinePlot::readoutText(qreal x, qreal y, const QColor &foreground) const
{
    const double seconds = x2v(x);
    QStringList lines{QString::number(y2v(y), 'f', 2) + QLatin1Char(' ') + yLabel(), timeText(seconds)};
    if (!std::isfinite(seconds))
        return lines.join(QStringLiteral("<br>"));
    const auto sources = visibleSources();
    const bool several = sources.size() > 1;
    for (const auto &source : sources) {
        const auto snapshot = source->timelineSnapshot();
        const auto sampleRate = snapshot->sampleRate;
        const auto &intervals = snapshot->intervals;
        if (sampleRate == 0 || intervals.empty())
            continue;
        const double sample = (seconds - sourceOffsetSeconds(source.get())) * sampleRate;
        if (sample < double(intervals.front().firstSample) ||
            sample >= double(intervals.back().firstSample + intervals.back().sampleCount))
            continue;
        const auto next = std::upper_bound(intervals.begin(), intervals.end(), sample,
                                           [](double value, const math::EnergyInterval &interval) {
                                               return value < double(interval.firstSample);
                                           });
        const auto index = std::size_t(std::distance(intervals.begin(), next)) - 1;
        const auto &interval = intervals[index];
        const bool inside = sample < double(interval.firstSample + interval.sampleCount);
        const auto previousEnd = index == 0 ? interval.firstSample :
            intervals[index - 1].firstSample + intervals[index - 1].sampleCount;
        const bool haveCurves = snapshot->curves.size() == intervals.size();
        const auto point = pointFromInterval(interval, haveCurves ? &snapshot->curves[index] : nullptr,
                                             sampleRate, previousEnd);
        QStringList values;
        if (!inside || point.invalid) {
            values << tr("gap");
        } else {
            for (int curve = 0; curve < TimelineCurveCount; ++curve) {
                const double value = point.values[std::size_t(curve)] + curveCorrection(curve);
                if (!curveDrawn(curve) || !std::isfinite(value))
                    continue;
                QString text = tr("%1 %2 dB").arg(curveName(curve), dbText(value));
                if (curve >= TwaFirst) {
                    const double dose = point.dosePercent[std::size_t(curve - TwaFirst)];
                    if (std::isfinite(dose))
                        text += tr(" (%1 %)").arg(dose, 0, 'f', 1);
                } else if (clockCurve(curve) && std::isfinite(point.clockStartSeconds) &&
                           std::isfinite(point.curveSeconds)) {
                    text += tr(" (%1 min)").arg((point.curveSeconds - point.clockStartSeconds) / 60.0, 0, 'f', 0);
                }
                values << text.toHtmlEscaped();
            }
        }
        if (values.isEmpty())
            continue;
        const QString prefix = several ? source->name().toHtmlEscaped() + QStringLiteral(": ") : QString();
        // Three values per line keep the readout narrow with many curves shown.
        QStringList rows;
        for (qsizetype i = 0; i < values.size(); i += 3)
            rows << values.mid(i, 3).join(QStringLiteral("  "));
        lines << QStringLiteral("<font color=\"%1\">%2%3</font>")
                     .arg((several ? source->color() : foreground).name(), prefix,
                          rows.join(QStringLiteral("<br>")));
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
    updateCurveEntries();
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

void TimelinePlot::setCursorSeconds(double seconds) noexcept
{
    if (std::isfinite(seconds))
        s_cursorHelper->setValue(xLabel(), "x", seconds);
    else
        s_cursorHelper->unsetValue(xLabel(), "x");
}

void TimelinePlot::setViewport(double fromSeconds, double toSeconds)
{
    if (!std::isfinite(fromSeconds) || !std::isfinite(toSeconds) || fromSeconds < 0) {
        qWarning() << "Invalid timeline viewport:" << fromSeconds << toSeconds;
        return;
    }
    if (fromSeconds > toSeconds)
        std::swap(fromSeconds, toSeconds);
    if (fromSeconds == toSeconds)
        toSeconds = fromSeconds + 1;
    setAutoRange(false);
    // Expand before moving either edge so disjoint ranges remain valid.
    m_x.setMax(float(std::max(double(m_x.max()), toSeconds)));
    m_x.setMin(float(fromSeconds));
    m_x.setMax(float(toSeconds));
}

void TimelinePlot::setLocationCorrection(const QVariantMap &location)
{
    const auto correction = math::LocationCorrection::fromJson(QJsonObject::fromVariantMap(location));
    m_locationCorrection = location;
    QHash<int, double> values;
    for (const auto curve : Weighting::allCurves)
        values.insert(int(curve), correction.correctionDb(curve));
    if (values == m_correctionDb)
        return;
    m_correctionDb = values;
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
    const bool haveCurves = snapshot->curves.size() == intervals.size();

    QVector<TimelinePoint> points;
    points.reserve(qsizetype(intervals.size()));
    quint64 previousEnd = intervals.front().firstSample;
    for (std::size_t i = 0; i < intervals.size(); ++i) {
        const auto &interval = intervals[i];
        points.append(pointFromInterval(interval, haveCurves ? &snapshot->curves[i] : nullptr,
                                        sampleRate, previousEnd));
        previousEnd = interval.firstSample + interval.sampleCount;
    }
    if (const double offset = sourceOffsetSeconds(source); offset != 0) {
        for (auto &point : points) {
            point.startSeconds += offset;
            point.endSeconds += offset;
            point.curveSeconds += offset;
            point.clockStartSeconds += offset;
        }
    }
    return points;
}

TimelinePoint TimelinePlot::pointFromInterval(const math::EnergyInterval &interval,
                                              const math::TimelineCurveValues *curves,
                                              unsigned int sampleRate, quint64 previousEnd) const
{
    TimelinePoint point;
    point.startSeconds = double(interval.firstSample) / sampleRate;
    point.endSeconds = double(interval.firstSample + interval.sampleCount) / sampleRate;
    point.gapBefore = (interval.quality & math::EnergyInterval::GapBefore) != 0 ||
                      interval.firstSample != previousEnd;
    point.invalid = interval.sampleCount == 0 || interval.invalidSampleCount != 0 ||
                    (!interval.a.available && !interval.c.available);
    if (interval.sampleCount != 0 && interval.invalidSampleCount == 0) {
        const auto level = [&](const math::WeightedInterval &weighted) {
            if (!weighted.available)
                return std::numeric_limits<double>::quiet_NaN();
            return 10.0 * std::log10(weighted.sumSquaredFullScale / interval.sampleCount) +
                   math::Calibration::splOffsetDb;
        };
        point.values[LeqA] = level(interval.a);
        point.values[LeqC] = level(interval.c);
        point.values[DifferenceCA] = point.values[LeqC] - point.values[LeqA];
    }
    if (curves) {
        using Value = math::TimelineCurveValues;
        const auto &values = curves->values;
        point.curveSeconds = curves->seconds;
        point.clockStartSeconds = values[Value::ClockStartSeconds];
        for (int curve = ClockA; curve < TimelineCurveCount; ++curve)
            point.values[std::size_t(curve)] = values[curveValue(curve)];
        for (std::size_t i = 0; i < math::occupationalDoseCount; ++i)
            point.dosePercent[i] = values[Value::DoseFirst + i];
    }
    return point;
}

QVector<TimelineTrace> TimelinePlot::timelineTraces(const Abstract::Source *source) const
{
    if (!source)
        return {};
    return timelineTraces(timelinePoints(source), source->color());
}

QVector<TimelineTrace> TimelinePlot::timelineTraces(const QVector<TimelinePoint> &points,
                                                    const QColor &sourceColor) const
{
    QVector<TimelineTrace> traces;
    if (points.isEmpty())
        return traces;
    // LAeq last, so the main level stays on top.
    for (int curve = TimelineCurveCount - 1; curve >= 0; --curve) {
        if (!curveDrawn(curve))
            continue;
        TimelineTrace trace;
        trace.curve = curve;
        trace.color = curveColor(curve, sourceColor);
        trace.opacity = curveOpacity(curve);
        const double correction = curveCorrection(curve);
        const bool running = runningCurve(curve);
        const bool clock = clockCurve(curve);
        QPolygonF run;
        double block = std::numeric_limits<double>::quiet_NaN();
        const auto closeRun = [&] {
            if (!run.isEmpty())
                trace.runs.append(run);
            run.clear();
        };
        for (const auto &point : points) {
            if (point.gapBefore)
                closeRun();
            const double value = point.values[std::size_t(curve)] + correction;
            if (!std::isfinite(value)) {
                // Running values persist between updates; interval levels do not.
                if (!running)
                    closeRun();
                continue;
            }
            const double x = running ? point.curveSeconds : (point.startSeconds + point.endSeconds) / 2;
            if (!std::isfinite(x))
                continue;
            // Each raster window starts its own running value.
            const bool sameBlock = point.clockStartSeconds == block ||
                                   (std::isnan(point.clockStartSeconds) && std::isnan(block));
            if (clock && !sameBlock) {
                closeRun();
                block = point.clockStartSeconds;
            }
            run.append(QPointF(x, value));
        }
        closeRun();
        if (!trace.runs.isEmpty())
            traces.append(trace);
    }
    return traces;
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
    const auto storedAxis = m_settings->reactValue<TimelinePlot, int>("timeAxis", this,
                                &TimelinePlot::timeAxisChanged, int(Automatic)).toInt();
    setTimeAxis(storedAxis >= Automatic && storedAxis <= Relative ? TimeAxisMode(storedAxis) : Automatic);
    m_profileKey = profileKey();
    loadCurves();
    setShowExceedance(m_settings->reactValue<TimelinePlot, bool>("showExceedance", this,
                        &TimelinePlot::showExceedanceChanged, true).toBool());
    setExceedanceColor(QColor(m_settings->value("exceedanceColor", QString()).toString()));
    connect(this, &TimelinePlot::exceedanceColorChanged, m_settings, [this] {
        m_settings->setValue("exceedanceColor", m_exceedanceColor.isValid() ?
                                                    m_exceedanceColor.name(QColor::HexArgb) : QString());
    });
    updateCurves();
}

void TimelinePlot::storeSettings() noexcept
{
    XYPlot::storeSettings();
    if (!m_settings)
        return;
    m_settings->setValue("autoRange", autoRange());
    m_settings->setValue("autoScale", autoScale());
    m_settings->setValue("timeAxis", int(m_timeAxis));
    m_settings->setValue(QStringLiteral("curves_") + m_profileKey, m_storedCurves);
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
    updateClock();
    updateLegend();
    m_decorations.update();
    double start = std::numeric_limits<double>::infinity();
    double end = -std::numeric_limits<double>::infinity();
    double low = std::numeric_limits<double>::infinity();
    double high = -std::numeric_limits<double>::infinity();
    for (const auto &source : visibleSources()) {
        const auto points = timelinePoints(source.get());
        for (const auto &point : points) {
            start = std::min(start, point.startSeconds);
            end = std::max(end, point.endSeconds);
        }
        const auto traces = timelineTraces(points, source->color());
        for (const auto &trace : traces) {
            for (const auto &run : trace.runs) {
                for (const auto &point : run) {
                    low = std::min(low, point.y());
                    high = std::max(high, point.y());
                }
            }
        }
    }
    if (!std::isfinite(start) || !std::isfinite(end)) {
        start = 0;
        end = 1;
    } else if (end <= start) {
        end = start + 1;
    }
    for (const auto &limit : std::as_const(m_limits)) {
        if (!curveDrawn(limit.curve))
            continue;
        low = std::min(low, limit.limitDb);
        high = std::max(high, limit.limitDb);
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
