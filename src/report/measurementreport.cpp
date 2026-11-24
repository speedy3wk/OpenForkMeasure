#include "measurementreport.h"

#include <QAbstractTextDocumentLayout>
#include <QBuffer>
#include <QDateTime>
#include <QFile>
#include <QFont>
#include <QHash>
#include <QImage>
#include <QJsonArray>
#include <QLocale>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPainterPath>
#include <QPdfWriter>
#include <QRegularExpression>
#include <QTextDocument>
#include <QTextOption>
#include <QTimeZone>
#include <algorithm>
#include <cmath>
#include <limits>

#include "math/locationcorrection.h"

namespace report {
namespace {

QString escaped(const QString &value)
{
    return value.toHtmlEscaped().replace("\n", "<br>");
}

bool loadTemplate(const QString &name, QString &html, QString &error)
{
    QFile file(":/measurement/report/" + name + ".html");
    if (!file.open(QIODevice::ReadOnly)) {
        error = QString("Cannot load report template %1: %2").arg(name, file.errorString());
        return false;
    }
    html = QString::fromUtf8(file.readAll());
    if (file.error() != QFileDevice::NoError || html.isEmpty()) {
        error = QString("Cannot read report template %1: %2").arg(name, file.errorString());
        return false;
    }
    return true;
}

// Inserted user values are not interpreted as template tokens.
QString render(const QString &source, const QHash<QString, QString> &values, QString &error)
{
    static const QRegularExpression token("\\{\\{([A-Za-z][A-Za-z0-9]*)\\}\\}");
    QString html;
    qsizetype position = 0;
    auto matches = token.globalMatch(source);
    while (matches.hasNext()) {
        const auto match = matches.next();
        const auto value = values.constFind(match.captured(1));
        if (value == values.cend()) {
            error = QString("Unknown report template placeholder: %1").arg(match.captured(1));
            return {};
        }
        html += source.mid(position, match.capturedStart() - position);
        html += *value;
        position = match.capturedEnd();
    }
    return html + source.mid(position);
}

QString row(const QStringList &cells, bool heading = false)
{
    const auto tag = heading ? QString("th") : QString("td");
    QString result = "<tr>";
    for (const auto &cell : cells)
        result += "<" + tag + ">" + escaped(cell) + "</" + tag + ">";
    return result + "</tr>";
}

QString table(const QStringList &headings, const QString &rows)
{
    return "<table width=\"100%\" class=\"measurement-table\" cellspacing=\"0\" cellpadding=\"5\"><thead>" +
        row(headings, true) + "</thead><tbody>" + rows + "</tbody></table>";
}

bool finiteLevel(const QJsonValue &value)
{
    return value.isDouble() && std::isfinite(value.toDouble());
}

bool clippedRow(const QJsonObject &row)
{
    return row.value("clippedSamples").toString("0") != "0";
}

// Assessment reasons are stored as English sentences in the snapshot.
QString germanReason(const QString &reason)
{
    static const QHash<QString, QString> sentences{
        {"The input clipped, so this level is a lower bound and compliance cannot be confirmed.",
         "Der Eingang war übersteuert. Dieser Pegel ist eine Untergrenze; die Einhaltung kann nicht bestätigt werden."},
        {"The input clipped. The true level is at least this high and already exceeds the limit.",
         "Der Eingang war übersteuert. Der wahre Pegel ist mindestens so hoch und überschreitet den Grenzwert bereits."},
        {"The input clipped. Levels are lower bounds; compliance cannot be confirmed.",
         "Der Eingang war übersteuert. Die Pegel sind Untergrenzen; die Einhaltung kann nicht bestätigt werden."},
        {"A complete 30-minute window exceeded the limit.",
         "Ein vollständiges 30-Minuten-Intervall hat den Grenzwert überschritten."},
        {"The energy observed in a 30-minute window already exceeds the limit for the whole window.",
         "Die in einem 30-Minuten-Intervall gemessene Schallenergie überschreitet bereits allein den Grenzwert für das ganze Intervall."},
        {"At the current level the running 30-minute window ends above the limit.",
         "Beim aktuellen Pegel endet das laufende 30-Minuten-Intervall über dem Grenzwert."},
        {"The running 30-minute window is provisional until it completes.",
         "Das laufende 30-Minuten-Intervall ist bis zu seinem Ende vorläufig."},
        {"The 30-minute window has uncertain timing or input.", "Das 30-Minuten-Intervall hat eine unsichere Zeitbasis oder unsichere Eingangsdaten."},
        {"The measurement window has uncertain timing or input.", "Das Messintervall hat eine unsichere Zeitbasis oder unsichere Eingangsdaten."},
        {"Waiting for valid measured levels.", "Es liegen noch keine gültigen Messwerte vor."},
        {"The integrated noise dose is unavailable for this recording.", "Die integrierte Lärmdosis ist für diese Aufzeichnung nicht verfügbar."},
        {"Area noise level at the microphone position during the recorded period; not a personal exposure measurement. Exceedances are definitive; results below a limit cover only the recorded period.",
         "Arbeitsbereichspegel am Mikrofonort im aufgezeichneten Zeitraum; keine personenbezogene Expositionsmessung. Überschreitungen der Referenzwerte stehen fest; Unterschreitungen gelten nur für den aufgezeichneten Zeitraum."},
        {"Area noise level at the microphone position during the recorded period; not a personal exposure measurement. Action values are compared to unattenuated levels; exposure limits requiring hearing-protector attenuation are not assessable without attenuation data.",
         "Arbeitsbereichspegel am Mikrofonort im aufgezeichneten Zeitraum; keine personenbezogene Expositionsmessung. Auslösewerte werden mit ungedämpften Pegeln verglichen; Expositionsgrenzwerte, die die Dämmung von Gehörschutz berücksichtigen, sind ohne Dämpfungsdaten nicht bewertbar."},
        {"This exposure limit includes hearing-protector attenuation, which was not supplied.",
         "Dieser Expositionsgrenzwert berücksichtigt die Dämmung durch Gehörschutz, für die keine Daten vorliegen."},
        {"Recorded samples only; no shift extrapolation. The unrecorded remainder of the shift is not assessed.",
         "Nur aufgezeichnete Samples; keine Hochrechnung auf eine Schicht. Der nicht aufgezeichnete Schichtrest wird nicht bewertet."},
        {"The limit comparison is invalid.", "Der Grenzwertvergleich ist ungültig."},
        {"The recording does not cover the whole input.", "Die Aufzeichnung deckt den Eingang nicht vollständig ab."},
        {"The recording has no usable duration.", "Die Aufzeichnung hat keine verwertbare Dauer."},
        {"The clipping count of the input is unknown.", "Die Anzahl übersteuerter Samples ist unbekannt."},
        {"The input delivered invalid samples.", "Der Eingang hat ungültige Samples geliefert."},
        {"Parts of the input signal are missing.", "Teile des Eingangssignals fehlen."},
        {"The input dropped or delivered invalid samples.", "Der Eingang hat Samples verloren oder ungültige Samples geliefert."},
        {"The recorded short Leq window is unavailable or invalid.", "Das aufgezeichnete kurze Leq-Intervall ist nicht verfügbar oder ungültig."},
        {"This value is unavailable for the recording.", "Dieser Wert ist für die Aufzeichnung nicht verfügbar."},
        {"One or more values are unavailable for the recording.", "Ein oder mehrere Werte sind für die Aufzeichnung nicht verfügbar."},
        {"One or more recorded points or rules are not assessable.", "Ein oder mehrere Messpunkte oder Regeln sind nicht bewertbar."},
        {"No recorded points.", "Keine aufgezeichneten Messpunkte."},
        {"The documented location correction is unavailable.", "Die dokumentierte Ortskorrektur ist nicht verfügbar."},
        {"Document the microphone location, audience reference locations and correction method.",
         "Mikrofonort, Publikums-Bezugsorte und Korrekturverfahren dokumentieren."},
        {"Audience transfer corrections must be finite numbers between -60 and +60 dB.",
         "Transferkorrekturen müssen Zahlen zwischen -60 und +60 dB sein."},
        {"Select a direct measurement or a documented transfer correction.",
         "Direkte Messung oder dokumentierte Transferkorrektur auswählen."},
        {"Direct measurements require coincident microphone and audience locations with zero correction.",
         "Eine direkte Messung setzt gleiche Mikrofon- und Publikumsorte ohne Korrektur voraus."},
        {"Describe how the A/C transfer corrections were determined.",
         "Beschreiben, wie die A-/C-Transferkorrekturen ermittelt wurden."},
        {"Unsupported or unavailable measurement profile.", "Nicht unterstütztes oder nicht verfügbares Messprofil."},
        {"The selected measurement profile does not match a supported revision.",
         "Das gewählte Messprofil entspricht keiner unterstützten Revision."}};
    return sentences.value(reason, reason);
}

QString trendImage(const QJsonArray &rows, double correctionA, double correctionC,
                   bool german, QString &error)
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
    const QLocale locale(german ? QLocale::German : QLocale::English);
    const bool secondsAxis = end < 120;
    low = std::floor((low - 3) / 10) * 10;
    high = std::ceil((high + 3) / 10) * 10;
    high = std::max(high, low + 20);
    QImage image(1280, 420, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::white);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setFont(QFont("Helvetica", 17));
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
    for (const auto &value : rows) {
        const auto point = value.toObject();
        if (!clippedRow(point))
            continue;
        const double left = plot.left() + point.value("startSeconds").toDouble() / end * plot.width();
        const double right = plot.left() + point.value("endSeconds").toDouble() / end * plot.width();
        painter.fillRect(QRectF(left, plot.top(), std::max(2.0, right - left), plot.height()), QColor("#f6dcd6"));
    }
    painter.drawText(QRectF(plot.left(), 385, plot.width(), 30), Qt::AlignCenter,
        german ? (secondsAxis ? "Sekunden seit erstem archivierten Sample" : "Minuten seit erstem archivierten Sample") :
                 (secondsAxis ? "Seconds since first archived sample" : "Minutes since first archived sample"));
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
        error = german ? "Das Pegeldiagramm konnte nicht erzeugt werden." : "Cannot encode the level chart.";
        return {};
    }
    return "<img width=\"640\" height=\"210\" src=\"data:image/png;base64," +
        QString::fromLatin1(bytes.toBase64()) + "\">";
}

QString field(const QString &label, const QString &value)
{
    return "<p><b>" + escaped(label) + ":</b> " + escaped(value) + "</p>";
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

// Language, number formatting and the frozen snapshot parts shared by all report sections.
struct ReportContext {
    explicit ReportContext(const QJsonObject &snapshotObject)
        : snapshot(snapshotObject),
          german(snapshotObject.value("language") == "de"),
          locale(german ? QLocale::German : QLocale::English),
          measurement(snapshotObject.value("measurement").toObject()),
          profile(measurement.value("profile").toObject()),
          assessment(measurement.value("profileAssessment").toObject()),
          evidence(measurement.value("recordingEvidence").toObject()),
          translation(german ? profile.value("translations").toObject().value("de").toObject() : QJsonObject{}),
          recorded(snapshotObject.value("measurementDataAvailable").toBool()),
          audience(profile.value("kind") == "audience")
    {
    }

    QString text(const char *en, const char *de) const
    {
        return QString::fromUtf8(german ? de : en);
    }

    QString number(const QJsonValue &value, int precision = 1) const
    {
        if (finiteLevel(value))
            return locale.toString(value.toDouble(), 'f', precision);
        if (value.isString() && !value.toString().isEmpty())
            return value.toString();
        return text("unavailable", "nicht verfügbar");
    }

    QString withUnit(const QJsonValue &value, const QString &unit, int precision = 1) const
    {
        const auto formatted = number(value, precision);
        return formatted == text("unavailable", "nicht verfügbar") ? formatted : formatted + unit;
    }

    QString status(const QString &value) const
    {
        if (value == "under-limit") return text("Below limits in recorded data", "Grenzwerte in den aufgezeichneten Daten unterschritten");
        if (value == "over-limit") return text("LIMIT EXCEEDED", "GRENZWERT ÜBERSCHRITTEN");
        if (value == "warning") return text("Warning level reached", "Warnpegel erreicht");
        return text("Assessment unavailable", "Bewertung nicht verfügbar");
    }

    QString metricName(const QString &metric) const
    {
        const QHash<QString, QString> names{
            {"leqADb", "LAeq"}, {"leqCDb", "LCeq"}, {"leqZDb", "LZeq"},
            {"clock30mA", "LAeq 30 min"}, {"clock30mC", "LCeq 30 min"},
            {"sampledPeakCDb", text("C sample peak", "C-Sample-Peak")},
            {"lcpeakInterpolatedEstimateDb", "LCpeak"},
            {"fastMaximumADb", "LAFmax"}, {"slowMaximumADb", "LASmax"},
            {"rollingLeqADb", text("Max LAeq,T (sliding)", "Max LAeq,T (gleitend)")},
            {"rollingLeqCDb", text("Max LCeq,T (sliding)", "Max LCeq,T (gleitend)")},
            {"laeDb", "LAE"}, {"lex8hDb", "LEX,8h"}, {"twaDb", "TWA"}};
        return names.value(metric, metric);
    }

    QString ruleName(const QJsonObject &rule) const
    {
        const auto metric = rule.value("metric").toString();
        if ((metric == "rollingLeqADb" || metric == "rollingLeqCDb") && rule.value("windowMinutes").toInt() > 0)
            return text("Max L%1eq,%2 min (sliding)", "Max L%1eq,%2 min (gleitend)")
                .arg(metric == "rollingLeqCDb" ? "C" : "A").arg(rule.value("windowMinutes").toInt());
        return rule.value("label").toString(metricName(rule.value("metric").toString()));
    }

    QJsonValue profileText(const char *key) const
    {
        return translation.contains(QLatin1StringView(key)) ? translation.value(QLatin1StringView(key)) :
                                                               profile.value(QLatin1StringView(key));
    }

    QString reasonText(const QString &reason) const
    {
        return german ? germanReason(reason) : reason;
    }

    QString stamp(const QJsonValue &value) const
    {
        const auto date = QDateTime::fromString(value.toString(), Qt::ISODateWithMs);
        return date.isValid() ? date.toUTC().toString("yyyy-MM-dd HH:mm:ss 'UTC'") :
            text("unavailable", "nicht verfügbar");
    }

    QString inputGain(const QJsonValue &value) const
    {
        const auto gain = value.toObject();
        const auto dB = [&](const char *key) { return number(gain.value(key)) + " dB"; };
        const bool channel = gain.value("channel").isDouble(), device = gain.value("device").isDouble();
        if (channel && device)
            return text("channel ", "Kanal ") + dB("channel") + text(", device ", ", Gerät ") + dB("device");
        return channel ? dB("channel") : device ? dB("device") : text("not readable", "nicht lesbar");
    }

    const QJsonObject snapshot;
    const bool german;
    const QLocale locale;
    const QJsonObject measurement;
    const QJsonObject profile;
    const QJsonObject assessment;
    const QJsonObject evidence;
    const QJsonObject translation;
    const bool recorded;
    const bool audience;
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
    QString checkRows;
    QString checkStatus;
};

QString metadataSection(const ReportContext &ctx)
{
    const auto &snapshot = ctx.snapshot;
    QString metadata;
    metadata += field(ctx.text("Event / job", "Veranstaltung / Auftrag"), snapshot.value("job").toObject().value("name").toString());
    metadata += field(ctx.text("Measurement", "Messung"), ctx.measurement.value("name").toString());
    metadata += field(ctx.text("Operator", "Bediener"), ctx.measurement.value("operatorName").toString());
    metadata += field(ctx.text("Measurement profile", "Messprofil"), ctx.profileText("name").toString() +
        ctx.text(" / revision ", " / Revision ") + ctx.number(ctx.profile.value("revision"), 0));
    if (ctx.recorded) {
        metadata += field(ctx.text("Start", "Beginn"), ctx.stamp(ctx.evidence.value("startedUtc")));
        metadata += field(ctx.text("End", "Ende"), ctx.stamp(ctx.evidence.value("endedUtc")));
    } else {
        metadata += field(ctx.text("Prepared", "Vorbereitet"), ctx.stamp(ctx.measurement.value("createdUtc")));
        for (const auto &event : snapshot.value("journal").toArray())
            if (event.toObject().value("kind") == "measurement-preparation-cancelled")
                metadata += field(ctx.text("Cancellation reason", "Abbruchgrund"),
                    event.toObject().value("payload").toObject().value("reason").toString());
    }
    return metadata;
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
            values += ctx.text(" / dose ", " / Dosis ") +
                (rule.value("lowerBound").toBool() ? QString::fromUtf8("≥ ") : QString()) +
                ctx.number(rule.value("dosePercent")) + " %";
    }
    if (values.isEmpty() && ctx.recorded)
        values = "LAeq: " + ctx.number(report.data.value("leqADb")) + " dB(A)\n" +
            QStringLiteral("LCpeak: ") + ctx.number(report.data.value("lcpeakInterpolatedEstimateDb")) + " dB(C)";
    return values;
}

// Fills the check table rows and the current (not outdated) pre and post observations.
void collectChecks(const ReportContext &ctx, PointReport &report)
{
    for (const auto &checkValue : report.point.value("checks").toArray()) {
        const auto check = checkValue.toObject();
        const auto observation = check.value("observation").toObject();
        const bool after = observation.value("phase") == "post";
        const bool outdated = check.value("outdated").toBool();
        if (!outdated) {
            if (after) report.post = observation;
            else report.pre = observation;
        }
        const auto measured = observation.value("evidence").toObject();
        const bool levels = observation.value("levelsAvailable").toBool();
        report.checkRows += row({
            (after ? ctx.text("Post-check", "Nachprüfung") : ctx.text("Pre-check", "Vorprüfung")) +
                (outdated ? ctx.text(" / OUTDATED BY GAIN CHANGE", " / VERALTET DURCH VERSTÄRKUNGSÄNDERUNG") : ""),
            ctx.stamp(observation.value("observedUtc")),
            ctx.number(measured.value("referenceDb")),
            ctx.number(levels ? measured.value("leqDb") : QJsonValue()),
            ctx.number(levels ? measured.value("deviationDb") : QJsonValue(), 2),
            ctx.number(observation.value("stabilityAvailable").toBool() ? measured.value("stabilityRangeDb") : QJsonValue(), 2)});
        report.checkRows += "<tr><td colspan=\"6\">" + escaped(
            (observation.value("provenance") == "source-calibration" ?
                 ctx.text("Calibration of the source; measurement chain unchanged until recording",
                          "Kalibrierung der Quelle; Messkette bis zur Aufzeichnung unverändert") :
                 ctx.text("Automatic capture", "Automatische Erfassung")) +
            " | " + observation.value("operatorName").toString() + " | " +
            observation.value("calibrator").toString() + " | " + observation.value("evidenceReference").toString()) +
            "</td></tr>";
        report.checkRows += "<tr><td colspan=\"6\">" +
            escaped(ctx.text("Clipped samples: ", "Übersteuerte Samples: ") + ctx.number(measured.value("clippedSampleCount")) +
                " | " + ctx.text("Invalid samples: ", "Ungültige Samples: ") + ctx.number(measured.value("invalidSampleCount")) +
                " | " + ctx.text("Duration: ", "Dauer: ") + ctx.withUnit(observation.value("durationSeconds"), " s") +
                (observation.value("inputGain").isObject() ?
                    " | " + ctx.text("Input volume: ", "Eingangslautstärke: ") +
                        ctx.inputGain(observation.value("inputGain").toObject().value("end")) : QString())) +
            "<br>" + escaped("SHA-256: " + observation.value("capturedDigest").toString()) + "</td></tr>";
    }
    report.checkStatus = (report.pre.isEmpty() ? ctx.text("Pre-check: missing", "Vorprüfung: fehlt") :
        ctx.text("Pre-check: documented", "Vorprüfung: dokumentiert")) + "\n" +
        (report.post.isEmpty() ? ctx.text("Post-check: missing", "Nachprüfung: fehlt") :
        ctx.text("Post-check: documented", "Nachprüfung: dokumentiert"));
}

QString chainSection(const ReportContext &ctx, const PointReport &report)
{
    const auto &chain = report.chain;
    const auto &location = report.location;
    QString detail = "<h3>" + escaped(ctx.text("Measurement chain & locations", "Messkette und Messorte")) + "</h3>";
    detail += table({ctx.text("Equipment", "Gerät"), ctx.text("Model / reference", "Modell / Referenz")},
        row({ctx.text("Microphone", "Mikrofon"), chain.value("microphone").toString()}) +
        row({ctx.text("Audio interface", "Audiointerface"), chain.value("interface").toString()}) +
        row({ctx.text("Calibrator", "Kalibrator"), chain.value("calibrator").toString()}));
    if (!location.isEmpty()) {
        detail += field(ctx.text("Microphone location", "Mikrofonort"), location.value("measurementLocation").toString());
        QString correctionRows;
        const auto correction = math::LocationCorrection::fromJson(location);
        for (const auto curve : Weighting::allCurves)
            correctionRows += row({Weighting::curveName(curve), location.value("referenceLocation").toString(),
                ctx.number(correction.correctionDb(curve)) + " dB(" + Weighting::curveName(curve) + ")"});
        detail += table({ctx.text("Weighting", "Bewertung"), ctx.text("Audience reference location", "Maßgeblicher Publikumsort"),
            ctx.text("Applied location correction", "Angewendete Ortskorrektur")}, correctionRows);
        detail += field(ctx.text("Correction evidence", "Korrekturmessung / Nachweis"), location.value("method") == "direct" ?
            ctx.text("Direct measurement, no transfer correction", "Direkte Messung, keine Transferkorrektur") :
            location.value("evidence").toString().isEmpty() ?
                ctx.text("Not documented", "Nicht dokumentiert") : location.value("evidence").toString());
    }
    if (chain.contains("acousticCalibration")) {
        const auto calibration = chain.value("acousticCalibration").toObject();
        detail += field(ctx.text("Explicit acoustic gain adjustment", "Expliziter akustischer Gain-Abgleich"),
            ctx.number(chain.value("sourceSnapshot").toObject().value("gain"), 3) + " dB");
        detail += field(ctx.text("Pressure at full scale", "Schalldruck bei Vollaussteuerung"),
            ctx.number(calibration.value("pascalsPerFullScale"), 6) + " Pa");
        QJsonValue originalCheckTime;
        for (const auto &entry : report.point.value("checks").toArray())
            if (entry.toObject().value("id") == calibration.value("checkId"))
                originalCheckTime = entry.toObject().value("observation").toObject().value("observedUtc");
        detail += field(ctx.text("Based on check from", "Grundlage: Prüfung vom"), ctx.stamp(originalCheckTime));
        detail += field("SHA-256", calibration.value("capturedDigest").toString());
    }
    return detail;
}

QString checksSection(const ReportContext &ctx, const PointReport &report)
{
    QString detail = "<h3>" + escaped(ctx.text("Calibrator checks", "Kalibrator-Funktionsprüfungen")) + "</h3>";
    detail += "<p class=\"notice\">" + escaped(report.checkStatus) + "</p>";
    if (!report.point.value("checks").toArray().isEmpty())
        detail += table({ctx.text("Phase", "Phase"), ctx.text("Observation time", "Beobachtungszeit"),
            ctx.text("Ref. dB", "Ref. dB"), ctx.text("Reading dB", "Ablesung dB"),
            ctx.text("Dev. dB", "Abw. dB"), ctx.text("Range dB", "Spanne dB")}, report.checkRows);
    const auto &pre = report.pre;
    const auto &post = report.post;
    const auto beforeDeviation = checkDeviation(pre), afterDeviation = checkDeviation(post);
    if (finiteLevel(beforeDeviation) && finiteLevel(afterDeviation) &&
        pre.value("calibrator") == post.value("calibrator") &&
        checkSetting(pre, "referenceDb", "referenceDb") == checkSetting(post, "referenceDb", "referenceDb") &&
        checkSetting(pre, "frequencyHz", "nominalFrequencyHz") == checkSetting(post, "frequencyHz", "nominalFrequencyHz")) {
        detail += field(ctx.text("Post-minus-pre deviation (no automatic acceptance)", "Abweichung nach minus vor (keine automatische Akzeptanz)"),
            ctx.number(afterDeviation.toDouble() - beforeDeviation.toDouble(), 2) + " dB");
    }
    return detail;
}

QString ruleRows(const ReportContext &ctx, const PointReport &report)
{
    QString rows;
    for (const auto &ruleValue : report.result.value("rules").toArray()) {
        const auto rule = ruleValue.toObject();
        rows += row({ctx.ruleName(rule),
            atLeast(rule) +
                ctx.number(rule.value("observedDb")),
            ctx.number(rule.value("limitDb")), rule.value("unit").toString("dB"),
            ctx.status(rule.value("status").toString())});
        if (rule.value("dosePercent").isDouble())
            rows += "<tr><td colspan=\"5\">" +
                escaped(ctx.text("Integrated dose: ", "Integrierte Dosis: ") +
                        (rule.value("lowerBound").toBool() ? QString::fromUtf8("≥ ") : QString()) +
                        ctx.number(rule.value("dosePercent")) + " %") + "</td></tr>";
        if (!rule.value("reason").toString().isEmpty())
            rows += "<tr><td colspan=\"5\">" + escaped(ctx.reasonText(rule.value("reason").toString())) + "</td></tr>";
        if (rule.value("provisional").toBool())
            rows += "<tr><td colspan=\"5\">" + escaped(ctx.text(
                "Last 30-minute window incomplete (%1 of 30 min observed): its level is provisional.", "Letztes 30-Minuten-Intervall unvollständig "
                "(%1 von 30 min gemessen): sein Pegel ist vorläufig.").arg(ctx.number(QJsonValue(
                rule.value("window").toObject().value("currentObservedSeconds").toDouble() / 60.0)))) +
                "</td></tr>";
    }
    return rows;
}

QString inputGainSection(const ReportContext &ctx, const PointReport &report)
{
    const auto gain = report.data.value("inputGain").toObject();
    const auto calibratedInputGain = report.chain.value("sourceSnapshot").toObject().value("inputGainAtCalibration");
    const auto changes = gain.value("changes").toArray();
    const bool sinceCalibration = calibratedInputGain.isObject() &&
                                  calibratedInputGain != gain.value("start");
    if (changes.isEmpty() && !gain.value("omittedChanges").toInt() && !sinceCalibration)
        return field(ctx.text("Input volume (system)", "Eingangslautstärke (System)"),
            ctx.inputGain(gain.value("start")) + ctx.text(", unchanged during the recording",
                                                          ", während der Aufzeichnung unverändert"));
    QString detail;
    QString notice;
    if (sinceCalibration)
        notice += ctx.text("The input volume at the start of the recording differs from the calibration: ",
                           "Die Eingangslautstärke zu Aufzeichnungsbeginn weicht von der Kalibrierung ab: ") +
                  ctx.inputGain(calibratedInputGain) + QString::fromUtf8(" → ") + ctx.inputGain(gain.value("start")) + ". ";
    if (!changes.isEmpty() || gain.value("omittedChanges").toInt())
        notice += ctx.text("The input volume changed during the recording.",
                           "Die Eingangslautstärke wurde während der Aufzeichnung geändert.") + " ";
    notice += ctx.text("Recorded levels are not corrected for this.",
                       "Die aufgezeichneten Pegel sind dafür nicht korrigiert.");
    detail += "<p class=\"notice\">" + escaped(notice) + "</p>";
    QString changeRows;
    for (const auto &changeValue : changes) {
        const auto change = changeValue.toObject();
        changeRows += row({ctx.stamp(change.value("utc")), ctx.inputGain(change.value("from")),
                           ctx.inputGain(change.value("to"))});
    }
    if (!changeRows.isEmpty())
        detail += table({ctx.text("Time", "Zeit"), ctx.text("Input volume before", "Eingangslautstärke vorher"),
                         ctx.text("after", "nachher")}, changeRows);
    if (gain.value("omittedChanges").toInt())
        detail += field(ctx.text("Further changes (not listed)", "Weitere Änderungen (nicht aufgeführt)"),
                        QString::number(gain.value("omittedChanges").toInt()));
    return detail;
}

QString resultsSection(const ReportContext &ctx, const PointReport &report)
{
    const auto &data = report.data;
    const auto rows = ruleRows(ctx, report);
    QString detail = "<h3>" + escaped(ctx.text("Results at this point", "Ergebnisse am Messpunkt")) + "</h3>";
    if (data.value("inputGain").isObject())
        detail += inputGainSection(ctx, report);
    if (!report.result.value("reason").toString().isEmpty())
        detail += "<p class=\"notice\">" + escaped(ctx.reasonText(report.result.value("reason").toString())) + "</p>";
    if (!rows.isEmpty())
        detail += table({ctx.text("Profile metric", "Profil-Messwert"), ctx.text("Assessed value", "Bewerteter Messwert"),
            ctx.text("Limit", "Grenze"), ctx.text("Unit", "Einheit"), ctx.text("Result", "Ergebnis")}, rows);
    else
        detail += "<p>" + escaped(ctx.text("No assessment thresholds saved; recording only.", "Keine Grenzwerte gespeichert; reine Aufzeichnung.")) + "</p>";
    detail += table({ctx.text("Microphone levels (before location corrections)", "Mikrofonpegel (vor Ortskorrektur)"), "dB"},
        row({"Leq dB(A)", ctx.number(data.value("leqADb"))}) +
        row({"Leq dB(C)", ctx.number(data.value("leqCDb"))}) +
        row({"Leq dB(Z)", ctx.number(data.value("leqZDb"))}) +
        row({"LAFmax dB(A)", ctx.number(data.value("fastMaximumADb"))}) +
        row({"LCpeak dB(C)", ctx.number(data.value("lcpeakInterpolatedEstimateDb"))}));
    detail += "<p class=\"muted\">" + escaped(ctx.text(
        "LCpeak is the largest C-weighted sample magnitude, refined between samples by parabolic interpolation; the method reproduces the IEC 61672-1 tone-burst reference differences. Partial windows compare observed samples only; no unrecorded exposure or assumed silence is included.",
        "LCpeak ist der größte C-bewertete Abtastbetrag, zwischen den Abtastwerten per Parabelinterpolation verfeinert; das Verfahren gibt die Referenzdifferenzen der Tonbursts nach IEC 61672-1 wieder. Teilintervalle vergleichen nur beobachtete Samples; unbeobachtete Exposition oder angenommene Stille gehen nicht ein.")) + "</p>";
    return detail;
}

QString qualitySection(const ReportContext &ctx, const PointReport &report)
{
    const auto &data = report.data;
    QString detail = "<h3>" + escaped(ctx.text("Recording quality", "Aufzeichnungsqualität")) + "</h3>";
    detail += table({ctx.text("Recorded duration", "Aufgezeichnete Dauer"), ctx.text("Missing samples", "Fehlende Samples"),
        ctx.text("Clipped samples", "Übersteuerte Samples"), ctx.text("Invalid samples", "Ungültige Samples"),
        ctx.text("Clock-uncertain intervals", "Zeitunsichere Intervalle")},
        row({ctx.withUnit(data.value("durationSeconds"), " s"), ctx.number(data.value("missingSamples")),
            ctx.number(data.value("clippedSamples")), ctx.number(data.value("invalidSamples")), ctx.number(data.value("uncertainIntervals"))}));
    detail += field(ctx.text("Sample rate / pressure scale", "Abtastrate / Druckskalierung"),
        ctx.withUnit(data.value("sampleRate"), " Hz", 0) + " | " +
            ctx.withUnit(data.value("pascalsPerFullScale"), ctx.text(" Pa at full scale", " Pa bei Vollaussteuerung"), 6));
    if (!ctx.evidence.value("workerError").toString().isEmpty())
        detail += field(ctx.text("Capture error", "Erfassungsfehler"), ctx.evidence.value("workerError").toString());
    return detail;
}

QString levelCorrected(const ReportContext &ctx, const QJsonObject &entry, const char *key, double correction)
{
    const auto level = entry.value(key);
    if (!finiteLevel(level))
        return ctx.number(level);
    return (clippedRow(entry) ? QString::fromUtf8("≥ ") : QString()) + ctx.number(level.toDouble() + correction);
}

QString levelHistoryTable(const ReportContext &ctx, const QJsonArray &timelineRows,
                          double correctionA, double correctionC)
{
    QString historyRows;
    for (const auto &value : timelineRows) {
        const auto entry = value.toObject();
        historyRows += row({ctx.number(entry.value("startSeconds")) + " - " + ctx.number(entry.value("endSeconds")),
            levelCorrected(ctx, entry, "leqADb", correctionA), levelCorrected(ctx, entry, "leqCDb", correctionC),
            levelCorrected(ctx, entry, "lcpeakInterpolatedEstimateDb", correctionC),
            entry.value("inputClean").toBool() ? ctx.text("Recorded", "Aufgezeichnet") :
                clippedRow(entry) ? ctx.text("Clipped, lower bound", "Übersteuert, Untergrenze") :
                ctx.text("Input problem", "Eingangsfehler")});
    }
    return table({ctx.text("Seconds since start", "Sekunden seit Beginn"), "LAeq dB(A)", "LCeq dB(C)",
        ctx.text("LC peak est. dB(C)", "LC-Peak geschätzt dB(C)"), ctx.text("Input", "Eingang")}, historyRows);
}

QString clippingSection(const ReportContext &ctx, const QJsonObject &timeline)
{
    QString clippingRows;
    for (const auto &value : timeline.value("clipping").toArray()) {
        const auto event = value.toObject();
        clippingRows += row({clockText(event.value("startSeconds").toDouble()) + " - " +
                                 clockText(event.value("endSeconds").toDouble()),
                             event.value("clippedSamples").toString()});
    }
    if (clippingRows.isEmpty())
        return {};
    QString detail = "<h3>" + escaped(ctx.text("Overloads", "Übersteuerungen")) + "</h3>";
    detail += "<p class=\"notice\">" + escaped(ctx.text(
        "The input clipped at these times. Levels that include them are lower bounds.",
        "Der Eingang war zu diesen Zeiten übersteuert. Pegel, die sie enthalten, sind Untergrenzen.")) + "</p>";
    detail += table({ctx.text("Time since start", "Zeit seit Beginn"),
                     ctx.text("Clipped samples", "Übersteuerte Samples")}, clippingRows);
    return detail;
}

// The first chart of the report becomes the overview; later charts stay with their point.
void chartBlock(const ReportContext &ctx, const PointReport &report, const QJsonArray &timelineRows,
                double correctionA, double correctionC, QString &detail, QString &overviewChart,
                QString &error)
{
    const auto chart = trendImage(timelineRows, correctionA, correctionC, ctx.german, error);
    bool clippedHistory = false;
    for (const auto &value : timelineRows)
        clippedHistory |= clippedRow(value.toObject());
    const auto legend = "<p><font color=\"#24658a\">LAeq</font> &nbsp; <font color=\"#637b38\">LCeq</font> &nbsp; <font color=\"#a74c37\">" +
        QStringLiteral("LCpeak") + "</font>" + (clippedHistory ? " &nbsp; <font color=\"#b0503a\">" +
        escaped(ctx.text("Shaded: input clipped, levels are lower bounds", "Hinterlegt: Eingang übersteuert, Pegel sind Untergrenzen")) +
        "</font>" : QString()) + "</p>";
    if (overviewChart.isEmpty() && !chart.isEmpty()) {
        overviewChart = "<h3>" + escaped(ctx.text("Level overview / ", "Pegelüberblick / ") + report.name) +
            "</h3>" + chart + legend +
            "<p class=\"muted\">" + escaped(ctx.audience ?
                ctx.text("Audience reference levels. Corrections A / C: ", "Publikums-Referenzpegel. Korrekturen A / C: ") +
                    ctx.number(correctionA) + " / " + ctx.number(correctionC) + " dB." :
                ctx.text("Microphone levels, without location corrections.", "Mikrofonpegel ohne Ortskorrekturen.")) + " " +
            escaped(ctx.text("Overview bins, not assessment windows. Details and input gaps follow.",
                             "Übersichtsintervalle, keine Bewertungsintervalle. Details und Eingangslücken folgen.")) + "</p>";
    } else if (!chart.isEmpty()) {
        detail += chart + legend;
    } else {
        detail += "<p>" + escaped(ctx.text(
            "No finite levels to plot; silence and unavailable values are listed below.",
            "Keine endlichen Pegel für ein Diagramm; Stille und fehlende Werte stehen in der Tabelle.")) + "</p>";
    }
}

QString historySection(const ReportContext &ctx, const PointReport &report, QString &overviewChart,
                       QString &error)
{
    const auto &timeline = report.timeline;
    QString detail = "<h2 class=\"page-start\">" + escaped(ctx.text("Level history", "Pegelverlauf") + " / " + report.name) + "</h2>";
    const auto timelineRows = timeline.value("rows").toArray();
    const auto locationCorrection = ctx.audience ?
        math::LocationCorrection::fromJson(report.location) : math::LocationCorrection{};
    const double correctionA = locationCorrection.correctionDb(Weighting::A);
    const double correctionC = locationCorrection.correctionDb(Weighting::C);
    if (!timeline.value("available").toBool() || timelineRows.isEmpty()) {
        detail += "<p class=\"notice\">" + escaped(ctx.text(
            "Detailed time history unavailable. Original archives are required to generate the chart; the frozen summary results above remain available.",
            "Detaillierter Zeitverlauf nicht verfügbar. Für das Diagramm werden die Originalarchive benötigt; die eingefrorenen Gesamtergebnisse oben bleiben erhalten.")) + "</p>";
        return detail;
    }
    chartBlock(ctx, report, timelineRows, correctionA, correctionC, detail, overviewChart, error);
    detail += "<p class=\"muted\">" + escaped(ctx.text(
        "Energy-weighted overview bins of at least ", "Energiegemittelte Übersichtsintervalle von mindestens ") +
        ctx.number(timeline.value("bucketSeconds"), 0) + ctx.text(
        " s; whole archived intervals are retained. Gaps and invalid data are not interpolated. These are not the profile's assessment windows.",
        " s; ganze Archivintervalle bleiben erhalten. Lücken und ungültige Daten werden nicht interpoliert. Dies sind nicht die Bewertungsintervalle des Profils.")) + "</p>";
    detail += field(ctx.text("Displayed location", "Dargestellter Ort"), ctx.audience ?
        ctx.text("Audience references, with declared A/C corrections", "Publikumsorte mit deklarierten A-/C-Korrekturen") :
        ctx.text("Microphone, no location correction", "Mikrofon, ohne Ortskorrektur"));
    detail += levelHistoryTable(ctx, timelineRows, correctionA, correctionC);
    detail += clippingSection(ctx, timeline);
    return detail;
}

QString clockSection(const ReportContext &ctx, const PointReport &report)
{
    const auto &data = report.data;
    QString detail;
    const auto inputClock = data.value("profileLevels").toObject().value("inputClock").toObject();
    if (inputClock.value("available").toBool()) {
        const auto drift = inputClock.value("driftPpm").toDouble();
        detail += field(ctx.text("Input clock against system clock", "Eingangstakt gegen Systemuhr"),
            QString::asprintf("%+.1f ppm (%+.2f s/h)", drift, drift * 3600e-6) + ", " +
            ctx.text("effective sample rate ", "effektive Samplerate ") +
            ctx.number(inputClock.value("effectiveSampleRate")) + " Hz, " +
            ctx.text("determined over ", "ermittelt über ") +
            ctx.number(QJsonValue(inputClock.value("spanSeconds").toDouble() / 60.0)) + " min");
    }
    QString windows;
    for (const auto &value : data.value("halfHourLeqA").toArray()) {
        const auto window = value.toObject();
        const double sampleRate = data.value("sampleRate").toDouble();
        const auto recordedSamples = window.value("recordedSamples").toString().toDouble();
        const auto expectedSamples = window.value("expectedSamples").toString().toDouble();
        windows += row({window.value("startLocal").toString() + "\n" + window.value("endLocal").toString(),
            window.value("complete").toBool() ? ctx.number(window.value("leqADb")) :
                ctx.number(window.value("observedLeqADb")) + ctx.text(" (observed time only)", " (nur beobachtete Zeit)"),
            sampleRate > 0 ? ctx.number(recordedSamples / sampleRate) + " / " +
                ctx.number(expectedSamples / sampleRate) + " s" : ctx.number(QJsonValue()),
            window.value("complete").toBool() ?
                ctx.text("Complete", "Vollständig") :
                ctx.text("Partial or uncertain interval", "Teilintervall oder unsichere Daten")});
    }
    if (!windows.isEmpty()) {
        detail += "<h3>" + escaped(ctx.text("Clock-aligned half-hour LAeq(A) / microphone", "Halb-Stunden-Raster LAeq(A) / Mikrofon")) + "</h3>";
        detail += field(ctx.text("Time zone", "Zeitzone"), data.value("measurementTimeZone").toString());
        detail += table({ctx.text("Local interval", "Lokales Intervall"), "LAeq dB(A)",
            ctx.text("Recorded / full duration", "Aufgezeichnete / volle Dauer"), ctx.text("Coverage", "Abdeckung")}, windows);
    }
    return detail;
}

// Appends the detail pages of one point and its overview row.
void appendPoint(const ReportContext &ctx, const QJsonObject &pointObject, QString &summaryRows,
                 QString &pointSections, QString &overviewChart, QString &error)
{
    auto report = pointReport(ctx, pointObject);
    const auto values = pointValues(ctx, report);
    collectChecks(ctx, report);
    summaryRows += row({report.name, ctx.recorded ? ctx.withUnit(report.data.value("durationSeconds"), " s") :
        ctx.text("No recording", "Keine Aufzeichnung"), values, report.checkStatus});
    QString detail = "<h2 class=\"page-start\">" + escaped(report.name) + "</h2>";
    detail += chainSection(ctx, report);
    detail += checksSection(ctx, report);
    if (ctx.recorded) {
        detail += resultsSection(ctx, report);
        detail += qualitySection(ctx, report);
        detail += historySection(ctx, report, overviewChart, error);
        detail += clockSection(ctx, report);
    }
    pointSections += detail;
}

QString summarySection(const ReportContext &ctx, const QString &summaryRows, const QString &overviewChart)
{
    QString summary = "<h2>" + escaped(ctx.text("Measurement overview", "Messübersicht")) + "</h2>" +
        table({ctx.text("Point", "Messpunkt"), ctx.text("Sample duration", "Sampledauer"),
            ctx.text("Recorded values / limits", "Messwerte / Grenzen"), ctx.text("Checks", "Prüfungen")}, summaryRows);
    summary += "<p class=\"notice\">" + escaped(ctx.text(
        "Results apply only to the recorded data and declared measurement locations. Checks document measured or externally declared observations; missing checks remain missing and acceptance is not automatic.",
        "Ergebnisse gelten nur für die aufgezeichneten Daten und deklarierten Messorte. Prüfungen dokumentieren erfasste oder extern angegebene Beobachtungen; fehlende Prüfungen bleiben fehlend, eine Akzeptanz erfolgt nicht automatisch.")) + "</p>";
    summary += overviewChart;
    return summary;
}

QString profileSection(const ReportContext &ctx)
{
    const auto &profile = ctx.profile;
    QString profileDetails = field(ctx.text("Scope", "Geltungsbereich"), ctx.profileText("scope").toString()) +
        field(ctx.text("Basis / source", "Grundlage / Quelle"), ctx.profileText("basis").toString() + "\n" + profile.value("source").toString());
    if (ctx.audience || profile.value("kind") == "occupational") {
        profileDetails += field(ctx.text("Legal status", "Rechtsstatus"), ctx.profileText("legalStatus").toString());
        for (const auto &instruction : ctx.profileText("instructions").toArray())
            profileDetails += "<p>" + escaped(instruction.toString()) + "</p>";
    }
    if (profile.value("kind") == "occupational" && ctx.recorded) {
        profileDetails += field(ctx.text("Assessment scope", "Bewertungsumfang"), ctx.reasonText(ctx.assessment.value("scope").toString()));
        profileDetails += field(ctx.text("Duration basis", "Dauerbezug"), ctx.reasonText(ctx.assessment.value("durationBasis").toString()));
    }
    return profileDetails;
}

QString integritySection(const ReportContext &ctx, const QByteArray &snapshotDigest)
{
    const auto &snapshot = ctx.snapshot;
    return field(ctx.text("Report ID", "Berichts-ID"), snapshot.value("reportId").toString()) +
        field(ctx.text("Exported", "Exportiert"), ctx.stamp(snapshot.value("createdUtc"))) +
        field("Snapshot SHA-256", QString::fromLatin1(snapshotDigest)) +
        field(ctx.text("Software / version", "Software / Version"), snapshot.value("software").toObject().value("name").toString() +
            " / " + snapshot.value("software").toObject().value("version").toString()) +
        "<p>" + escaped(ctx.text(
            "The complete source configuration, numerical evidence, check history and event journal are retained in the JSON snapshot next to this PDF, not printed as raw JSON. manifest.json binds the PDF and snapshot bytes with SHA-256. Checksums are not a digital signature. Original archives and audio are not included.",
            "Vollständige Quellenkonfiguration, numerische Nachweise, Prüfhistorie und Ereignisjournal stehen im JSON-Snapshot neben diesem PDF, nicht als JSON-Rohtext im PDF. manifest.json bindet PDF und Snapshot per SHA-256. Prüfsummen sind keine digitale Signatur. Originalarchive und Audio sind nicht enthalten.")) + "</p>";
}

} // namespace

bool measurementReportHtml(const QJsonObject &snapshot, const QByteArray &snapshotDigest,
                           QString &html, QString &error)
{
    html.clear();
    error.clear();
    QString source;
    if (!loadTemplate("preparation", source, error))
        return false;
    const ReportContext ctx(snapshot);
    const auto metadata = metadataSection(ctx);
    QString summaryRows, pointSections, overviewChart;
    for (const auto &pointValue : ctx.measurement.value("points").toArray())
        appendPoint(ctx, pointValue.toObject(), summaryRows, pointSections, overviewChart, error);
    const auto outcome = ctx.recorded ? ctx.status(ctx.assessment.value("status").toString()) :
        ctx.measurement.value("state") == "cancelled" ? ctx.text("Cancelled / no recording", "Abgebrochen / keine Aufzeichnung") :
        ctx.text("Preparation / no recording", "Vorbereitung / keine Aufzeichnung");
    const auto summary = summarySection(ctx, summaryRows, overviewChart);
    const auto profileDetails = profileSection(ctx);
    const auto integrity = integritySection(ctx, snapshotDigest);
    html = render(source, {{"title", escaped(ctx.text("Measurement report", "Messbericht"))}, {"outcome", escaped(outcome)}, {"metadata", metadata},
        {"summary", summary}, {"points", pointSections}, {"profileDetails", profileDetails},
        {"profileHeading", escaped(ctx.text("Measurement profile & responsibilities", "Messprofil und Verantwortlichkeiten"))},
        {"integrity", integrity}, {"integrityHeading", escaped(ctx.text("Export & traceability", "Export und Nachvollziehbarkeit"))}}, error);
    return error.isEmpty();
}

bool writeMeasurementReportPdf(QIODevice &output, const QJsonObject &snapshot, const QByteArray &snapshotDigest,
                         int &pageCount, QString &error)
{
    pageCount = 0;
    QString html;
    if (!measurementReportHtml(snapshot, snapshotDigest, html, error))
        return false;
    const bool german = snapshot.value("language") == "de";
    const QString title = german ? "Messbericht" : "Measurement report";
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
    document.setDefaultFont(QFont("Helvetica", 10));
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
        painter.setFont(QFont("Helvetica", 8));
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
                         Qt::AlignLeft | Qt::AlignVCenter, snapshot.value("reportId").toString());
        painter.drawText(QRectF(area.width() - 110, area.height() - FooterHeight, 110, FooterHeight),
                         Qt::AlignRight | Qt::AlignVCenter,
                         QString("%1 %2 / %3").arg(german ? "Seite" : "Page").arg(page + 1).arg(pages));
    }
    if (!painter.end()) {
        error = QStringLiteral("Cannot finalize the PDF painter.");
        return false;
    }
    pageCount = pages;
    return true;
}

} // namespace report
