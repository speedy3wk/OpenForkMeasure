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
#include <QTextDocument>
#include <QTextOption>
#include <QTimeZone>
#include <QVariantMap>
#include <algorithm>
#include <cmath>
#include <limits>
#include <mutex>

#include "assessment/assessment.h"
#include "assessment/assessmenttext.h"
#include "math/locationcorrection.h"
#include "reportlayout.h"
#include "reporttranslator.h"
#include "templateengine.h"

namespace report {
namespace {

using Model = QVariantMap;
using Models = QVariantList;

constexpr auto PageTemplate = "report";
constexpr auto TemplateSet = "default";
constexpr auto TemplateDirectory = ":/measurement/report/";
constexpr const char *ReportFontFiles[] = {":/fonts/Roboto/Regular.ttf", ":/fonts/Roboto/Bold.ttf",
                                           ":/fonts/Roboto/Italic.ttf", ":/fonts/Roboto/BoldItalic.ttf"};

// Each section is rendered from the partial "section-<id>" with the whole view model and reaches the page
// as {id, html}.
QString sectionTemplate(const QString &id)
{
    return "section-" + id;
}

bool finiteLevel(const QJsonValue &value)
{
    return value.isDouble() && std::isfinite(value.toDouble());
}

bool clippedRow(const QJsonObject &row)
{
    return row.value("clippedSamples").toString("0") != "0";
}

// A limit of the profile drawn as a dashed line in the colour of the curve it applies to.
struct ChartLimit {
    QString label;
    double db;
    QColor color;
};

// The chart as a PNG data URI; empty when there is nothing to plot.
QString trendImage(const QJsonArray &rows, double correctionA, double correctionC, const QList<ChartLimit> &limits,
                   const Translator &translator, const QLocale &locale, QString &error)
{
    if (rows.isEmpty())
        return {};
    struct Curve { QString metric; QColor color; double correction; };
    const Curve curves[]{{"leqADb", QColor("#24658a"), correctionA},
                         {"leqCDb", QColor("#637b38"), correctionC},
                         {"lcpeakInterpolatedEstimateDb", QColor("#a74c37"), correctionC}};
    double low = std::numeric_limits<double>::infinity(), high = -low, end = 0;
    for (const auto &value : rows) {
        const auto point = value.toObject();
        end = std::max(end, point.value("endSeconds").toDouble());
        for (const auto &curve : curves)
            if (finiteLevel(point.value(curve.metric))) {
                low = std::min(low, point.value(curve.metric).toDouble() + curve.correction);
                high = std::max(high, point.value(curve.metric).toDouble() + curve.correction);
            }
    }
    if (!std::isfinite(low) || end <= 0)
        return {};
    for (const auto &limit : limits) {
        low = std::min(low, limit.db);
        high = std::max(high, limit.db);
    }
    const bool secondsAxis = end < 120;
    low = std::floor((low - 3) / 10) * 10;
    high = std::ceil((high + 3) / 10) * 10;
    high = std::max(high, low + 20);
    QImage image(1280, 420, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::white);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setFont(QFont(reportFontFamily(), 17));
    const QRectF plot(95, 25, 1130, 320);
    const auto y = [&](double db) { return plot.bottom() - (db - low) / (high - low) * plot.height(); };
    const double dbStep = high - low > 60 ? 20 : 10;
    for (double db = low; db <= high + 0.001; db += dbStep) {
        painter.setPen(QColor("#dde4e8"));
        painter.drawLine(QPointF(plot.left(), y(db)), QPointF(plot.right(), y(db)));
        painter.setPen(QColor("#465661"));
        painter.drawText(QRectF(0, y(db) - 13, 80, 26), Qt::AlignRight, locale.toString(db, 'f', 0));
    }
    painter.drawText(QRectF(plot.left(), 0, 80, 22), Qt::AlignLeft, "dB");
    double timeStep = 1;
    for (const double candidate : {1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0, 300.0, 600.0, 900.0, 1800.0, 3600.0, 7200.0})
        if ((secondsAxis || candidate >= 60) && end / candidate <= 8) {
            timeStep = candidate;
            break;
        }
    if (end / timeStep > 8)
        timeStep = std::ceil(end / 8 / 3600) * 3600;
    for (double seconds = 0; seconds <= end + 0.001; seconds += timeStep) {
        const double x = plot.left() + plot.width() * seconds / end;
        painter.drawText(QRectF(x - 55, 350, 110, 30), Qt::AlignCenter,
                         locale.toString(secondsAxis ? seconds : seconds / 60, 'f', 0));
    }
    for (const auto &limit : limits) {
        painter.setPen(QPen(limit.color, 2, Qt::DashLine));
        painter.drawLine(QPointF(plot.left(), y(limit.db)), QPointF(plot.right(), y(limit.db)));
        painter.setPen(limit.color);
        painter.drawText(QRectF(plot.left(), y(limit.db) - 24, plot.width() - 6, 22), Qt::AlignRight | Qt::AlignBottom,
                         limit.label);
    }
    for (const auto &value : rows) {
        const auto point = value.toObject();
        if (!clippedRow(point))
            continue;
        const double left = plot.left() + point.value("startSeconds").toDouble() / end * plot.width();
        const double right = plot.left() + point.value("endSeconds").toDouble() / end * plot.width();
        painter.fillRect(QRectF(left, plot.top(), std::max(2.0, right - left), plot.height()), QColor("#f6dcd6"));
    }
    painter.drawText(QRectF(plot.left(), 385, plot.width(), 30), Qt::AlignCenter,
        secondsAxis ? translator.translate("report", "Seconds since first archived sample") :
                      translator.translate("report", "Minutes since first archived sample"));
    for (const auto &curve : curves) {
        painter.setPen(QPen(curve.color, 3));
        QPainterPath path;
        bool connected = false;
        double previousEnd = 0;
        for (const auto &value : rows) {
            const auto point = value.toObject();
            if ((!point.value("inputClean").toBool() && !clippedRow(point)) ||
                !finiteLevel(point.value(curve.metric))) {
                connected = false;
                continue;
            }
            const double start = point.value("startSeconds").toDouble();
            const double finish = point.value("endSeconds").toDouble();
            const double x = plot.left() + (start + finish) / 2 / end * plot.width();
            const QPointF next(x, y(point.value(curve.metric).toDouble() + curve.correction));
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
    painter.end();
    QByteArray bytes;
    QBuffer buffer(&bytes);
    if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG")) {
        error = translator.translate("report", "Cannot encode the level chart.");
        return {};
    }
    return "data:image/png;base64," + QString::fromLatin1(bytes.toBase64());
}

QJsonObject findPoint(const QJsonArray &array, const QJsonValue &id)
{
    for (const auto &value : array)
        if (value.toObject().value("id") == id)
            return value.toObject();
    return QJsonObject{};
}

// Clipped levels and observed-energy bounds of partial clock windows are lower bounds.
QString atLeast(const QJsonObject &rule)
{
    return (rule.value("lowerBound").toBool() || rule.value("assessedWindow") == QJsonValue("observed-energy")) &&
        finiteLevel(rule.value("observedDb")) ? QString::fromUtf8("≥ ") : QString();
}

QString clockText(double seconds)
{
    const auto whole = qint64(std::floor(std::max(0.0, seconds)));
    const auto rest = QString(":%1").arg(whole % 60, 2, 10, QChar('0'));
    return whole >= 3600 ? QString("%1:%2").arg(whole / 3600).arg(whole / 60 % 60, 2, 10, QChar('0')) + rest :
                           QString::number(whole / 60) + rest;
}

QJsonValue checkDeviation(const QJsonObject &observation)
{
    if (observation.value("kind") == "captured-observation") {
        if (!observation.value("levelsAvailable").toBool())
            return {};
        return observation.value("evidence").toObject().value("deviationDb");
    }
    return observation.value("deviationDb");
}

QJsonValue checkSetting(const QJsonObject &observation, const char *external, const char *captured)
{
    return observation.value("kind") == "captured-observation" ?
        observation.value("evidence").toObject().value(captured) : observation.value(external);
}

// Whether the recording runs over midnight of its time zone; its times then carry the date.
bool crossesMidnight(const QJsonObject &evidence)
{
    const auto start = QDateTime::fromString(evidence.value("startedUtc").toString(), Qt::ISODateWithMs);
    const auto end = QDateTime::fromString(evidence.value("endedUtc").toString(), Qt::ISODateWithMs);
    if (!start.isValid() || !end.isValid())
        return false;
    auto zoneId = evidence.value("measurementTimeZone").toString();
    for (const auto &point : evidence.value("points").toArray())
        if (zoneId.isEmpty())
            zoneId = point.toObject().value("measurementTimeZone").toString();
    const QTimeZone zone(zoneId.toUtf8());
    return zone.isValid() ? start.toTimeZone(zone).date() != end.toTimeZone(zone).date() :
        start.toUTC().date() != end.toUTC().date();
}

// Language, number formatting and the frozen snapshot parts shared by all report sections.
struct ReportContext {
    explicit ReportContext(const QJsonObject &snapshotObject)
        : snapshot(snapshotObject),
          language(snapshotObject.value("language").toString()),
          translator(language),
          locale(language),
          measurement(snapshotObject.value("measurement").toObject()),
          profile(measurement.value("profile").toObject()),
          assessment(measurement.value("profileAssessment").toObject()),
          evidence(measurement.value("recordingEvidence").toObject()),
          recorded(snapshotObject.value("measurementDataAvailable").toBool()),
          audience(profile.value("kind") == "audience"),
          datedTimes(crossesMidnight(evidence))
    {
    }

    QString translate(const char *context, const char *source) const
    {
        return translator.translate(context, source);
    }

    QString number(const QJsonValue &value, int precision = 1) const
    {
        if (finiteLevel(value))
            return locale.toString(value.toDouble(), 'f', precision);
        if (value.isString() && !value.toString().isEmpty())
            return value.toString();
        return translate("report", "unavailable");
    }

    QString withUnit(const QJsonValue &value, const QString &unit, int precision = 1) const
    {
        const auto formatted = number(value, precision);
        return formatted == translate("report", "unavailable") ? formatted : formatted + unit;
    }

    // A registered assessment text with the values it was stored with, translated.
    QString storedText(const assessment::StoredText &stored) const
    {
        auto text = translator.translate("report", stored.sourceText);
        for (const auto &argument : stored.arguments)
            text = text.arg(argument);
        return text;
    }

    // A registered assessment text with its values, translated.
    QString registeredText(assessment::Text text, const QStringList &arguments = {}) const
    {
        auto result = translate("report", assessment::sourceText(text));
        for (const auto &argument : arguments)
            result = result.arg(argument);
        return result;
    }

    QString metricName(const QString &metric) const
    {
        const QHash<QString, QString> names{
            {"leqADb", "LAeq"}, {"leqCDb", "LCeq"}, {"leqZDb", "LZeq"},
            {"clock30mA", "LAeq 30 min"}, {"clock30mC", "LCeq 30 min"},
            {"sampledPeakCDb", registeredText(assessment::Text::MetricSampledPeakC)},
            {"lcpeakInterpolatedEstimateDb", "LCpeak"},
            {"fastMaximumADb", "LAFmax"}, {"slowMaximumADb", "LASmax"},
            {"rollingLeqADb", registeredText(assessment::Text::MetricRollingLeqA)},
            {"rollingLeqCDb", registeredText(assessment::Text::MetricRollingLeqC)},
            {"laeDb", "LAE"}, {"lex8hDb", "LEX,8h"}, {"twaDb", "TWA"}};
        return names.value(metric, metric);
    }

    // The label of a rule result. The labels of a built-in profile are source texts of the profile catalog.
    // A custom profile stores its own labels, or the registered label of the metric, which is translated.
    QString ruleName(const QJsonObject &rule) const
    {
        const auto label = rule.value("label").toString();
        if (label.isEmpty()) {
            const auto metric = rule.value("metric").toString();
            if ((metric == "rollingLeqADb" || metric == "rollingLeqCDb") && rule.value("windowMinutes").toInt() > 0)
                return registeredText(assessment::Text::RollingLeqWindow,
                                      {metric == "rollingLeqCDb" ? "C" : "A",
                                       QString::number(rule.value("windowMinutes").toInt())});
            return metricName(metric);
        }
        if (profile.value("id") != "custom")
            return profileString(label);
        const auto stored = assessment::parseText(label);
        return stored ? storedText(*stored) : label;
    }

    // Built-in profile texts are source texts of the profile catalog; the text of a custom profile is
    // user text and is shown as stored.
    QString profileString(const QString &text) const
    {
        if (text.isEmpty() || profile.value("id") == "custom")
            return text;
        return translator.translate("profile", text.toUtf8().constData());
    }

    QString profileText(const char *key) const
    {
        return profileString(profile.value(QLatin1StringView(key)).toString());
    }

    // The assessment stores English sentences, with the values of the placeholders filled in; a text that
    // is none of them is translated as it is (and reported missing).
    QString reasonText(const QString &reason) const
    {
        const auto stored = assessment::parseText(reason);
        if (!stored)
            return translator.translate("report", reason.toUtf8().constData());
        return storedText(*stored);
    }

    QString stamp(const QJsonValue &value) const
    {
        const auto date = QDateTime::fromString(value.toString(), Qt::ISODateWithMs);
        return date.isValid() ? date.toUTC().toString("yyyy-MM-dd HH:mm:ss 'UTC'") :
            translate("report", "unavailable");
    }

    // A UTC instant in the measurement's own time zone, as the clock windows show it, with the date when the
    // recording crosses midnight. Without a captured zone the time stays UTC and says so.
    QString localTime(const QJsonValue &value, const QJsonValue &timeZone) const
    {
        const auto date = QDateTime::fromString(value.toString(), Qt::ISODateWithMs);
        if (!date.isValid())
            return translate("report", "unavailable");
        const auto zone = QTimeZone(timeZone.toString().toUtf8());
        const auto shown = zone.isValid() ? date.toTimeZone(zone) : date.toUTC();
        const auto time = shown.toString(zone.isValid() ? "HH:mm:ss" : "HH:mm:ss 'UTC'");
        return datedTimes ? locale.toString(shown.date(), QLocale::ShortFormat) + " " + time : time;
    }

    // A span between two UTC instants in the measurement's time zone, or an empty string without both.
    QString localSpan(const QJsonValue &start, const QJsonValue &end, const QJsonValue &timeZone) const
    {
        const auto valid = [](const QJsonValue &value) {
            return QDateTime::fromString(value.toString(), Qt::ISODateWithMs).isValid();
        };
        return valid(start) && valid(end) ? localTime(start, timeZone) + QString::fromUtf8(" – ") +
            localTime(end, timeZone) : QString();
    }

    QString inputGain(const QJsonValue &value) const
    {
        const auto gain = value.toObject();
        const auto dB = [&](const char *key) { return number(gain.value(key)) + " dB"; };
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
QString durationText(const ReportContext &ctx, const QJsonValue &seconds)
{
    if (!finiteLevel(seconds))
        return ctx.number(seconds);
    return clockText(seconds.toDouble()) + (seconds.toDouble() >= 3600 ? " h" : " min");
}

Model statusModel(const QString &value)
{
    return {{"under", value == "under-limit"}, {"over", value == "over-limit"}, {"warning", value == "warning"}};
}

Model metadataModel(const ReportContext &ctx)
{
    QStringList cancellations;
    if (!ctx.recorded)
        for (const auto &event : ctx.snapshot.value("journal").toArray())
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
            {"prepared", ctx.recorded ? QString() : ctx.stamp(ctx.measurement.value("createdUtc"))},
            {"cancellations", cancellations}};
}

PointReport pointReport(const ReportContext &ctx, const QJsonObject &point)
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
QString peakTime(const ReportContext &ctx, const PointReport &report)
{
    const auto utc = report.data.value("lcpeakPeakUtc");
    if (!QDateTime::fromString(utc.toString(), Qt::ISODateWithMs).isValid())
        return {};
    return ", " + ctx.localTime(utc, report.data.value("measurementTimeZone"));
}

// Recorded values or limits of the point for the overview table.
QString pointValues(const ReportContext &ctx, const PointReport &report)
{
    QString values;
    for (const auto &ruleValue : report.result.value("rules").toArray()) {
        const auto rule = ruleValue.toObject();
        if (!values.isEmpty()) values += "\n";
        values += ctx.ruleName(rule) + ": " +
            atLeast(rule) +
            ctx.number(rule.value("observedDb")) +
            " / " + ctx.number(rule.value("limitDb")) + " " + rule.value("unit").toString("dB");
        if (rule.value("dosePercent").isDouble())
            values += ctx.translate("report", " / dose ") +
                (rule.value("lowerBound").toBool() ? QString::fromUtf8("≥ ") : QString()) +
                ctx.number(rule.value("dosePercent")) + " %";
    }
    if (values.isEmpty() && ctx.recorded)
        values = "LAeq: " + ctx.number(report.data.value("leqADb")) + " dB(A)\n" +
            QStringLiteral("LCpeak: ") + ctx.number(report.data.value("lcpeakInterpolatedEstimateDb")) + " dB(C)" +
            peakTime(ctx, report);
    return values;
}

Model checkRow(const ReportContext &ctx, const QJsonObject &observation, bool outdated)
{
    const auto measured = observation.value("evidence").toObject();
    const bool levels = observation.value("levelsAvailable").toBool();
    const auto gain = observation.value("inputGain");
    return {{"after", observation.value("phase") == "post"}, {"outdated", outdated},
            {"observed", ctx.stamp(observation.value("observedUtc"))},
            {"reference", ctx.number(measured.value("referenceDb"))},
            {"reading", ctx.number(levels ? measured.value("leqDb") : QJsonValue())},
            {"deviation", ctx.number(levels ? measured.value("deviationDb") : QJsonValue(), 2)},
            {"range", ctx.number(observation.value("stabilityAvailable").toBool() ?
                                     measured.value("stabilityRangeDb") : QJsonValue(), 2)},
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
QString deviationText(const ReportContext &ctx, const PointReport &report)
{
    const auto &pre = report.pre;
    const auto &post = report.post;
    const auto before = checkDeviation(pre), after = checkDeviation(post);
    const bool comparable = finiteLevel(before) && finiteLevel(after) &&
        pre.value("calibrator") == post.value("calibrator") &&
        checkSetting(pre, "referenceDb", "referenceDb") == checkSetting(post, "referenceDb", "referenceDb") &&
        checkSetting(pre, "frequencyHz", "nominalFrequencyHz") == checkSetting(post, "frequencyHz", "nominalFrequencyHz");
    return comparable ? ctx.number(after.toDouble() - before.toDouble(), 2) : QString();
}

// Also records the current (not outdated) pre and post observations of the report.
Model checksModel(const ReportContext &ctx, PointReport &report)
{
    Models rows;
    for (const auto &checkValue : report.point.value("checks").toArray()) {
        const auto check = checkValue.toObject();
        const auto observation = check.value("observation").toObject();
        const bool outdated = check.value("outdated").toBool();
        if (!outdated)
            (observation.value("phase") == "post" ? report.post : report.pre) = observation;
        rows.append(checkRow(ctx, observation, outdated));
    }
    const auto observations = report.point.value("checks").toArray();
    const bool hasRange = std::any_of(observations.begin(), observations.end(), [](const QJsonValue &check) {
        return check.toObject().value("observation").toObject().value("stabilityAvailable").toBool();
    });
    return {{"rows", rows}, {"hasRange", hasRange}, {"deviation", deviationText(ctx, report)}};
}

Model locationModel(const QJsonObject &location)
{
    if (location.isEmpty())
        return {};
    return {{"measurementLocation", location.value("measurementLocation").toString()},
            {"reference", location.value("referenceLocation").toString()},
            {"direct", location.value("method") == "direct"},
            {"evidence", location.value("evidence").toString()}};
}

Models correctionRows(const ReportContext &ctx, const QJsonObject &location)
{
    Models rows;
    if (location.isEmpty())
        return rows;
    const auto correction = math::LocationCorrection::fromJson(location);
    for (const auto curve : Weighting::allCurves) {
        const QString name = Weighting::curveName(curve);
        rows.append(Model{{"weighting", name}, {"reference", location.value("referenceLocation").toString()},
                          {"correction", ctx.number(correction.correctionDb(curve)) + " dB(" + name + ")"}});
    }
    return rows;
}

// The time from the calibration check to the start of the recording, empty when either is unknown.
QString ageText(const ReportContext &ctx, const QJsonValue &from, const QJsonValue &to)
{
    const auto start = QDateTime::fromString(from.toString(), Qt::ISODateWithMs);
    const auto end = QDateTime::fromString(to.toString(), Qt::ISODateWithMs);
    if (!start.isValid() || !end.isValid() || end < start)
        return {};
    const double seconds = double(start.secsTo(end));
    return seconds >= 2 * 86400 ? ctx.number(QJsonValue(seconds / 86400)) + " d" : durationText(ctx, QJsonValue(seconds));
}

Model calibrationModel(const ReportContext &ctx, const PointReport &report)
{
    if (!report.chain.contains("acousticCalibration"))
        return {};
    const auto calibration = report.chain.value("acousticCalibration").toObject();
    QJsonValue originalCheckTime;
    for (const auto &entry : report.point.value("checks").toArray())
        if (entry.toObject().value("id") == calibration.value("checkId"))
            originalCheckTime = entry.toObject().value("observation").toObject().value("observedUtc");
    return {{"gain", ctx.number(report.chain.value("sourceSnapshot").toObject().value("gain"), 3)},
            {"pressure", ctx.number(calibration.value("pascalsPerFullScale"), 6)},
            {"basedOn", ctx.stamp(originalCheckTime)},
            {"age", ageText(ctx, originalCheckTime, ctx.evidence.value("startedUtc"))},
            {"digest", calibration.value("capturedDigest").toString()}};
}

// No location correction: every weighting is shown unchanged.
bool correctionsAreZero(const QJsonObject &location)
{
    if (location.isEmpty())
        return true;
    const auto correction = math::LocationCorrection::fromJson(location);
    for (const auto curve : Weighting::allCurves)
        if (correction.correctionDb(curve) != 0)
            return false;
    return true;
}

Model chainModel(const ReportContext &ctx, const PointReport &report)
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
QString basisText(const ReportContext &ctx, const QString &metric)
{
    const auto basis = assessment::metricBasis(metric);
    if (basis == "recording")
        return ctx.translate("report", "Whole recording");
    if (basis == "recording-maximum")
        return ctx.translate("report", "Maximum of the recording");
    if (basis == "clock-30-minute")
        return ctx.translate("report", "Clock-aligned 30-minute window");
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

RuleTime ruleTime(const ReportContext &ctx, const PointReport &report, const QJsonObject &rule)
{
    const auto metric = rule.value("metric").toString();
    const auto &data = report.data;
    const auto zone = data.value("measurementTimeZone");
    const auto levels = data.value("profileLevels").toObject();
    QString text;
    bool expected = true;
    if (metric == "lcpeakInterpolatedEstimateDb" || metric == "fastMaximumADb" || metric == "slowMaximumADb") {
        const char *key = metric == "fastMaximumADb" ? "fastMaximumAUtc" :
                          metric == "slowMaximumADb" ? "slowMaximumAUtc" : "lcpeakPeakUtc";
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
        const auto window = levels.value(QStringLiteral("rolling%1m%2").arg(rule.value("windowMinutes").toInt())
            .arg(metric == "rollingLeqCDb" ? "C" : "A")).toObject();
        text = ctx.localSpan(window.value("maximumStartUtc"), window.value("maximumEndUtc"), zone);
    } else {
        expected = false;
    }
    if (text.isEmpty() && expected)
        return {ctx.translate("report", "Time not recorded"), true};
    return {text, false};
}

// One decimal, more when the shown level would equal the limit although the level does not.
int comparisonPrecision(const QJsonValue &observed, const QJsonValue &limit)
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

// The distance below the limit with its sign, or an empty string where it has no meaning.
QString marginText(const ReportContext &ctx, const QJsonObject &rule, int precision)
{
    const auto observed = rule.value("observedDb"), limit = rule.value("limitDb");
    if (!finiteLevel(observed) || !finiteLevel(limit) || rule.value("lowerBound").toBool() ||
        rule.value("assessedWindow") == QJsonValue("observed-energy") || rule.value("dosePercent").isDouble())
        return {};
    const double scale = std::pow(10.0, precision);
    const double margin = std::round((limit.toDouble() - observed.toDouble()) * scale) / scale;
    return (margin > 0 ? "+" : "") + ctx.number(QJsonValue(margin == 0 ? 0.0 : margin), precision);
}

Model ruleModel(const ReportContext &ctx, const PointReport &report, const QJsonObject &rule)
{
    const auto reason = rule.value("reason").toString();
    const bool provisional = rule.value("provisional").toBool();
    const QString lowerBound = rule.value("lowerBound").toBool() ? QString::fromUtf8("≥ ") : QString();
    const int precision = comparisonPrecision(rule.value("observedDb"), rule.value("limitDb"));
    const auto time = ruleTime(ctx, report, rule);
    return {{"name", ctx.ruleName(rule)},
            {"basis", basisText(ctx, rule.value("metric").toString())},
            {"observed", atLeast(rule) + ctx.number(rule.value("observedDb"), precision)},
            {"time", time.text}, {"timeMissing", time.missing},
            {"limit", ctx.number(rule.value("limitDb"), precision)},
            {"margin", marginText(ctx, rule, precision)},
            {"unit", rule.value("unit").toString("dB")},
            {"status", statusModel(rule.value("status").toString())},
            {"dose", rule.value("dosePercent").isDouble() ?
                         lowerBound + ctx.number(rule.value("dosePercent")) + " %" : QString()},
            {"reason", reason.isEmpty() ? QString() : ctx.reasonText(reason)},
            {"provisional", provisional},
            {"observedMinutes", provisional ? ctx.number(QJsonValue(rule.value("window").toObject()
                .value("currentObservedSeconds").toDouble() / 60.0)) : QString()}};
}

Model inputGainModel(const ReportContext &ctx, const PointReport &report)
{
    const auto gain = report.data.value("inputGain").toObject();
    const auto calibrated = report.chain.value("sourceSnapshot").toObject().value("inputGainAtCalibration");
    const auto changes = gain.value("changes").toArray();
    const int omitted = gain.value("omittedChanges").toInt();
    const bool sinceCalibration = calibrated.isObject() && calibrated != gain.value("start");
    Models changeRows;
    for (const auto &changeValue : changes) {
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

Model resultsModel(const ReportContext &ctx, const PointReport &report)
{
    const auto &data = report.data;
    Models rules;
    for (const auto &rule : report.result.value("rules").toArray())
        rules.append(ruleModel(ctx, report, rule.toObject()));
    const auto reason = report.result.value("reason").toString();
    return {{"gain", data.value("inputGain").isObject() ? inputGainModel(ctx, report) : Model{}},
            {"reason", reason.isEmpty() ? QString() : ctx.reasonText(reason)},
            {"rules", rules},
            {"leqA", ctx.number(data.value("leqADb"))}, {"leqC", ctx.number(data.value("leqCDb"))},
            {"leqZ", ctx.number(data.value("leqZDb"))}, {"fastMaximum", ctx.number(data.value("fastMaximumADb"))},
            {"peak", ctx.number(data.value("lcpeakInterpolatedEstimateDb"))},
            {"peakTime", peakTime(ctx, report)}, {"peakTimeMissing", peakTime(ctx, report).isEmpty()}};
}

Model qualityModel(const ReportContext &ctx, const PointReport &report)
{
    const auto &data = report.data;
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
            for (const auto &entry : check.value("shortfalls").toArray()) {
                const auto shortfall = entry.toObject();
                items.append(ctx.translate("report", "%1: %2 dB needed, %3 dB available")
                                 .arg(ctx.profileString(shortfall.value("label").toString()),
                                      ctx.number(shortfall.value("requiredDb")), ctx.number(shortfall.value("availableDb"))));
            }
            rangeNote = ctx.translate("report", "The full-scale level is too low for these limits; peaks above it clip: ") +
                items.join("; ");
        }
    }
    return {{"rangeNote", rangeNote}, {"rangeShortfall", rangeShortfall},
            {"duration", durationText(ctx, data.value("durationSeconds"))},
            {"missing", ctx.number(data.value("missingSamples"))},
            {"clipped", ctx.number(data.value("clippedSamples"))},
            {"invalid", ctx.number(data.value("invalidSamples"))},
            {"uncertain", ctx.number(data.value("uncertainIntervals"))},
            {"scale", ctx.withUnit(data.value("sampleRate"), " Hz", 0) + " | " + range},
            {"error", ctx.evidence.value("workerError").toString()},
            {"irregularEnd", data.value("endedIrregularly").toBool() ?
                ctx.translate("report", "The recording ended irregularly and was recovered from its archive.") : QString()}};
}

QString levelCorrected(const ReportContext &ctx, const QJsonObject &entry, const char *key, double correction)
{
    const auto level = entry.value(key);
    if (!finiteLevel(level))
        return ctx.number(level);
    return (clippedRow(entry) ? QString::fromUtf8("≥ ") : QString()) + ctx.number(level.toDouble() + correction);
}

Models historyRows(const ReportContext &ctx, const QJsonArray &timelineRows, double correctionA, double correctionC,
                   const QJsonValue &timeZone)
{
    Models rows;
    for (const auto &value : timelineRows) {
        const auto entry = value.toObject();
        rows.append(Model{{"time", ctx.localTime(entry.value("startUtc"), timeZone)},
                          {"a", levelCorrected(ctx, entry, "leqADb", correctionA)},
                          {"c", levelCorrected(ctx, entry, "leqCDb", correctionC)},
                          {"peak", levelCorrected(ctx, entry, "lcpeakInterpolatedEstimateDb", correctionC)},
                          {"clean", entry.value("inputClean").toBool()}, {"clipped", clippedRow(entry)}});
    }
    return rows;
}

Models clippingRows(const QJsonObject &timeline)
{
    Models rows;
    for (const auto &value : timeline.value("clipping").toArray()) {
        const auto event = value.toObject();
        rows.append(Model{{"range", clockText(event.value("startSeconds").toDouble()) + " - " +
                                        clockText(event.value("endSeconds").toDouble())},
                          {"samples", event.value("clippedSamples").toString()}});
    }
    return rows;
}

// The limits of the profile's rules that apply to one of the plotted curves, in the colour of that curve.
QList<ChartLimit> chartLimits(const ReportContext &ctx, const PointReport &report)
{
    QList<ChartLimit> limits;
    for (const auto &ruleValue : report.result.value("rules").toArray()) {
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
            limits.append({ctx.ruleName(rule) + " " + ctx.number(rule.value("limitDb"), 0), rule.value("limitDb").toDouble(), color});
    }
    return limits;
}

// The first chart of the report becomes the overview; later charts stay with their point.
Model historyModel(const ReportContext &ctx, const PointReport &report, Model &overview, QString &error)
{
    const auto &timeline = report.timeline;
    const auto rows = timeline.value("rows").toArray();
    Model model{{"available", timeline.value("available").toBool() && !rows.isEmpty()}, {"chart", QString()},
                {"overview", false}, {"clipped", false}, {"bucketSeconds", QString()}, {"rows", Models{}},
                {"clipping", Models{}}};
    if (!model.value("available").toBool())
        return model;
    const auto locationCorrection = ctx.audience ?
        math::LocationCorrection::fromJson(report.location) : math::LocationCorrection{};
    const double correctionA = locationCorrection.correctionDb(Weighting::A);
    const double correctionC = locationCorrection.correctionDb(Weighting::C);
    const auto limits = chartLimits(ctx, report);
    const auto chart = trendImage(rows, correctionA, correctionC, limits, ctx.translator, ctx.locale, error);
    const bool clipped = std::any_of(rows.begin(), rows.end(), [](const QJsonValue &row) { return clippedRow(row.toObject()); });
    const bool promoted = overview.value("chart").toString().isEmpty() && !chart.isEmpty();
    if (promoted)
        overview = {{"name", report.name}, {"chart", chart}, {"clipped", clipped}, {"hasLimits", !limits.isEmpty()},
                    {"noCorrection", correctionA == 0 && correctionC == 0},
                    {"correctionA", ctx.number(correctionA)}, {"correctionC", ctx.number(correctionC)}};
    model.insert("chart", chart);
    model.insert("overview", promoted);
    model.insert("clipped", clipped);
    model.insert("hasLimits", !limits.isEmpty());
    model.insert("bucketSeconds", ctx.number(timeline.value("bucketSeconds"), 0));
    const auto historyTable = historyRows(ctx, rows, correctionA, correctionC, report.data.value("measurementTimeZone"));
    model.insert("hasProblems", std::any_of(historyTable.begin(), historyTable.end(),
                                            [](const QVariant &row) { return !row.toMap().value("clean").toBool(); }));
    model.insert("rows", historyTable);
    model.insert("clipping", clippingRows(timeline));
    return model;
}

// Share of the window that was recorded; a complete window is exactly 100 %.
QString coverageText(const ReportContext &ctx, double recordedSamples, double expectedSamples, bool complete)
{
    if (complete)
        return ctx.number(QJsonValue(100.0), 0) + " %";
    return expectedSamples > 0 ? ctx.number(QJsonValue(std::min(1.0, recordedSamples / expectedSamples) * 100.0)) + " %" :
        ctx.number(QJsonValue());
}

bool ruleUsesMetric(const ReportContext &ctx, const char *metric)
{
    const auto rules = ctx.profile.value("assessmentRules").toArray();
    return std::any_of(rules.begin(), rules.end(), [&](const QJsonValue &rule) {
        return rule.toObject().value("metric") == QLatin1StringView(metric);
    });
}

Models clockWindows(const ReportContext &ctx, const QJsonObject &data)
{
    Models windows;
    const double sampleRate = data.value("sampleRate").toDouble();
    const auto zone = data.value("measurementTimeZone");
    for (const auto &value : data.value("halfHourLeqA").toArray()) {
        const auto window = value.toObject();
        const bool complete = window.value("complete").toBool();
        const bool completeC = window.value("completeC").toBool();
        const auto recordedSamples = window.value("recordedSamples").toString().toDouble();
        const auto expectedSamples = window.value("expectedSamples").toString().toDouble();
        const auto peakTime = window.value("lcpeakUtc");
        windows.append(Model{{"start", window.value("startLocal").toString()}, {"end", window.value("endLocal").toString()},
            {"complete", complete},
            {"leq", ctx.number(window.value(complete ? "leqADb" : "observedLeqADb"))},
            {"leqC", ctx.number(window.value(completeC ? "leqCDb" : "observedLeqCDb"))},
            {"completeC", completeC},
            {"peak", ctx.number(window.value("lcpeakDb")) +
                (QDateTime::fromString(peakTime.toString(), Qt::ISODateWithMs).isValid() ?
                     ", " + ctx.localTime(peakTime, zone) : QString())},
            {"overload", sampleRate > 0 ? ctx.number(window.value("clippedSamples").toString().toDouble() / sampleRate, 2) + " s" :
                 ctx.number(QJsonValue())},
            {"coverage", coverageText(ctx, recordedSamples, expectedSamples, complete)}});
    }
    return windows;
}

Model clockModel(const ReportContext &ctx, const PointReport &report)
{
    const auto &data = report.data;
    const auto inputClock = data.value("profileLevels").toObject().value("inputClock").toObject();
    QString drift, sampleRate, span;
    if (inputClock.value("available").toBool()) {
        const auto ppm = inputClock.value("driftPpm").toDouble();
        drift = QString("%1 ppm (%2 s/h)").arg(ppm >= 0 ? "+" + ctx.number(QJsonValue(ppm)) : ctx.number(QJsonValue(ppm)),
                                                (ppm >= 0 ? "+" : "") + ctx.locale.toString(ppm * 3600e-6, 'f', 2));
        sampleRate = ctx.number(inputClock.value("effectiveSampleRate"));
        span = ctx.number(QJsonValue(inputClock.value("spanSeconds").toDouble() / 60.0));
    }
    const auto windows = data.value("halfHourLeqA").toArray();
    const bool hasPeak = std::any_of(windows.begin(), windows.end(), [](const QJsonValue &window) {
        return window.toObject().contains("lcpeakDb");
    });
    return {{"drift", drift}, {"sampleRate", sampleRate}, {"span", span},
            {"timeZone", data.value("measurementTimeZone").toString()}, {"windows", clockWindows(ctx, data)},
            {"hasC", ruleUsesMetric(ctx, "clock30mC")}, {"hasPeak", hasPeak}};
}

// The rows of the result table on the first page: every rule of every point with its value, time and limit,
// or, for a profile without limits, the recorded LAeq and LCpeak.
Models summaryRows(const ReportContext &ctx, const QJsonArray &points)
{
    Models rows;
    for (const auto &pointValue : points) {
        const auto report = pointReport(ctx, pointValue.toObject());
        const auto rules = report.result.value("rules").toArray();
        for (const auto &ruleValue : rules) {
            auto row = ruleModel(ctx, report, ruleValue.toObject());
            row.insert("point", report.name);
            row.insert("assessed", true);
            rows.append(row);
        }
        if (rules.isEmpty()) {
            const auto peak = report.data.value("lcpeakInterpolatedEstimateDb");
            const auto peakTimeText = QDateTime::fromString(report.data.value("lcpeakPeakUtc").toString(), Qt::ISODateWithMs).isValid() ?
                ctx.localTime(report.data.value("lcpeakPeakUtc"), report.data.value("measurementTimeZone")) : QString();
            const Model unassessed{{"assessed", false}, {"limit", QString()}, {"margin", QString()},
                                   {"point", report.name}, {"status", Model{}}};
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
            peakRow.insert("time", peakTimeText.isEmpty() ? ctx.translate("report", "Time not recorded") : peakTimeText);
            peakRow.insert("timeMissing", peakTimeText.isEmpty());
            rows.append(peakRow);
        }
    }
    return rows;
}

// The operator's notes of the point from the journal, with the time they were entered.
Models notesModel(const ReportContext &ctx, const PointReport &report)
{
    Models rows;
    const auto zone = report.data.value("measurementTimeZone");
    for (const auto &value : ctx.snapshot.value("journal").toArray()) {
        const auto event = value.toObject();
        const auto payload = event.value("payload").toObject();
        if (event.value("kind") != "operator-annotation-recorded" ||
            payload.value("measurementPointId") != report.point.value("id"))
            continue;
        rows.append(Model{{"time", ctx.localTime(event.value("utc"), zone)}, {"author", payload.value("author").toString()},
                          {"category", payload.value("category").toString()}, {"text", payload.value("text").toString()}});
    }
    return rows;
}

// The events of the recording in the order they happened: start and end, input overloads, checks, gain and
// location changes. Overloads are placed by their sample position after the start of the recording.
Model eventsModel(const ReportContext &ctx)
{
    struct Entry {
        QDateTime when;
        QString shown, point, text;
    };
    QList<Entry> entries;
    if (!ctx.recorded)
        return Model{{"rows", Models{}}};
    constexpr int MaximumOverloadsPerPoint = 10;
    const auto points = ctx.measurement.value("points").toArray();
    const auto zone = ctx.evidence.value("measurementTimeZone");
    const auto parse = [](const QJsonValue &value) { return QDateTime::fromString(value.toString(), Qt::ISODateWithMs); };
    const auto shownTime = [&](const QDateTime &when) {
        return ctx.localTime(when.toUTC().toString(Qt::ISODateWithMs), zone);
    };
    const auto add = [&](const QDateTime &when, const QString &point, const QString &text, const QString &shown = {}) {
        if (when.isValid())
            entries.append({when, shown.isEmpty() ? shownTime(when) : shown, point, text});
    };
    const auto started = parse(ctx.evidence.value("startedUtc"));
    add(started, {}, ctx.translate("report", "Recording started"));
    add(parse(ctx.evidence.value("endedUtc")), {}, ctx.translate("report", "Recording ended"));

    QHash<QString, QString> names;
    for (const auto &value : points) {
        const auto report = pointReport(ctx, value.toObject());
        names.insert(report.point.value("id").toString(), report.name);
        const auto uncertain = report.data.value("uncertainIntervals");
        const bool clockKnown = (uncertain.isString() ? uncertain.toString().toDouble() : uncertain.toDouble()) == 0;
        const auto overloads = report.timeline.value("clipping").toArray();
        int listed = 0;
        for (const auto &overloadValue : overloads) {
            const auto overload = overloadValue.toObject();
            const auto when = started.isValid() ?
                started.addMSecs(qRound64(overload.value("startSeconds").toDouble() * 1000.0)) : QDateTime();
            if (listed == MaximumOverloadsPerPoint) {
                add(when, report.name, ctx.translate("report", "%1 more input overloads, listed in the level history")
                                           .arg(overloads.size() - listed),
                    clockKnown ? QString() : ctx.translate("report", "%1 after start").arg(clockText(overload.value("startSeconds").toDouble())));
                break;
            }
            ++listed;
            add(when, report.name,
                ctx.translate("report", "Input overload, %1 clipped samples").arg(overload.value("clippedSamples").toString()),
                clockKnown ? QString() : ctx.translate("report", "%1 after start").arg(clockText(overload.value("startSeconds").toDouble())));
        }
    }
    for (const auto &value : ctx.snapshot.value("journal").toArray()) {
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
            add(when, point, ctx.translate("report", "Input gain changed from %1 dB to %2 dB")
                                 .arg(ctx.number(payload.value("oldGainDb")), ctx.number(payload.value("newGainDb"))));
        else if (kind == "location-correction-applied")
            add(when, point, ctx.translate("report", "Location correction applied"));
    }
    std::stable_sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) { return a.when < b.when; });
    Models rows;
    for (const auto &entry : std::as_const(entries))
        rows.append(Model{{"time", entry.shown}, {"point", entry.point}, {"text", entry.text}});
    return Model{{"rows", rows}};
}

Model pointModel(const ReportContext &ctx, const QJsonObject &pointObject, Model &overview, QString &error)
{
    auto report = pointReport(ctx, pointObject);
    Model model{{"name", report.name},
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
        model.insert("history", historyModel(ctx, report, overview, error));
        model.insert("clock", clockModel(ctx, report));
    }
    return model;
}

Model profileModel(const ReportContext &ctx)
{
    const auto &profile = ctx.profile;
    const bool occupational = profile.value("kind") == "occupational";
    const bool legal = ctx.audience || occupational;
    const bool assessed = occupational && ctx.recorded;
    QStringList instructions;
    if (legal)
        for (const auto &instruction : profile.value("instructions").toArray())
            instructions.append(ctx.profileString(instruction.toString()));
    return {{"scope", ctx.profileText("scope")},
            {"basis", ctx.profileText("basis")},
            {"source", profile.value("source").toString()},
            {"legal", legal},
            {"legalStatus", legal ? ctx.profileText("legalStatus") : QString()},
            {"instructions", instructions},
            {"assessment", assessed},
            {"assessmentScope", assessed ? ctx.reasonText(ctx.assessment.value("scope").toString()) : QString()},
            {"durationBasis", assessed ? ctx.reasonText(ctx.assessment.value("durationBasis").toString()) : QString()}};
}

Model integrityModel(const ReportContext &ctx, const QByteArray &snapshotDigest)
{
    const auto software = ctx.snapshot.value("software").toObject();
    return {{"reportId", ctx.snapshot.value("reportId").toString()},
            {"exported", ctx.stamp(ctx.snapshot.value("createdUtc"))},
            {"digest", QString::fromLatin1(snapshotDigest)},
            {"software", software.value("name").toString()},
            {"version", software.value("version").toString()}};
}

// The parts of a point the layout shows, read by point.html and its partials.
Model partsModel(const ReportLayout &layout)
{
    Model parts;
    for (const auto &part : ReportLayout::pointParts())
        parts.insert(part, layout.pointPartEnabled(part));
    return parts;
}

// Everything the templates show: final strings and flags, no HTML.
Model reportModel(const ReportContext &ctx, const QByteArray &snapshotDigest, const ReportLayout &layout,
                  QString &error)
{
    Model overview{{"name", QString()}, {"chart", QString()}, {"clipped", false}, {"hasLimits", false},
                   {"noCorrection", true},
                   {"correctionA", QString()}, {"correctionC", QString()}};
    Models points;
    for (const auto &pointValue : ctx.measurement.value("points").toArray())
        points.append(pointModel(ctx, pointValue.toObject(), overview, error));
    return {{"recorded", ctx.recorded}, {"audience", ctx.audience},
            {"cancelled", ctx.measurement.value("state") == "cancelled"},
            {"status", statusModel(ctx.recorded ? ctx.assessment.value("status").toString() : QString())},
            {"metadata", metadataModel(ctx)}, {"overview", overview}, {"points", points},
            {"summary", Model{{"rows", ctx.recorded ? summaryRows(ctx, ctx.measurement.value("points").toArray()) : Models{}}}},
            {"events", eventsModel(ctx)},
            {"profile", profileModel(ctx)}, {"integrity", integrityModel(ctx, snapshotDigest)},
            {"parts", partsModel(layout)}, {"signature", layout.signature()},
            {"annexed", layout.sectionEnabled("annex")},
            {"annex", Model{{"any", ctx.recorded && (layout.pointPartEnabled("history") || layout.pointPartEnabled("clock"))}}}};
}

// The enabled sections in layout order.
Models renderSections(TemplateEngine &engine, const Model &model, const ReportLayout &layout, QString &error)
{
    Models sections;
    for (const auto &section : layout.sections()) {
        if (!section.enabled)
            continue;
        const auto &id = section.id;
        QString html;
        if (!engine.render(sectionTemplate(id), model, html, error))
            return {};
        sections.append(Model{{"id", id}, {"html", html}});
    }
    return sections;
}

void appendMissing(const Translator &translator, QStringList *missingTranslations)
{
    if (!missingTranslations)
        return;
    for (const auto &text : translator.missing())
        if (!missingTranslations->contains(text))
            missingTranslations->append(text);
}

} // namespace

bool measurementReportHtml(const QJsonObject &snapshot, const QByteArray &snapshotDigest, const ReportLayout &layout,
                           QString &html, QString &error, QStringList *missingTranslations)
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
        for (const auto *file : ReportFontFiles) {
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

bool loadReportTemplate(const QString &name, QString &source, QString &error)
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
    for (auto &file : files)
        file.chop(5);
    return files;
}

QStringList sectionTemplates()
{
    QStringList names{PageTemplate};
    for (const auto &id : ReportLayout::sectionIds())
        names.append(sectionTemplate(id));
    return names;
}

QByteArray templateSetDigest()
{
    // Names are sorted with their extension, like `LC_ALL=C sort` of the file names.
    QCryptographicHash hash(QCryptographicHash::Sha256);
    bool any = false;
    for (const auto &name : templateNames()) {
        QFile file(TemplateDirectory + name + ".html");
        if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file))
            return {};
        any = true;
    }
    return any ? hash.result().toHex() : QByteArray();
}

bool writeMeasurementReportPdf(QIODevice &output, const QJsonObject &snapshot, const QByteArray &snapshotDigest,
                               const ReportLayout &layout, int &pageCount, QString &error,
                               QStringList *missingTranslations)
{
    pageCount = 0;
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
    const auto pages = document.pageCount();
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
        painter.drawText(QRectF(0, 0, area.width(), HeaderHeight), Qt::AlignLeft | Qt::AlignVCenter,
                         "OpenForkMeasure  /  " + title);
        painter.save();
        painter.setClipRect(QRectF(0, HeaderHeight, area.width(), contentHeight));
        painter.translate(0, HeaderHeight - page * contentHeight);
        QAbstractTextDocumentLayout::PaintContext context;
        context.clip = QRectF(0, page * contentHeight, area.width(), contentHeight);
        document.documentLayout()->draw(&painter, context);
        painter.restore();
        painter.drawText(QRectF(0, area.height() - FooterHeight, area.width() - 110, FooterHeight),
                         Qt::AlignLeft | Qt::AlignVCenter, snapshot.value("reportId").toString().left(8));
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
