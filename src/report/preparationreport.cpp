#include "preparationreport.h"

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

namespace soundlevel {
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
        {"The 30-minute window is not complete yet.", "Das 30-Minuten-Intervall ist noch nicht vollständig."},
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
        {"The selected measurement procedure does not match a supported profile revision.",
         "Das gewählte Messverfahren entspricht keiner unterstützten Profilrevision."}};
    static const QString earlier = QStringLiteral("An earlier complete 30-minute window exceeded the limit. ");
    if (reason.startsWith(earlier))
        return QString::fromUtf8("Ein früheres vollständiges 30-Minuten-Intervall hat den Grenzwert überschritten. ") +
            germanReason(reason.mid(earlier.size()));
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

} // namespace

bool preparationReportHtml(const QJsonObject &snapshot, const QByteArray &snapshotDigest,
                           QString &html, QString &error)
{
    html.clear();
    error.clear();
    QString source;
    if (!loadTemplate("preparation", source, error))
        return false;
    const bool german = snapshot.value("language") == "de";
    const QLocale locale(german ? QLocale::German : QLocale::English);
    const auto text = [german](const char *en, const char *de) {
        return QString::fromUtf8(german ? de : en);
    };
    const auto number = [&](const QJsonValue &value, int precision = 1) {
        if (finiteLevel(value))
            return locale.toString(value.toDouble(), 'f', precision);
        if (value.isString() && !value.toString().isEmpty())
            return value.toString();
        return text("unavailable", "nicht verfügbar");
    };
    const auto withUnit = [&](const QJsonValue &value, const QString &unit, int precision = 1) {
        const auto formatted = number(value, precision);
        return formatted == text("unavailable", "nicht verfügbar") ? formatted : formatted + unit;
    };
    const auto field = [&](const QString &label, const QString &value) {
        return "<p><b>" + escaped(label) + ":</b> " + escaped(value) + "</p>";
    };
    const auto status = [&](const QString &value) {
        if (value == "under-limit") return text("Below limits in recorded data", "Grenzwerte in den aufgezeichneten Daten unterschritten");
        if (value == "over-limit") return text("LIMIT EXCEEDED", "GRENZWERT ÜBERSCHRITTEN");
        if (value == "warning") return text("Warning level reached", "Warnpegel erreicht");
        return text("Assessment unavailable", "Bewertung nicht verfügbar");
    };
    const auto metricName = [&](const QString &metric) {
        const QHash<QString, QString> names{
            {"leqADb", "LAeq"}, {"leqCDb", "LCeq"}, {"leqZDb", "LZeq"},
            {"clock30mA", "LAeq 30 min"}, {"clock30mC", "LCeq 30 min"},
            {"sampledPeakCDb", text("C sample peak", "C-Sample-Peak")},
            {"lcpeakInterpolatedEstimateDb", text("LC peak estimate", "LC-Peak-Schätzung")},
            {"fastMaximumADb", "LAFmax"}, {"slowMaximumADb", "LASmax"},
            {"laeDb", "LAE"}, {"lex8hDb", "LEX,8h"}, {"twaDb", "TWA"}};
        return names.value(metric, metric);
    };
    const auto session = snapshot.value("session").toObject();
    const auto profile = session.value("profile").toObject();
    const auto assessment = session.value("profileAssessment").toObject();
    const auto evidence = session.value("recordingEvidence").toObject();
    const auto translation = german ? profile.value("translations").toObject().value("de").toObject() : QJsonObject{};
    const auto profileText = [&](const char *key) {
        return translation.contains(QLatin1StringView(key)) ? translation.value(QLatin1StringView(key)) :
                                                              profile.value(QLatin1StringView(key));
    };
    const auto reasonText = [german](const QString &reason) { return german ? germanReason(reason) : reason; };
    const bool recorded = snapshot.value("measurementDataAvailable").toBool();
    const bool audience = profile.value("kind") == "audience";
    const auto findPoint = [](const QJsonArray &array, const QJsonValue &id) {
        for (const auto &value : array)
            if (value.toObject().value("id") == id)
                return value.toObject();
        return QJsonObject{};
    };
    const auto stamp = [&](const QJsonValue &value) {
        const auto date = QDateTime::fromString(value.toString(), Qt::ISODateWithMs);
        return date.isValid() ? date.toUTC().toString("yyyy-MM-dd HH:mm:ss 'UTC'") :
            text("unavailable", "nicht verfügbar");
    };
    QString metadata;
    metadata += field(text("Event / job", "Veranstaltung / Auftrag"), snapshot.value("job").toObject().value("name").toString());
    metadata += field(text("Measurement", "Messung"), session.value("name").toString());
    metadata += field(text("Operator", "Bediener"), session.value("operatorName").toString());
    metadata += field(text("Measurement procedure", "Messverfahren"), profileText("name").toString() +
        text(" / revision ", " / Revision ") + number(profile.value("revision"), 0));
    if (recorded) {
        metadata += field(text("Start", "Beginn"), stamp(evidence.value("startedUtc")));
        metadata += field(text("End", "Ende"), stamp(evidence.value("endedUtc")));
    } else {
        metadata += field(text("Prepared", "Vorbereitet"), stamp(session.value("createdUtc")));
        for (const auto &event : snapshot.value("journal").toArray())
            if (event.toObject().value("kind") == "session-preparation-cancelled")
                metadata += field(text("Cancellation reason", "Abbruchgrund"),
                    event.toObject().value("payload").toObject().value("reason").toString());
    }
    QString summaryRows, pointSections, overviewChart;
    for (const auto &pointValue : session.value("points").toArray()) {
        const auto point = pointValue.toObject();
        const auto id = point.value("id");
        const auto setup = point.value("snapshot").toObject();
        const auto chain = setup.value("chain").toObject();
        const auto location = chain.value("audienceLocation").toObject();
        const auto data = findPoint(evidence.value("points").toArray(), id);
        const auto result = findPoint(assessment.value("points").toArray(), id);
        const auto timeline = findPoint(snapshot.value("reportTimelines").toArray(), id);
        const auto name = setup.value("name").toString();
        QString values;
        for (const auto &ruleValue : result.value("rules").toArray()) {
            const auto rule = ruleValue.toObject();
            if (!values.isEmpty()) values += "\n";
            values += rule.value("label").toString(metricName(rule.value("metric").toString())) + ": " +
                (rule.value("lowerBound").toBool() && finiteLevel(rule.value("observedDb")) ? QString::fromUtf8("≥ ") : QString()) +
                number(rule.value("observedDb")) +
                " / " + number(rule.value("limitDb")) + " " + rule.value("unit").toString("dB");
            if (rule.value("dosePercent").isDouble())
                values += text(" / dose ", " / Dosis ") +
                    (rule.value("lowerBound").toBool() ? QString::fromUtf8("≥ ") : QString()) +
                    number(rule.value("dosePercent")) + " %";
        }
        if (values.isEmpty() && recorded)
            values = "LAeq: " + number(data.value("leqADb")) + " dB(A)\n" +
                text("LC peak estimate: ", "LC-Peak-Schätzung: ") + number(data.value("lcpeakInterpolatedEstimateDb")) + " dB(C)";
        const auto checks = point.value("checks").toArray();
        QJsonObject pre, post;
        QString checkRows;
        for (const auto &checkValue : checks) {
            const auto check = checkValue.toObject();
            const auto observation = check.value("observation").toObject();
            bool superseded = false;
            for (const auto &other : checks)
                superseded |= other.toObject().value("supersedesId") == check.value("id");
            const bool after = observation.value("phase") == "post";
            const bool outdated = check.value("outdated").toBool();
            if (!superseded && !outdated) {
                if (after) post = observation;
                else pre = observation;
            }
            const bool captured = observation.value("kind") == "captured-observation";
            const auto measured = captured ? observation.value("evidence").toObject() : observation;
            const bool levels = !captured || observation.value("levelsAvailable").toBool();
            const bool stable = !captured || observation.value("stabilityAvailable").toBool();
            checkRows += row({
                (after ? text("Post-check", "Nachprüfung") : text("Pre-check", "Vorprüfung")) +
                    (superseded ? text(" / SUPERSEDED", " / ERSETZT") :
                     outdated ? text(" / OUTDATED BY GAIN CHANGE", " / VERALTET DURCH VERSTÄRKUNGSÄNDERUNG") : ""),
                stamp(observation.value("observedUtc")),
                number(measured.value("referenceDb")),
                number(levels ? measured.value(captured ? "leqDb" : "measuredDb") : QJsonValue()),
                number(levels ? measured.value("deviationDb") : QJsonValue(), 2),
                number(stable ? measured.value(captured ? "stabilityRangeDb" : "stabilityDb") : QJsonValue(), 2)});
            checkRows += "<tr><td colspan=\"6\">" + escaped(
                (captured ? text("Automatic capture", "Automatische Erfassung") :
                            text("External instrument declaration", "Externe Geräteangabe")) +
                " | " + observation.value("operatorName").toString() + " | " +
                observation.value("calibrator").toString() + " | " + observation.value("evidenceReference").toString()) +
                (check.value("reason").toString().isEmpty() ? "" :
                 "<br>" + escaped(text("Correction: ", "Korrektur: ") + check.value("reason").toString())) + "</td></tr>";
            if (captured) {
                checkRows += "<tr><td colspan=\"6\">" +
                    escaped(text("Clipped samples: ", "Übersteuerte Samples: ") + number(measured.value("clippedSampleCount")) +
                        " | " + text("Invalid samples: ", "Ungültige Samples: ") + number(measured.value("invalidSampleCount")) +
                        " | " + text("Duration: ", "Dauer: ") + withUnit(observation.value("durationSeconds"), " s")) +
                    "<br>" + escaped("SHA-256: " + observation.value("capturedDigest").toString()) + "</td></tr>";
            }
        }
        const auto checkStatus = (pre.isEmpty() ? text("Pre-check: missing", "Vorprüfung: fehlt") :
            text("Pre-check: documented", "Vorprüfung: dokumentiert")) + "\n" +
            (post.isEmpty() ? text("Post-check: missing", "Nachprüfung: fehlt") :
            text("Post-check: documented", "Nachprüfung: dokumentiert"));
        summaryRows += row({name, recorded ? withUnit(data.value("durationSeconds"), " s") :
            text("No recording", "Keine Aufzeichnung"), values, checkStatus});
        QString detail = "<h2 class=\"page-start\">" + escaped(name) + "</h2>";
        detail += "<h3>" + escaped(text("Measurement chain & locations", "Messkette und Messorte")) + "</h3>";
        detail += table({text("Equipment", "Gerät"), text("Model / reference", "Modell / Referenz")},
            row({text("Microphone", "Mikrofon"), chain.value("microphone").toString()}) +
            row({text("Audio interface", "Audiointerface"), chain.value("interface").toString()}) +
            row({text("Calibrator", "Kalibrator"), chain.value("calibrator").toString()}));
        if (!location.isEmpty()) {
            detail += field(text("Microphone location", "Mikrofonort"), location.value("measurementLocation").toString());
            QString correctionRows;
            for (const auto &curve : {QString("A"), QString("C")})
                correctionRows += row({curve, location.value("referenceLocation" + curve).toString(),
                    number(location.value("correction" + curve + "Db")) + " dB(" + curve + ")"});
            detail += table({text("Weighting", "Bewertung"), text("Audience reference location", "Maßgeblicher Publikumsort"),
                text("Applied location correction", "Angewendete Ortskorrektur")}, correctionRows);
            detail += field(text("Correction evidence", "Korrekturmessung / Nachweis"), location.value("method") == "direct" ?
                text("Direct measurement, no transfer correction", "Direkte Messung, keine Transferkorrektur") :
                location.value("evidence").toString().isEmpty() ?
                    text("Not documented", "Nicht dokumentiert") : location.value("evidence").toString());
        }
        if (chain.contains("acousticCalibration")) {
            const auto calibration = chain.value("acousticCalibration").toObject();
            detail += field(text("Explicit acoustic gain adjustment", "Expliziter akustischer Gain-Abgleich"),
                number(chain.value("sourceSnapshot").toObject().value("gain"), 3) + " dB");
            detail += field(text("Pressure at full scale", "Schalldruck bei Vollaussteuerung"),
                number(calibration.value("pascalsPerFullScale"), 6) + " Pa");
            QJsonValue originalCheckTime;
            for (const auto &entry : point.value("checks").toArray())
                if (entry.toObject().value("id") == calibration.value("checkId"))
                    originalCheckTime = entry.toObject().value("observation").toObject().value("observedUtc");
            detail += field(text("Based on check from", "Grundlage: Prüfung vom"), stamp(originalCheckTime));
            detail += field("SHA-256", calibration.value("capturedDigest").toString());
        }
        detail += "<h3>" + escaped(text("Calibrator checks", "Kalibrator-Funktionsprüfungen")) + "</h3>";
        detail += "<p class=\"notice\">" + escaped(checkStatus) + "</p>";
        if (!checks.isEmpty())
            detail += table({text("Phase", "Phase"), text("Observation time", "Beobachtungszeit"),
                text("Ref. dB", "Ref. dB"), text("Reading dB", "Ablesung dB"),
                text("Dev. dB", "Abw. dB"), text("Range dB", "Spanne dB")}, checkRows);
        const auto deviation = [](const QJsonObject &observation) -> QJsonValue {
            if (observation.value("kind") == "captured-observation") {
                if (!observation.value("levelsAvailable").toBool())
                    return {};
                return observation.value("evidence").toObject().value("deviationDb");
            }
            return observation.value("deviationDb");
        };
        const auto beforeDeviation = deviation(pre), afterDeviation = deviation(post);
        const auto checkSetting = [](const QJsonObject &observation, const char *external, const char *captured) {
            return observation.value("kind") == "captured-observation" ?
                observation.value("evidence").toObject().value(captured) : observation.value(external);
        };
        if (finiteLevel(beforeDeviation) && finiteLevel(afterDeviation) &&
            pre.value("calibrator") == post.value("calibrator") &&
            checkSetting(pre, "referenceDb", "referenceDb") == checkSetting(post, "referenceDb", "referenceDb") &&
            checkSetting(pre, "frequencyHz", "nominalFrequencyHz") == checkSetting(post, "frequencyHz", "nominalFrequencyHz")) {
            detail += field(text("Post-minus-pre deviation (no automatic acceptance)", "Abweichung nach minus vor (keine automatische Akzeptanz)"),
                number(afterDeviation.toDouble() - beforeDeviation.toDouble(), 2) + " dB");
        }
        if (recorded) {
            detail += "<h3>" + escaped(text("Results at this point", "Ergebnisse am Messpunkt")) + "</h3>";
            QString ruleRows;
            for (const auto &ruleValue : result.value("rules").toArray()) {
                const auto rule = ruleValue.toObject();
                ruleRows += row({rule.value("label").toString(metricName(rule.value("metric").toString())),
                    (rule.value("lowerBound").toBool() && finiteLevel(rule.value("observedDb")) ? QString::fromUtf8("≥ ") : QString()) +
                        number(rule.value("observedDb")),
                    number(rule.value("limitDb")), rule.value("unit").toString("dB"),
                    status(rule.value("status").toString())});
                if (rule.value("dosePercent").isDouble())
                    ruleRows += "<tr><td colspan=\"5\">" +
                        escaped(text("Integrated dose: ", "Integrierte Dosis: ") +
                                (rule.value("lowerBound").toBool() ? QString::fromUtf8("≥ ") : QString()) +
                                number(rule.value("dosePercent")) + " %") + "</td></tr>";
                if (!rule.value("reason").toString().isEmpty())
                    ruleRows += "<tr><td colspan=\"5\">" + escaped(reasonText(rule.value("reason").toString())) + "</td></tr>";
            }
            if (!result.value("reason").toString().isEmpty())
                detail += "<p class=\"notice\">" + escaped(reasonText(result.value("reason").toString())) + "</p>";
            if (!ruleRows.isEmpty())
                detail += table({text("Profile metric", "Profil-Messwert"), text("Observed max.", "Beobachtetes Max."),
                    text("Limit", "Grenze"), text("Unit", "Einheit"), text("Result", "Ergebnis")}, ruleRows);
            else
                detail += "<p>" + escaped(text("No assessment thresholds saved; recording only.", "Keine Grenzwerte gespeichert; reine Aufzeichnung.")) + "</p>";
            detail += table({text("Microphone levels (before location corrections)", "Mikrofonpegel (vor Ortskorrektur)"), "dB"},
                row({"Leq dB(A)", number(data.value("leqADb"))}) +
                row({"Leq dB(C)", number(data.value("leqCDb"))}) +
                row({"Leq dB(Z)", number(data.value("leqZDb"))}) +
                row({"LAFmax dB(A)", number(data.value("fastMaximumADb"))}) +
                row({text("C-weighted parabolic peak estimate", "C-bewertete parabolische Peak-Schätzung"),
                     number(data.value("lcpeakInterpolatedEstimateDb"))}));
            detail += "<p class=\"muted\">" + escaped(text(
                "The interpolated C peak is an estimate, not a certified true-peak instrument result. Partial windows compare observed samples only; no unrecorded exposure or assumed silence is included.",
                "Der interpolierte C-Peak ist eine Schätzung, kein zertifiziertes True-Peak-Geräteergebnis. Teilintervalle vergleichen nur beobachtete Samples; unbeobachtete Exposition oder angenommene Stille gehen nicht ein.")) + "</p>";
            detail += "<h3>" + escaped(text("Recording quality", "Aufzeichnungsqualität")) + "</h3>";
            detail += table({text("Recorded duration", "Aufgezeichnete Dauer"), text("Missing samples", "Fehlende Samples"),
                text("Clipped samples", "Übersteuerte Samples"), text("Invalid samples", "Ungültige Samples"),
                text("Clock-uncertain intervals", "Zeitunsichere Intervalle")},
                row({withUnit(data.value("durationSeconds"), " s"), number(data.value("missingSamples")),
                    number(data.value("clippedSamples")), number(data.value("invalidSamples")), number(data.value("uncertainIntervals"))}));
            detail += field(text("Sample rate / pressure scale", "Abtastrate / Druckskalierung"),
                withUnit(data.value("sampleRate"), " Hz", 0) + " | " + withUnit(data.value("pascalsPerFullScale"), text(" Pa at full scale", " Pa bei Vollaussteuerung"), 6));
            if (!evidence.value("workerError").toString().isEmpty())
                detail += field(text("Capture error", "Erfassungsfehler"), evidence.value("workerError").toString());
            const auto gainMonitoring = data.value("inputGainMonitoring").toObject();
            if (!gainMonitoring.isEmpty()) {
                const auto gainEvents = gainMonitoring.value("events").toArray();
                const auto gainControls = gainMonitoring.value("controls").toArray();
                const bool gainTruncated = gainMonitoring.value("eventsTruncated").toBool();
                bool preparedDifference = false;
                for (const auto &eventValue : gainEvents)
                    preparedDifference |= eventValue.toObject().value("timing") == "before-first-observation";
                detail += "<h3>" + escaped(text("Input-gain observations", "Beobachtete Eingangsverstärkung")) + "</h3>";
                detail += "<p class=\"muted\">" + escaped(
                    (gainMonitoring.value("pollIntervalMs").isDouble() ?
                        text("Monitoring method: where the backend reports input-gain controls, the worker aims to read them every ",
                             "Überwachungsverfahren: Sofern das Backend Eingangsregler meldet, versucht der Worker, sie alle ") +
                            number(gainMonitoring.value("pollIntervalMs"), 0) +
                            text(" ms. Reads can be delayed by the worker or backend. ",
                                 " ms auszulesen. Abfragen können durch den Worker oder das Backend verzögert werden. ") :
                        text("Monitoring method: where the backend reports input-gain controls, the worker reads them periodically. ",
                             "Überwachungsverfahren: Sofern das Backend Eingangsregler meldet, liest der Worker sie periodisch aus. ")) +
                    text("Times below are detection times, not sample-accurate change times; changes that begin and end between polls may be missed. The backend may not distinguish hardware from software controls. Raw samples and reported levels are not corrected by these notices.",
                         "Die Zeiten sind Erkennungszeiten, keine samplegenauen Änderungszeitpunkte; Änderungen, die zwischen zwei Abfragen beginnen und enden, können unentdeckt bleiben. Das Backend unterscheidet möglicherweise nicht zwischen Hardware- und Software-Reglern. Rohdaten und Pegel werden durch diese Hinweise nicht korrigiert.")) + "</p>";
                if (!gainEvents.isEmpty() || gainTruncated) {
                    const auto calibrationNotice = preparedDifference ?
                        text("At the first reading, the input-gain controls did not match the prepared source. The difference arose at an unknown earlier time, so the original calibration (Pa at full scale) may not apply to any part of this recording. ",
                             "Bei der ersten Abfrage stimmten die Eingangsregler nicht mit der vorbereiteten Quelle überein. Die Abweichung entstand zu einem unbekannten früheren Zeitpunkt; die ursprüngliche Kalibrierung (Pa bei Vollaussteuerung) gilt daher möglicherweise für keinen Teil dieser Aufzeichnung. ") :
                        !gainEvents.isEmpty() ?
                        text("Input-gain changes or observation gaps were detected. The original calibration (Pa at full scale) may have ceased to apply already before the first detection, because a change can occur at any time between two readings. ",
                             "Änderungen der Eingangsverstärkung oder Beobachtungslücken wurden erkannt. Die ursprüngliche Kalibrierung (Pa bei Vollaussteuerung) kann bereits vor der ersten Erkennung ihre Gültigkeit verloren haben, da eine Änderung jederzeit zwischen zwei Abfragen auftreten kann. ") :
                        text("Input-gain observation was incomplete because the observation limit was reached. Unobserved changes cannot be excluded, so the original calibration (Pa at full scale) may not apply to any part of this recording. ",
                             "Die Beobachtung der Eingangsverstärkung war unvollständig, weil die Beobachtungsgrenze erreicht wurde. Unbeobachtete Änderungen sind nicht auszuschließen; die ursprüngliche Kalibrierung (Pa bei Vollaussteuerung) gilt daher möglicherweise für keinen Teil dieser Aufzeichnung. ");
                    detail += "<p class=\"notice\">" + escaped(calibrationNotice + (gainEvents.isEmpty() ?
                        text("The levels in this report are not corrected.", "Die Pegel in diesem Bericht sind nicht korrigiert.") :
                        text("Detection times do not mark exact sample boundaries, and the levels in this report are not corrected.",
                             "Erkennungszeiten markieren keine exakten Samplegrenzen, und die Pegel in diesem Bericht sind nicht korrigiert."))) + "</p>";
                }
                if (gainMonitoring.value("state") == "unknown") {
                    detail += "<p class=\"notice\">" + escaped(text(
                        "Input-gain monitoring evidence is missing. It is unknown whether controls were monitored or changed.",
                        "Die Nachweise zur Überwachung der Eingangsverstärkung fehlen. Es ist unbekannt, ob Regler überwacht wurden oder sich geändert haben.")) + "</p>";
                } else if (gainMonitoring.value("state") == "unavailable") {
                    detail += "<p class=\"notice\">" + escaped(gainControls.isEmpty() ?
                        text("No readable source-related input gain was available to monitor; this does not establish that the gain remained unchanged.",
                             "Es war keine lesbare, quellenrelevante Eingangsverstärkung zur Überwachung verfügbar; daraus folgt nicht, dass sie unverändert blieb.") :
                        text("No input control known for this source was readable at the last reading. Its value while unreadable is unknown.",
                             "Bei der letzten Abfrage war kein für diese Quelle bekannter Eingangsregler lesbar. Sein Wert während der Unlesbarkeit ist unbekannt.")) + "</p>";
                } else if (gainMonitoring.value("state") == "partial") {
                    detail += "<p class=\"notice\">" + escaped(text(
                        "At the last reading, at least one input control known for this source could not be read. Its value while unreadable is unknown.",
                        "Bei der letzten Abfrage war mindestens ein für diese Quelle bekannter Eingangsregler nicht lesbar. Sein Wert während der Unlesbarkeit ist unbekannt.")) + "</p>";
                }
                const auto value = [&](const QJsonObject &gain) {
                    if (!gain.value("value").isDouble())
                        return text("unavailable", "nicht verfügbar");
                    return number(gain.value("value"), 2) + " " + gain.value("unit").toString();
                };
                QString gainControlRows;
                for (const auto &controlValue : gainControls) {
                    const auto control = controlValue.toObject();
                    const auto initial = control.value("initial").toObject();
                    const auto described = !initial.isEmpty() ? initial : control.value("prepared").toObject();
                    gainControlRows += row({control.value("controlId").toString(),
                        described.value("controlType").toString(), described.value("scope").toString(),
                        value(initial), value(control.value("lastKnown").toObject()),
                        control.value("state") == "observed" ? text("observed", "beobachtet") :
                                                               text("not readable", "nicht lesbar")});
                }
                if (!gainControlRows.isEmpty())
                    detail += table({text("Control", "Regler"), text("Backend type", "Backend-Typ"),
                        text("Scope", "Wirkungsbereich"), text("First reading", "Erste Abfrage"),
                        text("Last observed", "Zuletzt beobachtet"), text("State", "Status")}, gainControlRows);
                QString gainRows;
                for (const auto &eventValue : gainEvents) {
                    const auto event = eventValue.toObject();
                    const auto previous = event.value("previous").toObject();
                    const auto current = event.value("current").toObject();
                    const auto scope = !current.isEmpty() ? current.value("scope").toString() :
                                                             previous.value("scope").toString();
                    const auto eventName = [&]() {
                        const auto kind = event.value("kind").toString();
                        if (kind == "gain-changed")
                            return text("Gain changed", "Verstärkung geändert");
                        if (kind == "control-changed")
                            return text("Control changed", "Regler geändert");
                        if (kind == "observation-lost")
                            return text("Observation lost", "Beobachtung unterbrochen");
                        if (kind == "observation-restored")
                            return text("Observation restored", "Beobachtung wieder aufgenommen");
                        if (kind == "observation-started")
                            return text("Observation started", "Beobachtung begonnen");
                        if (kind == "prepared-control-changed")
                            return text("Differs from prepared source", "Weicht von vorbereiteter Quelle ab");
                        if (kind == "prepared-control-missing")
                            return text("Prepared control not readable", "Vorbereiteter Regler nicht lesbar");
                        return text("Other observation", "Sonstige Beobachtung");
                    };
                    const auto detected = event.value("timing") == "before-first-observation" ?
                        text("Unknown time before first reading (", "Unbekannter Zeitpunkt vor erster Abfrage (") +
                            stamp(event.value("detectedUtc")) + ")" :
                        stamp(event.value("detectedUtc"));
                    gainRows += row({detected, event.value("controlId").toString(),
                                     eventName(), scope,
                                     value(previous), value(current)});
                }
                if (!gainRows.isEmpty())
                    detail += table({text("Detected (UTC)", "Erkannt (UTC)"), text("Control", "Regler"),
                        text("Event", "Ereignis"),
                        text("Scope", "Wirkungsbereich"), text("Previous", "Vorher"), text("Current", "Nachher")},
                        gainRows);
                if (gainTruncated) {
                    const auto dropped = gainMonitoring.value("droppedEvents");
                    detail += "<p class=\"notice\">" + escaped(text(
                        "The gain-observation limit was reached; further changes or controls may not be listed.",
                        "Die Höchstgrenze der Gain-Beobachtungen wurde erreicht; weitere Änderungen oder Regler sind möglicherweise nicht aufgeführt.") +
                        (dropped.isDouble() && dropped.toDouble() > 0 ?
                            text(" Unlisted detections: ", " Nicht aufgeführte Erkennungen: ") + number(dropped, 0) + "." :
                            QString())) + "</p>";
                }
            }
            detail += "<h2 class=\"page-start\">" + escaped(text("Level history", "Pegelverlauf") + " / " + name) + "</h2>";
            const auto timelineRows = timeline.value("rows").toArray();
            const double correctionA = audience ? location.value("correctionADb").toDouble() : 0;
            const double correctionC = audience ? location.value("correctionCDb").toDouble() : 0;
            if (!timeline.value("available").toBool() || timelineRows.isEmpty()) {
                detail += "<p class=\"notice\">" + escaped(text(
                    "Detailed time history unavailable. Original archives are required to generate the chart; the frozen summary results above remain available.",
                    "Detaillierter Zeitverlauf nicht verfügbar. Für das Diagramm werden die Originalarchive benötigt; die eingefrorenen Gesamtergebnisse oben bleiben erhalten.")) + "</p>";
            } else {
                const auto chart = trendImage(timelineRows, correctionA, correctionC, german, error);
                bool clippedHistory = false;
                for (const auto &value : timelineRows)
                    clippedHistory |= clippedRow(value.toObject());
                const auto legend = "<p><font color=\"#24658a\">LAeq</font> &nbsp; <font color=\"#637b38\">LCeq</font> &nbsp; <font color=\"#a74c37\">" +
                    escaped(text("LC peak estimate", "LC-Peak-Schätzung")) + "</font>" + (clippedHistory ? " &nbsp; <font color=\"#b0503a\">" +
                    escaped(text("Shaded: input clipped, levels are lower bounds", "Hinterlegt: Eingang übersteuert, Pegel sind Untergrenzen")) +
                    "</font>" : QString()) + "</p>";
                if (overviewChart.isEmpty() && !chart.isEmpty()) {
                    overviewChart = "<h3>" + escaped(text("Level overview / ", "Pegelüberblick / ") + name) +
                        "</h3>" + chart + legend +
                        "<p class=\"muted\">" + escaped(audience ?
                            text("Audience reference levels. Corrections A / C: ", "Publikums-Referenzpegel. Korrekturen A / C: ") +
                                number(correctionA) + " / " + number(correctionC) + " dB." :
                            text("Microphone levels, without location corrections.", "Mikrofonpegel ohne Ortskorrekturen.")) + " " +
                        escaped(text("Overview bins, not assessment windows. Details and input gaps follow.",
                                     "Übersichtsintervalle, keine Bewertungsintervalle. Details und Eingangslücken folgen.")) + "</p>";
                } else if (!chart.isEmpty()) {
                    detail += chart + legend;
                } else {
                    detail += "<p>" + escaped(text(
                        "No finite levels to plot; silence and unavailable values are listed below.",
                        "Keine endlichen Pegel für ein Diagramm; Stille und fehlende Werte stehen in der Tabelle.")) + "</p>";
                }
                detail += "<p class=\"muted\">" + escaped(text(
                    "Energy-weighted overview bins of at least ", "Energiegemittelte Übersichtsintervalle von mindestens ") +
                    number(timeline.value("bucketSeconds"), 0) + text(
                    " s; whole archived intervals are retained. Gaps and invalid data are not interpolated. These are not the profile's assessment windows.",
                    " s; ganze Archivintervalle bleiben erhalten. Lücken und ungültige Daten werden nicht interpoliert. Dies sind nicht die Bewertungsintervalle des Profils.")) + "</p>";
                detail += field(text("Displayed location", "Dargestellter Ort"), audience ?
                    text("Audience references, with declared A/C corrections", "Publikumsorte mit deklarierten A-/C-Korrekturen") :
                    text("Microphone, no location correction", "Mikrofon, ohne Ortskorrektur"));
                QString historyRows;
                for (const auto &value : timelineRows) {
                    const auto entry = value.toObject();
                    const auto corrected = [&](const char *key, double correction) {
                        const auto level = entry.value(key);
                        if (!finiteLevel(level))
                            return number(level);
                        return (clippedRow(entry) ? QString::fromUtf8("≥ ") : QString()) + number(level.toDouble() + correction);
                    };
                    historyRows += row({number(entry.value("startSeconds")) + " - " + number(entry.value("endSeconds")),
                        corrected("leqADb", correctionA), corrected("leqCDb", correctionC),
                        corrected("lcpeakInterpolatedEstimateDb", correctionC),
                        entry.value("inputClean").toBool() ? text("Recorded", "Aufgezeichnet") :
                            clippedRow(entry) ? text("Clipped, lower bound", "Übersteuert, Untergrenze") :
                            text("Input problem", "Eingangsfehler")});
                }
                detail += table({text("Seconds since start", "Sekunden seit Beginn"), "LAeq dB(A)", "LCeq dB(C)",
                    text("LC peak est. dB(C)", "LC-Peak geschätzt dB(C)"), text("Input", "Eingang")}, historyRows);
                QString clippingRows;
                const auto clock = [](double seconds) {
                    const auto whole = qint64(std::floor(std::max(0.0, seconds)));
                    const auto rest = QString(":%1").arg(whole % 60, 2, 10, QChar('0'));
                    return whole >= 3600 ? QString("%1:%2").arg(whole / 3600).arg(whole / 60 % 60, 2, 10, QChar('0')) + rest :
                                           QString::number(whole / 60) + rest;
                };
                for (const auto &value : timeline.value("clipping").toArray()) {
                    const auto event = value.toObject();
                    clippingRows += row({clock(event.value("startSeconds").toDouble()) + " - " +
                                             clock(event.value("endSeconds").toDouble()),
                                         event.value("clippedSamples").toString()});
                }
                if (!clippingRows.isEmpty()) {
                    detail += "<h3>" + escaped(text("Overloads", "Übersteuerungen")) + "</h3>";
                    detail += "<p class=\"notice\">" + escaped(text(
                        "The input clipped at these times. Levels that include them are lower bounds.",
                        "Der Eingang war zu diesen Zeiten übersteuert. Pegel, die sie enthalten, sind Untergrenzen.")) + "</p>";
                    detail += table({text("Time since start", "Zeit seit Beginn"),
                                     text("Clipped samples", "Übersteuerte Samples")}, clippingRows);
                }
            }
            QString windows;
            for (const auto &value : data.value("halfHourLeqA").toArray()) {
                const auto window = value.toObject();
                const double sampleRate = data.value("sampleRate").toDouble();
                const auto recordedSamples = window.value("recordedSamples").toString().toDouble();
                const auto expectedSamples = window.value("expectedSamples").toString().toDouble();
                windows += row({window.value("startLocal").toString() + "\n" + window.value("endLocal").toString(),
                    number(window.value("leqADb")),
                    sampleRate > 0 ? number(recordedSamples / sampleRate) + " / " +
                        number(expectedSamples / sampleRate) + " s" : number(QJsonValue()),
                    window.value("complete").toBool() ?
                        text("Complete", "Vollständig") :
                        text("Partial or uncertain interval", "Teilintervall oder unsichere Daten")});
            }
            if (!windows.isEmpty()) {
                detail += "<h3>" + escaped(text("Clock-aligned half-hour LAeq(A) / microphone", "Halb-Stunden-Raster LAeq(A) / Mikrofon")) + "</h3>";
                detail += field(text("Time zone", "Zeitzone"), data.value("measurementTimeZone").toString());
                detail += table({text("Local interval", "Lokales Intervall"), "LAeq dB(A)",
                    text("Recorded / full duration", "Aufgezeichnete / volle Dauer"), text("Coverage", "Abdeckung")}, windows);
            }
        }
        pointSections += detail;
    }
    const auto outcome = recorded ? status(assessment.value("status").toString()) :
        session.value("state") == "cancelled" ? text("Cancelled / no recording", "Abgebrochen / keine Aufzeichnung") :
        text("Preparation / no recording", "Vorbereitung / keine Aufzeichnung");
    QString summary = "<h2>" + escaped(text("Measurement overview", "Messübersicht")) + "</h2>" +
        table({text("Point", "Messpunkt"), text("Sample duration", "Sampledauer"),
            text("Recorded values / limits", "Messwerte / Grenzen"), text("Checks", "Prüfungen")}, summaryRows);
    summary += "<p class=\"notice\">" + escaped(text(
        "Results apply only to the recorded data and declared measurement locations. Checks document measured or externally declared observations; missing checks remain missing and acceptance is not automatic.",
        "Ergebnisse gelten nur für die aufgezeichneten Daten und deklarierten Messorte. Prüfungen dokumentieren erfasste oder extern angegebene Beobachtungen; fehlende Prüfungen bleiben fehlend, eine Akzeptanz erfolgt nicht automatisch.")) + "</p>";
    summary += overviewChart;
    QString procedure = field(text("Scope", "Geltungsbereich"), profileText("scope").toString()) +
        field(text("Basis / source", "Grundlage / Quelle"), profileText("basis").toString() + "\n" + profile.value("source").toString());
    if (audience || profile.value("kind") == "occupational") {
        procedure += field(text("Legal status", "Rechtsstatus"), profileText("legalStatus").toString());
        for (const auto &instruction : profileText("instructions").toArray())
            procedure += "<p>" + escaped(instruction.toString()) + "</p>";
    }
    if (profile.value("kind") == "occupational" && recorded) {
        procedure += field(text("Assessment scope", "Bewertungsumfang"), reasonText(assessment.value("scope").toString()));
        procedure += field(text("Duration basis", "Dauerbezug"), reasonText(assessment.value("durationBasis").toString()));
    }
    QString integrity = field(text("Report ID", "Berichts-ID"), snapshot.value("reportId").toString()) +
        field(text("Exported", "Exportiert"), stamp(snapshot.value("createdUtc"))) +
        field("Snapshot SHA-256", QString::fromLatin1(snapshotDigest)) +
        field(text("Software / version", "Software / Version"), snapshot.value("software").toObject().value("name").toString() +
            " / " + snapshot.value("software").toObject().value("version").toString()) +
        "<p>" + escaped(text(
            "The complete source configuration, numerical evidence, check history and event journal are retained in snapshot.json, not printed as raw JSON. manifest.json binds the PDF and snapshot bytes with SHA-256. Checksums are not a digital signature. Original archives and audio are not included.",
            "Vollständige Quellenkonfiguration, numerische Nachweise, Prüfhistorie und Ereignisjournal stehen in snapshot.json, nicht als JSON-Rohtext im PDF. manifest.json bindet PDF und Snapshot per SHA-256. Prüfsummen sind keine digitale Signatur. Originalarchive und Audio sind nicht enthalten.")) + "</p>";
    html = render(source, {{"title", escaped(recorded ? text("Sound-level report", "Pegelprotokoll") :
        text("Measurement preparation", "Messvorbereitung"))}, {"outcome", escaped(outcome)}, {"metadata", metadata},
        {"summary", summary}, {"points", pointSections}, {"procedure", procedure},
        {"procedureHeading", escaped(text("Measurement procedure & responsibilities", "Messverfahren und Verantwortlichkeiten"))},
        {"integrity", integrity}, {"integrityHeading", escaped(text("Export & traceability", "Export und Nachvollziehbarkeit"))}}, error);
    return error.isEmpty();
}

bool writePreparationPdf(QIODevice &output, const QJsonObject &snapshot, const QByteArray &snapshotDigest,
                         int &pageCount, QString &error)
{
    pageCount = 0;
    QString html;
    if (!preparationReportHtml(snapshot, snapshotDigest, html, error))
        return false;
    const bool german = snapshot.value("language") == "de";
    const bool recorded = snapshot.value("measurementDataAvailable").toBool();
    const QString title = german ? (recorded ? "Pegelprotokoll" : "Messvorbereitung") :
                                   (recorded ? "Sound-level report" : "Measurement preparation");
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

} // namespace soundlevel
