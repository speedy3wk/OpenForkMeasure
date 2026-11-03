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
    for (int i = 0; i <= 4; ++i) {
        const double db = low + (high - low) * i / 4;
        painter.setPen(QColor("#dde4e8"));
        painter.drawLine(QPointF(plot.left(), y(db)), QPointF(plot.right(), y(db)));
        painter.setPen(QColor("#465661"));
        painter.drawText(QRectF(0, y(db) - 13, 80, 26), Qt::AlignRight,
            locale.toString(db, 'f', std::floor(db) == db ? 0 : 1));
    }
    painter.drawText(QRectF(plot.left(), 0, 80, 22), Qt::AlignLeft, "dB");
    for (int i = 0; i <= 4; ++i) {
        const double seconds = end * i / 4;
        painter.drawText(QRectF(plot.left() + plot.width() * i / 4 - 55, 350, 110, 30),
                         Qt::AlignCenter, locale.toString(secondsAxis ? seconds : seconds / 60, 'f', 1));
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
            if (!point.value("inputClean").toBool() || !finiteLevel(point.value(curve.metric))) {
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
        return text("unavailable", "nicht verfuegbar");
    };
    const auto field = [&](const QString &label, const QString &value) {
        return "<p><b>" + escaped(label) + ":</b> " + escaped(value) + "</p>";
    };
    const auto status = [&](const QString &value) {
        if (value == "under-limit") return text("Below limits in recorded data", "Grenzwerte in den aufgezeichneten Daten unterschritten");
        if (value == "over-limit") return text("LIMIT EXCEEDED", "GRENZWERT UEBERSCHRITTEN");
        if (value == "warning") return text("Warning level reached", "Warnpegel erreicht");
        return text("Assessment unavailable", "Bewertung nicht verfuegbar");
    };
    const auto metricName = [&](const QString &metric) {
        const QHash<QString, QString> names{
            {"leqADb", "LAeq"}, {"leqCDb", "LCeq"}, {"leqZDb", "LZeq"},
            {"clock30mA", "LAeq 30 min"}, {"clock30mC", "LCeq 30 min"},
            {"sampledPeakCDb", text("C sample peak", "C-Sample-Peak")},
            {"lcpeakInterpolatedEstimateDb", text("LC peak estimate", "LC-Peak-Schaetzung")},
            {"fastMaximumADb", "LAFmax"}, {"slowMaximumADb", "LASmax"},
            {"laeDb", "LAE"}, {"lex8hDb", "LEX,8h"}};
        return names.value(metric, metric);
    };
    const auto session = snapshot.value("session").toObject();
    const auto profile = session.value("profile").toObject();
    const auto assessment = session.value("profileAssessment").toObject();
    const auto evidence = session.value("recordingEvidence").toObject();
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
            text("unavailable", "nicht verfuegbar");
    };
    QString metadata;
    metadata += field(text("Event / job", "Veranstaltung / Auftrag"), snapshot.value("job").toObject().value("name").toString());
    metadata += field(text("Measurement", "Messung"), session.value("name").toString());
    metadata += field(text("Operator", "Bediener"), session.value("operatorName").toString());
    metadata += field(text("Measurement procedure", "Messverfahren"), profile.value("name").toString() +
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
            values += metricName(rule.value("metric").toString()) + ": " + number(rule.value("observedDb")) +
                " / " + number(rule.value("limitDb")) + " " + rule.value("unit").toString("dB");
        }
        if (values.isEmpty() && recorded)
            values = "LAeq: " + number(data.value("leqADb")) + " dB(A)\n" +
                text("LC peak estimate: ", "LC-Peak-Schaetzung: ") + number(data.value("lcpeakInterpolatedEstimateDb")) + " dB(C)";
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
            if (!superseded) {
                if (after) post = observation;
                else pre = observation;
            }
            const bool captured = observation.value("kind") == "captured-observation";
            const auto measured = captured ? observation.value("evidence").toObject() : observation;
            const bool levels = !captured || observation.value("levelsAvailable").toBool();
            const bool stable = !captured || observation.value("stabilityAvailable").toBool();
            checkRows += row({
                (after ? text("Post-check", "Nachpruefung") : text("Pre-check", "Vorpruefung")) +
                    (superseded ? text(" / SUPERSEDED", " / ERSETZT") : ""),
                stamp(observation.value("observedUtc")),
                number(measured.value("referenceDb")),
                number(levels ? measured.value(captured ? "leqDb" : "measuredDb") : QJsonValue()),
                number(levels ? measured.value("deviationDb") : QJsonValue(), 2),
                number(stable ? measured.value(captured ? "stabilityRangeDb" : "stabilityDb") : QJsonValue(), 2)});
            checkRows += "<tr><td colspan=\"6\">" + escaped(
                (captured ? text("Automatic capture", "Automatische Erfassung") :
                            text("External instrument declaration", "Externe Geraeteangabe")) +
                " | " + observation.value("operatorName").toString() + " | " +
                observation.value("calibrator").toString() + " | " + observation.value("evidenceReference").toString()) +
                (check.value("reason").toString().isEmpty() ? "" :
                 "<br>" + escaped(text("Correction: ", "Korrektur: ") + check.value("reason").toString())) + "</td></tr>";
            if (captured) {
                checkRows += "<tr><td colspan=\"6\">" +
                    escaped(text("Clipped samples: ", "Uebersteuerte Samples: ") + number(measured.value("clippedSampleCount")) +
                        " | " + text("Invalid samples: ", "Ungueltige Samples: ") + number(measured.value("invalidSampleCount")) +
                        " | " + text("Duration: ", "Dauer: ") + number(observation.value("durationSeconds")) + " s") +
                    "<br>" + escaped("SHA-256: " + observation.value("capturedDigest").toString()) + "</td></tr>";
            }
        }
        const auto checkStatus = (pre.isEmpty() ? text("Pre-check: missing", "Vorpruefung: fehlt") :
            text("Pre-check: documented", "Vorpruefung: dokumentiert")) + "\n" +
            (post.isEmpty() ? text("Post-check: missing", "Nachpruefung: fehlt") :
            text("Post-check: documented", "Nachpruefung: dokumentiert"));
        summaryRows += row({name, recorded ? number(data.value("durationSeconds")) + " s" :
            text("No recording", "Keine Aufzeichnung"), values, checkStatus});
        QString detail = "<h2 class=\"page-start\">" + escaped(name) + "</h2>";
        detail += "<h3>" + escaped(text("Measurement chain & locations", "Messkette und Messorte")) + "</h3>";
        detail += table({text("Equipment", "Geraet"), text("Model / reference", "Modell / Referenz")},
            row({text("Microphone", "Mikrofon"), chain.value("microphone").toString()}) +
            row({text("Audio interface", "Audiointerface"), chain.value("interface").toString()}) +
            row({text("Calibrator", "Kalibrator"), chain.value("calibrator").toString()}));
        if (!location.isEmpty()) {
            detail += field(text("Microphone location", "Mikrofonort"), location.value("measurementLocation").toString());
            QString correctionRows;
            for (const auto &curve : {QString("A"), QString("C")})
                correctionRows += row({curve, location.value("referenceLocation" + curve).toString(),
                    number(location.value("correction" + curve + "Db")) + " dB(" + curve + ")"});
            detail += table({text("Weighting", "Bewertung"), text("Audience reference location", "Massgeblicher Publikumsort"),
                text("Applied location correction", "Angewendete Ortskorrektur")}, correctionRows);
            detail += field(text("Correction evidence", "Korrekturmessung / Nachweis"), location.value("method") == "direct" ?
                text("Direct measurement, no transfer correction", "Direkte Messung, keine Transferkorrektur") :
                location.value("evidence").toString().isEmpty() ?
                    text("Not documented", "Nicht dokumentiert") : location.value("evidence").toString());
        }
        if (chain.contains("acousticCalibration")) {
            const auto calibration = chain.value("acousticCalibration").toObject();
            detail += field(text("Explicit OSM acoustic gain adjustment", "Expliziter akustischer OSM-Gain-Abgleich"),
                number(chain.value("sourceSnapshot").toObject().value("gain"), 3) + " dB");
            detail += field("Pa / full scale", number(calibration.value("pascalsPerFullScale"), 6));
            detail += field(text("Original check", "Urspruengliche Pruefung"), calibration.value("checkId").toString());
            detail += field("SHA-256", calibration.value("capturedDigest").toString());
        }
        detail += "<h3>" + escaped(text("Calibrator checks", "Kalibrator-Funktionspruefungen")) + "</h3>";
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
        detail += "<p class=\"muted\">" + escaped(text(
            "Checks document measured or externally declared observations. No automatic calibration pass, instrument-class certification or drift acceptance is implied.",
            "Die Pruefungen dokumentieren erfasste oder extern angegebene Beobachtungen. Keine automatische Kalibrierfreigabe, Geraeteklassen-Zertifizierung oder Driftakzeptanz.")) + "</p>";
        if (recorded) {
            detail += "<h3>" + escaped(text("Results at this point", "Ergebnisse am Messpunkt")) + "</h3>";
            QString ruleRows;
            for (const auto &ruleValue : result.value("rules").toArray()) {
                const auto rule = ruleValue.toObject();
                ruleRows += row({metricName(rule.value("metric").toString()), number(rule.value("observedDb")),
                    number(rule.value("limitDb")), rule.value("unit").toString("dB"),
                    status(rule.value("status").toString())});
                if (!rule.value("reason").toString().isEmpty())
                    ruleRows += "<tr><td colspan=\"5\">" + escaped(rule.value("reason").toString()) + "</td></tr>";
            }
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
                row({text("C-weighted parabolic peak estimate", "C-bewertete parabolische Peak-Schaetzung"),
                     number(data.value("lcpeakInterpolatedEstimateDb"))}));
            detail += "<p class=\"muted\">" + escaped(text(
                "The interpolated C peak is an estimate, not a certified true-peak instrument result. Partial windows compare observed samples only; no unrecorded exposure or assumed silence is included.",
                "Der interpolierte C-Peak ist eine Schaetzung, kein zertifiziertes True-Peak-Geraeteergebnis. Teilintervalle vergleichen nur beobachtete Samples; unbeobachtete Exposition oder angenommene Stille gehen nicht ein.")) + "</p>";
            detail += "<h3>" + escaped(text("Recording quality", "Aufzeichnungsqualitaet")) + "</h3>";
            detail += table({text("Recorded duration", "Aufgezeichnete Dauer"), text("Missing samples", "Fehlende Samples"),
                text("Clipped samples", "Uebersteuerte Samples"), text("Invalid samples", "Ungueltige Samples"),
                text("Clock-uncertain intervals", "Zeitunsichere Intervalle")},
                row({number(data.value("durationSeconds")) + " s", number(data.value("missingSamples")),
                    number(data.value("clippedSamples")), number(data.value("invalidSamples")), number(data.value("uncertainIntervals"))}));
            detail += field(text("Sample rate / pressure scale", "Abtastrate / Druckskalierung"),
                number(data.value("sampleRate"), 0) + " Hz | " + number(data.value("pascalsPerFullScale"), 6) + " Pa / full scale");
            if (!evidence.value("workerError").toString().isEmpty())
                detail += field(text("Capture error", "Erfassungsfehler"), evidence.value("workerError").toString());
            detail += "<h2 class=\"page-start\">" + escaped(text("Level history", "Pegelverlauf") + " / " + name) + "</h2>";
            const auto timelineRows = timeline.value("rows").toArray();
            const double correctionA = audience ? location.value("correctionADb").toDouble() : 0;
            const double correctionC = audience ? location.value("correctionCDb").toDouble() : 0;
            if (!timeline.value("available").toBool() || timelineRows.isEmpty()) {
                detail += "<p class=\"notice\">" + escaped(text(
                    "Detailed time history unavailable. Original archives are required to generate the chart; the frozen summary results above remain available.",
                    "Detaillierter Zeitverlauf nicht verfuegbar. Fuer das Diagramm werden die Originalarchive benoetigt; die eingefrorenen Gesamtergebnisse oben bleiben erhalten.")) + "</p>";
            } else {
                const auto chart = trendImage(timelineRows, correctionA, correctionC, german, error);
                const auto legend = "<p><font color=\"#24658a\">LAeq</font> &nbsp; <font color=\"#637b38\">LCeq</font> &nbsp; <font color=\"#a74c37\">" +
                    escaped(text("LC peak estimate", "LC-Peak-Schaetzung")) + "</font></p>";
                if (overviewChart.isEmpty() && !chart.isEmpty()) {
                    overviewChart = "<h3>" + escaped(text("Level overview / ", "Pegelueberblick / ") + name) +
                        "</h3>" + chart + legend +
                        "<p class=\"muted\">" + escaped(audience ?
                            text("Audience reference levels. Corrections A / C: ", "Publikums-Referenzpegel. Korrekturen A / C: ") +
                                number(correctionA) + " / " + number(correctionC) + " dB." :
                            text("Microphone levels, without location corrections.", "Mikrofonpegel ohne Ortskorrekturen.")) + " " +
                        escaped(text("Overview bins, not assessment windows. Details and input gaps follow.",
                                     "Uebersichtsintervalle, keine Bewertungsintervalle. Details und Eingangsluecken folgen.")) + "</p>";
                } else if (!chart.isEmpty()) {
                    detail += chart + legend;
                } else {
                    detail += "<p>" + escaped(text(
                        "No finite levels to plot; silence and unavailable values are listed below.",
                        "Keine endlichen Pegel fuer ein Diagramm; Stille und fehlende Werte stehen in der Tabelle.")) + "</p>";
                }
                detail += "<p class=\"muted\">" + escaped(text(
                    "Energy-weighted overview bins of at least ", "Energiegemittelte Uebersichtsintervalle von mindestens ") +
                    number(timeline.value("bucketSeconds"), 0) + text(
                    " s; whole archived intervals are retained. Gaps and invalid data are not interpolated. These are not the profile's assessment windows.",
                    " s; ganze Archivintervalle bleiben erhalten. Luecken und ungueltige Daten werden nicht interpoliert. Dies sind nicht die Bewertungsintervalle des Profils.")) + "</p>";
                detail += field(text("Displayed location", "Dargestellter Ort"), audience ?
                    text("Audience references, with declared A/C corrections", "Publikumsorte mit deklarierten A-/C-Korrekturen") :
                    text("Microphone, no location correction", "Mikrofon, ohne Ortskorrektur"));
                QString historyRows;
                for (const auto &value : timelineRows) {
                    const auto entry = value.toObject();
                    const auto corrected = [&](const char *key, double correction) {
                        if (!entry.value("inputClean").toBool())
                            return text("unavailable", "nicht verfuegbar");
                        const auto level = entry.value(key);
                        return finiteLevel(level) ? number(level.toDouble() + correction) : number(level);
                    };
                    historyRows += row({number(entry.value("startSeconds")) + " - " + number(entry.value("endSeconds")),
                        corrected("leqADb", correctionA), corrected("leqCDb", correctionC),
                        corrected("lcpeakInterpolatedEstimateDb", correctionC),
                        entry.value("inputClean").toBool() ? text("Recorded", "Aufgezeichnet") : text("Input problem", "Eingangsfehler")});
                }
                detail += table({text("Seconds since start", "Sekunden seit Beginn"), "LAeq dB(A)", "LCeq dB(C)",
                    text("LC peak est. dB(C)", "LC-Peak geschaetzt dB(C)"), text("Input", "Eingang")}, historyRows);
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
                        text("Complete", "Vollstaendig") :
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
    QString summary = "<h2>" + escaped(text("Measurement overview", "Messuebersicht")) + "</h2>" +
        table({text("Point", "Messpunkt"), text("Sample duration", "Sampledauer"),
            text("Recorded values / limits", "Messwerte / Grenzen"), text("Checks", "Pruefungen")}, summaryRows);
    summary += "<p class=\"notice\">" + escaped(text(
        "Results apply only to the recorded data and declared measurement locations. Missing checks remain missing. This report is not a compliance certificate.",
        "Ergebnisse gelten nur fuer die aufgezeichneten Daten und deklarierten Messorte. Fehlende Pruefungen bleiben fehlend. Dieses Protokoll ist kein Konformitaetszertifikat.")) + "</p>";
    summary += overviewChart;
    QString procedure = field(text("Scope", "Geltungsbereich"), profile.value("scope").toString()) +
        field(text("Basis / source", "Grundlage / Quelle"), profile.value("basis").toString() + "\n" + profile.value("source").toString());
    if (audience) {
        procedure += field(text("Legal status", "Rechtsstatus"), profile.value("legalStatus").toString());
        for (const auto &instruction : profile.value("instructions").toArray())
            procedure += "<p>" + escaped(instruction.toString()) + "</p>";
    }
    QString integrity = field(text("Report ID", "Berichts-ID"), snapshot.value("reportId").toString()) +
        field(text("Exported", "Exportiert"), stamp(snapshot.value("createdUtc"))) +
        field(text("Session ID", "Session-ID"), session.value("id").toString()) +
        field("Snapshot SHA-256", QString::fromLatin1(snapshotDigest)) +
        field(text("Software / version", "Software / Version"), snapshot.value("software").toObject().value("name").toString() +
            " / " + snapshot.value("software").toObject().value("version").toString()) +
        "<p>" + escaped(text(
            "The complete source configuration, numerical evidence, check history and event journal are retained in snapshot.json, not printed as raw JSON. manifest.json binds the PDF and snapshot bytes with SHA-256. Checksums are not a digital signature. Original archives and audio are not included.",
            "Vollstaendige Quellenkonfiguration, numerische Nachweise, Pruefhistorie und Ereignisjournal stehen in snapshot.json, nicht als JSON-Rohtext im PDF. manifest.json bindet PDF und Snapshot per SHA-256. Pruefsummen sind keine digitale Signatur. Originalarchive und Audio sind nicht enthalten.")) + "</p>";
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
