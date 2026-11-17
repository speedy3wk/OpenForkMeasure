#include <QtTest>
#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTextDocument>
#include <QUuid>

#include "workspace/workspace.h"
#include "assessment/assessment.h"
#include "report/preparationreport.h"
#include "storage/timeseriesarchive.h"

static void setTemplatesEnabled(bool enabled)
{
    if (enabled) {
        Q_INIT_RESOURCE(templates);
    } else {
        Q_CLEANUP_RESOURCE(templates);
    }
}

namespace {

QVariantMap chain()
{
    return {{"microphone", "Mic <test> & \"serial\""}, {"interface", "Interface / 456"},
            {"calibrator", "Calibrator / 789"}, {"sourceSnapshot", QVariantMap{{"gain", 0}, {"dataChanel", 1}}}};
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

QVariantMap observation()
{
    QTest::qWait(5);
    return {{"operatorName", "Operator {{title}} <b>literal</b>"},
            {"calibrator", chain().value("calibrator")}, {"evidenceReference", "Protocol / first"},
            {"observedUtc", QDateTime::currentDateTimeUtc().addMSecs(-2).toString(Qt::ISODateWithMs)},
            {"referenceDb", 94.0}, {"measuredDb", 94.2}, {"frequencyHz", 1000.0},
            {"durationSeconds", 0.001}, {"stabilityDb", 0.05}};
}

void withDatabase(const QString &path, const std::function<void(QSqlDatabase &)> &action)
{
    const auto connection = QUuid::createUuid().toString();
    {
        auto database = QSqlDatabase::addDatabase("QSQLITE", connection);
        database.setDatabaseName(path);
        QVERIFY2(database.open(), qPrintable(database.lastError().text()));
        action(database);
        database.close();
    }
    QSqlDatabase::removeDatabase(connection);
}

QString prepare(soundlevel::Workspace &workspace)
{
    if (!workspace.initialize() || !workspace.createJob("Job {{points}} <script>literal</script>", "custom"))
        return {};
    const auto job = workspace.jobs().last().toMap().value("id").toString();
    if (!workspace.addPoint(job, "FOH", QUuid::createUuid().toString(), chain()) ||
        !workspace.prepareSession(job, "Individual measurement", "Operator"))
        return {};
    return workspace.sessions().last().toMap().value("id").toString();
}

} // namespace

class PreparationReportTest : public QObject
{
    Q_OBJECT

private slots:
    void occupationalReportExplainsScopeAndLimits_data()
    {
        QTest::addColumn<QString>("language");
        QTest::addColumn<QString>("profileId");
        for (const auto &language : {QString("en"), QString("de")})
            for (const auto &id : {QString("niosh-98-126"), QString("osha-1910-95"), QString("eu-2003-10-ec")})
                QTest::newRow(qPrintable(language + "-" + id)) << language << id;
    }

    void occupationalReportExplainsScopeAndLimits()
    {
        QFETCH(QString, language);
        QFETCH(QString, profileId);
        QJsonObject profile;
        for (const auto &entry : soundlevel::Assessment::profileCatalog())
            if (entry.toObject().value("id") == profileId)
                profile = entry.toObject();
        QVERIFY(!profile.isEmpty());
        const QJsonObject point{{"id", "point"}, {"inputComplete", true}, {"durationSeconds", 28800},
            {"leqADb", 85.0}, {"lcpeakInterpolatedEstimateDb", 120.0},
            {"clippedSamples", "0"}, {"invalidSamples", "0"}, {"missingSamples", "0"},
            {"noiseDosePercent", QJsonObject{{"niosh", 100.0}, {"oshaPel", 0.0}, {"oshaHca", 50.0}}}};
        const auto assessment = soundlevel::Assessment::evaluate(profile, {point});
        const QJsonObject preparedPoint{{"id", "point"}, {"snapshot", QJsonObject{{"name", "Microphone"}}}};
        const QJsonObject session{{"profile", profile}, {"profileAssessment", assessment},
            {"points", QJsonArray{preparedPoint}},
            {"recordingEvidence", QJsonObject{{"points", QJsonArray{point}}}}};
        const QJsonObject snapshot{{"language", language}, {"measurementDataAvailable", true}, {"session", session}};
        QString html, error;
        QVERIFY2(soundlevel::preparationReportHtml(snapshot, {}, html, error), qPrintable(error));
        QVERIFY(html.contains(language == "de" ? "Rechtsstatus" : "Legal status"));
        QVERIFY(html.contains(language == "de" ? "keine personenbezogene Expositionsmessung" : "not a personal exposure measurement"));
        QVERIFY(html.contains(language == "de" ? "nicht aufgezeichnete Schichtrest" : "unrecorded remainder of the shift"));
        if (profileId == "eu-2003-10-ec")
            QVERIFY(html.contains(language == "de" ? "Dämmwirkung" : "hearing-protector attenuation"));
        else {
            QVERIFY(html.contains(language == "de" ? "automatisch bewertet" : "evaluated automatically"));
            QVERIFY(html.contains(language == "de" ? "Integrierte Dosis" : "Integrated dose"));
        }
    }

    void recordedReportOverviewAndTimeline_data()
    {
        QTest::addColumn<QString>("language");
        QTest::newRow("english") << QString("en");
        QTest::newRow("german") << QString("de");
    }

    void recordedReportOverviewAndTimeline()
    {
        QFETCH(QString, language);
        QJsonArray rows;
        for (int i = 0; i < 12; ++i)
            rows.append(QJsonObject{{"startSeconds", i * 10}, {"endSeconds", (i + 1) * 10},
                {"inputClean", i != 5}, {"leqADb", i == 5 ? QJsonValue() : QJsonValue(90 + i % 4)},
                {"leqCDb", 100.0}, {"lcpeakInterpolatedEstimateDb", 120.0}});
        const QJsonObject data{{"id", "point-1"}, {"leqADb", 91.2}, {"leqCDb", 100.0}, {"leqZDb", 101.0},
            {"durationSeconds", 120.0}, {"missingSamples", "0"}, {"clippedSamples", "0"},
            {"invalidSamples", "0"}, {"uncertainIntervals", "0"},
            {"lcpeakInterpolatedEstimateDb", 120.0}, {"sampleRate", 48000}, {"pascalsPerFullScale", 1.0},
            {"inputGainMonitoring", QJsonObject{{"state", "observed"}, {"eventsTruncated", false},
                {"controls", QJsonArray{QJsonObject{{"controlId", "coreaudio-channel-1"},
                    {"state", "observed"}, {"initial", QJsonObject{{"controlType", "coreaudio-input-volume-control"},
                        {"scope", "channel"}, {"value", -5.0}, {"unit", "dB"}}},
                    {"lastKnown", QJsonObject{{"controlType", "coreaudio-input-volume-control"},
                        {"scope", "channel"}, {"value", 2.5}, {"unit", "dB"}}}}}},
                {"events", QJsonArray{QJsonObject{{"kind", "gain-changed"},
                    {"controlId", "coreaudio-channel-1"}, {"detectedUtc", "2026-11-03T10:01:00.000Z"},
                    {"timing", "detection-time"},
                    {"previous", QJsonObject{{"scope", "channel"}, {"value", -5.0}, {"unit", "dB"}}},
                    {"current", QJsonObject{{"scope", "channel"}, {"value", 2.5}, {"unit", "dB"}}}}}}}},
            {"halfHourLeqA", QJsonArray{
                QJsonObject{{"startLocal", "13:00"}, {"endLocal", "13:30"}, {"recordedSamples", "5760000"},
                    {"expectedSamples", "86400000"}, {"complete", false}, {"leqADb", QJsonValue()}},
                QJsonObject{{"startLocal", "13:30"}, {"endLocal", "14:00"}, {"recordedSamples", "86400000"},
                    {"expectedSamples", "86400000"}, {"complete", true}, {"leqADb", "-inf"}}}}};
        const QJsonObject profile{{"name", "Audience test"}, {"kind", "audience"}, {"revision", 3},
            {"source", "Fixture source"}, {"scope", "Audience test scope"}};
        const QJsonObject location{{"measurementLocation", "FOH"}, {"referenceLocationA", "Front row"},
            {"referenceLocationC", "At subwoofer"}, {"correctionADb", 3.5}, {"correctionCDb", -2.0},
            {"method", "transfer"}, {"evidence", "Comparison measurement"}};
        const QJsonObject point{{"id", "point-1"}, {"snapshot", QJsonObject{{"name", "FOH <literal>"},
            {"chain", QJsonObject{{"microphone", "Test mic"}, {"interface", "Test interface"},
                {"calibrator", "Test calibrator"}, {"audienceLocation", location},
                {"sourceSnapshot", QJsonObject{{"secretTestKey", "Not for PDF"}}}}}}}};
        auto secondPoint = point;
        secondPoint["id"] = "point-2";
        const QJsonObject assessment{{"status", "over-limit"}, {"points", QJsonArray{QJsonObject{
            {"id", "point-1"}, {"rules", QJsonArray{QJsonObject{{"metric", "clock30mA"},
                {"observedDb", 100.2}, {"limitDb", 99}, {"unit", "dB(A)"}, {"status", "over-limit"}}}}}}}};
        const QJsonObject snapshot{{"language", language}, {"reportId", "report-test"},
            {"createdUtc", "2026-11-03T12:00:00.000Z"}, {"measurementDataAvailable", true},
            {"job", QJsonObject{{"name", "Event summary"}}},
            {"session", QJsonObject{{"id", "session-test"}, {"name", "Evening show"}, {"operatorName", "Operator"},
                {"profile", profile}, {"points", QJsonArray{point, secondPoint}}, {"profileAssessment", assessment},
                {"recordingEvidence", QJsonObject{{"startedUtc", "2026-11-03T10:00:00.000Z"},
                    {"endedUtc", "2026-11-03T10:02:00.000Z"}, {"points", QJsonArray{data}}}}}},
            {"reportTimelines", QJsonArray{QJsonObject{{"id", "point-1"}, {"available", true},
                {"bucketSeconds", 10}, {"rows", rows}, {"clipping", QJsonArray{QJsonObject{{"startSeconds", 65.0},
                    {"endSeconds", 66.5}, {"clippedSamples", "37"}}}}}}},
            {"journal", QJsonArray{QJsonObject{{"payload", QJsonObject{{"rawPayload", "Not for PDF"}}}}}}};
        QString html, error;
        QVERIFY2(soundlevel::preparationReportHtml(snapshot, "fixture-sha256", html, error), qPrintable(error));
        QVERIFY(html.contains(language == "de" ? "GRENZWERT ÜBERSCHRITTEN" : "LIMIT EXCEEDED"));
        QVERIFY(html.indexOf("Event summary") < html.indexOf("FOH &lt;literal&gt;"));
        QVERIFY(html.indexOf(language == "de" ? "Messübersicht" : "Measurement overview") <
                html.indexOf(language == "de" ? "Kalibrator-Funktionsprüfungen" : "Calibrator checks"));
        QVERIFY(html.contains("data:image/png;base64,"));
        QVERIFY(html.contains(language == "de" ? "Lücken" : "Gaps"));
        QVERIFY(html.contains(language == "de" ? "118,0" : "118.0"));
        QVERIFY(html.contains(language == "de" ? "120,0 / 1.800,0 s" : "120.0 / 1,800.0 s"));
        QVERIFY(html.contains(language == "de" ? "Teilintervall oder unsichere Daten" : "Partial or uncertain interval"));
        QVERIFY(html.contains(language == "de" ? "<td>Vollständig</td>" : "<td>Complete</td>"));
        QVERIFY(html.contains(language == "de" ? "Übersteuerungen" : "Overloads"));
        QVERIFY(html.contains(language == "de" ? "Verstärkung geändert" : "Gain changed"));
        QVERIFY(html.contains("10:01:00 UTC"));
        QVERIFY(html.contains(language == "de" ? "2,50 dB" : "2.50 dB"));
        QVERIFY(html.contains(language == "de" ? "Sofern das Backend Eingangsregler meldet, liest der Worker sie periodisch aus" :
                                                 "where the backend reports input-gain controls, the worker reads them periodically"));
        QVERIFY(html.contains(language == "de" ? "kann bereits vor der ersten Erkennung ihre Gültigkeit verloren haben" :
                                                 "may have ceased to apply already before the first detection"));
        QVERIFY(html.contains(language == "de" ? "Erkennungszeiten markieren keine exakten Samplegrenzen" :
                                                 "Detection times do not mark exact sample boundaries"));
        QVERIFY(html.contains(language == "de" ? "<td>beobachtet</td>" : "<td>observed</td>"));
        QVERIFY(html.contains("1:05"));
        QVERIFY(!html.contains("secretTestKey"));
        QVERIFY(!html.contains("rawPayload"));
        QVERIFY(html.contains("fixture-sha256"));
        QCOMPARE(html.count(language == "de" ? "Prüfungen dokumentieren erfasste" : "Checks document measured"), 1);
        QVERIFY(!html.contains(language == "de" ? "Konformitätszertifikat" : "compliance certificate"));
        QByteArray pdf;
        QBuffer buffer(&pdf);
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        int pages = 0;
        QVERIFY2(soundlevel::writePreparationPdf(buffer, snapshot, "fixture-sha256", pages, error), qPrintable(error));
        QVERIFY(pages >= 3);
        QVERIFY(pages <= 7);
        QVERIFY(pdf.startsWith("%PDF-"));
        const auto output = qEnvironmentVariable("OPENFORKMEASURE_TEST_REPORTS");
        if (!output.isEmpty()) {
            QFile file(QDir(output).filePath("recorded-report-" + language + ".pdf"));
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(pdf), pdf.size());
        }
        const auto withGainMonitoring = [&](const QJsonObject &monitoring) {
            auto changedData = data;
            changedData["inputGainMonitoring"] = monitoring;
            auto session = snapshot.value("session").toObject();
            auto evidence = session.value("recordingEvidence").toObject();
            evidence["points"] = QJsonArray{changedData};
            session["recordingEvidence"] = evidence;
            auto changed = snapshot;
            changed["session"] = session;
            return changed;
        };
        auto preparedMonitoring = data.value("inputGainMonitoring").toObject();
        preparedMonitoring["pollIntervalMs"] = 100;
        preparedMonitoring["events"] = QJsonArray{QJsonObject{{"kind", "prepared-control-changed"},
            {"controlId", "coreaudio-channel-1"}, {"detectedUtc", "2026-11-03T10:00:00.050Z"},
            {"timing", "before-first-observation"},
            {"previous", QJsonObject{{"scope", "channel"}, {"value", -6.0}, {"unit", "dB"}}},
            {"current", QJsonObject{{"scope", "channel"}, {"value", -5.0}, {"unit", "dB"}}}}};
        QVERIFY2(soundlevel::preparationReportHtml(withGainMonitoring(preparedMonitoring), {}, html, error), qPrintable(error));
        QVERIFY(html.contains(language == "de" ? "versucht der Worker, sie alle 100 ms auszulesen" :
                                                 "the worker aims to read them every 100 ms"));
        QVERIFY(html.contains(language == "de" ? "Abfragen können durch den Worker oder das Backend verzögert werden" :
                                                 "Reads can be delayed by the worker or backend"));
        QVERIFY(html.contains(language == "de" ? "möglicherweise für keinen Teil dieser Aufzeichnung" :
                                                 "may not apply to any part of this recording"));
        QVERIFY(!html.contains(language == "de" ? "vor der ersten Erkennung" : "before the first detection"));
        QVERIFY(html.contains(language == "de" ? "Weicht von vorbereiteter Quelle ab" : "Differs from prepared source"));
        QVERIFY(html.contains(language == "de" ? "Unbekannter Zeitpunkt vor erster Abfrage (" :
                                                 "Unknown time before first reading ("));
        // A full event budget without retained events is reported as incomplete observation, not as a detection.
        auto truncatedMonitoring = data.value("inputGainMonitoring").toObject();
        truncatedMonitoring["events"] = QJsonArray{};
        truncatedMonitoring["eventsTruncated"] = true;
        truncatedMonitoring["droppedEvents"] = 3;
        QVERIFY2(soundlevel::preparationReportHtml(withGainMonitoring(truncatedMonitoring), {}, html, error), qPrintable(error));
        QVERIFY(html.contains(language == "de" ? "Die Beobachtung der Eingangsverstärkung war unvollständig" :
                                                 "Input-gain observation was incomplete"));
        QVERIFY(!html.contains(language == "de" ? "Beobachtungslücken wurden erkannt" : "observation gaps were detected"));
        QVERIFY(!html.contains(language == "de" ? "Erkennungszeiten markieren" : "Detection times do not mark"));
        QVERIFY(html.contains(language == "de" ? "Nicht aufgeführte Erkennungen: 3." : "Unlisted detections: 3."));
        // Without a readable control the poll interval describes the method, not readings that took place.
        const QJsonObject unavailableMonitoring{{"schema", 1}, {"state", "unavailable"}, {"pollIntervalMs", 100},
            {"controls", QJsonArray{}}, {"events", QJsonArray{}}, {"eventsTruncated", false}};
        QVERIFY2(soundlevel::preparationReportHtml(withGainMonitoring(unavailableMonitoring), {}, html, error), qPrintable(error));
        QVERIFY(html.contains(language == "de" ? "Überwachungsverfahren: Sofern das Backend Eingangsregler meldet" :
                                                 "Monitoring method: where the backend reports input-gain controls"));
        QVERIFY(html.contains(language == "de" ? "Es war keine lesbare, quellenrelevante Eingangsverstärkung" :
                                                 "No readable source-related input gain was available"));
        QVERIFY(!html.contains(language == "de" ? "Der Worker hat vom Backend gemeldete Regler" : "The worker sampled"));
        QVERIFY(!html.contains(language == "de" ? "Die ursprüngliche Kalibrierung" : "The original calibration"));
        const QJsonObject missingMonitoring{{"state", "unknown"}, {"reason", "monitoring-evidence-missing"}};
        QVERIFY2(soundlevel::preparationReportHtml(withGainMonitoring(missingMonitoring), {}, html, error),
                 qPrintable(error));
        QVERIFY(html.contains(language == "de" ? "Nachweise zur Überwachung der Eingangsverstärkung fehlen" :
                                                 "Input-gain monitoring evidence is missing"));
        QVERIFY(!html.contains(language == "de" ? "Es war keine lesbare, quellenrelevante Eingangsverstärkung" :
                                                  "No readable source-related input gain was available"));
        auto silent = snapshot;
        auto timeline = silent.value("reportTimelines").toArray().first().toObject();
        timeline.insert("rows", QJsonArray{QJsonObject{{"startSeconds", 0}, {"endSeconds", 10},
            {"inputClean", true}, {"leqADb", "-inf"}, {"leqCDb", "-inf"},
            {"lcpeakInterpolatedEstimateDb", "-inf"}}});
        silent.insert("reportTimelines", QJsonArray{timeline});
        QVERIFY2(soundlevel::preparationReportHtml(silent, {}, html, error), qPrintable(error));
        QVERIFY(!html.contains("data:image/png;base64,"));
        QVERIFY(html.contains(language == "de" ? "Keine endlichen Pegel" : "No finite levels to plot"));
        QVERIFY(html.contains("<td>-inf</td>"));
    }

    void missingTemplatesFailExplicitly()
    {
        setTemplatesEnabled(false);
        QString html, error;
        const auto rendered = soundlevel::preparationReportHtml({}, {}, html, error);
        setTemplatesEnabled(true);
        QVERIFY(!rendered);
        QVERIFY(html.isEmpty());
        QVERIFY(error.contains("Cannot load report template"));
    }

    void exportingFrozenEvidence_data()
    {
        QTest::addColumn<QString>("language");
        QTest::newRow("english") << QString("en");
        QTest::newRow("german") << QString("de");
    }

    void exportingFrozenEvidence()
    {
        QFETCH(QString, language);
        QTemporaryDir directory;
        const auto databasePath = directory.filePath("workspace.sqlite");
        soundlevel::Workspace workspace(databasePath);
        const auto sessionId = prepare(workspace);
        QVERIFY(!sessionId.isEmpty());
        const auto point = workspace.sessions().last().toMap().value("points").toList().first().toMap();
        const auto pointId = point.value("id").toString();
        QVERIFY(workspace.recordExternalPreCheck(pointId, observation()));
        const auto originalId = workspace.sessions().last().toMap().value("points").toList().first().toMap()
                                    .value("checks").toList().first().toMap().value("id").toString();
        auto correction = observation();
        correction.insert("supersedesId", originalId);
        correction.insert("reason", "Corrected transcription <not markup>");
        correction.insert("measuredDb", 94.1);
        QVERIFY(workspace.recordExternalPreCheck(pointId, correction));
        // A separate session's journal and operator declarations must not leak into this export.
        const auto jobId = workspace.jobs().last().toMap().value("id").toString();
        QVERIFY(workspace.prepareSession(jobId, "Other session / private", "Other operator"));
        const auto report = workspace.exportPreparationReport(sessionId, QUrl::fromLocalFile(directory.path()), language);
        QVERIFY2(!report.isEmpty(), qPrintable(workspace.lastError()));
        QVERIFY(report.value("pages").toInt() > 1);
        const auto exportedPath = report.value("directory").toUrl().toLocalFile();
        const auto snapshotBytes = readFile(QDir(exportedPath).filePath("snapshot.json"));
        const auto snapshot = QJsonDocument::fromJson(snapshotBytes).object();
        const auto digest = QCryptographicHash::hash(snapshotBytes, QCryptographicHash::Sha256).toHex();
        QCOMPARE(report.value("snapshotSha256").toByteArray(), digest);
        QCOMPARE(snapshot.value("schema").toInt(), 1);
        QCOMPARE(snapshot.value("kind").toString(), "unvalidated-preparation-report");
        QCOMPARE(snapshot.value("language").toString(), language);
        QCOMPARE(snapshot.value("release").toString(), "draft");
        QCOMPARE(snapshot.value("measurementDataAvailable").toBool(), false);
        QCOMPARE(snapshot.value("originalArchivesIncluded").toBool(), false);
        QCOMPARE(snapshot.value("session").toObject().value("id").toString(), sessionId);
        const auto checks = snapshot.value("session").toObject().value("points").toArray().first().toObject().value("checks").toArray();
        QCOMPARE(checks.size(), 2);
        QCOMPARE(checks.first().toObject().value("id").toString(), originalId);
        QCOMPARE(checks.last().toObject().value("supersedesId").toString(), originalId);
        for (const auto &event : snapshot.value("journal").toArray())
            QCOMPARE(event.toObject().value("payload").toObject().value("sessionId").toString(), sessionId);
        QVERIFY(!snapshotBytes.contains("Other session / private"));
        const auto manifest = QJsonDocument::fromJson(readFile(QDir(exportedPath).filePath("manifest.json"))).object();
        QCOMPARE(manifest.value("reportId"), snapshot.value("reportId"));
        QCOMPARE(manifest.value("snapshotSha256").toString().toLatin1(), digest);
        QCOMPARE(manifest.value("pdfPages").toInt(), report.value("pages").toInt());
        QCOMPARE(manifest.value("signed").toBool(), false);
        QCOMPARE(manifest.value("files").toArray().size(), 2);
        for (const auto &value : manifest.value("files").toArray()) {
            const auto entry = value.toObject();
            const auto bytes = readFile(QDir(exportedPath).filePath(entry.value("path").toString()));
            QVERIFY(!bytes.isEmpty());
            QCOMPARE(entry.value("bytes").toString().toLongLong(), bytes.size());
            QCOMPARE(entry.value("sha256").toString().toLatin1(),
                     QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
        }
        const auto pdf = readFile(report.value("pdf").toUrl().toLocalFile());
        QVERIFY(pdf.startsWith("%PDF-"));
        QVERIFY(pdf.contains("%%EOF"));
        QString html, error;
        QVERIFY2(soundlevel::preparationReportHtml(snapshot, digest, html, error), qPrintable(error));
        QVERIFY(html.contains("&lt;script&gt;literal&lt;/script&gt;"));
        QVERIFY(!html.contains("<script>literal</script>"));
        QVERIFY(html.contains("{{points}}")); // A user token is literal, never a second template expansion.
        QVERIFY(html.contains("&lt;b&gt;literal&lt;/b&gt;"));
        QVERIFY(html.contains("Mic &lt;test&gt; &amp; &quot;serial&quot;"));
        QVERIFY(html.contains(language == "de" ? "ERSETZT" : "SUPERSEDED"));
        QVERIFY(html.contains(language == "de" ? "Nachprüfung: fehlt" : "Post-check: missing"));
        QVERIFY(!html.contains("{{metadata}}"));
        QVERIFY(!html.contains("{{fields}}"));
        QTextDocument document;
        document.setHtml(html);
        QVERIFY(document.toPlainText().contains("Operator {{title}} <b>literal</b>"));
        QVERIFY(document.toPlainText().contains(QString::fromLatin1(digest)));
        // Later changes create another report, never rewrite the published snapshot.
        QVERIFY(workspace.recordExternalPreCheck(pointId, observation()));
        const auto second = workspace.exportPreparationReport(sessionId, QUrl::fromLocalFile(directory.path()), language);
        QVERIFY(!second.isEmpty());
        QVERIFY(second.value("reportId") != report.value("reportId"));
        QCOMPARE(readFile(QDir(exportedPath).filePath("snapshot.json")), snapshotBytes);
        QString renderedAgain;
        QVERIFY(soundlevel::preparationReportHtml(snapshot, digest, renderedAgain, error));
        QCOMPARE(renderedAgain, html);
        auto adjustedSnapshot = snapshot;
        auto adjustedSession = adjustedSnapshot.value("session").toObject();
        auto adjustedPoints = adjustedSession.value("points").toArray();
        auto adjustedPoint = adjustedPoints.first().toObject();
        auto adjustedPointSnapshot = adjustedPoint.value("snapshot").toObject();
        auto adjustedChain = adjustedPointSnapshot.value("chain").toObject();
        adjustedChain["acousticCalibration"] = QJsonObject{
            {"pascalsPerFullScale", 2.0},
            {"checkId", "<original-check>"}, {"capturedDigest", QString(64, 'a')}};
        adjustedPointSnapshot["chain"] = adjustedChain;
        adjustedPoint["snapshot"] = adjustedPointSnapshot;
        adjustedPoints[0] = adjustedPoint;
        adjustedSession["points"] = adjustedPoints;
        adjustedSnapshot["session"] = adjustedSession;
        QString adjustedHtml;
        QVERIFY(soundlevel::preparationReportHtml(adjustedSnapshot, {}, adjustedHtml, error));
        QVERIFY(adjustedHtml.contains(language == "de" ? "Expliziter akustischer Gain-Abgleich" :
                                                       "Explicit acoustic gain adjustment"));
        QVERIFY(adjustedHtml.contains(language == "de" ? "Schalldruck bei Vollaussteuerung" : "Pressure at full scale"));
        QVERIFY(!adjustedHtml.contains("&lt;original-check&gt;"));
        QVERIFY(adjustedHtml.contains(QString(64, 'a')));
        // Optional local artefacts for independent PDF text/visual validation.
        const auto evidenceDirectory = qEnvironmentVariable("OPENFORKMEASURE_TEST_REPORTS");
        if (!evidenceDirectory.isEmpty()) {
            const auto prefix = QDir(evidenceDirectory).filePath("preparation-report-" + language);
            QVERIFY(QFile::copy(report.value("pdf").toUrl().toLocalFile(), prefix + ".pdf"));
            QVERIFY(QFile::copy(QDir(exportedPath).filePath("snapshot.json"), prefix + ".json"));
        }
    }

    void capturedChecksPreserveUnavailableValues()
    {
        using namespace soundlevel;
        QTemporaryDir directory;
        Workspace workspace(directory.filePath("workspace.sqlite"));
        const auto sessionId = prepare(workspace);
        QVERIFY(!sessionId.isEmpty());
        const auto point = workspace.sessions().last().toMap().value("points").toList().first().toMap();
        const auto pointId = point.value("id").toString();
        const auto archivePath = directory.filePath("capture");
        const auto observed = QDateTime::currentDateTimeUtc();
        {
            TimeSeriesArchive archive(archivePath, {QUuid(sessionId), QUuid(pointId), 48000, 2.0});
            QVERIFY(archive.open());
            const SourceArchiveStart start{QUuid(point.value("snapshot").toMap().value("sourceId").toString()),
                QJsonObject::fromVariantMap(chain().value("sourceSnapshot").toMap()), 2, 1, FieldCheckConfiguration{}};
            QVERIFY(archive.recordSourceStart(start));
            const float sample = 1.0f;
            FieldCheckAccumulator accumulator(48000, 2.0, *start.fieldCheck);
            accumulator.addSamples(&sample, 1);
            EnergyInterval interval;
            interval.sampleCount = 1;
            interval.sumSquaredFullScale = 1;
            interval.peakFullScale = 1;
            interval.clippedSampleCount = 1;
            QVERIFY(archive.append({interval}));
            SourceArchiveClosure closure;
            closure.sourceId = start.sourceId;
            closure.sourceSnapshot = start.sourceSnapshot;
            closure.channelCount = 2;
            closure.channel = 1;
            closure.observedFrames = 1;
            QVERIFY(archive.finalize(closure));
            QVERIFY(archive.recordFieldCheck(accumulator.result()));
        }
        auto documentation = observation();
        documentation.insert("observedUtc", observed.toString(Qt::ISODateWithMs));
        documentation.insert("confirmedForThisMeasurement", true);
        const auto preview = workspace.inspectCapturedPreCheck(pointId, archivePath);
        QVERIFY(!preview.isEmpty());
        QVERIFY(workspace.recordCapturedPreCheck(pointId, archivePath, preview.value("digest").toString(), documentation));
        const auto exported = workspace.exportPreparationReport(sessionId, QUrl::fromLocalFile(directory.path()), "en");
        QVERIFY2(!exported.isEmpty(), qPrintable(workspace.lastError()));
        const auto snapshot = QJsonDocument::fromJson(readFile(QDir(exported.value("directory").toUrl().toLocalFile())
                                                               .filePath("snapshot.json"))).object();
        const auto retained = snapshot.value("session").toObject().value("points").toArray().first().toObject()
                                  .value("checks").toArray().first().toObject().value("observation").toObject();
        QCOMPARE(retained.value("evidence").toObject().toVariantMap(), preview.value("evidence").toMap());
        QString html, error;
        QVERIFY(preparationReportHtml(snapshot, exported.value("snapshotSha256").toByteArray(), html, error));
        QTextDocument document;
        document.setHtml(html);
        const auto plain = document.toPlainText();
        QVERIFY(plain.contains("Reading dB"));
        QVERIFY(plain.contains("Range dB"));
        QVERIFY(plain.count("unavailable") >= 2);
        QVERIFY(plain.contains("Clipped samples: 1"));
        QVERIFY(plain.contains("Automatic capture"));
        QVERIFY(plain.contains(preview.value("digest").toString()));
    }

    void pointsCanBeEditedAndDeleted()
    {
        QTemporaryDir directory;
        soundlevel::Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());
        QVERIFY(workspace.createJob("Job", "custom"));
        const auto job = workspace.jobs().last().toMap().value("id").toString();
        const auto sourceId = QUuid::createUuid().toString();
        QVERIFY2(workspace.addPoint(job, "FOH", sourceId, chain()), qPrintable(workspace.lastError()));
        const auto point = workspace.jobs().last().toMap().value("points").toList().first().toMap();
        const auto pointId = point.value("id").toString();
        QVERIFY(!pointId.isEmpty());

        // Editing keeps the point identity and replaces name, source and chain.
        const auto newSourceId = QUuid::createUuid().toString();
        auto edited = chain();
        edited["microphone"] = "Other mic";
        QVERIFY2(workspace.updatePoint(job, pointId, "Front row", newSourceId, edited),
                 qPrintable(workspace.lastError()));
        const auto updated = workspace.jobs().last().toMap().value("points").toList().first().toMap();
        QCOMPARE(updated.value("id").toString(), pointId);
        QCOMPARE(updated.value("name").toString(), QString("Front row"));
        QCOMPARE(updated.value("sourceId").toString(),
                 QUuid(newSourceId).toString(QUuid::WithoutBraces));
        QCOMPARE(updated.value("chain").toMap().value("microphone").toString(), QString("Other mic"));

        // An incomplete chain is rejected and leaves the point untouched.
        auto incomplete = chain();
        incomplete["calibrator"] = "  ";
        QVERIFY(!workspace.updatePoint(job, pointId, "Front row", newSourceId, incomplete));
        QVERIFY(!workspace.lastError().isEmpty());
        QCOMPARE(workspace.jobs().last().toMap().value("points").toList().size(), 1);

        // Deleting removes the point from the job.
        QVERIFY2(workspace.deletePoint(job, pointId), qPrintable(workspace.lastError()));
        QVERIFY(workspace.jobs().last().toMap().value("points").toList().isEmpty());
        // Deleting again reports a missing point instead of succeeding silently.
        QVERIFY(!workspace.deletePoint(job, pointId));
    }

    void pointUsedByPreparationCannotBeDeleted()
    {
        QTemporaryDir directory;
        soundlevel::Workspace workspace(directory.filePath("workspace.sqlite"));
        const auto sessionId = prepare(workspace);
        QVERIFY(!sessionId.isEmpty());
        const auto job = workspace.jobs().last().toMap().value("id").toString();
        const auto pointId = workspace.jobs().last().toMap().value("points").toList().first().toMap()
                                 .value("id").toString();
        QVERIFY(!workspace.deletePoint(job, pointId));
        QVERIFY(workspace.lastError().contains("prepared measurement"));
        QCOMPARE(workspace.jobs().last().toMap().value("points").toList().size(), 1);
    }

    void preparationRebindsAPointWhoseSourceWasRecreated()
    {
        QTemporaryDir directory;
        soundlevel::Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());
        QVERIFY(workspace.createJob("Job", "custom"));
        const auto job = workspace.jobs().last().toMap().value("id").toString();
        const auto oldSourceId = QUuid::createUuid().toString();
        auto documented = chain();
        documented["sourceSnapshot"] = QVariantMap{{"gain", 0}, {"dataChanel", 1},
                                                   {"deviceName", "Usb Microphone"}};
        QVERIFY2(workspace.addPoint(job, "FOH", oldSourceId, documented), qPrintable(workspace.lastError()));

        // The analysis source was deleted and created again, so the stored id no
        // longer resolves. The point must stay usable.
        const auto newSourceId = QUuid::createUuid().toString();
        QJsonObject reboundSnapshot{{"gain", 0}, {"dataChanel", 1}, {"deviceName", "Usb Microphone"}};
        workspace.setSourceSnapshotReader(
            [newSourceId](const QString &id, QJsonObject &snapshot, QString &error) {
                if (id != newSourceId) {
                    error = "The configured Measurement source is unavailable.";
                    return false;
                }
                snapshot = QJsonObject{{"gain", 0}, {"dataChanel", 1}, {"deviceName", "Usb Microphone"}};
                return true;
            });
        workspace.setSourceRebindResolver(
            [newSourceId, reboundSnapshot](const QJsonObject &previous, QString &id, QJsonObject &snapshot,
                                           QString &error) {
                if (previous.value("deviceName").toString() != reboundSnapshot.value("deviceName").toString()) {
                    error = "No Measurement source uses the documented device.";
                    return false;
                }
                id = newSourceId;
                snapshot = reboundSnapshot;
                return true;
            });

        QVERIFY2(workspace.prepareSession(job, "Measurement", "Operator"), qPrintable(workspace.lastError()));
        const auto rebound = workspace.jobs().last().toMap().value("points").toList().first().toMap();
        QCOMPARE(rebound.value("sourceId").toString(),
                 QUuid(newSourceId).toString(QUuid::WithoutBraces));
        QCOMPARE(rebound.value("chain").toMap().value("sourceSnapshot").toMap()
                     .value("deviceName").toString(), QString("Usb Microphone"));
    }

    void preparationFailsClearlyWhenNoSourceMatches()
    {
        QTemporaryDir directory;
        soundlevel::Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());
        QVERIFY(workspace.createJob("Job", "custom"));
        const auto job = workspace.jobs().last().toMap().value("id").toString();
        QVERIFY2(workspace.addPoint(job, "FOH", QUuid::createUuid().toString(), chain()),
                 qPrintable(workspace.lastError()));
        workspace.setSourceSnapshotReader(
            [](const QString &, QJsonObject &, QString &error) {
                error = "The configured Measurement source is unavailable.";
                return false;
            });
        workspace.setSourceRebindResolver(
            [](const QJsonObject &, QString &, QJsonObject &, QString &error) {
                error = "No Measurement source uses the documented device.";
                return false;
            });
        QVERIFY(!workspace.prepareSession(job, "Measurement", "Operator"));
        QVERIFY(workspace.lastError().contains("Choose a source for the point"));
    }

    void missingChecksAndCancelledPreparation()
    {
        QTemporaryDir directory;
        soundlevel::Workspace workspace(directory.filePath("workspace.sqlite"));
        const auto sessionId = prepare(workspace);
        QVERIFY(!sessionId.isEmpty());
        QVERIFY(workspace.cancelPreparation(sessionId, "Cancelled <test>"));
        const auto exported = workspace.exportPreparationReport(sessionId, QUrl::fromLocalFile(directory.path()), "en");
        QVERIFY2(!exported.isEmpty(), qPrintable(workspace.lastError()));
        const auto snapshot = QJsonDocument::fromJson(readFile(QDir(exported.value("directory").toUrl().toLocalFile())
                                                               .filePath("snapshot.json"))).object();
        QString html, error;
        QVERIFY(soundlevel::preparationReportHtml(snapshot, exported.value("snapshotSha256").toByteArray(), html, error));
        QVERIFY(html.contains("Pre-check: missing"));
        QVERIFY(html.contains("Cancelled / no recording"));
        QVERIFY(html.contains("Cancelled &lt;test&gt;"));
        QVERIFY(snapshot.value("journal").toArray().size() > 0);
        QVERIFY(!html.contains("Original event payload"));
    }

    void invalidExports_data()
    {
        QTest::addColumn<QString>("scenario");
        for (const auto *name : {"not-ready", "missing-session", "empty-session", "language", "remote",
                                 "relative", "missing-directory", "file", "journal-failure", "damaged-event", "unknown-check"})
            QTest::newRow(name) << QString::fromLatin1(name);
    }

    void invalidExports()
    {
        QFETCH(QString, scenario);
        QTemporaryDir directory;
        QTemporaryDir destination;
        const auto databasePath = directory.filePath("workspace.sqlite");
        soundlevel::Workspace workspace(databasePath);
        auto sessionId = scenario == "not-ready" ? QString("not-ready") : prepare(workspace);
        auto target = QUrl::fromLocalFile(destination.path());
        if (scenario == "missing-session") sessionId = QUuid::createUuid().toString();
        if (scenario == "empty-session") sessionId.clear();
        if (scenario == "remote") target = QUrl("https://example.invalid/export");
        if (scenario == "relative") target = QUrl("relative");
        if (scenario == "missing-directory") target = QUrl::fromLocalFile(directory.filePath("does-not-exist"));
        if (scenario == "file") target = QUrl::fromLocalFile(databasePath);
        if (scenario == "journal-failure" || scenario == "damaged-event" || scenario == "unknown-check") {
            withDatabase(databasePath, [&](QSqlDatabase &database) {
                QSqlQuery query(database);
                if (scenario == "journal-failure")
                    QVERIFY(query.exec("CREATE TRIGGER reject_report BEFORE INSERT ON events "
                                       "WHEN NEW.kind='preparation-report-exported' "
                                       "BEGIN SELECT RAISE(FAIL,'Injected journal failure'); END"));
                if (scenario == "damaged-event")
                    QVERIFY(query.exec("UPDATE events SET payload='broken' WHERE kind='session-prepared'"));
                if (scenario == "unknown-check") {
                    query.prepare("INSERT INTO field_checks VALUES('unknown',?,?,'{\"kind\":\"future-kind\"}',NULL,'')");
                    query.addBindValue(workspace.sessions().last().toMap().value("points").toList().first().toMap().value("id"));
                    query.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
                    QVERIFY(query.exec());
                }
            });
        }
        QVERIFY(workspace.exportPreparationReport(sessionId, target, scenario == "language" ? "fr" : "en").isEmpty());
        QVERIFY(!workspace.lastError().isEmpty());
        QCOMPARE(QDir(destination.path()).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).size(), 0);
    }
};

QTEST_MAIN(PreparationReportTest)
#include "tst_preparationreport.moc"
