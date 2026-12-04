#include "measurementreport.h"

#include <QAbstractTextDocumentLayout>
#include <QBuffer>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFont>
#include <QFontDatabase>
#include <QHash>
#include <QImage>
#include <QJsonArray>
#include <QLocale>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPainterPath>
#include <QPdfWriter>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextFragment>
#include <QTextOption>
#include <QTimeZone>
#include <QVariantMap>
#include <algorithm>
#include <cmath>
#include <limits>
#include <mutex>
#include <optional>

#include "assessment/assessment.h"
#include "assessment/assessmenttext.h"
#include "math/locationcorrection.h"
#include "reportlayout.h"
#include "reporttranslator.h"
#include "templateengine.h"

namespace report
{
namespace
{

using Model = QVariantMap;
using Models = QVariantList;

constexpr auto PageTemplate = "report";
constexpr auto TemplateSet = "default";
constexpr auto TemplateDirectory = ":/measurement/report/";
constexpr const char* ReportFontFiles[] = {":/fonts/Roboto/Regular.ttf", ":/fonts/Roboto/Bold.ttf",
                                           ":/fonts/Roboto/Italic.ttf", ":/fonts/Roboto/BoldItalic.ttf"};

// Each section is rendered from the partial "section-<id>" with the whole view model and reaches the page
// as {id, html}.
QString sectionTemplate(const QString& id)
{
    return "section-" + id;
}

bool finiteLevel(const QJsonValue& value)
{
    return value.isDouble() && std::isfinite(value.toDouble());
}

bool clippedRow(const QJsonObject& row)
{
    return row.value("clippedSamples").toString("0") != "0";
}

// A limit of the profile drawn as a dashed line in the colour of the curve it applies to.
struct ChartLimit {
    QString label;
    double db;
    QColor color;
};

// A clock-aligned assessment window with its caption, in three lengths for the width the window has on the chart.
struct ChartWindow {
    QDateTime start, end;
    QString full, medium, brief;
};

// The loudest peak of the recording, marked on the chart.
struct ChartMarker {
    bool valid = false;
    bool over = false;
    QDateTime utc;
    double db = 0;
    QString text;
};

// One curve of a chart: a level metric of the timeline rows of a point, shifted by its location correction.
struct ChartSeries {
    QJsonArray rows;
    QString metric;
    QColor color;
    double correction;
};

// What the chart needs besides the levels: the time zone of the clock axis, the assessment windows and the peak.
struct ChartOptions {
    QTimeZone zone;
    bool dated = false;
    QList<ChartWindow> windows;
    ChartMarker marker;
};

constexpr qint64 MillisecondsPerMinute = 60000;

// The first multiple of step at or after value (or at or before, with floor).
qint64 alignedTo(qint64 value, qint64 step, bool floor)
{
    const qint64 down = (value >= 0 ? value / step : -((-value + step - 1) / step)) * step;
    return floor || down == value ? down : down + step;
}

QString elided(QPainter& painter, const QString& text, double width)
{
    return painter.fontMetrics().elidedText(text, Qt::ElideRight, int(width));
}

// The chart as a PNG data URI; empty when there is nothing to plot. The x axis is the local clock when the
// archive knows the time of its first sample, otherwise the time since that sample. Time that was not recorded
// is hatched, assessment windows are separated and captioned, and the loudest peak is marked.
QString trendImage(const QList<ChartSeries>& series, const QList<ChartLimit>& limits, const ChartOptions& options,
                   const Translator& translator, const QLocale& locale, QString& error)
{
    struct Interval {
        double start, end;
    };
    QList<Interval> intervals;
    for (const auto& curve : series)
        for (const auto& value : curve.rows)
            intervals.append(
                {value.toObject().value("startSeconds").toDouble(), value.toObject().value("endSeconds").toDouble()});
    if (intervals.isEmpty())
        return {};
    std::stable_sort(intervals.begin(), intervals.end(),
                     [](const Interval& a, const Interval& b) { return a.start < b.start; });
    double low = std::numeric_limits<double>::infinity(), high = -low, end = 0;
    QDateTime origin;
    for (const auto& curve : series)
        for (const auto& value : curve.rows) {
            const auto point = value.toObject();
            end = std::max(end, point.value("endSeconds").toDouble());
            if (!origin.isValid()) {
                const auto first = QDateTime::fromString(point.value("startUtc").toString(), Qt::ISODateWithMs);
                if (first.isValid() && point.value("clockKnown").toBool())
                    origin = first.addMSecs(-qRound64(point.value("startSeconds").toDouble() * 1000.0));
            }
            if (finiteLevel(point.value(curve.metric))) {
                low = std::min(low, point.value(curve.metric).toDouble() + curve.correction);
                high = std::max(high, point.value(curve.metric).toDouble() + curve.correction);
            }
        }
    if (!std::isfinite(low) || end <= 0)
        return {};
    for (const auto& limit : limits) {
        low = std::min(low, limit.db);
        high = std::max(high, limit.db);
    }
    if (options.marker.valid) {
        low = std::min(low, options.marker.db);
        high = std::max(high, options.marker.db);
    }
    low = std::floor((low - 3) / 10) * 10;
    high = std::ceil((high + 3) / 10) * 10;
    high = std::max(high, low + 20);

    // The x axis in seconds since the first sample: the span of the recording, rounded out to whole clock ticks.
    const bool clock = origin.isValid();
    const qint64 offsetMs = clock ? qint64(options.zone.isValid() ? options.zone.offsetFromUtc(origin) : 0) * 1000 : 0;
    const qint64 originLocalMs = clock ? origin.toMSecsSinceEpoch() + offsetMs : 0;
    double axisFrom = 0, axisTo = end, timeStep = 1;
    qint64 stepMs = MillisecondsPerMinute;
    if (clock) {
        for (const qint64 minutes : {1, 2, 5, 10, 15, 30, 60, 120, 180, 360, 720}) {
            stepMs = minutes * MillisecondsPerMinute;
            if (end * 1000.0 / double(stepMs) <= 7)
                break;
        }
        const qint64 roundMs = std::min(stepMs, 30 * MillisecondsPerMinute);
        axisFrom = double(alignedTo(originLocalMs, roundMs, true) - originLocalMs) / 1000.0;
        axisTo = double(alignedTo(originLocalMs + qRound64(end * 1000.0), roundMs, false) - originLocalMs) / 1000.0;
    } else {
        const bool secondsAxis = end < 120;
        for (const double candidate :
             {1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0, 300.0, 600.0, 900.0, 1800.0, 3600.0, 7200.0})
            if ((secondsAxis || candidate >= 60) && end / candidate <= 8) {
                timeStep = candidate;
                break;
            }
        if (end / timeStep > 8)
            timeStep = std::ceil(end / 8 / 3600) * 3600;
    }
    const bool secondsAxis = !clock && end < 120;

    QImage image(1280, 420, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::white);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setFont(QFont(reportFontFamily(), 17));
    const bool captions = clock && !options.windows.isEmpty();
    const QRectF plot(95, captions ? 52 : 25, 1130, captions ? 293 : 320);
    const auto y = [&](double db) { return plot.bottom() - (db - low) / (high - low) * plot.height(); };
    const auto x = [&](double seconds) {
        return plot.left() + (seconds - axisFrom) / (axisTo - axisFrom) * plot.width();
    };
    const auto seconds = [&](const QDateTime& utc) {
        return double(utc.toMSecsSinceEpoch() - origin.toMSecsSinceEpoch()) / 1000.0;
    };

    // Time that has no row: before the first and after the last interval of the recording and every gap between.
    painter.setPen(Qt::NoPen);
    painter.setBrush(QBrush(QColor("#b4bfc6"), Qt::BDiagPattern));
    double covered = axisFrom, widest = 0, widestFrom = 0;
    const auto hatch = [&](double from, double to) {
        if (to - from <= 0.001)
            return;
        painter.drawRect(QRectF(x(from), plot.top(), x(to) - x(from), plot.height()));
        if (x(to) - x(from) > widest) {
            widest = x(to) - x(from);
            widestFrom = from;
        }
    };
    for (const auto& interval : intervals) {
        hatch(covered, interval.start);
        covered = std::max(covered, interval.end);
    }
    hatch(covered, axisTo);
    painter.setBrush(Qt::NoBrush);

    const double dbStep = high - low > 60 ? 20 : 10;
    for (double db = low; db <= high + 0.001; db += dbStep) {
        painter.setPen(QColor("#dde4e8"));
        painter.drawLine(QPointF(plot.left(), y(db)), QPointF(plot.right(), y(db)));
        painter.setPen(QColor("#465661"));
        painter.drawText(QRectF(0, y(db) - 13, 80, 26), Qt::AlignRight, locale.toString(db, 'f', 0));
    }
    painter.drawText(QRectF(plot.left(), captions ? 28 : 0, 80, 22), Qt::AlignLeft, "dB");
    if (clock) {
        const bool dated = options.dated;
        for (qint64 tick = alignedTo(originLocalMs + qRound64(axisFrom * 1000.0), stepMs, false);
             double(tick - originLocalMs) / 1000.0 <= axisTo + 0.001; tick += stepMs) {
            const double position = x(double(tick - originLocalMs) / 1000.0);
            painter.setPen(QColor("#e8edf0"));
            painter.drawLine(QPointF(position, plot.top()), QPointF(position, plot.bottom()));
            painter.setPen(QColor("#465661"));
            painter.drawText(
                QRectF(position - 70, plot.bottom() + 6, 140, 30), Qt::AlignCenter,
                QDateTime::fromMSecsSinceEpoch(tick, QTimeZone::UTC).toString(dated ? "dd.MM. HH:mm" : "HH:mm"));
        }
    } else {
        for (double position = 0; position <= end + 0.001; position += timeStep)
            painter.drawText(QRectF(x(position) - 55, 350, 110, 30), Qt::AlignCenter,
                             locale.toString(secondsAxis ? position : position / 60, 'f', 0));
    }
    if (widest > 170) {
        painter.setPen(QColor("#6a7a84"));
        painter.setFont(QFont(reportFontFamily(), 14));
        painter.drawText(QRectF(x(widestFrom) + 4, plot.bottom() - 26, widest - 8, 24),
                         Qt::AlignLeft | Qt::AlignVCenter, translator.translate("report", "not recorded"));
        painter.setFont(QFont(reportFontFamily(), 17));
    }

    // Window boundaries and captions.
    if (captions) {
        painter.setFont(QFont(reportFontFamily(), 14, QFont::Bold));
        for (const auto& window : options.windows) {
            const double from = std::clamp(seconds(window.start), axisFrom, axisTo);
            const double to = std::clamp(seconds(window.end), axisFrom, axisTo);
            if (to - from <= 0)
                continue;
            const QRectF band(x(from), 25, x(to) - x(from), 22);
            painter.setPen(QPen(QColor("#9fb3bf"), 1));
            painter.setBrush(QColor("#eaf0f3"));
            painter.drawRect(band);
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QColor("#23343e"));
            const auto& text = band.width() >= 330 ? window.full : band.width() >= 150 ? window.medium : window.brief;
            if (band.width() >= 60)
                painter.drawText(band.adjusted(4, 0, -4, 0), Qt::AlignCenter, elided(painter, text, band.width() - 8));
            painter.setPen(QPen(QColor("#6a7a84"), 1.5, Qt::DotLine));
            painter.drawLine(QPointF(band.right(), plot.top()), QPointF(band.right(), plot.bottom()));
        }
        painter.setFont(QFont(reportFontFamily(), 17));
    }
    for (const auto& limit : limits) {
        painter.setPen(QPen(limit.color, 2, Qt::DashLine));
        painter.drawLine(QPointF(plot.left(), y(limit.db)), QPointF(plot.right(), y(limit.db)));
        painter.setPen(limit.color);
        painter.drawText(QRectF(plot.left(), y(limit.db) - 24, plot.width() - 6, 22), Qt::AlignRight | Qt::AlignBottom,
                         limit.label);
    }
    for (const auto& curve : series)
        for (const auto& value : curve.rows) {
            const auto point = value.toObject();
            if (!clippedRow(point))
                continue;
            const double left = x(point.value("startSeconds").toDouble());
            const double right = x(point.value("endSeconds").toDouble());
            painter.fillRect(QRectF(left, plot.top(), std::max(2.0, right - left), plot.height()), QColor("#f6dcd6"));
        }
    painter.setPen(QColor("#465661"));
    const auto axisTitle =
        !clock ? (secondsAxis ? translator.translate("report", "Seconds since first archived sample")
                              : translator.translate("report", "Minutes since first archived sample"))
        : options.zone.isValid()
            ? translator.translate("report", "Local time (%1)").arg(QString::fromLatin1(options.zone.id()))
            : translator.translate("report", "Time (UTC)");
    painter.drawText(QRectF(plot.left(), 385, plot.width(), 30), Qt::AlignCenter, axisTitle);
    for (const auto& curve : series) {
        painter.setPen(QPen(curve.color, 3));
        QPainterPath path;
        bool connected = false;
        double previousEnd = 0;
        for (const auto& value : curve.rows) {
            const auto point = value.toObject();
            if ((!point.value("inputClean").toBool() && !clippedRow(point)) ||
                !finiteLevel(point.value(curve.metric))) {
                connected = false;
                continue;
            }
            const double start = point.value("startSeconds").toDouble();
            const double finish = point.value("endSeconds").toDouble();
            const QPointF next(x((start + finish) / 2), y(point.value(curve.metric).toDouble() + curve.correction));
            if (!connected || start > previousEnd + 0.001)
                path.moveTo(next);
            else
                path.lineTo(next);
            painter.drawEllipse(next, 3, 3);
            previousEnd = finish;
            connected = true;
        }
        painter.drawPath(path);
    }
    if (clock && options.marker.valid) {
        const double at = seconds(options.marker.utc);
        if (at >= axisFrom && at <= axisTo) {
            const QColor color = options.marker.over ? QColor("#9b1c1c") : QColor("#34444d");
            const QPointF center(x(at), y(options.marker.db));
            QPainterPath diamond;
            diamond.moveTo(center + QPointF(0, -9));
            diamond.lineTo(center + QPointF(9, 0));
            diamond.lineTo(center + QPointF(0, 9));
            diamond.lineTo(center + QPointF(-9, 0));
            diamond.closeSubpath();
            painter.setPen(QPen(Qt::white, 2));
            painter.setBrush(color);
            painter.drawPath(diamond);
            painter.setBrush(Qt::NoBrush);
            painter.setFont(QFont(reportFontFamily(), 14, QFont::Bold));
            const double width = painter.fontMetrics().horizontalAdvance(options.marker.text) + 16;
            QRectF box(center.x() - 16 - width, std::max(plot.top() + 2, center.y() - 11), width, 24);
            if (box.left() < plot.left() + 2)
                box.moveLeft(center.x() + 16);
            painter.setPen(QPen(color, 1.5));
            painter.setBrush(Qt::white);
            painter.drawRect(box);
            painter.setBrush(Qt::NoBrush);
            painter.setPen(color);
            painter.drawText(box, Qt::AlignCenter, options.marker.text);
        }
    }
    painter.end();
    QByteArray bytes;
    QBuffer buffer(&bytes);
    if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG")) {
        error = translator.translate("report", "Cannot encode the level chart.");
        return {};
    }
    return "data:image/png;base64," + QString::fromLatin1(bytes.toBase64());
}

QJsonObject findPoint(const QJsonArray& array, const QJsonValue& id)
{
    for (const auto& value : array)
        if (value.toObject().value("id") == id)
            return value.toObject();
    return QJsonObject{};
}

// Clipped levels and observed-energy bounds of partial clock windows are lower bounds.
QString atLeast(const QJsonObject& rule)
{
    return (rule.value("lowerBound").toBool() || rule.value("assessedWindow") == QJsonValue("observed-energy")) &&
                   finiteLevel(rule.value("observedDb"))
               ? QString::fromUtf8("≥ ")
               : QString();
}

QString clockText(double seconds)
{
    const auto whole = qint64(std::floor(std::max(0.0, seconds)));
    const auto rest = QString(":%1").arg(whole % 60, 2, 10, QChar('0'));
    return whole >= 3600 ? QString("%1:%2").arg(whole / 3600).arg(whole / 60 % 60, 2, 10, QChar('0')) + rest
                         : QString::number(whole / 60) + rest;
}

QJsonValue checkDeviation(const QJsonObject& observation)
{
    if (observation.value("kind") == "captured-observation") {
        if (!observation.value("levelsAvailable").toBool())
            return {};
        return observation.value("evidence").toObject().value("deviationDb");
    }
    return observation.value("deviationDb");
}

QJsonValue checkSetting(const QJsonObject& observation, const char* external, const char* captured)
{
    return observation.value("kind") == "captured-observation"
               ? observation.value("evidence").toObject().value(captured)
               : observation.value(external);
}

QTimeZone parseTimeZone(const QJsonValue& value)
{
    const auto zoneId = value.toString();
    if (zoneId.isEmpty())
        return QTimeZone();
    const QTimeZone zone(zoneId.toUtf8());
    return zone.isValid() ? zone : QTimeZone();
}

// The time zone the recording was measured in; invalid when none was captured.
QTimeZone measurementZone(const QJsonObject& evidence)
{
    if (const auto zone = parseTimeZone(evidence.value("measurementTimeZone")); zone.isValid())
        return zone;
    for (const auto& point : evidence.value("points").toArray())
        if (const auto zone = parseTimeZone(point.toObject().value("measurementTimeZone")); zone.isValid())
            return zone;
    return QTimeZone();
}

// Whether the recording runs over midnight of its time zone; its times then carry the date.
bool crossesMidnight(const QJsonObject& evidence)
{
    const auto start = QDateTime::fromString(evidence.value("startedUtc").toString(), Qt::ISODateWithMs);
    const auto end = QDateTime::fromString(evidence.value("endedUtc").toString(), Qt::ISODateWithMs);
    if (!start.isValid() || !end.isValid())
        return false;
    const auto zone = measurementZone(evidence);
    return zone.isValid() ? start.toTimeZone(zone).date() != end.toTimeZone(zone).date()
                          : start.toUTC().date() != end.toUTC().date();
}

// Language, number formatting and the frozen snapshot parts shared by all report sections.
struct ReportContext {
    explicit ReportContext(const QJsonObject& snapshotObject)
        : snapshot(snapshotObject), language(snapshotObject.value("language").toString()), translator(language),
          locale(language), measurement(snapshotObject.value("measurement").toObject()),
          profile(measurement.value("profile").toObject()),
          assessment(measurement.value("profileAssessment").toObject()),
          evidence(measurement.value("recordingEvidence").toObject()),
          recorded(snapshotObject.value("measurementDataAvailable").toBool()),
          audience(profile.value("kind") == "audience"), datedTimes(crossesMidnight(evidence)),
          zone(measurementZone(evidence))
    {
    }

    QString translate(const char* context, const char* source) const { return translator.translate(context, source); }

    QString number(const QJsonValue& value, int precision = 1) const
    {
        if (finiteLevel(value))
            return locale.toString(value.toDouble(), 'f', precision);
        if (value.isString() && !value.toString().isEmpty())
            return value.toString();
        return translate("report", "unavailable");
    }

    QString withUnit(const QJsonValue& value, const QString& unit, int precision = 1) const
    {
        const auto formatted = number(value, precision);
        return formatted == translate("report", "unavailable") ? formatted : formatted + unit;
    }

    // A registered assessment text with the values it was stored with, translated.
    QString storedText(const assessment::StoredText& stored) const
    {
        auto text = translator.translate("report", stored.sourceText);
        for (const auto& argument : stored.arguments)
            text = text.arg(argument);
        return text;
    }

    // A registered assessment text with its values, translated.
    QString registeredText(assessment::Text text, const QStringList& arguments = {}) const
    {
        auto result = translate("report", assessment::sourceText(text));
        for (const auto& argument : arguments)
            result = result.arg(argument);
        return result;
    }

    QString metricName(const QString& metric) const
    {
        const QHash<QString, QString> names{{"leqADb", "LAeq"},
                                            {"leqCDb", "LCeq"},
                                            {"leqZDb", "LZeq"},
                                            {"clock30mA", "LAeq 30 min"},
                                            {"clock30mC", "LCeq 30 min"},
                                            {"sampledPeakCDb", registeredText(assessment::Text::MetricSampledPeakC)},
                                            {"lcpeakInterpolatedEstimateDb", "LCpeak"},
                                            {"fastMaximumADb", "LAFmax"},
                                            {"slowMaximumADb", "LASmax"},
                                            {"rollingLeqADb", registeredText(assessment::Text::MetricRollingLeqA)},
                                            {"rollingLeqCDb", registeredText(assessment::Text::MetricRollingLeqC)},
                                            {"laeDb", "LAE"},
                                            {"lex8hDb", "LEX,8h"},
                                            {"twaDb", "TWA"}};
        return names.value(metric, metric);
    }

    // The label of a rule result. The labels of a built-in profile are source texts of the profile catalog.
    // A custom profile stores its own labels, or the registered label of the metric, which is translated.
    QString ruleName(const QJsonObject& rule) const
    {
        const auto label = rule.value("label").toString();
        if (label.isEmpty()) {
            const auto metric = rule.value("metric").toString();
            if ((metric == "rollingLeqADb" || metric == "rollingLeqCDb") && rule.value("windowMinutes").toInt() > 0)
                return registeredText(
                    assessment::Text::RollingLeqWindow,
                    {metric == "rollingLeqCDb" ? "C" : "A", QString::number(rule.value("windowMinutes").toInt())});
            return metricName(metric);
        }
        if (profile.value("id") != "custom")
            return profileString(label);
        const auto stored = assessment::parseText(label);
        return stored ? storedText(*stored) : label;
    }

    // Built-in profile texts are source texts of the profile catalog; the text of a custom profile is
    // user text and is shown as stored.
    QString profileString(const QString& text) const
    {
        if (text.isEmpty() || profile.value("id") == "custom")
            return text;
        return translator.translate("profile", text.toUtf8().constData());
    }

    QString profileText(const char* key) const
    {
        return profileString(profile.value(QLatin1StringView(key)).toString());
    }

    // The assessment stores English sentences, with the values of the placeholders filled in; a text that
    // is none of them is translated as it is (and reported missing).
    QString reasonText(const QString& reason) const
    {
        const auto stored = assessment::parseText(reason);
        if (!stored)
            return translator.translate("report", reason.toUtf8().constData());
        return storedText(*stored);
    }

    // A UTC instant with its date, in the measurement's time zone, or in UTC when none was captured.
    QString stamp(const QJsonValue& value) const
    {
        const auto date = QDateTime::fromString(value.toString(), Qt::ISODateWithMs);
        if (!date.isValid())
            return translate("report", "unavailable");
        return zone.isValid() ? date.toTimeZone(zone).toString("yyyy-MM-dd HH:mm:ss")
                              : date.toUTC().toString("yyyy-MM-dd HH:mm:ss 'UTC'");
    }

    // A UTC instant in the measurement's own time zone, as the clock windows show it, with the date when the
    // recording crosses midnight. Without a captured zone the time stays UTC and says so.
    QString localTime(const QJsonValue& value, const QTimeZone& timeZone) const
    {
        const auto date = QDateTime::fromString(value.toString(), Qt::ISODateWithMs);
        if (!date.isValid())
            return translate("report", "unavailable");
        const auto shown = timeZone.isValid() ? date.toTimeZone(timeZone) : date.toUTC();
        const auto time = shown.toString(timeZone.isValid() ? "HH:mm:ss" : "HH:mm:ss 'UTC'");
        return datedTimes ? locale.toString(shown.date(), QLocale::ShortFormat) + " " + time : time;
    }

    QString localTime(const QJsonValue& value, const QJsonValue& timeZone) const
    {
        const auto pointZone = parseTimeZone(timeZone);
        return localTime(value, pointZone.isValid() ? pointZone : zone);
    }

    // A span between two UTC instants in the measurement's time zone, or an empty string without both.
    QString localSpan(const QJsonValue& start, const QJsonValue& end, const QJsonValue& timeZone) const
    {
        const auto valid = [](const QJsonValue& value) {
            return QDateTime::fromString(value.toString(), Qt::ISODateWithMs).isValid();
        };
        return valid(start) && valid(end)
                   ? localTime(start, timeZone) + QString::fromUtf8(" – ") + localTime(end, timeZone)
                   : QString();
    }

    QString inputGain(const QJsonValue& value) const
    {
        const auto gain = value.toObject();
        const auto dB = [&](const char* key) { return number(gain.value(key)) + " dB"; };
        const bool channel = gain.value("channel").isDouble(), device = gain.value("device").isDouble();
        if (channel && device)
            return translate("report", "channel ") + dB("channel") + translate("report", ", device ") + dB("device");
        return channel ? dB("channel") : device ? dB("device") : translate("report", "not readable");
    }

    const QJsonObject snapshot;
    const QString language;
    const Translator translator;
    const QLocale locale;
    const QJsonObject measurement;
    const QJsonObject profile;
    const QJsonObject assessment;
    const QJsonObject evidence;
    const bool recorded;
    const bool audience;
    const bool datedTimes;
    const QTimeZone zone;
};

// One measurement point of the frozen snapshot with its evidence and calibrator checks.
struct PointReport {
    QJsonObject point;
    QJsonObject setup;
    QJsonObject chain;
    QJsonObject location;
    QJsonObject data;
    QJsonObject result;
    QJsonObject timeline;
    QString name;
    QJsonObject pre;
    QJsonObject post;
};

// A duration as h:mm:ss with its unit, or m:ss for less than an hour.
QString durationText(const ReportContext& ctx, const QJsonValue& seconds)
{
    if (!finiteLevel(seconds))
        return ctx.number(seconds);
    return clockText(seconds.toDouble()) + (seconds.toDouble() >= 3600 ? " h" : " min");
}

// The state of a rule or of the whole assessment. The symbol is a glyph of the report font; the border style of
// the template carries the state as well, so a black-and-white print stays unambiguous.
Model statusModel(const QString& value)
{
    const bool over = value == "over-limit", warning = value == "warning", under = value == "under-limit";
    return {{"under", under},
            {"over", over},
            {"warning", warning},
            {"key", over      ? "over"
                    : warning ? "warning"
                    : under   ? "under"
                              : "unavailable"},
            {"symbol", over      ? QString::fromUtf8("×")
                       : warning ? QString("!")
                       : under   ? QString::fromUtf8("√")
                                 : QString::fromUtf8("–")}};
}

// The longest recorded duration of the points.
QString recordingDuration(const ReportContext& ctx)
{
    double longest = 0;
    for (const auto& point : ctx.evidence.value("points").toArray())
        longest = std::max(longest, point.toObject().value("durationSeconds").toDouble());
    return durationText(ctx, QJsonValue(longest));
}

Model metadataModel(const ReportContext& ctx)
{
    QStringList cancellations;
    if (!ctx.recorded)
        for (const auto& event : ctx.snapshot.value("journal").toArray())
            if (event.toObject().value("kind") == "measurement-preparation-cancelled")
                cancellations.append(event.toObject().value("payload").toObject().value("reason").toString());
    const auto job = ctx.snapshot.value("job").toObject();
    return {{"job", job.value("name").toString()},
            {"venue", job.value("venue").toString()},
            {"client", job.value("client").toString()},
            {"name", ctx.measurement.value("name").toString()},
            {"operator", ctx.measurement.value("operatorName").toString()},
            {"profile", ctx.profileText("name")},
            {"revision", ctx.number(ctx.profile.value("revision"), 0)},
            {"start", ctx.recorded ? ctx.stamp(ctx.evidence.value("startedUtc")) : QString()},
            {"end", ctx.recorded ? ctx.stamp(ctx.evidence.value("endedUtc")) : QString()},
            {"duration", ctx.recorded ? recordingDuration(ctx) : QString()},
            {"prepared", ctx.recorded ? QString() : ctx.stamp(ctx.measurement.value("createdUtc"))},
            {"cancellations", cancellations}};
}

PointReport pointReport(const ReportContext& ctx, const QJsonObject& point)
{
    PointReport report;
    const auto id = point.value("id");
    report.point = point;
    report.setup = point.value("snapshot").toObject();
    report.chain = report.setup.value("chain").toObject();
    report.location = report.chain.value("audienceLocation").toObject();
    report.data = findPoint(ctx.evidence.value("points").toArray(), id);
    report.result = findPoint(ctx.assessment.value("points").toArray(), id);
    report.timeline = findPoint(ctx.snapshot.value("reportTimelines").toArray(), id);
    report.name = report.setup.value("name").toString();
    return report;
}

// The local time of the recorded LCpeak, or an empty string when the archive did not record one.
QString peakTime(const ReportContext& ctx, const PointReport& report)
{
    const auto utc = report.data.value("lcpeakPeakUtc");
    if (!QDateTime::fromString(utc.toString(), Qt::ISODateWithMs).isValid())
        return {};
    return ", " + ctx.localTime(utc, report.data.value("measurementTimeZone"));
}

// Recorded values or limits of the point for the overview table.
QString pointValues(const ReportContext& ctx, const PointReport& report)
{
    QString values;
    for (const auto& ruleValue : report.result.value("rules").toArray()) {
        const auto rule = ruleValue.toObject();
        if (!values.isEmpty())
            values += "\n";
        values += ctx.ruleName(rule) + ": " + atLeast(rule) + ctx.number(rule.value("observedDb")) + " / " +
                  ctx.number(rule.value("limitDb")) + " " + rule.value("unit").toString("dB");
        if (rule.value("dosePercent").isDouble())
            values += ctx.translate("report", " / dose ") +
                      (rule.value("lowerBound").toBool() ? QString::fromUtf8("≥ ") : QString()) +
                      ctx.number(rule.value("dosePercent")) + " %";
    }
    if (values.isEmpty() && ctx.recorded)
        values = "LAeq: " + ctx.number(report.data.value("leqADb")) + " dB(A)\n" + QStringLiteral("LCpeak: ") +
                 ctx.number(report.data.value("lcpeakInterpolatedEstimateDb")) + " dB(C)" + peakTime(ctx, report);
    return values;
}

Model checkRow(const ReportContext& ctx, const QJsonObject& observation, bool outdated)
{
    const auto measured = observation.value("evidence").toObject();
    const bool levels = observation.value("levelsAvailable").toBool();
    const auto gain = observation.value("inputGain");
    return {{"after", observation.value("phase") == "post"},
            {"outdated", outdated},
            {"observed", ctx.stamp(observation.value("observedUtc"))},
            {"reference", ctx.number(measured.value("referenceDb"))},
            {"reading", ctx.number(levels ? measured.value("leqDb") : QJsonValue())},
            {"deviation", ctx.number(levels ? measured.value("deviationDb") : QJsonValue(), 2)},
            {"range", ctx.number(observation.value("stabilityAvailable").toBool() ? measured.value("stabilityRangeDb")
                                                                                  : QJsonValue(),
                                 2)},
            {"sourceCalibration", observation.value("provenance") == "source-calibration"},
            {"operator", observation.value("operatorName").toString()},
            {"calibrator", observation.value("calibrator").toString()},
            {"evidenceReference", observation.value("evidenceReference").toString()},
            {"clipped", ctx.number(measured.value("clippedSampleCount"))},
            {"invalid", ctx.number(measured.value("invalidSampleCount"))},
            {"duration", ctx.withUnit(observation.value("durationSeconds"), " s")},
            {"inputGain", gain.isObject() ? ctx.inputGain(gain.toObject().value("end")) : QString()},
            {"digest", observation.value("capturedDigest").toString()}};
}

// The deviation between the current post and pre check, when both used the same calibrator and setting.
QString deviationText(const ReportContext& ctx, const PointReport& report)
{
    const auto& pre = report.pre;
    const auto& post = report.post;
    const auto before = checkDeviation(pre), after = checkDeviation(post);
    const bool comparable =
        finiteLevel(before) && finiteLevel(after) && pre.value("calibrator") == post.value("calibrator") &&
        checkSetting(pre, "referenceDb", "referenceDb") == checkSetting(post, "referenceDb", "referenceDb") &&
        checkSetting(pre, "frequencyHz", "nominalFrequencyHz") ==
            checkSetting(post, "frequencyHz", "nominalFrequencyHz");
    return comparable ? ctx.number(after.toDouble() - before.toDouble(), 2) : QString();
}

// Also records the current (not outdated) pre and post observations of the report.
Model checksModel(const ReportContext& ctx, PointReport& report)
{
    Models rows;
    for (const auto& checkValue : report.point.value("checks").toArray()) {
        const auto check = checkValue.toObject();
        const auto observation = check.value("observation").toObject();
        const bool outdated = check.value("outdated").toBool();
        if (!outdated)
            (observation.value("phase") == "post" ? report.post : report.pre) = observation;
        rows.append(checkRow(ctx, observation, outdated));
    }
    const auto observations = report.point.value("checks").toArray();
    const bool hasRange = std::any_of(observations.begin(), observations.end(), [](const QJsonValue& check) {
        return check.toObject().value("observation").toObject().value("stabilityAvailable").toBool();
    });
    return {{"rows", rows}, {"hasRange", hasRange}, {"deviation", deviationText(ctx, report)}};
}

Model locationModel(const QJsonObject& location)
{
    if (location.isEmpty())
        return {};
    return {{"measurementLocation", location.value("measurementLocation").toString()},
            {"reference", location.value("referenceLocation").toString()},
            {"direct", location.value("method") == "direct"},
            {"evidence", location.value("evidence").toString()}};
}

Models correctionRows(const ReportContext& ctx, const QJsonObject& location)
{
    Models rows;
    if (location.isEmpty())
        return rows;
    const auto correction = math::LocationCorrection::fromJson(location);
    for (const auto curve : Weighting::allCurves) {
        const QString name = Weighting::curveName(curve);
        rows.append(Model{{"weighting", name},
                          {"reference", location.value("referenceLocation").toString()},
                          {"correction", ctx.number(correction.correctionDb(curve)) + " dB(" + name + ")"}});
    }
    return rows;
}

// The time from the calibration check to the start of the recording, empty when either is unknown.
QString ageText(const ReportContext& ctx, const QJsonValue& from, const QJsonValue& to)
{
    const auto start = QDateTime::fromString(from.toString(), Qt::ISODateWithMs);
    const auto end = QDateTime::fromString(to.toString(), Qt::ISODateWithMs);
    if (!start.isValid() || !end.isValid() || end < start)
        return {};
    const double seconds = double(start.secsTo(end));
    return seconds >= 2 * 86400 ? ctx.number(QJsonValue(seconds / 86400)) + " d"
                                : durationText(ctx, QJsonValue(seconds));
}

Model calibrationModel(const ReportContext& ctx, const PointReport& report)
{
    if (!report.chain.contains("acousticCalibration"))
        return {};
    const auto calibration = report.chain.value("acousticCalibration").toObject();
    QJsonValue originalCheckTime;
    for (const auto& entry : report.point.value("checks").toArray())
        if (entry.toObject().value("id") == calibration.value("checkId"))
            originalCheckTime = entry.toObject().value("observation").toObject().value("observedUtc");
    return {{"gain", ctx.number(report.chain.value("sourceSnapshot").toObject().value("gain"), 3)},
            {"pressure", ctx.number(calibration.value("pascalsPerFullScale"), 6)},
            {"basedOn", ctx.stamp(originalCheckTime)},
            {"age", ageText(ctx, originalCheckTime, ctx.evidence.value("startedUtc"))},
            {"digest", calibration.value("capturedDigest").toString()}};
}

// No location correction: every weighting is shown unchanged.
bool correctionsAreZero(const QJsonObject& location)
{
    if (location.isEmpty())
        return true;
    const auto correction = math::LocationCorrection::fromJson(location);
    for (const auto curve : Weighting::allCurves)
        if (correction.correctionDb(curve) != 0)
            return false;
    return true;
}

Model chainModel(const ReportContext& ctx, const PointReport& report)
{
    return {{"microphone", report.chain.value("microphone").toString()},
            {"interface", report.chain.value("interface").toString()},
            {"calibrator", report.chain.value("calibrator").toString()},
            {"location", locationModel(report.location)},
            {"noCorrection", correctionsAreZero(report.location)},
            {"corrections", correctionRows(ctx, report.location)},
            {"calibration", calibrationModel(ctx, report)}};
}

// How the metric of a rule is evaluated, in words.
QString basisText(const ReportContext& ctx, const QString& metric, const QString& assessedWindow = {})
{
    const auto basis = assessment::metricBasis(metric);
    if (basis == "recording")
        return ctx.translate("report", "Whole recording");
    if (basis == "recording-maximum")
        return ctx.translate("report", "Maximum of the recording");
    if (basis == "clock-30-minute") {
        if (assessedWindow == "complete")
            return ctx.translate("report", "Loudest clock-aligned 30-minute window");
        if (assessedWindow == "running")
            return ctx.translate("report", "Running clock-aligned 30-minute window");
        if (assessedWindow == "observed-energy")
            return ctx.translate("report", "Observed energy of a clock-aligned 30-minute window");
        return ctx.translate("report", "Clock-aligned 30-minute window");
    }
    if (basis == "sliding")
        return ctx.translate("report", "Sliding window");
    if (basis == "recording-dose")
        return ctx.translate("report", "Dose of the recording");
    if (basis == "recording-contribution")
        return ctx.translate("report", "Contribution to LEX,8h");
    if (basis == "recording-exposure")
        return ctx.translate("report", "Exposure of the recording");
    return {};
}

// The time of the value a rule compares: the instant of a peak or maximum, or the window that holds it.
// A time the recording did not capture (an older recording, an uncertain clock) is reported as missing.
struct RuleTime {
    QString text;
    bool missing = false;
};

RuleTime ruleTime(const ReportContext& ctx, const PointReport& report, const QJsonObject& rule)
{
    const auto metric = rule.value("metric").toString();
    const auto& data = report.data;
    const auto zone = data.value("measurementTimeZone");
    const auto levels = data.value("profileLevels").toObject();
    QString text;
    bool expected = true;
    if (metric == "lcpeakInterpolatedEstimateDb" || metric == "fastMaximumADb" || metric == "slowMaximumADb") {
        const char* key = metric == "fastMaximumADb"   ? "fastMaximumAUtc"
                          : metric == "slowMaximumADb" ? "slowMaximumAUtc"
                                                       : "lcpeakPeakUtc";
        const auto instant = data.value(QLatin1StringView(key));
        if (QDateTime::fromString(instant.toString(), Qt::ISODateWithMs).isValid())
            text = ctx.localTime(instant, zone);
    } else if (metric == "clock30mA" || metric == "clock30mC") {
        const auto window = levels.value(metric).toObject();
        const auto assessed = rule.value("assessedWindow").toString();
        if (assessed == "complete")
            text = ctx.localSpan(window.value("maximumCompleteStartUtc"), window.value("maximumCompleteEndUtc"), zone);
        else if (assessed == "running")
            text = ctx.localSpan(window.value("currentStartUtc"), window.value("currentEndUtc"), zone);
        else
            expected = false;
    } else if (metric == "rollingLeqADb" || metric == "rollingLeqCDb") {
        const auto window = levels
                                .value(QStringLiteral("rolling%1m%2")
                                           .arg(rule.value("windowMinutes").toInt())
                                           .arg(metric == "rollingLeqCDb" ? "C" : "A"))
                                .toObject();
        text = ctx.localSpan(window.value("maximumStartUtc"), window.value("maximumEndUtc"), zone);
    } else {
        expected = false;
    }
    if (text.isEmpty() && expected)
        return {ctx.translate("report", "Time not recorded"), true};
    return {text, false};
}

// One decimal, more when the shown level would equal the limit although the level does not.
int comparisonPrecision(const QJsonValue& observed, const QJsonValue& limit)
{
    if (!finiteLevel(observed) || !finiteLevel(limit) || observed.toDouble() == limit.toDouble())
        return 1;
    int precision = 1;
    while (precision < 3) {
        const double scale = std::pow(10.0, precision);
        if (std::round(observed.toDouble() * scale) != std::round(limit.toDouble() * scale))
            break;
        ++precision;
    }
    return precision;
}

// How far the value of a rule is from its limit: "7.5 dB over limit" or "13.8 dB under limit". Empty where the
// distance has no meaning (a lower bound, observed energy of a partial window, a dose).
struct Reserve {
    QString text;
    bool over = false;
    bool valid = false;
};

Reserve reserveOf(const ReportContext& ctx, const QJsonObject& rule, int precision)
{
    Reserve reserve;
    const auto observed = rule.value("observedDb"), limit = rule.value("limitDb");
    if (!finiteLevel(observed) || !finiteLevel(limit) || rule.value("lowerBound").toBool() ||
        rule.value("assessedWindow") == QJsonValue("observed-energy") || rule.value("dosePercent").isDouble())
        return reserve;
    const double scale = std::pow(10.0, precision);
    const double margin = std::round((limit.toDouble() - observed.toDouble()) * scale) / scale;
    reserve.valid = true;
    reserve.over = margin < 0;
    const auto amount = ctx.number(QJsonValue(std::abs(margin)), precision);
    reserve.text = reserve.over ? ctx.translate("report", "%1 dB over limit").arg(amount)
                                : ctx.translate("report", "%1 dB under limit").arg(amount);
    return reserve;
}

// The reserve bar: the filled part grows with the level, the dark tick marks the limit at three quarters. The
// cells are percentages of a table (rich text has no shapes); a zero cell is left out by the template.
Model barModel(const QJsonObject& rule, const Reserve& reserve)
{
    const auto observed = rule.value("observedDb"), limit = rule.value("limitDb");
    if (!reserve.valid || !finiteLevel(observed) || !finiteLevel(limit))
        return {{"show", false}, {"a", 0}, {"b", 0}, {"c", 0}, {"d", 0}, {"color", QString()}};
    const auto status = rule.value("status").toString();
    const int fill =
        std::clamp(int(std::lround(75.0 * (observed.toDouble() - (limit.toDouble() - 60.0)) / 60.0)), 2, 100);
    const QString color = status == "over-limit"    ? "#9b1c1c"
                          : status == "warning"     ? "#8a4b00"
                          : status == "under-limit" ? "#0b5c8c"
                                                    : "#8a979f";
    Model bar{{"show", true}, {"color", color}};
    if (fill < 76) {
        bar.insert("a", fill);
        bar.insert("b", 75 - fill);
        bar.insert("c", 0);
        bar.insert("d", 24);
    } else {
        bar.insert("a", 75);
        bar.insert("b", 0);
        bar.insert("c", fill - 76);
        bar.insert("d", 100 - fill);
    }
    return bar;
}

Model ruleModel(const ReportContext& ctx, const PointReport& report, const QJsonObject& rule)
{
    const auto reason = rule.value("reason").toString();
    const bool provisional = rule.value("provisional").toBool();
    const QString lowerBound = rule.value("lowerBound").toBool() ? QString::fromUtf8("≥ ") : QString();
    const int precision = comparisonPrecision(rule.value("observedDb"), rule.value("limitDb"));
    const auto time = ruleTime(ctx, report, rule);
    const auto reserve = reserveOf(ctx, rule, precision);
    return {{"name", ctx.ruleName(rule)},
            {"basis", basisText(ctx, rule.value("metric").toString(), rule.value("assessedWindow").toString())},
            {"observed", atLeast(rule) + ctx.number(rule.value("observedDb"), precision)},
            {"time", time.text},
            {"timeMissing", time.missing},
            {"limit", ctx.number(rule.value("limitDb"), precision)},
            {"reserve", reserve.text},
            {"reserveOver", reserve.over},
            {"bar", barModel(rule, reserve)},
            {"unit", rule.value("unit").toString("dB")},
            {"status", statusModel(rule.value("status").toString())},
            {"dose", rule.value("dosePercent").isDouble() ? lowerBound + ctx.number(rule.value("dosePercent")) + " %"
                                                          : QString()},
            {"reason", reason.isEmpty() ? QString() : ctx.reasonText(reason)},
            {"provisional", provisional},
            {"observedMinutes",
             provisional ? ctx.number(QJsonValue(
                               rule.value("window").toObject().value("currentObservedSeconds").toDouble() / 60.0))
                         : QString()}};
}

Model inputGainModel(const ReportContext& ctx, const PointReport& report)
{
    const auto gain = report.data.value("inputGain").toObject();
    const auto calibrated = report.chain.value("sourceSnapshot").toObject().value("inputGainAtCalibration");
    const auto changes = gain.value("changes").toArray();
    const int omitted = gain.value("omittedChanges").toInt();
    const bool sinceCalibration = calibrated.isObject() && calibrated != gain.value("start");
    Models changeRows;
    for (const auto& changeValue : changes) {
        const auto change = changeValue.toObject();
        changeRows.append(Model{{"time", ctx.stamp(change.value("utc"))},
                                {"from", ctx.inputGain(change.value("from"))},
                                {"to", ctx.inputGain(change.value("to"))}});
    }
    return {{"unchanged", changes.isEmpty() && !omitted && !sinceCalibration},
            {"start", ctx.inputGain(gain.value("start"))},
            {"sinceCalibration", sinceCalibration},
            {"calibration", sinceCalibration ? ctx.inputGain(calibrated) : QString()},
            {"changed", !changes.isEmpty() || omitted},
            {"changes", changeRows},
            {"omitted", omitted ? QString::number(omitted) : QString()}};
}

Model resultsModel(const ReportContext& ctx, const PointReport& report)
{
    const auto& data = report.data;
    Models rules;
    for (const auto& rule : report.result.value("rules").toArray())
        rules.append(ruleModel(ctx, report, rule.toObject()));
    const auto reason = report.result.value("reason").toString();
    const auto ruleList = report.result.value("rules").toArray();
    const bool peakOver = std::any_of(ruleList.begin(), ruleList.end(), [](const QJsonValue& rule) {
        return rule.toObject().value("metric") == "lcpeakInterpolatedEstimateDb" &&
               rule.toObject().value("status") == "over-limit";
    });
    return {{"gain", data.value("inputGain").isObject() ? inputGainModel(ctx, report) : Model{}},
            {"peakOver", peakOver},
            {"reason", reason.isEmpty() ? QString() : ctx.reasonText(reason)},
            {"rules", rules},
            {"leqA", ctx.number(data.value("leqADb"))},
            {"leqC", ctx.number(data.value("leqCDb"))},
            {"leqZ", ctx.number(data.value("leqZDb"))},
            {"fastMaximum", ctx.number(data.value("fastMaximumADb"))},
            {"peak", ctx.number(data.value("lcpeakInterpolatedEstimateDb"))},
            {"peakTime", peakTime(ctx, report)},
            {"peakTimeMissing", peakTime(ctx, report).isEmpty()}};
}

Model qualityModel(const ReportContext& ctx, const PointReport& report)
{
    const auto& data = report.data;
    // The level at digital full scale: the highest peak the chain can record and, 3 dB below it, the highest
    // sine level for energy values.
    const auto scale = data.value("pascalsPerFullScale");
    QString range = ctx.number(QJsonValue());
    if (finiteLevel(scale) && scale.toDouble() > 0) {
        const double clipDb = 20.0 * std::log10(scale.toDouble() / 20e-6);
        range = ctx.translate("report", "Full-scale level %1 dB peak, %2 dB for Leq")
                    .arg(ctx.number(QJsonValue(clipDb)), ctx.number(QJsonValue(clipDb - 3.0)));
    }
    // Whether the chain can record the levels the profile's limits require, derived from the frozen profile,
    // location and pressure scale.
    QString rangeNote;
    bool rangeShortfall = false;
    if (finiteLevel(scale) && scale.toDouble() > 0) {
        const auto check = assessment::measurementRange(ctx.profile, report.location, scale.toDouble());
        if (check.value("sufficient").toBool()) {
            rangeNote = ctx.translate("report", "The full-scale level covers every limit of the profile.");
        } else if (check.contains("shortfalls")) {
            rangeShortfall = true;
            QStringList items;
            for (const auto& entry : check.value("shortfalls").toArray()) {
                const auto shortfall = entry.toObject();
                items.append(ctx.translate("report", "%1: %2 dB needed, %3 dB available")
                                 .arg(ctx.profileString(shortfall.value("label").toString()),
                                      ctx.number(shortfall.value("requiredDb")),
                                      ctx.number(shortfall.value("availableDb"))));
            }
            rangeNote =
                ctx.translate("report", "The full-scale level is too low for these limits; peaks above it clip: ") +
                items.join("; ");
        }
    }
    return {{"rangeNote", rangeNote},
            {"rangeShortfall", rangeShortfall},
            {"duration", durationText(ctx, data.value("durationSeconds"))},
            {"missing", ctx.number(data.value("missingSamples"))},
            {"clipped", ctx.number(data.value("clippedSamples"))},
            {"invalid", ctx.number(data.value("invalidSamples"))},
            {"uncertain", ctx.number(data.value("uncertainIntervals"))},
            {"scale", ctx.withUnit(data.value("sampleRate"), " Hz", 0) + " | " + range},
            {"error", ctx.evidence.value("workerError").toString()},
            {"irregularEnd",
             data.value("endedIrregularly").toBool()
                 ? ctx.translate("report", "The recording ended irregularly and was recovered from its archive.")
                 : QString()}};
}

QString levelCorrected(const ReportContext& ctx, const QJsonObject& entry, const char* key, double correction)
{
    const auto level = entry.value(key);
    if (!finiteLevel(level))
        return ctx.number(level);
    return (clippedRow(entry) ? QString::fromUtf8("≥ ") : QString()) + ctx.number(level.toDouble() + correction);
}

// A level with its sign for a column of reserves: "+42.0" below the limit, "-1.2" above.
QString signedLevel(const ReportContext& ctx, double value)
{
    const auto text = ctx.number(QJsonValue(value));
    return value > 0 ? "+" + text : text;
}

bool ruleUsesMetric(const ReportContext& ctx, const char* metric);
std::optional<double> clockLimit(const ReportContext& ctx);

// The limit of the first rule of the profile that compares this metric, if it has one.
std::optional<double> ruleLimit(const ReportContext& ctx, const char* metric)
{
    for (const auto& rule : ctx.profile.value("assessmentRules").toArray())
        if (rule.toObject().value("metric") == QLatin1StringView(metric) &&
            finiteLevel(rule.toObject().value("limitDb")))
            return rule.toObject().value("limitDb").toDouble();
    return std::nullopt;
}

// The level table of a point: one row per interval of the overview timeline. With a clock-aligned window rule
// the rows are grouped by window, each window starting with a heading and closing with its assessed result,
// and every row carries the running level of its window as the archive supplies it (windowLeqADb). Gaps are rows of
// their own, never interpolated.
Model levelTable(const ReportContext& ctx, const PointReport& report, const QJsonArray& timelineRows,
                 double correctionA, double correctionC)
{
    const auto pointZone = parseTimeZone(report.data.value("measurementTimeZone"));
    const auto zone = pointZone.isValid() ? pointZone : ctx.zone;
    const auto clockText = [&](const QDateTime& utc) {
        return ctx.localTime(utc.toUTC().toString(Qt::ISODateWithMs), zone);
    };
    const auto leqLimit = clockLimit(ctx);
    const auto peakLimit = ruleLimit(ctx, "lcpeakInterpolatedEstimateDb");
    struct Window {
        QDateTime start, end;
        QJsonObject data;
    };
    QList<Window> windows;
    if (leqLimit || ruleUsesMetric(ctx, "clock30mA"))
        for (const auto& value : report.data.value("halfHourLeqA").toArray()) {
            const auto data = value.toObject();
            const Window window{QDateTime::fromString(data.value("startUtc").toString(), Qt::ISODateWithMs),
                                QDateTime::fromString(data.value("endUtc").toString(), Qt::ISODateWithMs), data};
            if (window.start.isValid() && window.end.isValid())
                windows.append(window);
        }
    const bool windowed = !windows.isEmpty();
    Models rows;
    const auto separator = [&](const char* kind, const QString& text, bool provisional = false) {
        return Model{{"isHead", QByteArray(kind) == "head"},
                     {"isFoot", QByteArray(kind) == "foot"},
                     {"isGap", QByteArray(kind) == "gap"},
                     {"isEnd", QByteArray(kind) == "end"},
                     {"isRow", false},
                     {"text", text},
                     {"provisional", provisional}};
    };
    int current = -1;
    bool hasNotes = false;
    QDateTime firstRow, lastRowEnd;
    const auto closeWindow = [&] {
        if (current < 0)
            return;
        const auto& window = windows.at(current).data;
        const bool complete = window.value("complete").toBool();
        const auto leq = window.value(complete ? "leqADb" : "observedLeqADb");
        const double expected = window.value("expectedSamples").toString().toDouble();
        const double recorded = window.value("recordedSamples").toString().toDouble();
        const auto coverage =
            complete ? ctx.number(QJsonValue(100.0), 0)
                     : ctx.number(QJsonValue(expected > 0 ? std::min(1.0, recorded / expected) * 100.0 : 0.0));
        const double corrected = finiteLevel(leq) ? leq.toDouble() + correctionA : 0;
        QString reserve;
        if (leqLimit && finiteLevel(leq)) {
            const double margin = std::round((*leqLimit - corrected) * 10) / 10;
            const auto amount = ctx.number(QJsonValue(std::abs(margin)));
            reserve = margin < 0 ? ctx.translate("report", "%1 dB over limit").arg(amount)
                                 : ctx.translate("report", "%1 dB under limit").arg(amount);
        }
        const auto peakTime = window.value("lcpeakUtc");
        const auto peak = ctx.number(window.value("lcpeakDb")) +
                          (QDateTime::fromString(peakTime.toString(), Qt::ISODateWithMs).isValid()
                               ? ", " + ctx.localTime(peakTime, report.data.value("measurementTimeZone"))
                               : QString());
        const double rate = report.data.value("sampleRate").toDouble();
        const auto overload = rate > 0
                                  ? ctx.number(window.value("clippedSamples").toString().toDouble() / rate, 2) + " s"
                                  : ctx.number(QJsonValue());
        const auto level = ctx.number(finiteLevel(leq) ? QJsonValue(corrected) : leq);
        const auto text =
            complete
                ? ctx.translate(
                         "report",
                         "Window %1 closed | LAeq,30min %2 dB(A) | %3 | coverage %4 % | LCpeak %5 dB(C) | overload %6")
                      .arg(current + 1)
                      .arg(level, reserve, coverage, peak, overload)
                : ctx.translate(
                         "report",
                         "Window %1 provisional | LAeq,30min %2 dB(A), observed samples only | %3 | coverage %4 % | LCpeak %5 dB(C) | overload %6")
                      .arg(current + 1)
                      .arg(level, reserve, coverage, peak, overload);
        rows.append(separator("foot", text, !complete));
    };
    const auto openWindow = [&](int index, const QDateTime& firstStart) {
        current = index;
        const auto& window = windows.at(index);
        rows.append(separator("head",
                              ctx.translate("report", "Window %1 | %2 - %3 | recorded from %4")
                                  .arg(index + 1)
                                  .arg(clockText(window.start), clockText(window.end), clockText(firstStart)),
                              !window.data.value("complete").toBool()));
    };
    double previousEnd = 0;
    QDateTime previousEndTime;
    bool first = true;
    for (const auto& value : timelineRows) {
        const auto entry = value.toObject();
        const auto start = QDateTime::fromString(entry.value("startUtc").toString(), Qt::ISODateWithMs);
        const double startSeconds = entry.value("startSeconds").toDouble();
        const double recordedSeconds = entry.value("recordedSeconds").toDouble();
        if (windowed && start.isValid()) {
            int index = current;
            while (index + 1 < windows.size() && start >= windows.at(index + 1).start)
                ++index;
            if (index != current) {
                closeWindow();
                openWindow(index, start);
            }
        }
        if (!first && startSeconds > previousEnd + 0.5 && previousEndTime.isValid() && start.isValid())
            rows.append(separator(
                "gap",
                ctx.translate("report", "Not recorded %1 - %2").arg(clockText(previousEndTime), clockText(start))));
        first = false;
        const auto a = entry.value("leqADb");
        const auto windowLeq = entry.value("windowLeqADb");
        const double running = windowed && current >= 0 && finiteLevel(windowLeq)
                                   ? windowLeq.toDouble() + correctionA
                                   : std::numeric_limits<double>::quiet_NaN();
        const auto peakValue = entry.value("lcpeakInterpolatedEstimateDb");
        const bool overPeak = peakLimit && finiteLevel(peakValue) && peakValue.toDouble() + correctionC > *peakLimit;
        const bool overLeq = leqLimit && finiteLevel(a) && a.toDouble() + correctionA > *leqLimit;
        QString note;
        if (overPeak)
            note = ctx.translate("report", "LCpeak > %1").arg(ctx.number(QJsonValue(*peakLimit)));
        else if (overLeq)
            note = ctx.translate("report", "LAeq > %1 (info)").arg(ctx.number(QJsonValue(*leqLimit)));
        else if (!entry.value("inputClean").toBool())
            note = clippedRow(entry) ? ctx.translate("report", "Clipped, lower bound")
                                     : ctx.translate("report", "Input problem");
        hasNotes |= !note.isEmpty();
        rows.append(
            Model{{"isHead", false},
                  {"isFoot", false},
                  {"isGap", false},
                  {"isEnd", false},
                  {"isRow", true},
                  {"time", start.isValid() ? clockText(start) : ctx.number(QJsonValue())},
                  {"a", levelCorrected(ctx, entry, "leqADb", correctionA)},
                  {"c", levelCorrected(ctx, entry, "leqCDb", correctionC)},
                  {"z", levelCorrected(ctx, entry, "leqZDb", 0)},
                  {"peak", levelCorrected(ctx, entry, "lcpeakInterpolatedEstimateDb", correctionC)},
                  {"running", std::isfinite(running) ? ctx.number(QJsonValue(running)) : QString::fromUtf8("–")},
                  {"reserve", std::isfinite(running) && leqLimit
                                  ? signedLevel(ctx, std::round((*leqLimit - running) * 10) / 10)
                                  : QString()},
                  {"note", note},
                  {"hot", overPeak},
                  {"info", !overPeak && overLeq}});
        previousEnd = entry.value("endSeconds").toDouble();
        previousEndTime = start.isValid() ? start.addMSecs(qRound64(recordedSeconds * 1000.0)) : QDateTime();
        lastRowEnd = previousEndTime;
    }
    closeWindow();
    if (lastRowEnd.isValid())
        rows.append(separator("end", ctx.translate("report", "Recording ended %1").arg(clockText(lastRowEnd))));
    // Without a note the data columns share the width of the note column.
    const int columns = (windowed ? 7 : 5) + (hasNotes ? 1 : 0);
    return Model{{"rows", rows},
                 {"windowed", windowed},
                 {"columns", columns},
                 {"hasNotes", hasNotes},
                 {"startWidth", hasNotes   ? 11
                                : windowed ? 16
                                           : 20},
                 {"valueWidth", hasNotes   ? 11
                                : windowed ? 14
                                           : 20},
                 {"hasLeqLimit", leqLimit.has_value()},
                 {"hasPeakLimit", peakLimit.has_value()},
                 {"leqLimit", leqLimit ? ctx.number(QJsonValue(*leqLimit)) : QString()},
                 {"peakLimit", peakLimit ? ctx.number(QJsonValue(*peakLimit)) : QString()}};
}

Models clippingRows(const QJsonObject& timeline)
{
    Models rows;
    for (const auto& value : timeline.value("clipping").toArray()) {
        const auto event = value.toObject();
        rows.append(Model{{"range", clockText(event.value("startSeconds").toDouble()) + " - " +
                                        clockText(event.value("endSeconds").toDouble())},
                          {"samples", event.value("clippedSamples").toString()}});
    }
    return rows;
}

// The limits of the profile's rules that apply to one of the plotted curves, in the colour of that curve.
QList<ChartLimit> chartLimits(const ReportContext& ctx, const PointReport& report)
{
    QList<ChartLimit> limits;
    for (const auto& ruleValue : report.result.value("rules").toArray()) {
        const auto rule = ruleValue.toObject();
        const auto metric = rule.value("metric").toString();
        QColor color;
        if (metric == "leqADb" || metric == "clock30mA" || metric == "rollingLeqADb" || metric == "fastMaximumADb" ||
            metric == "slowMaximumADb")
            color = QColor("#24658a");
        else if (metric == "leqCDb" || metric == "clock30mC" || metric == "rollingLeqCDb")
            color = QColor("#637b38");
        else if (metric == "lcpeakInterpolatedEstimateDb")
            color = QColor("#a74c37");
        if (color.isValid() && finiteLevel(rule.value("limitDb")))
            limits.append({ctx.ruleName(rule) + " " + ctx.number(rule.value("limitDb"), 0),
                           rule.value("limitDb").toDouble(), color});
    }
    return limits;
}

bool ruleUsesMetric(const ReportContext& ctx, const char* metric);

// The zone, assessment windows and loudest peak of a point for its chart.
ChartOptions chartOptions(const ReportContext& ctx, const PointReport& report, double correctionC)
{
    ChartOptions options;
    const auto pointZone = parseTimeZone(report.data.value("measurementTimeZone"));
    options.zone = pointZone.isValid() ? pointZone : ctx.zone;
    options.dated = ctx.datedTimes;
    const auto shown = [&](const QDateTime& utc) {
        return options.zone.isValid() ? utc.toTimeZone(options.zone).toString("HH:mm") : utc.toUTC().toString("HH:mm");
    };
    if (ruleUsesMetric(ctx, "clock30mA")) {
        int index = 0;
        for (const auto& value : report.data.value("halfHourLeqA").toArray()) {
            const auto window = value.toObject();
            ChartWindow entry;
            entry.start = QDateTime::fromString(window.value("startUtc").toString(), Qt::ISODateWithMs);
            entry.end = QDateTime::fromString(window.value("endUtc").toString(), Qt::ISODateWithMs);
            ++index;
            if (!entry.start.isValid() || !entry.end.isValid())
                continue;
            const bool complete = window.value("complete").toBool();
            const double expected = window.value("expectedSamples").toString().toDouble();
            const double recorded = window.value("recordedSamples").toString().toDouble();
            const auto level = ctx.number(window.value(complete ? "leqADb" : "observedLeqADb"));
            const auto coverage =
                complete ? ctx.number(QJsonValue(100.0), 0)
                         : ctx.number(QJsonValue(expected > 0 ? std::min(1.0, recorded / expected) * 100.0 : 0.0));
            entry.full = QString("W%1 %2-%3 | LAeq %4 dB(A) | %5 %")
                             .arg(index)
                             .arg(shown(entry.start), shown(entry.end), level, coverage);
            entry.medium = QString("%1 dB(A) | %2 %").arg(level, coverage);
            entry.brief = level;
            options.windows.append(entry);
        }
    }
    const auto peakUtc = QDateTime::fromString(report.data.value("lcpeakPeakUtc").toString(), Qt::ISODateWithMs);
    const auto peak = report.data.value("lcpeakInterpolatedEstimateDb");
    if (peakUtc.isValid() && finiteLevel(peak)) {
        options.marker.valid = true;
        options.marker.utc = peakUtc;
        options.marker.db = peak.toDouble() + correctionC;
        options.marker.text =
            ctx.number(QJsonValue(options.marker.db)) + " dB(C) | " +
            ctx.localTime(report.data.value("lcpeakPeakUtc"), report.data.value("measurementTimeZone"));
        for (const auto& ruleValue : report.result.value("rules").toArray()) {
            const auto rule = ruleValue.toObject();
            if (rule.value("metric") != "lcpeakInterpolatedEstimateDb" || rule.value("status") != "over-limit")
                continue;
            options.marker.over = true;
            options.marker.text +=
                " | " + reserveOf(ctx, rule, comparisonPrecision(rule.value("observedDb"), rule.value("limitDb"))).text;
        }
    }
    return options;
}

// The legend of a chart: the colour and name of every curve.
Models chartLegend(const QList<ChartSeries>& series, const QStringList& names)
{
    Models legend;
    for (int index = 0; index < series.size(); ++index)
        legend.append(Model{{"color", series.at(index).color.name()}, {"label", names.at(index)}});
    return legend;
}

// The level history of a point: its chart, level table and clipped intervals.
Model historyModel(const ReportContext& ctx, const PointReport& report, QString& error)
{
    const auto& timeline = report.timeline;
    const auto rows = timeline.value("rows").toArray();
    Model model{{"available", timeline.value("available").toBool() && !rows.isEmpty()},
                {"chart", QString()},
                {"legend", Models{}},
                {"clipped", false},
                {"bucketSeconds", QString()},
                {"table", Model{}},
                {"clipping", Models{}}};
    if (!model.value("available").toBool())
        return model;
    const auto locationCorrection =
        ctx.audience ? math::LocationCorrection::fromJson(report.location) : math::LocationCorrection{};
    const double correctionA = locationCorrection.correctionDb(Weighting::A);
    const double correctionC = locationCorrection.correctionDb(Weighting::C);
    const auto limits = chartLimits(ctx, report);
    const QList<ChartSeries> series{{rows, "leqADb", QColor("#24658a"), correctionA},
                                    {rows, "leqCDb", QColor("#637b38"), correctionC},
                                    {rows, "lcpeakInterpolatedEstimateDb", QColor("#a74c37"), correctionC}};
    const auto chart =
        trendImage(series, limits, chartOptions(ctx, report, correctionC), ctx.translator, ctx.locale, error);
    const bool clipped =
        std::any_of(rows.begin(), rows.end(), [](const QJsonValue& row) { return clippedRow(row.toObject()); });
    model.insert("chart", chart);
    model.insert("legend", chartLegend(series, {"LAeq", "LCeq", "LCpeak"}));
    model.insert("clipped", clipped);
    model.insert("hasLimits", !limits.isEmpty());
    model.insert("bucketSeconds", ctx.number(timeline.value("bucketSeconds"), 0));
    model.insert("table", levelTable(ctx, report, rows, correctionA, correctionC));
    model.insert("clipping", clippingRows(timeline));
    return model;
}

// The overview chart of a measurement with several points: the LAeq of every point in the colour of the point,
// against the limits of the A-weighted rules.
Model overviewChartModel(const ReportContext& ctx, const QJsonArray& points, QString& error)
{
    static const char* const Palette[]{"#24658a", "#a74c37", "#637b38", "#7a4f9a", "#a06d00", "#2a8c82"};
    Model model{{"chart", QString()}, {"legend", Models{}},         {"clipped", false},
                {"hasLimits", false}, {"bucketSeconds", QString()}, {"corrected", false}};
    QList<ChartSeries> series;
    QStringList names;
    QList<ChartLimit> limits;
    bool corrected = false;
    for (const auto& pointValue : points) {
        const auto report = pointReport(ctx, pointValue.toObject());
        const auto rows = report.timeline.value("rows").toArray();
        if (!report.timeline.value("available").toBool() || rows.isEmpty())
            continue;
        const auto correction =
            ctx.audience ? math::LocationCorrection::fromJson(report.location) : math::LocationCorrection{};
        const double correctionA = correction.correctionDb(Weighting::A);
        corrected |= correctionA != 0 || correction.correctionDb(Weighting::C) != 0;
        if (series.isEmpty()) {
            model.insert("bucketSeconds", ctx.number(report.timeline.value("bucketSeconds"), 0));
            for (const auto& limit : chartLimits(ctx, report))
                if (limit.color == QColor("#24658a"))
                    limits.append({limit.label, limit.db, QColor("#34444d")});
        }
        series.append({rows, "leqADb", QColor(Palette[series.size() % std::size(Palette)]), correctionA});
        names.append(report.name);
    }
    if (series.isEmpty())
        return model;
    auto options = chartOptions(ctx, pointReport(ctx, points.first().toObject()), 0);
    options.windows.clear();
    options.marker = {};
    const auto chart = trendImage(series, limits, options, ctx.translator, ctx.locale, error);
    if (chart.isEmpty())
        return model;
    model.insert("chart", chart);
    model.insert("legend", chartLegend(series, names));
    model.insert("clipped", std::any_of(series.begin(), series.end(), [](const ChartSeries& curve) {
                     return std::any_of(curve.rows.begin(), curve.rows.end(),
                                        [](const QJsonValue& row) { return clippedRow(row.toObject()); });
                 }));
    model.insert("hasLimits", !limits.isEmpty());
    model.insert("corrected", corrected);
    return model;
}

// Share of the window that was recorded; a complete window is exactly 100 %.
QString coverageText(const ReportContext& ctx, double recordedSamples, double expectedSamples, bool complete)
{
    if (complete)
        return ctx.number(QJsonValue(100.0), 0) + " %";
    return expectedSamples > 0 ? ctx.number(QJsonValue(std::min(1.0, recordedSamples / expectedSamples) * 100.0)) + " %"
                               : ctx.number(QJsonValue());
}

bool ruleUsesMetric(const ReportContext& ctx, const char* metric)
{
    const auto rules = ctx.profile.value("assessmentRules").toArray();
    return std::any_of(rules.begin(), rules.end(), [&](const QJsonValue& rule) {
        return rule.toObject().value("metric") == QLatin1StringView(metric);
    });
}

// The limit of the first clock-aligned 30-minute LAeq rule of the profile, if it has one.
std::optional<double> clockLimit(const ReportContext& ctx)
{
    for (const auto& rule : ctx.profile.value("assessmentRules").toArray())
        if (rule.toObject().value("metric") == "clock30mA" && finiteLevel(rule.toObject().value("limitDb")))
            return rule.toObject().value("limitDb").toDouble();
    return std::nullopt;
}

Models clockWindows(const ReportContext& ctx, const QJsonObject& data)
{
    Models windows;
    const auto limit = clockLimit(ctx);
    const double sampleRate = data.value("sampleRate").toDouble();
    const auto zone = data.value("measurementTimeZone");
    for (const auto& value : data.value("halfHourLeqA").toArray()) {
        const auto window = value.toObject();
        const bool complete = window.value("complete").toBool();
        const bool completeC = window.value("completeC").toBool();
        const auto recordedSamples = window.value("recordedSamples").toString().toDouble();
        const auto expectedSamples = window.value("expectedSamples").toString().toDouble();
        const auto peakTime = window.value("lcpeakUtc");
        const auto leqValue = window.value(complete ? "leqADb" : "observedLeqADb");
        const bool over = limit && finiteLevel(leqValue) && leqValue.toDouble() > *limit;
        const int coverageFill = complete ? 100
                                 : expectedSamples > 0
                                     ? std::clamp(int(std::lround(recordedSamples / expectedSamples * 100.0)), 1, 99)
                                     : 0;
        QString reserve;
        if (limit && finiteLevel(leqValue)) {
            const double margin = std::round((*limit - leqValue.toDouble()) * 10) / 10;
            const auto amount = ctx.number(QJsonValue(std::abs(margin)));
            reserve = margin < 0 ? ctx.translate("report", "%1 dB over limit").arg(amount)
                                 : ctx.translate("report", "%1 dB under limit").arg(amount);
        }
        windows.append(Model{
            {"start", ctx.localTime(window.value("startUtc"), zone)},
            {"end", ctx.localTime(window.value("endUtc"), zone)},
            {"complete", complete},
            {"reserve", reserve},
            {"reserveOver", over},
            {"state", !complete ? "warning"
                      : over    ? "over"
                                : "under"},
            {"stateText", !complete ? ctx.translate("report", "Partial")
                          : over    ? ctx.translate("report", "Exceeded")
                                    : ctx.translate("report", "Complete")},
            {"coverageFill", coverageFill},
            {"coverageRest", 100 - coverageFill},
            {"coverageColor", complete ? "#0b5c8c" : "#8a4b00"},
            {"leq", ctx.number(window.value(complete ? "leqADb" : "observedLeqADb"))},
            {"leqC", ctx.number(window.value(completeC ? "leqCDb" : "observedLeqCDb"))},
            {"completeC", completeC},
            {"peak", ctx.number(window.value("lcpeakDb")) +
                         (QDateTime::fromString(peakTime.toString(), Qt::ISODateWithMs).isValid()
                              ? ", " + ctx.localTime(peakTime, zone)
                              : QString())},
            {"overload", sampleRate > 0
                             ? ctx.number(window.value("clippedSamples").toString().toDouble() / sampleRate, 2) + " s"
                             : ctx.number(QJsonValue())},
            {"coverage", coverageText(ctx, recordedSamples, expectedSamples, complete)}});
    }
    return windows;
}

Model clockModel(const ReportContext& ctx, const PointReport& report)
{
    const auto& data = report.data;
    const auto inputClock = data.value("profileLevels").toObject().value("inputClock").toObject();
    QString drift, sampleRate, span;
    if (inputClock.value("available").toBool()) {
        const auto ppm = inputClock.value("driftPpm").toDouble();
        drift = QString("%1 ppm (%2 s/h)")
                    .arg(ppm >= 0 ? "+" + ctx.number(QJsonValue(ppm)) : ctx.number(QJsonValue(ppm)),
                         (ppm >= 0 ? "+" : "") + ctx.locale.toString(ppm * 3600e-6, 'f', 2));
        sampleRate = ctx.number(inputClock.value("effectiveSampleRate"));
        span = ctx.number(QJsonValue(inputClock.value("spanSeconds").toDouble() / 60.0));
    }
    const auto windows = data.value("halfHourLeqA").toArray();
    const bool hasPeak = std::any_of(windows.begin(), windows.end(),
                                     [](const QJsonValue& window) { return window.toObject().contains("lcpeakDb"); });
    const auto clockRows = clockWindows(ctx, data);
    const bool hasPartialC = std::any_of(clockRows.begin(), clockRows.end(),
                                         [](const QVariant& row) { return !row.toMap().value("completeC").toBool(); });
    return {{"drift", drift},
            {"sampleRate", sampleRate},
            {"span", span},
            {"timeZone", data.value("measurementTimeZone").toString()},
            {"windows", clockRows},
            {"hasLimit", clockLimit(ctx).has_value()},
            {"hasPartialC", hasPartialC && ruleUsesMetric(ctx, "clock30mC")},
            {"hasC", ruleUsesMetric(ctx, "clock30mC")},
            {"hasPeak", hasPeak}};
}

QString statusText(const ReportContext& ctx, const QString& key)
{
    if (key == "over")
        return ctx.translate("report", "LIMIT EXCEEDED");
    if (key == "warning")
        return ctx.translate("report", "Warning level reached");
    if (key == "under")
        return ctx.translate("report", "Below limits in recorded data");
    return ctx.translate("report", "Assessment unavailable");
}

// Whether the point has a current (not outdated) pre-check and post-check.
void currentChecks(const QJsonObject& point, bool& pre, bool& post)
{
    pre = post = false;
    for (const auto& checkValue : point.value("checks").toArray()) {
        const auto check = checkValue.toObject();
        if (!check.value("outdated").toBool())
            (check.value("observation").toObject().value("phase") == "post" ? post : pre) = true;
    }
}

quint64 sampleCount(const QJsonValue& value)
{
    return value.isString() ? value.toString().toULongLong() : quint64(std::max(0.0, value.toDouble()));
}

// The banner of the first page: the state of the whole assessment and the value that decides it - the worst
// violation, the tightest margin or, when nothing can be assessed, the highest observed value.
Model verdictModel(const ReportContext& ctx)
{
    const auto state = statusModel(ctx.recorded ? ctx.assessment.value("status").toString() : QString());
    const auto key = state.value("key").toString();
    Model model{{"state", state}, {"headline", QString()}, {"label", QString()},
                {"found", false}, {"rule", Model{}},       {"point", QString()}};
    if (!ctx.recorded) {
        model.insert("headline", ctx.locale.toUpper(ctx.measurement.value("state") == "cancelled"
                                                        ? ctx.translate("report", "Cancelled / no recording")
                                                        : ctx.translate("report", "Preparation / no recording")));
        return model;
    }
    model.insert("headline", ctx.locale.toUpper(statusText(ctx, key)));
    double best = -std::numeric_limits<double>::infinity();
    for (const auto& pointValue : ctx.measurement.value("points").toArray()) {
        const auto report = pointReport(ctx, pointValue.toObject());
        for (const auto& ruleValue : report.result.value("rules").toArray()) {
            const auto rule = ruleValue.toObject();
            const auto observed = rule.value("observedDb"), limit = rule.value("limitDb");
            if (!finiteLevel(observed) || !finiteLevel(limit))
                continue;
            const auto ruleStatus = rule.value("status").toString();
            const auto reserve = reserveOf(ctx, rule, comparisonPrecision(observed, limit));
            // A rule without a comparable distance (a dose, a lower bound) only decides when no other can.
            const double fallback = reserve.valid ? 0.0 : -1e6;
            double score;
            if (key == "over")
                score = ruleStatus == "over-limit" ? observed.toDouble() - limit.toDouble()
                                                   : -std::numeric_limits<double>::infinity();
            else if (key == "warning")
                score = ruleStatus == "warning" ? observed.toDouble() - limit.toDouble() + fallback
                                                : -std::numeric_limits<double>::infinity();
            else if (key == "under")
                score = observed.toDouble() - limit.toDouble() + fallback;
            else
                score = observed.toDouble();
            if (score > best) {
                best = score;
                model.insert("found", true);
                model.insert("rule", ruleModel(ctx, report, rule));
                model.insert("point", report.name);
            }
        }
    }
    model.insert("label", key == "over"          ? ctx.translate("report", "Worst violation")
                          : key == "unavailable" ? ctx.translate("report", "Highest observed value")
                                                 : ctx.translate("report", "Tightest margin"));
    return model;
}

// The evidence bar under the banner. It is complete only when every point has a pre-check and a post-check, at
// least one clock window is complete (a recording rarely starts and stops on the clock, so the partial edge windows
// are shown but do not count against it), the input volume never changed and nothing clipped; everything else is
// incomplete. It is computed independently of the verdict and never hidden.
Model gateModel(const ReportContext& ctx)
{
    Model model{{"show", ctx.recorded}, {"complete", false}};
    if (!ctx.recorded)
        return model;
    int points = 0, pre = 0, post = 0, windows = 0, completeWindows = 0;
    bool gainKnown = true, gainUnchanged = true;
    quint64 clipped = 0;
    QString gain;
    for (const auto& pointValue : ctx.measurement.value("points").toArray()) {
        const auto report = pointReport(ctx, pointValue.toObject());
        ++points;
        bool hasPre, hasPost;
        currentChecks(report.point, hasPre, hasPost);
        pre += hasPre;
        post += hasPost;
        for (const auto& window : report.data.value("halfHourLeqA").toArray()) {
            ++windows;
            completeWindows += window.toObject().value("complete").toBool();
        }
        clipped += sampleCount(report.data.value("clippedSamples"));
        if (report.data.value("inputGain").isObject()) {
            const auto changes = inputGainModel(ctx, report);
            gainUnchanged &= changes.value("unchanged").toBool();
            if (gain.isEmpty())
                gain = changes.value("start").toString();
        } else {
            gainKnown = false;
        }
    }
    const auto documented = [&](int count) {
        return count == points ? ctx.translate("report", "documented")
               : count == 0    ? ctx.translate("report", "missing")
                               : ctx.translate("report", "%1 of %2 documented").arg(count).arg(points);
    };
    const bool windowsComplete = windows == 0 || completeWindows > 0;
    model.insert("pre", documented(pre));
    model.insert("preMissing", pre != points);
    model.insert("post", documented(post));
    model.insert("postMissing", post != points);
    model.insert("hasWindows", windows > 0);
    model.insert("windows", ctx.translate("report", "%1 of %2 complete").arg(completeWindows).arg(windows));
    model.insert("input", !gainKnown ? ctx.number(QJsonValue())
                                     : gain + (gainUnchanged ? ctx.translate("report", ", unchanged")
                                                             : ctx.translate("report", ", changed")));
    model.insert("overloads",
                 clipped ? ctx.translate("report", "%1 samples").arg(clipped) : ctx.translate("report", "none"));
    model.insert("complete", points > 0 && pre == points && post == points && windowsComplete && gainKnown &&
                                 gainUnchanged && clipped == 0);
    return model;
}

// The rows of the result table on the first page: every rule of every point with its value, time and limit,
// or, for a profile without limits, the recorded LAeq and LCpeak.
Models summaryRows(const ReportContext& ctx, const QJsonArray& points)
{
    Models rows;
    for (const auto& pointValue : points) {
        const auto report = pointReport(ctx, pointValue.toObject());
        const auto rules = report.result.value("rules").toArray();
        for (const auto& ruleValue : rules) {
            auto row = ruleModel(ctx, report, ruleValue.toObject());
            row.insert("point", report.name);
            row.insert("assessed", true);
            rows.append(row);
        }
        if (rules.isEmpty()) {
            const auto peak = report.data.value("lcpeakInterpolatedEstimateDb");
            const auto peakTimeText =
                QDateTime::fromString(report.data.value("lcpeakPeakUtc").toString(), Qt::ISODateWithMs).isValid()
                    ? ctx.localTime(report.data.value("lcpeakPeakUtc"), report.data.value("measurementTimeZone"))
                    : QString();
            const Model unassessed{{"assessed", false},    {"limit", QString()},      {"reserve", QString()},
                                   {"reserveOver", false}, {"bar", barModel({}, {})}, {"point", report.name},
                                   {"status", Model{}}};
            auto level = unassessed;
            level.insert("name", "LAeq");
            level.insert("basis", basisText(ctx, "leqADb"));
            level.insert("observed", ctx.number(report.data.value("leqADb")));
            level.insert("unit", "dB(A)");
            level.insert("time", QString());
            level.insert("timeMissing", false);
            rows.append(level);
            auto peakRow = unassessed;
            peakRow.insert("name", "LCpeak");
            peakRow.insert("basis", basisText(ctx, "lcpeakInterpolatedEstimateDb"));
            peakRow.insert("observed", ctx.number(peak));
            peakRow.insert("unit", "dB(C)");
            peakRow.insert("time",
                           peakTimeText.isEmpty() ? ctx.translate("report", "Time not recorded") : peakTimeText);
            peakRow.insert("timeMissing", peakTimeText.isEmpty());
            rows.append(peakRow);
        }
    }
    return rows;
}

// With several points the first page lists one row per point: tightest reserve, LCpeak and checks.
Models matrixRows(const ReportContext& ctx, const QJsonArray& points)
{
    Models rows;
    for (const auto& pointValue : points) {
        const auto report = pointReport(ctx, pointValue.toObject());
        Model tightest{
            {"reserve", QString()}, {"name", QString()}, {"bar", barModel({}, {})}, {"status", statusModel(QString())}};
        double best = -std::numeric_limits<double>::infinity();
        for (const auto& ruleValue : report.result.value("rules").toArray()) {
            const auto rule = ruleValue.toObject();
            const auto observed = rule.value("observedDb"), limit = rule.value("limitDb");
            if (!finiteLevel(observed) || !finiteLevel(limit) ||
                !reserveOf(ctx, rule, comparisonPrecision(observed, limit)).valid ||
                observed.toDouble() - limit.toDouble() <= best)
                continue;
            best = observed.toDouble() - limit.toDouble();
            tightest = ruleModel(ctx, report, rule);
        }
        bool hasPre, hasPost;
        currentChecks(report.point, hasPre, hasPost);
        rows.append(Model{
            {"name", report.name},
            {"tightest", tightest},
            {"peak", ctx.number(report.data.value("lcpeakInterpolatedEstimateDb")) + " dB(C)" + peakTime(ctx, report)},
            {"hasPre", hasPre},
            {"hasPost", hasPost},
            {"status", statusModel(report.result.value("status").toString())}});
    }
    return rows;
}

// The operator's notes of the point from the journal, with the time they were entered.
Models notesModel(const ReportContext& ctx, const PointReport& report)
{
    Models rows;
    const auto zone = report.data.value("measurementTimeZone");
    for (const auto& value : ctx.snapshot.value("journal").toArray()) {
        const auto event = value.toObject();
        const auto payload = event.value("payload").toObject();
        if (event.value("kind") != "operator-annotation-recorded" ||
            payload.value("measurementPointId") != report.point.value("id"))
            continue;
        rows.append(Model{{"time", ctx.localTime(event.value("utc"), zone)},
                          {"author", payload.value("author").toString()},
                          {"category", payload.value("category").toString()},
                          {"text", payload.value("text").toString()}});
    }
    return rows;
}

// The events of the recording in the order they happened: start and end, input overloads, checks, gain and
// location changes. Overloads are placed by their sample position after the start of the recording.
Model eventsModel(const ReportContext& ctx)
{
    struct Entry {
        QDateTime when;
        QString shown, point, text;
    };
    QList<Entry> entries;
    if (!ctx.recorded)
        return Model{{"rows", Models{}}, {"showPoint", false}};
    constexpr int MaximumOverloadsPerPoint = 10;
    const auto points = ctx.measurement.value("points").toArray();
    const auto evidenceZone = parseTimeZone(ctx.evidence.value("measurementTimeZone"));
    const auto zone = evidenceZone.isValid() ? evidenceZone : ctx.zone;
    const auto parse = [](const QJsonValue& value) {
        return QDateTime::fromString(value.toString(), Qt::ISODateWithMs);
    };
    const auto shownTime = [&](const QDateTime& when) {
        return ctx.localTime(when.toUTC().toString(Qt::ISODateWithMs), zone);
    };
    const auto add = [&](const QDateTime& when, const QString& point, const QString& text, const QString& shown = {}) {
        if (when.isValid())
            entries.append({when, shown.isEmpty() ? shownTime(when) : shown, point, text});
    };
    const auto started = parse(ctx.evidence.value("startedUtc"));
    add(started, {}, ctx.translate("report", "Recording started"));
    add(parse(ctx.evidence.value("endedUtc")), {}, ctx.translate("report", "Recording ended"));
    const auto metadataEntries = entries.size();

    QHash<QString, QString> names;
    for (const auto& value : points) {
        const auto report = pointReport(ctx, value.toObject());
        names.insert(report.point.value("id").toString(), report.name);
        const auto uncertain = report.data.value("uncertainIntervals");
        const bool clockKnown = (uncertain.isString() ? uncertain.toString().toDouble() : uncertain.toDouble()) == 0;
        const auto overloads = report.timeline.value("clipping").toArray();
        int listed = 0;
        for (const auto& overloadValue : overloads) {
            const auto overload = overloadValue.toObject();
            const auto when = started.isValid()
                                  ? started.addMSecs(qRound64(overload.value("startSeconds").toDouble() * 1000.0))
                                  : QDateTime();
            if (listed == MaximumOverloadsPerPoint) {
                add(when, report.name,
                    ctx.translate("report", "%1 more input overloads, listed in the level history")
                        .arg(overloads.size() - listed),
                    clockKnown ? QString()
                               : ctx.translate("report", "%1 after start")
                                     .arg(clockText(overload.value("startSeconds").toDouble())));
                break;
            }
            ++listed;
            add(when, report.name,
                ctx.translate("report", "Input overload, %1 clipped samples")
                    .arg(overload.value("clippedSamples").toString()),
                clockKnown ? QString()
                           : ctx.translate("report", "%1 after start")
                                 .arg(clockText(overload.value("startSeconds").toDouble())));
        }
    }
    for (const auto& value : ctx.snapshot.value("journal").toArray()) {
        const auto event = value.toObject();
        const auto kind = event.value("kind").toString();
        const auto payload = event.value("payload").toObject();
        const auto point = names.value(payload.value("measurementPointId").toString());
        const auto when = parse(event.value("utc"));
        if (kind == "captured-pre-check-documented")
            add(when, point, ctx.translate("report", "Pre-check documented"));
        else if (kind == "captured-post-check-documented")
            add(when, point, ctx.translate("report", "Post-check documented"));
        else if (kind == "acoustic-gain-adjusted")
            add(when, point,
                ctx.translate("report", "Input gain changed from %1 dB to %2 dB")
                    .arg(ctx.number(payload.value("oldGainDb")), ctx.number(payload.value("newGainDb"))));
        else if (kind == "location-correction-applied")
            add(when, point, ctx.translate("report", "Location correction applied"));
    }
    // Start and end are in the metadata; the section lists events only when there are others.
    if (entries.size() == metadataEntries)
        return Model{{"rows", Models{}}, {"showPoint", false}};
    std::stable_sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.when < b.when; });
    Models rows;
    for (const auto& entry : std::as_const(entries))
        rows.append(Model{{"time", entry.shown}, {"point", entry.point}, {"text", entry.text}});
    return Model{{"rows", rows}, {"showPoint", points.size() > 1}};
}

Model pointModel(const ReportContext& ctx, const QJsonObject& pointObject, int index, int count, QString& error)
{
    auto report = pointReport(ctx, pointObject);
    Model model{{"name", report.name},
                {"startsPage", index > 0 || (ctx.recorded && count > 1)},
                {"showHeading", !ctx.recorded || count > 1},
                {"showPosition", count > 1},
                {"position", ctx.translate("report", "%1 of %2").arg(index + 1).arg(count)},
                {"duration", ctx.recorded ? durationText(ctx, report.data.value("durationSeconds")) : QString()},
                {"values", pointValues(ctx, report)}};
    model.insert("checks", checksModel(ctx, report));
    model.insert("hasPre", !report.pre.isEmpty());
    model.insert("hasPost", !report.post.isEmpty());
    model.insert("chain", chainModel(ctx, report));
    if (ctx.recorded) {
        model.insert("results", resultsModel(ctx, report));
        model.insert("quality", qualityModel(ctx, report));
        model.insert("notes", notesModel(ctx, report));
        model.insert("history", historyModel(ctx, report, error));
        model.insert("rules", summaryRows(ctx, QJsonArray{pointObject}));
        model.insert("clock", clockModel(ctx, report));
    }
    return model;
}

Model profileModel(const ReportContext& ctx)
{
    const auto& profile = ctx.profile;
    const bool occupational = profile.value("kind") == "occupational";
    const bool legal = ctx.audience || occupational;
    const bool assessed = occupational && ctx.recorded;
    QStringList instructions;
    if (legal)
        for (const auto& instruction : profile.value("instructions").toArray())
            instructions.append(ctx.profileString(instruction.toString()));
    // The rules that have a warning level, with the highest value that was compared against it.
    Models warnings;
    const auto points = ctx.measurement.value("points").toArray();
    if (ctx.recorded)
        for (const auto& pointValue : points) {
            const auto report = pointReport(ctx, pointValue.toObject());
            for (const auto& ruleValue : report.result.value("rules").toArray()) {
                const auto rule = ruleValue.toObject();
                if (!finiteLevel(rule.value("warningDb")))
                    continue;
                const auto status = rule.value("status").toString();
                warnings.append(
                    Model{{"name", ctx.ruleName(rule)},
                          {"point", points.size() > 1 ? report.name : QString()},
                          {"threshold", ctx.number(rule.value("warningDb")) + " " + rule.value("unit").toString("dB")},
                          {"value", atLeast(rule) + ctx.number(rule.value("observedDb")) + " " +
                                        rule.value("unit").toString("dB")},
                          {"reached", status == "warning" || status == "over-limit"}});
            }
        }
    return {{"scope", ctx.profileText("scope")},
            {"basis", ctx.profileText("basis")},
            {"name", ctx.profileText("name")},
            {"revision", ctx.number(profile.value("revision"), 0)},
            {"warnings", warnings},
            {"source", profile.value("source").toString()},
            {"legal", legal},
            {"legalStatus", legal ? ctx.profileText("legalStatus") : QString()},
            {"instructions", instructions},
            {"assessment", assessed},
            {"assessmentScope", assessed ? ctx.reasonText(ctx.assessment.value("scope").toString()) : QString()},
            {"durationBasis", assessed ? ctx.reasonText(ctx.assessment.value("durationBasis").toString()) : QString()}};
}

// The export time in the time zone of the measurement, with the zone and the UTC instant.
QString exportedText(const ReportContext& ctx)
{
    const auto created = QDateTime::fromString(ctx.snapshot.value("createdUtc").toString(), Qt::ISODateWithMs);
    if (!created.isValid() || !ctx.zone.isValid())
        return ctx.stamp(ctx.snapshot.value("createdUtc"));
    return ctx.stamp(ctx.snapshot.value("createdUtc")) + " " + QString::fromLatin1(ctx.zone.id()) + " (" +
           created.toUTC().toString("HH:mm:ss 'UTC'") + ")";
}

Model integrityModel(const ReportContext& ctx, const QByteArray& snapshotDigest)
{
    const auto software = ctx.snapshot.value("software").toObject();
    return {{"reportId", ctx.snapshot.value("reportId").toString()},
            {"exported", exportedText(ctx)},
            {"digest", QString::fromLatin1(snapshotDigest)},
            {"software", software.value("name").toString()},
            {"version", software.value("version").toString()}};
}

// The parts of a point the layout shows, read by point.html and its partials.
Model partsModel(const ReportLayout& layout)
{
    Model parts;
    for (const auto& part : ReportLayout::pointParts())
        parts.insert(part, layout.pointPartEnabled(part));
    return parts;
}

// Everything the templates show: final strings and flags, no HTML.
Model reportModel(const ReportContext& ctx, const QByteArray& snapshotDigest, const ReportLayout& layout,
                  QString& error)
{
    Models points;
    const auto pointList = ctx.measurement.value("points").toArray();
    for (int index = 0; index < pointList.size(); ++index)
        points.append(pointModel(ctx, pointList.at(index).toObject(), index, int(pointList.size()), error));
    const bool several = pointList.size() > 1;
    return {
        {"recorded", ctx.recorded},
        {"audience", ctx.audience},
        {"cancelled", ctx.measurement.value("state") == "cancelled"},
        {"status", statusModel(ctx.recorded ? ctx.assessment.value("status").toString() : QString())},
        {"verdict", verdictModel(ctx)},
        {"gate", gateModel(ctx)},
        {"metadata", metadataModel(ctx)},
        {"points", points},
        {"summary", Model{{"single", !several},
                          {"matrix", ctx.recorded && several ? matrixRows(ctx, pointList) : Models{}},
                          {"overview", ctx.recorded && several ? overviewChartModel(ctx, pointList, error) : Model{}}}},
        {"events", eventsModel(ctx)},
        {"profile", profileModel(ctx)},
        {"integrity", integrityModel(ctx, snapshotDigest)},
        {"parts", partsModel(layout)},
        {"signature", layout.signature()},
        {"annexed", layout.sectionEnabled("annex")},
        {"annex", Model{{"any", ctx.recorded && layout.pointPartEnabled("history")}}}};
}

// The enabled sections in layout order.
Models renderSections(TemplateEngine& engine, const Model& model, const ReportLayout& layout, QString& error)
{
    Models sections;
    for (const auto& section : layout.sections()) {
        if (!section.enabled)
            continue;
        const auto& id = section.id;
        QString html;
        if (!engine.render(sectionTemplate(id), model, html, error))
            return {};
        sections.append(Model{{"id", id}, {"html", html}});
    }
    return sections;
}

void appendMissing(const Translator& translator, QStringList* missingTranslations)
{
    if (!missingTranslations)
        return;
    for (const auto& text : translator.missing())
        if (!missingTranslations->contains(text))
            missingTranslations->append(text);
}

} // namespace

bool measurementReportHtml(const QJsonObject& snapshot, const QByteArray& snapshotDigest, const ReportLayout& layout,
                           QString& html, QString& error, QStringList* missingTranslations)
{
    html.clear();
    error.clear();
    if (!layout.isValid()) {
        error = QStringLiteral("The report layout is not valid.");
        return false;
    }
    const auto language = snapshot.value("language").toString();
    if (!isAvailableLanguage(language)) {
        error = QString("Unsupported report language: %1").arg(language);
        return false;
    }
    const ReportContext ctx(snapshot);
    auto model = reportModel(ctx, snapshotDigest, layout, error);
    if (error.isEmpty()) {
        model.insert("fontFamily", reportFontFamily());
        TemplateEngine engine(loadReportTemplate, ctx.translator);
        model.insert("sections", renderSections(engine, model, layout, error));
        if (error.isEmpty() && !engine.render(PageTemplate, model, html, error))
            html.clear();
    }
    appendMissing(ctx.translator, missingTranslations);
    return error.isEmpty();
}

QString reportFontFamily()
{
    static QString family;
    static std::once_flag registered;
    std::call_once(registered, []() {
        for (const auto* file : ReportFontFiles) {
            const int id = QFontDatabase::addApplicationFont(file);
            const auto families = id < 0 ? QStringList() : QFontDatabase::applicationFontFamilies(id);
            if (family.isEmpty() && !families.isEmpty())
                family = families.first();
        }
        if (family.isEmpty())
            family = QStringLiteral("Roboto");
    });
    return family;
}

bool loadReportTemplate(const QString& name, QString& source, QString& error)
{
    QFile file(TemplateDirectory + name + ".html");
    if (!file.open(QIODevice::ReadOnly)) {
        error = QString("Cannot load report template %1: %2").arg(name, file.errorString());
        return false;
    }
    source = QString::fromUtf8(file.readAll());
    if (file.error() != QFileDevice::NoError || source.isEmpty()) {
        error = QString("Cannot read report template %1: %2").arg(name, file.errorString());
        return false;
    }
    return true;
}

QString templateSetId()
{
    return TemplateSet;
}

QStringList templateNames()
{
    auto files = QDir(TemplateDirectory).entryList({"*.html"}, QDir::Files);
    files.sort(Qt::CaseSensitive);
    for (auto& file : files)
        file.chop(5);
    return files;
}

QStringList sectionTemplates()
{
    QStringList names{PageTemplate};
    for (const auto& id : ReportLayout::sectionIds())
        names.append(sectionTemplate(id));
    return names;
}

QByteArray templateSetDigest()
{
    // Names are sorted with their extension, like `LC_ALL=C sort` of the file names.
    QCryptographicHash hash(QCryptographicHash::Sha256);
    bool any = false;
    for (const auto& name : templateNames()) {
        QFile file(TemplateDirectory + name + ".html");
        if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file))
            return {};
        any = true;
    }
    return any ? hash.result().toHex() : QByteArray();
}

namespace
{

// "Times in Europe/Berlin (UTC+01:00)" for the footer; times without a captured zone are UTC.
QString timeZoneNote(const QJsonObject& snapshot, const Translator& translator)
{
    const auto evidence = snapshot.value("measurement").toObject().value("recordingEvidence").toObject();
    const auto zone = measurementZone(evidence);
    if (!zone.isValid() || !snapshot.value("measurementDataAvailable").toBool())
        return translator.translate("report", "Times in UTC");
    auto start = QDateTime::fromString(evidence.value("startedUtc").toString(), Qt::ISODateWithMs);
    if (!start.isValid())
        start = QDateTime::currentDateTimeUtc();
    const int offset = zone.offsetFromUtc(start);
    const auto sign = offset < 0 ? '-' : '+';
    return translator.translate("report", "Times in %1 (UTC%2)")
        .arg(QString::fromLatin1(zone.id()), QString("%1%2:%3")
                                                 .arg(sign)
                                                 .arg(std::abs(offset) / 3600, 2, 10, QChar('0'))
                                                 .arg(std::abs(offset) / 60 % 60, 2, 10, QChar('0')));
}

// The sections of the document: the templates put a named anchor around the heading of every section, and
// its name is the text the page header shows from the page on which the heading starts.
struct SectionStart {
    int page;
    QString label;
};

QList<SectionStart> sectionStarts(const QTextDocument& document, double pageHeight)
{
    QList<SectionStart> starts;
    for (auto block = document.begin(); block.isValid(); block = block.next())
        for (auto fragment = block.begin(); !fragment.atEnd(); ++fragment) {
            const auto format = fragment.fragment().charFormat();
            if (format.isAnchor() && !format.anchorNames().isEmpty())
                starts.append({int(document.documentLayout()->blockBoundingRect(block).top() / pageHeight),
                               format.anchorNames().first()});
        }
    return starts;
}

// Starts a section on a new page when a page boundary would cut it although it is short (at most half a page; moving
// a longer one would leave too much of the page empty). A section runs from a heading to the next heading; the
// heading of a point is kept together with its first subsection. A heading is never left with less than a few
// lines of its section at the bottom of a page. Longer sections flow over pages.
void keepSectionsTogether(QTextDocument& document, double pageHeight)
{
    struct Heading {
        QTextBlock block;
        int level;
    };
    QList<Heading> headings;
    for (auto block = document.begin(); block.isValid(); block = block.next()) {
        const int level = block.blockFormat().headingLevel();
        if (level >= 1 && level <= 3)
            headings.append({block, level});
    }
    auto layout = document.documentLayout();
    const auto top = [&](int index) {
        return index < headings.size() ? layout->blockBoundingRect(headings.at(index).block).top()
                                       : document.size().height();
    };
    constexpr double Tolerance = 2.0, MaximumShare = 0.5, MinimumTail = 100.0;
    for (int i = 0; i < headings.size(); ++i) {
        int last = i + 1;
        if (headings.at(i).level == 2 && last < headings.size() && headings.at(last).level == 3)
            ++last;
        const double start = top(i);
        double end = top(last);
        // A heading that starts a page sits below the margin on the new page; the section ends before it.
        if (last < headings.size() &&
            headings.at(last).block.blockFormat().pageBreakPolicy() & QTextFormat::PageBreak_AlwaysBefore)
            end = std::min(end, std::floor(end / pageHeight) * pageHeight);
        const double used = std::fmod(start, pageHeight);
        if (used < Tolerance || int(start / pageHeight) == int((end - 1.0) / pageHeight))
            continue;
        const bool fits = end - start <= MaximumShare * pageHeight;
        const bool orphaned = pageHeight - used < std::min(end - start, MinimumTail);
        if (!fits && !orphaned)
            continue;
        QTextCursor cursor(headings.at(i).block);
        auto format = headings.at(i).block.blockFormat();
        format.setPageBreakPolicy(QTextFormat::PageBreak_AlwaysBefore);
        cursor.setBlockFormat(format);
    }
}

} // namespace

bool writeMeasurementReportPdf(QIODevice& output, const QJsonObject& snapshot, const QByteArray& snapshotDigest,
                               const ReportLayout& layout, int& pageCount, QString& error,
                               QStringList* missingTranslations, QStringList* pageSections)
{
    pageCount = 0;
    if (pageSections)
        pageSections->clear();
    QString html;
    if (!measurementReportHtml(snapshot, snapshotDigest, layout, html, error, missingTranslations))
        return false;
    const Translator translator(snapshot.value("language").toString());
    const QString title = translator.translate("report", "Measurement report");
    QPdfWriter writer(&output);
    writer.setResolution(96);
    writer.setPageSize(QPageSize(QPageSize::A4));
    writer.setPageMargins(QMarginsF(16, 16, 16, 16), QPageLayout::Millimeter);
    writer.setTitle(title);
    writer.setCreator("OpenForkMeasure");
    const auto area = writer.pageLayout().paintRectPixels(writer.resolution());
    constexpr int HeaderHeight = 28, FooterHeight = 32;
    const auto contentHeight = area.height() - HeaderHeight - FooterHeight;
    QTextDocument document;
    document.setDefaultFont(QFont(reportFontFamily(), 10));
    auto option = document.defaultTextOption();
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    document.setDefaultTextOption(option);
    document.setPageSize(QSizeF(area.width(), contentHeight));
    document.setHtml(html);
    keepSectionsTogether(document, contentHeight);
    const auto pages = document.pageCount();
    const auto reportId = snapshot.value("reportId").toString().left(8);
    const auto job = snapshot.value("job").toObject().value("name").toString();
    const auto name = snapshot.value("measurement").toObject().value("name").toString();
    const auto headerCenter = translator.translate("report", "Event: %1 | Measurement: %2").arg(job, name);
    const auto footerLeft = snapshotDigest.isEmpty()
                                ? reportId
                                : translator.translate("report", "Report %1 | SHA-256: %2")
                                      .arg(reportId, QString::fromLatin1(snapshotDigest.left(8)) + "...");
    const auto zoneNote = timeZoneNote(snapshot, translator);
    const auto starts = sectionStarts(document, contentHeight);
    QPainter painter;
    if (!painter.begin(&writer)) {
        error = QStringLiteral("Cannot initialize the PDF painter.");
        return false;
    }
    for (int page = 0; page < pages; ++page) {
        if (page > 0 && !writer.newPage()) {
            painter.end();
            error = QStringLiteral("Cannot write the next PDF page.");
            return false;
        }
        painter.setFont(QFont(reportFontFamily(), 8));
        painter.setPen(QColor("#526570"));
        const QFontMetrics metrics(painter.font());
        QString section = starts.isEmpty() ? title : starts.first().label;
        for (const auto& start : starts)
            if (start.page <= page)
                section = start.label;
        if (pageSections)
            pageSections->append(section);
        const auto headerLeft = metrics.elidedText(section, Qt::ElideRight, int(area.width() * 0.3));
        painter.drawText(QRectF(0, 0, area.width(), HeaderHeight), Qt::AlignLeft | Qt::AlignVCenter, headerLeft);
        const double side = std::max(metrics.horizontalAdvance(headerLeft), metrics.horizontalAdvance(reportId)) + 16;
        painter.drawText(QRectF(side, 0, area.width() - 2 * side, HeaderHeight), Qt::AlignHCenter | Qt::AlignVCenter,
                         metrics.elidedText(headerCenter, Qt::ElideRight, int(area.width() - 2 * side)));
        painter.drawText(QRectF(0, 0, area.width(), HeaderHeight), Qt::AlignRight | Qt::AlignVCenter, reportId);
        painter.save();
        painter.setClipRect(QRectF(0, HeaderHeight, area.width(), contentHeight));
        painter.translate(0, HeaderHeight - page * contentHeight);
        QAbstractTextDocumentLayout::PaintContext context;
        context.clip = QRectF(0, page * contentHeight, area.width(), contentHeight);
        document.documentLayout()->draw(&painter, context);
        painter.restore();
        painter.drawText(QRectF(0, area.height() - FooterHeight, area.width() - 110, FooterHeight),
                         Qt::AlignLeft | Qt::AlignVCenter, footerLeft);
        painter.drawText(QRectF(0, area.height() - FooterHeight, area.width(), FooterHeight),
                         Qt::AlignHCenter | Qt::AlignVCenter, zoneNote);
        painter.drawText(QRectF(area.width() - 110, area.height() - FooterHeight, 110, FooterHeight),
                         Qt::AlignRight | Qt::AlignVCenter,
                         translator.translate("report", "Page %1 / %2").arg(page + 1).arg(pages));
    }
    if (!painter.end()) {
        error = QStringLiteral("Cannot finalize the PDF painter.");
        return false;
    }
    appendMissing(translator, missingTranslations);
    pageCount = pages;
    return true;
}

} // namespace report
