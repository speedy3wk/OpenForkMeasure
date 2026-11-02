#include "preparationreport.h"

#include <QAbstractTextDocumentLayout>
#include <QFont>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QRegularExpression>
#include <QTextDocument>
#include <QTextOption>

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

// Only template tokens are parsed; inserted values are never expanded again.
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

} // namespace

bool preparationReportHtml(const QJsonObject &snapshot, const QByteArray &snapshotDigest,
                           QString &html, QString &error)
{
    html.clear();
    error.clear();
    QHash<QString, QString> templates;
    for (const auto *name : {"preparation", "point", "check", "field"}) {
        QString source;
        if (!loadTemplate(name, source, error))
            return false;
        templates.insert(name, source);
    }
    const bool german = snapshot.value("language").toString() == "de";
    const auto text = [german](const char *en, const char *de) {
        return QString::fromUtf8(german ? de : en);
    };
    const auto field = [&](const QString &label, const QString &value) {
        return render(templates.value("field"), {{"label", escaped(label)}, {"value", escaped(value)}}, error);
    };
    const auto number = [german](const QJsonValue &value) {
        if (value.isDouble())
            return QLocale::c().toString(value.toDouble(), 'g', 15);
        if (value.isString())
            return value.toString();
        return QString(german ? "nicht verfuegbar" : "unavailable");
    };
    const auto session = snapshot.value("session").toObject();
    const auto profile = session.value("profile").toObject();
    const bool recorded = snapshot.value("measurementDataAvailable").toBool();
    const auto warning = recorded ? text(
        "DRAFT / UNVALIDATED / RECORDED LEVEL EVIDENCE\n"
        "Not a compliance certificate or reviewer approval. Pre/post observations are unassessed. "
        "Profile comparisons are diagnostic, not legal compliance. No drift acceptance, uncertainty or site correction is applied. "
        "Original archives/audio are not included.",
        "ENTWURF / UNVALIDIERT / AUFGEZEICHNETE PEGELNACHWEISE\n"
        "Kein Konformitaetsnachweis und keine Prueferfreigabe. Vor-/Nachbeobachtungen sind unbewertet. "
        "Profilvergleiche sind diagnostisch, keine Rechtskonformitaet. Keine Driftakzeptanz, Unsicherheit oder Ortskorrektur wird angewendet. "
        "Originalarchive/Audio sind nicht enthalten.") : text(
        "DRAFT / UNVALIDATED / NO RECORDING\n"
        "Not a completed measurement report or compliance certificate. No acoustic check is accepted by this report. "
        "Post-checks, recorded measurement time series and normative assessment are missing. "
        "A cancelled preparation remains cancelled.",
        "ENTWURF / UNVALIDIERT / KEINE AUFZEICHNUNG\n"
        "Kein abgeschlossener Messbericht und kein Konformitaetsnachweis. Dieser Bericht akzeptiert keine "
        "akustische Pruefung. Nachpruefungen, aufgezeichnete Messzeitreihen und normative Bewertung fehlen. "
        "Eine abgebrochene Vorbereitung bleibt abgebrochen.");
    QString metadata;
    metadata += field(text("Report ID", "Berichts-ID"), snapshot.value("reportId").toString());
    metadata += field(text("Snapshot UTC", "Snapshot UTC"), snapshot.value("createdUtc").toString());
    metadata += field(text("Snapshot SHA-256", "Snapshot SHA-256"), QString::fromLatin1(snapshotDigest));
    metadata += field(text("Job", "Auftrag"), snapshot.value("job").toObject().value("name").toString());
    metadata += field(text("Job ID", "Auftrags-ID"), session.value("jobId").toString());
    metadata += field(text("Individual measurement", "Einzelmessung"), session.value("name").toString());
    metadata += field(text("Session ID", "Session-ID"), session.value("id").toString());
    metadata += field(text("Operator", "Bediener"), session.value("operatorName").toString());
    metadata += field(text("Preparation UTC", "Vorbereitung UTC"), session.value("createdUtc").toString());
    metadata += field(text("State", "Status"), recorded ?
                      text("Recording evidence imported / unvalidated", "Aufzeichnungsnachweise importiert / unvalidiert") :
                      session.value("state").toString() == "cancelled" ?
                      text("Cancelled / not recording", "Abgebrochen / keine Aufzeichnung") :
                      text("Preparing / not recording", "Vorbereitung / keine Aufzeichnung"));
    if (recorded) {
        const auto evidence = session.value("recordingEvidence").toObject();
        metadata += field(text("Worker start UTC", "Worker-Start UTC"), evidence.value("startedUtc").toString());
        metadata += field(text("Worker end UTC", "Worker-Ende UTC"), evidence.value("endedUtc").toString());
        metadata += field(text("Time provenance", "Zeitprovenienz"), evidence.value("timeProvenance").toString());
        metadata += field(text("Worker terminal state", "Worker-Abschlussstatus"), evidence.value("workerState").toString());
        metadata += field(text("Worker error", "Worker-Fehler"), evidence.value("workerError").toString());
        metadata += field(text("Recording manifest SHA-256", "Aufzeichnungsmanifest SHA-256"),
                          evidence.value("manifestSha256").toString());
    }
    QString profileFields;
    profileFields += field(text("Profile", "Profil"), profile.value("name").toString());
    profileFields += field(text("Profile ID / revision", "Profil-ID / Revision"),
                  profile.value("id").toString() + " / " + number(profile.value("revision")));
    profileFields += field(text("Declared scope", "Deklarierter Geltungsbereich"), profile.value("scope").toString());
    profileFields += field(text("Source reference (not a validation)", "Quellenreferenz (keine Validierung)"),
                  profile.value("source").toString());
    profileFields += field(text("Validation", "Validierung"), profile.value("validation").toString());
    const auto assessment = session.value("profileAssessment").toObject();
    if (recorded && !assessment.isEmpty()) {
        profileFields += field(text("Diagnostic profile comparison", "Diagnostischer Profilvergleich"),
                               assessment.value("status").toString());
        profileFields += field(text("Reason / limitations", "Begruendung / Einschraenkungen"),
                               assessment.value("reason").toString() + "\n" +
                               assessment.value("scope").toString() + "\n" +
                               assessment.value("durationBasis").toString() + "\n" +
                               assessment.value("lex8hScope").toString());
    }
    QString pointsHtml;
    for (const auto &pointValue : session.value("points").toArray()) {
        const auto point = pointValue.toObject();
        const auto pointSnapshot = point.value("snapshot").toObject();
        const auto chain = pointSnapshot.value("chain").toObject();
        QString chainFields;
        chainFields += field(text("Session point ID", "Session-Messpunkt-ID"), point.value("id").toString());
        chainFields += field(text("Original point ID", "Stamm-Messpunkt-ID"), point.value("pointId").toString());
        chainFields += field(text("OSM source ID", "OSM-Quellen-ID"), pointSnapshot.value("sourceId").toString());
        for (const auto &entry : {std::pair<const char *, QString>{"microphone", text("Microphone", "Mikrofon")},
                                 {"interface", text("Audio interface", "Audiointerface")},
                                 {"calibrator", text("Calibrator", "Kalibrator")}})
            chainFields += field(entry.second, chain.value(entry.first).toString());
        chainFields += field(text("Source configuration snapshot", "Snapshot der Quellenkonfiguration"),
                      QString::fromUtf8(QJsonDocument(chain.value("sourceSnapshot").toObject())
                                            .toJson(QJsonDocument::Indented)));
        if (chain.contains("acousticCalibration")) {
            const auto calibration = chain.value("acousticCalibration").toObject();
            chainFields += field(text("Explicit OSM acoustic gain adjustment / unassessed",
                                      "Expliziter akustischer OSM-Gain-Abgleich / unbewertet"),
                                 number(chain.value("sourceSnapshot").toObject().value("gain")) + " dB");
            chainFields += field("Pa / full scale", number(calibration.value("pascalsPerFullScale")));
            chainFields += field(text("Original preparation / check ID", "Urspruengliche Vorbereitung / Pruef-ID"),
                                 calibration.value("originalSessionId").toString() + " / " +
                                     calibration.value("checkId").toString());
            chainFields += field(text("Original check SHA-256", "SHA-256 der urspruenglichen Pruefung"),
                                 calibration.value("capturedDigest").toString());
            chainFields += field(text("Control pre-check", "Kontroll-Vorpruefung"),
                                 text("Required separately; no automatic acceptance",
                                      "Gesondert erforderlich; keine automatische Akzeptanz"));
        }
        if (recorded) {
            for (const auto &value : assessment.value("points").toArray()) {
                const auto result = value.toObject();
                if (result.value("id") != point.value("id"))
                    continue;
                chainFields += field(text("Diagnostic comparison / not certification",
                                          "Diagnostischer Vergleich / keine Zertifizierung"),
                                     result.value("status").toString() + "\n" + result.value("reason").toString());
                const auto metrics = result.value("metrics").toObject();
                chainFields += field("LAE dB(A)", number(metrics.value("laeDb")));
                chainFields += field(text("LEX,8h: measured contribution only dB(A)",
                                         "LEX,8h: nur gemessener Beitrag dB(A)"), number(metrics.value("lex8hDb")));
                for (const auto &ruleValue : result.value("rules").toArray()) {
                    const auto rule = ruleValue.toObject();
                    chainFields += field(text("Rule / metric / limit dB", "Regel / Messwert / Grenze dB"),
                        rule.value("id").toString() + " / " + rule.value("metric").toString() + " / " +
                        number(rule.value("limitDb")));
                    chainFields += field(text("Observed / diagnostic result", "Beobachtet / diagnostisches Ergebnis"),
                        number(rule.value("observedDb")) + " / " + rule.value("status").toString() + " / " +
                        rule.value("referenceStatus").toString() + "\n" + rule.value("reason").toString());
                    chainFields += field(text("Rule revision / source", "Regelrevision / Quelle"),
                        number(rule.value("profileRevision")) + " / " + rule.value("profileSource").toString());
                }
            }
            for (const auto &value : session.value("recordingEvidence").toObject().value("points").toArray()) {
                const auto data = value.toObject();
                if (data.value("id") != point.value("id"))
                    continue;
                for (const auto &entry : {
                        std::pair<const char *, QString>{"sampleRate", text("Actual sample rate (Hz)", "Tatsaechliche Abtastrate (Hz)")},
                        {"pascalsPerFullScale", "Pa / full scale"},
                        {"durationSeconds", text("Recorded sample duration (s), not wall time", "Aufgezeichnete Sampledauer (s), keine Wandzeit")},
                        {"sampleCount", text("Recorded samples", "Aufgezeichnete Samples")},
                        {"missingSamples", text("Missing samples", "Fehlende Samples")},
                        {"invalidSamples", text("Invalid samples", "Ungueltige Samples")},
                        {"clippedSamples", text("Clipped samples", "Uebersteuerte Samples")},
                        {"uncertainIntervals", text("Clock-uncertain intervals", "Zeitunsichere Intervalle")},
                        {"droppedFrames", text("Dropped frames", "Verworfene Frames")},
                        {"rejectedBlocks", text("Rejected input blocks", "Abgewiesene Eingangsbloecke")},
                        {"leqZDb", "Leq dB(Z)"}, {"sampledPeakZDb", text("Sampled peak dB(Z)", "Sample-Peak dB(Z)")},
                        {"shortLeqWindowMinutes", text("Short-term LAeq window (min)", "Kurzzeit-LAeq-Fenster (min)")},
                        {"shortLeqADb", text("Short-term LAeq dB(A)", "Kurzzeit-LAeq dB(A)")},
                        {"chunkCount", text("Verified chunks", "Verifizierte Chunks")},
                        {"lastDigest", text("Verified archive chain SHA-256", "Verifizierte Archivkette SHA-256")}})
                    chainFields += field(entry.second, number(data.value(entry.first)));
                const auto peakWarning = data.value("lcpeakThresholdExceeded");
                chainFields += field(text("C-weighted parabolic peak estimate", "C-bewertete parabolische Peak-Schaetzung"),
                    number(data.value("lcpeakInterpolatedEstimateDb")));
                chainFields += field(text("135 dB(C) interpolated-peak threshold", "135-dB(C)-Interpolations-Peak-Schwelle"),
                    peakWarning.isBool() ?
                        (peakWarning.toBool() ? text("at/above threshold", "ab/ueber Schwelle") :
                                                text("below threshold", "unter Schwelle")) :
                        text("not assessable", "nicht bewertbar"));
                const auto windows = data.value("halfHourLeqA").toArray();
                QString windowTable = "<h3>" + escaped(text("Synchronized half-hour LAeq(A) / informational 99 dB threshold",
                                                           "Synchronisiertes Halb-Stunden-LAeq(A) / Hinweis-Schwelle 99 dB")) +
                    "</h3><p>" + escaped(text("Time zone: ", "Zeitzone: ")) +
                    escaped(data.value("measurementTimeZone").toString()) +
                    "</p><table class=\"measurement-table\"><thead><tr><th>" +
                    escaped(text("Local interval", "Lokales Intervall")) + "</th><th>LAeq dB(A)</th><th>" +
                    escaped(text("Coverage / status", "Abdeckung / Status")) +
                    "</th></tr></thead><tbody>";
                for (const auto &windowValue : windows) {
                    const auto window = windowValue.toObject();
                    QString status = window.value("status").toString();
                    if (status == "at-or-above-threshold")
                        status = text("at/above 99 dB (warning)", "ab/ueber 99 dB (Hinweis)");
                    else if (status == "below-threshold")
                        status = text("below 99 dB", "unter 99 dB");
                    else
                        status = text("incomplete / not assessable", "unvollstaendig / nicht bewertbar");
                    windowTable += "<tr><td>" + escaped(window.value("startLocal").toString()) + " - " +
                        escaped(window.value("endLocal").toString()) + "</td><td>" +
                        escaped(number(window.value("leqADb"))) + "</td><td>" + escaped(status) +
                        "<br>" + escaped(number(window.value("recordedSamples"))) + " / " +
                        escaped(number(window.value("expectedSamples"))) + " " +
                        escaped(text("samples", "Samples")) + "</td></tr>";
                }
                if (windows.isEmpty())
                    windowTable += "<tr><td colspan=\"3\">" +
                        escaped(text("No clock-aligned half-hour interval is available.",
                                     "Kein uhrzeitgebundenes Halb-Stunden-Intervall verfuegbar.")) +
                        "</td></tr>";
                windowTable += "</tbody></table><p class=\"warning\">" +
                    escaped(text("Informational thresholds only; not a DIN/LevelCheck conformity assessment.",
                                 "Nur informative Schwellen; keine DIN-/LevelCheck-Konformitaetsbewertung.")) +
                    "</p>";
                chainFields += windowTable;
                chainFields += "<p>" + escaped(text(
                    "The C-weighted peak estimate uses parabolic interpolation between adjacent filtered samples. "
                    "It is not a validated true peak or a claim of DIN/IEC conformity.",
                    "Die C-bewertete Peak-Schaetzung verwendet parabolische Interpolation zwischen benachbarten gefilterten Samples. "
                    "Sie ist weder ein validierter True-Peak noch eine DIN-/IEC-Konformitaetsbehauptung.")) + "</p>";
                for (const auto &curve : {QString("A"), QString("C")}) {
                    for (const auto &entry : {std::pair<QString, QString>{"leq", "Leq"},
                            {"sampledPeak", curve == "C" ?
                                text("C-weighted sampled peak (not validated LCpeak)",
                                     "C-bewerteter Sample-Peak (kein validierter LCpeak)") :
                                text("Sampled peak", "Sample-Peak")},
                            {"fast", "Fast"}, {"slow", "Slow"},
                            {"fastMaximum", text("Fast maximum", "Fast-Maximum")},
                            {"slowMaximum", text("Slow maximum", "Slow-Maximum")}})
                        chainFields += field(entry.second + " dB(" + curve + ")",
                                             number(data.value(entry.first + curve + "Db")));
                }
                chainFields += field(text("Technical input coverage, not acceptance", "Technische Eingangsabdeckung, keine Akzeptanz"),
                    data.value("inputComplete").toBool() ? text("Complete", "Vollstaendig") : text("Incomplete", "Unvollstaendig"));
            }
        }
        const auto missingDataNotice = recorded ? text(
            "Recording archive chains and closure accounting were checked at import. This snapshot does not contain the original chunks. "
            "Missing pre/post checks stay missing; documented checks are unassessed. "
            "Instrument class, certificates, drift, uncertainty, site corrections, limits and compliance remain unvalidated.",
            "Archivketten und Abschlusszaehler wurden beim Import geprueft. Dieser Snapshot enthaelt keine Original-Chunks. "
            "Fehlende Vor-/Nachpruefungen bleiben fehlend; dokumentierte Pruefungen sind unbewertet. "
            "Geraeteklasse, Zertifikate, Drift, Unsicherheit, Ortskorrekturen, Grenzwerte und Konformitaet bleiben unvalidiert.") : text(
            "Equipment and certificate references are operator declarations, not verified device classes or certificate contents. "
            "Post-check: missing. Measurement recording: unavailable. Uncertainty, site corrections, limits and assessment: unavailable.",
            "Geraete- und Zertifikatsreferenzen sind Bedienerangaben, keine geprueften Geraeteklassen oder Zertifikatsinhalte. "
            "Nachpruefung: fehlt. Messaufzeichnung: nicht verfuegbar. Unsicherheit, Ortskorrekturen, Grenzwerte und Bewertung: nicht verfuegbar.");
        const auto checks = point.value("checks").toArray();
        QString checksHtml;
        for (const auto &checkValue : checks) {
            const auto check = checkValue.toObject();
            const auto observation = check.value("observation").toObject();
            const bool captured = observation.value("kind").toString() == "captured-observation";
            bool superseded = false;
            for (const auto &candidate : checks)
                superseded |= candidate.toObject().value("supersedesId").toString() == check.value("id").toString();
            const auto checkHeading = (observation.value("phase") == QJsonValue("post") ?
                    text("Post-check / unassessed", "Nachpruefung / unbewertet") :
                    text("Pre-check / unassessed", "Vorpruefung / unbewertet")) +
                    (superseded ? text(" / SUPERSEDED", " / ERSETZT") : "");
            QString fields;
            fields += field(text("Evidence type", "Nachweistyp"), captured ?
                          text("Captured Z observation (raw, before source gain/filters)",
                               "Erfasste Z-Beobachtung (roh, vor Quellenverstaerkung/Filtern)") :
                          text("External, manually documented observation", "Externe, manuell dokumentierte Beobachtung"));
            fields += field(text("Check ID", "Pruef-ID"), check.value("id").toString());
            fields += field(text("Recorded UTC", "Dokumentiert UTC"), check.value("recordedUtc").toString());
            fields += field(text("Observed UTC (operator-declared)", "Beobachtet UTC (Bedienerangabe)"),
                          observation.value("observedUtc").toString());
            fields += field(text("Operator", "Bediener"), observation.value("operatorName").toString());
            fields += field(text("Calibrator", "Kalibrator"), observation.value("calibrator").toString());
            fields += field(text("Certificate / protocol reference", "Zertifikat / Protokollreferenz"),
                          observation.value("evidenceReference").toString());
            const auto values = captured ? observation.value("evidence").toObject() : observation;
            const bool levels = !captured || observation.value("levelsAvailable").toBool();
            const bool stability = !captured || observation.value("stabilityAvailable").toBool();
            fields += field(text("Reference (dB)", "Referenz (dB)"), number(values.value("referenceDb")));
            fields += field(text("Reading (dB)", "Ablesung (dB)"),
                          number(levels ? values.value(captured ? "leqDb" : "measuredDb") : QJsonValue()));
            fields += field(text("Deviation (dB)", "Abweichung (dB)"),
                          number(levels ? values.value("deviationDb") : QJsonValue()));
            fields += field(text("Stability range (dB)", "Stabilitaetsbereich (dB)"),
                          number(stability ? values.value(captured ? "stabilityRangeDb" : "stabilityDb") : QJsonValue()));
            fields += field(text("Declared frequency (Hz, not measured)", "Deklarierte Frequenz (Hz, nicht gemessen)"),
                          number(values.value(captured ? "nominalFrequencyHz" : "frequencyHz")));
            fields += field(text("Duration (s)", "Dauer (s)"), number(observation.value("durationSeconds")));
            QString provenanceNotice;
            if (captured) {
                fields += field(text("Technical input coverage (not acceptance)", "Technische Eingangsabdeckung (keine Akzeptanz)"),
                              observation.value("inputComplete").toBool() ? text("Complete", "Vollstaendig") : text("Incomplete", "Unvollstaendig"));
                for (const auto &entry : {std::pair<const char *, QString>{"sampleCount", text("Samples", "Samples")},
                                         {"clippedSampleCount", text("Clipped samples", "Uebersteuerte Samples")},
                                         {"invalidSampleCount", text("Invalid samples", "Ungueltige Samples")},
                                         {"completeWindows", text("Complete one-second windows", "Vollstaendige Einsekundenfenster")},
                                         {"partialWindowSamples", text("Partial-window samples", "Samples im Restfenster")}})
                    fields += field(entry.second, number(values.value(entry.first)));
                fields += field(text("Sample rate (Hz)", "Abtastrate (Hz)"), number(observation.value("sampleRate")));
                fields += field("Pa / full scale", number(observation.value("pascalsPerFullScale")));
                fields += field(text("Captured evidence SHA-256", "Erfasster Nachweis SHA-256"),
                              observation.value("capturedDigest").toString());
                provenanceNotice = text("The JSON snapshot retains all numerical evidence and source/closure digest bindings. "
                                    "Original archive chunks/audio are not included in this bundle.",
                                    "Der JSON-Snapshot enthaelt alle numerischen Nachweise und Quellen-/Abschlusshash-Bindungen. "
                                    "Originalarchiv-Chunks/Audio sind nicht Bestandteil dieses Pakets.");
            } else {
                provenanceNotice = text("No samples were captured by this software for this external declaration; weighting and instrument method are not independently verified.",
                                    "Fuer diese externe Angabe wurden keine Samples durch diese Software erfasst; Gewichtung und Instrumentenmethode sind nicht unabhaengig geprueft.");
            }
            QString correction;
            if (!check.value("supersedesId").toString().isEmpty()) {
                correction += field(text("Corrects check", "Korrigiert Pruefung"), check.value("supersedesId").toString());
                correction += field(text("Correction reason", "Korrekturgrund"), check.value("reason").toString());
            }
            checksHtml += render(templates.value("check"), {{"heading", escaped(checkHeading)},
                {"fields", fields}, {"provenanceNotice", escaped(provenanceNotice)}, {"correction", correction}}, error);
        }
        pointsHtml += render(templates.value("point"), {
            {"heading", escaped(text("Measurement point", "Messpunkt") + ": " + pointSnapshot.value("name").toString())},
            {"chain", chainFields}, {"missingDataNotice", escaped(missingDataNotice)}, {"checks", checksHtml},
            {"preCheckStatus", escaped((point.value("preCheckStatus").toString("missing") == "missing" ?
                text("Pre-check: missing", "Vorpruefung: fehlt") :
                text("Pre-check observations documented / unassessed", "Vorpruefungen dokumentiert / unbewertet")) +
                (recorded ? "\n" + (point.value("postCheckStatus").toString("missing") == "missing" ?
                    text("Post-check: missing", "Nachpruefung: fehlt") :
                    text("Post-check observations documented / unassessed", "Nachpruefungen dokumentiert / unbewertet")) : QString{}))}}, error);
    }
    QString journal;
    for (const auto &value : snapshot.value("journal").toArray()) {
        const auto event = value.toObject();
        journal += field(event.value("utc").toString(), event.value("kind").toString());
        journal += field(text("Original event payload", "Original-Ereignisdaten"),
                      QString::fromUtf8(QJsonDocument(event.value("payload").toObject()).toJson(QJsonDocument::Compact)));
    }
    const auto software = snapshot.value("software").toObject();
    QString softwareFields;
    softwareFields += field(text("Software", "Software"), software.value("name").toString());
    softwareFields += field(text("Application version", "Anwendungsversion"), number(software.value("version")));
    softwareFields += field("Qt", software.value("qtVersion").toString());
    const auto integrityNotice = text(
        "report.pdf and snapshot.json describe the same frozen session evidence. manifest.json binds their exact bytes with SHA-256. "
        "Checksums detect changes only when compared with a trusted copy; they are not a digital signature or tamper-proof certification. "
        "This is not PDF/A, an accessible-PDF certification, a reviewer approval or a complete measurement archive.",
        "report.pdf und snapshot.json beschreiben dieselben eingefrorenen Messungsnachweise. manifest.json bindet ihre exakten Bytes mit SHA-256. "
        "Pruefsummen erkennen Aenderungen nur im Vergleich mit einer vertrauenswuerdigen Kopie; sie sind keine digitale Signatur oder manipulationssichere Zertifizierung. "
        "Dies ist weder PDF/A noch eine Barrierefreiheitszertifizierung, Prueferfreigabe oder ein vollstaendiges Messarchiv.");
    const auto rendered = render(templates.value("preparation"), {
        {"title", escaped(recorded ? text("Recorded measurement evidence", "Nachweis der Messaufzeichnung") :
                                    text("Measurement preparation evidence", "Nachweis der Messvorbereitung"))},
        {"warning", escaped(warning)}, {"metadata", metadata}, {"profile", profileFields},
        {"profileHeading", escaped(text("Rule profile / unvalidated", "Regelprofil / unvalidiert"))},
        {"originalLanguageNotice", escaped(text("Profile names and original declarations below are retained in their original language.",
            "Profilnamen und Originalangaben bleiben nachfolgend in ihrer Ursprungssprache erhalten."))},
        {"points", pointsHtml}, {"journalHeading", escaped(text("Session journal", "Session-Journal"))},
        {"journal", journal}, {"integrityHeading", escaped(text("Export and integrity", "Export und Integritaet"))},
        {"software", softwareFields}, {"integrityNotice", escaped(integrityNotice)}}, error);
    if (!error.isEmpty())
        return false;
    html = rendered;
    return true;
}

bool writePreparationPdf(QIODevice &output, const QJsonObject &snapshot, const QByteArray &snapshotDigest,
                         int &pageCount, QString &error)
{
    pageCount = 0;
    QString html;
    if (!preparationReportHtml(snapshot, snapshotDigest, html, error))
        return false;
    QPdfWriter writer(&output);
    writer.setResolution(96);
    writer.setPageSize(QPageSize(QPageSize::A4));
    writer.setPageMargins(QMarginsF(16, 16, 16, 16), QPageLayout::Millimeter);
    const bool recorded = snapshot.value("measurementDataAvailable").toBool();
    writer.setTitle(snapshot.value("language").toString() == "de" ?
                        (recorded ? "Messaufzeichnung / unvalidiert" : "Messvorbereitung / unvalidiert") :
                        (recorded ? "Recorded measurement / unvalidated" : "Measurement preparation / unvalidated"));
    writer.setCreator("OpenForkMeasure");
    const auto area = writer.pageLayout().paintRectPixels(writer.resolution());
    constexpr int HeaderHeight = 32;
    constexpr int FooterHeight = 45;
    const auto contentHeight = area.height() - HeaderHeight - FooterHeight;
    QTextDocument document;
    document.setDefaultFont(QFont("sans-serif", 10));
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
    const bool german = snapshot.value("language").toString() == "de";
    for (int page = 0; page < pages; ++page) {
        if (page > 0 && !writer.newPage()) {
            painter.end();
            error = QStringLiteral("Cannot write the next PDF page.");
            return false;
        }
        painter.setFont(QFont("sans-serif", 8));
        painter.setPen(QColor("#424242"));
        painter.drawText(QRectF(0, 0, area.width(), HeaderHeight), Qt::AlignLeft | Qt::AlignVCenter,
                         german ? "OpenForkMeasure / ENTWURF / UNVALIDIERT" : "OpenForkMeasure / DRAFT / UNVALIDATED");
        painter.save();
        painter.setClipRect(QRectF(0, HeaderHeight, area.width(), contentHeight));
        painter.translate(0, HeaderHeight - page * contentHeight);
        QAbstractTextDocumentLayout::PaintContext context;
        context.clip = QRectF(0, page * contentHeight, area.width(), contentHeight);
        document.documentLayout()->draw(&painter, context);
        painter.restore();
        painter.drawText(QRectF(0, area.height() - FooterHeight, area.width(), FooterHeight),
                         Qt::AlignLeft | Qt::AlignVCenter,
                         QString("%1 / %2\nSHA-256 %3\n%4 %5 / %6")
                             .arg(snapshot.value("reportId").toString(), snapshot.value("createdUtc").toString(),
                                  QString::fromLatin1(snapshotDigest), german ? "Seite" : "Page")
                             .arg(page + 1).arg(pages));
    }
    if (!painter.end()) {
        error = QStringLiteral("Cannot finalize the PDF painter.");
        return false;
    }
    pageCount = pages;
    return true;
}

} // namespace soundlevel
