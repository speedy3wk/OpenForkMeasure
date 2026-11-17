#include <QtTest>
#include <QJsonDocument>
#include <QJsonArray>
#include <QLockFile>
#include <QDir>
#include <QFile>
#include <QCryptographicHash>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QUuid>
#include <cmath>
#include <limits>
#include <vector>
#include <algorithm>

#include "workspace/workspace.h"
#include "assessment/assessment.h"
#include "audio/capture/eventaudiorecorder.h"
#include "storage/timeseriesarchive.h"

namespace {

QVariantMap chain()
{
    return {{"microphone", "Microphone / serial 123"},
            {"interface", "Interface / serial 456"},
            {"calibrator", "Calibrator / serial 789"},
            {"sourceSnapshot", QVariantMap{{"gain", 0}, {"dataChannel", 1}}}};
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

int countRows(const QString &path, const QString &table)
{
    int count = -1;
    withDatabase(path, [&](QSqlDatabase &database) {
        QSqlQuery query(database);
        QVERIFY(query.exec("SELECT COUNT(*) FROM " + table));
        QVERIFY(query.next());
        count = query.value(0).toInt();
    });
    return count;
}

QVariantMap preCheck()
{
    QTest::qWait(2);
    return {{"operatorName", "Test operator"}, {"calibrator", chain().value("calibrator")},
            {"evidenceReference", "External instrument protocol / test record"},
            {"observedUtc", QDateTime::currentDateTimeUtc().addMSecs(-1).toString(Qt::ISODateWithMs)},
            {"referenceDb", 94.0}, {"measuredDb", 94.2}, {"frequencyHz", 1000.0},
            {"durationSeconds", 0.001}, {"stabilityDb", 0.05}};
}

QString addPreparedSession(soundlevel::Workspace &workspace, const QVariantList &rules = {},
                           const QVariantMap &pointChain = chain())
{
    if (!workspace.createJob("Session job", "custom", rules, rules.isEmpty() ? QString() : QString("Test limits")))
        return {};
    const auto jobId = workspace.jobs().last().toMap().value("id").toString();
    if (!workspace.addPoint(jobId, "Point", QUuid::createUuid().toString(), pointChain) ||
        !workspace.prepareSession(jobId, "Measurement", "Test operator"))
        return {};
    return workspace.sessions().last().toMap().value("id").toString();
}

// Mirrors the source snapshot's hardwareInputGainSnapshot schema for one dedicated control of `channel`.
QJsonObject preparedInputGain(bool available, int channel = 0)
{
    const QJsonObject control{{"controlId", QString("input-volume-db:channel:%1").arg(channel + 1)},
        {"controlType", "test-input-control"}, {"shared", false}, {"channel", channel}, {"settable", false},
        {"observable", true}, {"minimumDb", -10.0}, {"maximumDb", 10.0}, {"valueDb", -5.0}};
    auto snapshot = available ? control : QJsonObject{{"controlId", ""}, {"channel", -1}, {"settable", false},
                                                      {"observable", false}};
    snapshot["available"] = available;
    snapshot["deviceKey"] = "existing";
    snapshot["controls"] = available ? QJsonArray{control} : QJsonArray{};
    return snapshot;
}

// Mirrors the production adjuster: only a verified, observable control becomes the calibration state.
void adjustFakeInputGainCalibration(QJsonObject &source, bool verified, const QJsonObject &restoreCalibration)
{
    const auto inputGain = source.value("hardwareInputGainSnapshot").toObject();
    if (verified) {
        if (inputGain.value("available").toBool() && inputGain.value("observable").toBool())
            source["hardwareInputGainCalibrationSnapshot"] = inputGain;
    } else if (source.contains("hardwareInputGainCalibrationSnapshot")) {
        source["hardwareInputGainCalibrationSnapshot"] = restoreCalibration;
    }
}

// Worker point evidence for calibration manifests; scenarios starting with "gain-" are rejected.
QJsonArray calibrationGainPoints(const QString &pointId, const QString &scenario, int channel = 0)
{
    if (scenario == "gain-evidence-missing")
        return {};
    const QJsonObject control{{"controlId", QString("input-volume-db:channel:%1").arg(channel + 1)},
        {"controlType", "test-input-control"}, {"scope", "channel"}, {"channel", channel + 1}, {"unit", "dB"},
        {"value", -5.0}, {"minimum", -10.0}, {"maximum", 10.0}};
    const QJsonObject sharedControl{{"controlId", "input-volume-db:device"}, {"controlType", "test-input-control"},
        {"scope", "device"}, {"channel", QJsonValue(QJsonValue::Null)}, {"unit", "dB"}, {"value", 0.0},
        {"minimum", -10.0}, {"maximum", 10.0}};
    auto initial = control;
    auto lastKnown = control;
    const auto detected = QDateTime::currentDateTimeUtc().addSecs(-7).toString(Qt::ISODateWithMs);
    QJsonArray events;
    if (scenario == "gain-changed") {
        lastKnown["value"] = 2.5;
        events.append(QJsonObject{{"controlId", control.value("controlId")}, {"kind", "gain-changed"},
            {"detectedUtc", detected}, {"timing", "detection-time"}, {"previous", control}, {"current", lastKnown}});
    } else if (scenario == "gain-initial-value-mismatch") {
        // Damaged evidence: no event, yet the first reading differs from the prepared value.
        initial["value"] = -4.0;
        lastKnown["value"] = -4.0;
    } else if (scenario == "gain-initial-control-mismatch") {
        initial["minimum"] = -20.0;
    }
    QJsonArray controls{QJsonObject{{"controlId", control.value("controlId")}, {"state", "observed"},
        {"prepared", control}, {"initial", initial}, {"lastKnown", lastKnown}}};
    QJsonObject monitoring{{"schema", 1}, {"method", "periodic-read"}, {"pollIntervalMs", 100},
        {"state", "observed"}, {"eventLimit", 256}, {"eventsTruncated", false}, {"droppedEvents", 0},
        {"lastObservedUtc", detected}};
    if (scenario == "gain-expected-control-missing") {
        controls = QJsonArray{QJsonObject{{"controlId", sharedControl.value("controlId")}, {"state", "observed"},
            {"initial", sharedControl}, {"lastKnown", sharedControl}}};
    } else if (scenario == "gain-gap") {
        monitoring["state"] = "partial";
        controls.append(QJsonObject{{"controlId", sharedControl.value("controlId")}, {"state", "unavailable"},
            {"initial", sharedControl}, {"lastKnown", sharedControl}});
        events.append(QJsonObject{{"controlId", sharedControl.value("controlId")}, {"kind", "observation-lost"},
            {"detectedUtc", detected}, {"timing", "detection-time"}, {"previous", sharedControl},
            {"current", QJsonValue(QJsonValue::Null)}});
    } else if (scenario == "gain-truncated") {
        // A truncated observation is incomplete even when no event was retained.
        monitoring["eventsTruncated"] = true;
    } else if (scenario == "no-gain-control" || scenario == "gain-unavailable-prepared-control") {
        monitoring["state"] = "unavailable";
        controls = QJsonArray{};
        if (scenario != "no-gain-control")
            monitoring["reason"] = "The worker has no input-gain reader for this audio backend.";
    }
    monitoring["controls"] = controls;
    monitoring["events"] = events;
    return {QJsonObject{{"id", pointId}, {"inputGainMonitoring", monitoring}}};
}

} // namespace

class SoundLevelWorkspaceTest : public QObject
{
    Q_OBJECT

private slots:
    void sourceCalibrationWithoutPreparation_data()
    {
        QTest::addColumn<QString>("scenario");
        QTest::addColumn<double>("referenceDb");
        QTest::newRow("94-dB") << QString("valid") << 94.0;
        QTest::newRow("114-dB") << QString("valid") << 114.0;
        for (const auto *name : {"confirmation", "changed-source", "changed-input", "blocked",
                                "digest", "clipped", "unstable", "short", "request-changed", "no-gain-control",
                                "keep-near-zero", "keep-deviation", "unobservable-control",
                                "gain-changed", "gain-gap", "gain-truncated",
                                "gain-unavailable-prepared-control", "gain-evidence-missing",
                                "gain-initial-value-mismatch", "gain-initial-control-mismatch",
                                "gain-expected-control-missing", "gain-device-mismatch"})
            QTest::newRow(name) << QString(name) << 94.0;
    }

    void sourceCalibrationWithoutPreparation()
    {
        using namespace soundlevel;
        QFETCH(QString, scenario);
        QFETCH(double, referenceDb);
        QTemporaryDir directory;
        Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());
        const auto sourceId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        // Gain at which the synthetic 0.0025 FS tone reads exactly the reference level.
        const auto referenceGain = referenceDb - 20 * std::log10(0.0025 *
            math::Calibration::pressureScaleFromGainDb(0) / math::Calibration::referencePressurePa);
        const bool keep = scenario.startsWith("keep-");
        const double keptDeviation = scenario == "keep-near-zero" ? 0.05 : scenario == "keep-deviation" ? 0.2 : 0.0;
        // An earlier verified input-gain calibration must survive a calibration without an observable control.
        QJsonObject source{{"gain", keep ? referenceGain + keptDeviation : 0.0}, {"offset", -3}, {"levelResponse", 0},
            {"hardwareInputGainSnapshot", preparedInputGain(scenario != "no-gain-control")},
            {"hardwareInputGainCalibrationSnapshot", scenario == "no-gain-control" ? preparedInputGain(true) :
                                                                                  QJsonObject{}}};
        if (scenario == "gain-device-mismatch") {
            auto inputGain = source.value("hardwareInputGainSnapshot").toObject();
            inputGain["deviceKey"] = "different-device";
            source["hardwareInputGainSnapshot"] = inputGain;
        } else if (scenario == "unobservable-control") {
            auto inputGain = source.value("hardwareInputGainSnapshot").toObject();
            inputGain["observable"] = false;
            auto controls = inputGain.value("controls").toArray();
            auto control = controls.first().toObject();
            control["observable"] = false;
            controls[0] = control;
            inputGain["controls"] = controls;
            source["hardwareInputGainSnapshot"] = inputGain;
            source["hardwareInputGainCalibrationSnapshot"] = preparedInputGain(true);
        }
        const auto original = source;
        const bool accepted = scenario == "valid" || scenario == "no-gain-control" ||
            scenario == "keep-near-zero" || scenario == "unobservable-control";
        int rate = 8000, adjustments = 0;
        bool blocked = false;
        workspace.setSourceSnapshotReader([&](const QString &, QJsonObject &snapshot, QString &) {
            snapshot = source;
            return true;
        });
        workspace.setCalibrationSourceResolver([&](const QString &, const QJsonObject &expected,
                                                    QJsonObject &binding, QString &error) {
            if (source != expected) {
                error = "Source changed";
                return false;
            }
            binding = {{"device", "existing"}, {"channel", 0}, {"channels", 1}, {"sampleRate", rate}};
            return true;
        });
        workspace.setSourceActivityGuard([&](const QString &, QString &error) {
            error = blocked ? "Source in use" : QString();
            return !blocked;
        });
        workspace.setAcousticGainAdjuster([&](const QString &, const QJsonObject &expected, double gain, bool verified,
                                              const QJsonObject &restoreCalibration, QJsonObject &updated,
                                              QString &error) {
            if (source != expected) {
                error = "Source changed";
                return false;
            }
            ++adjustments;
            source["gain"] = gain;
            adjustFakeInputGainCalibration(source, verified, restoreCalibration);
            updated = source;
            return true;
        });
        const auto request = workspace.prepareSourceAcousticCheck(sourceId, referenceDb, 1000, 5);
        QVERIFY2(!request.isEmpty(), qPrintable(workspace.lastError()));
        QVERIFY(workspace.jobs().isEmpty());
        QVERIFY(workspace.sessions().isEmpty());
        const auto captureId = request.value("sessionId").toString();
        const auto root = directory.filePath("worker/recordings/" + captureId);
        const auto path = QDir(root).filePath(sourceId);
        const auto spec = request.value("points").toList().first().toMap();
        const auto scale = spec.value("pascalsPerFullScale").toDouble();
        {
            TimeSeriesArchive archive(path, {QUuid(captureId), QUuid(sourceId), 8000, scale});
            QVERIFY(archive.open());
            const FieldCheckConfiguration configuration{FieldCheckConfiguration::Phase::Pre, referenceDb, 1000};
            const SourceArchiveStart start{QUuid(sourceId), original, 1, 0, configuration};
            QVERIFY(archive.recordSourceStart(start));
            std::vector<float> samples(scenario == "short" ? 24000 : 40000,
                                       scenario == "clipped" ? 1.0f : 0.0025f);
            if (scenario == "unstable")
                std::fill(samples.begin() + 16000, samples.end(), 0.005f);
            FieldCheckAccumulator accumulator(8000, scale, configuration);
            accumulator.addSamples(samples.data(), samples.size());
            const auto energy = accumulator.result().energy;
            EnergyInterval interval;
            interval.sampleCount = energy.sampleCount;
            interval.sumSquaredFullScale = energy.sumSquaredFullScale;
            interval.peakFullScale = energy.peakFullScale;
            interval.clippedSampleCount = energy.clippedSampleCount;
            QVERIFY(archive.append({interval}));
            QVERIFY(archive.finalize({QUuid(sourceId), original, 1, 0,
                SourceArchiveClosure::Reason::Stopped, quint64(samples.size()), 0, 0, false}));
            QVERIFY(archive.recordFieldCheck(accumulator.result()));
        }
        auto capturedRequest = QJsonObject::fromVariantMap(request);
        if (scenario == "request-changed")
            capturedRequest["operatorName"] = "Changed";
        const auto began = QDateTime::currentDateTimeUtc().addSecs(-10);
        QFile manifest(QDir(root).filePath("session.json"));
        QVERIFY(manifest.open(QIODevice::WriteOnly));
        QVERIFY(manifest.write(QJsonDocument(QJsonObject{{"schema", 1}, {"kind", "unvalidated-recording"},
            {"sessionId", captureId}, {"request", capturedRequest}, {"state", "stopped"},
            {"startedUtc", began.toString(Qt::ISODateWithMs)},
            {"updatedUtc", began.addSecs(5).toString(Qt::ISODateWithMs)},
            {"points", calibrationGainPoints(sourceId, scenario)}}).toJson()) > 0);
        manifest.close();
        const auto preview = workspace.inspectSourceAcousticCheck(sourceId, captureId);
        if (scenario.startsWith("gain-")) {
            QVERIFY(preview.isEmpty());
            QVERIFY2(workspace.lastError().contains("gain"), qPrintable(workspace.lastError()));
            QVERIFY(!workspace.applySourceAcousticGain(sourceId, captureId, "unavailable", true));
            QCOMPARE(adjustments, 0);
            QCOMPARE(source, original);
            return;
        }
        if (scenario == "short" || scenario == "request-changed") {
            QVERIFY(preview.isEmpty());
            QVERIFY(!workspace.lastError().isEmpty());
            QCOMPARE(adjustments, 0);
            return;
        }
        QVERIFY2(preview.contains("digest"), qPrintable(workspace.lastError()));
        // Analysis has no profile: the preview reports only the corrected clip level.
        const auto range = preview.value("measurementRange").toMap();
        if (scenario == "clipped") {
            QVERIFY(range.isEmpty());
            QVERIFY(preview.value("evidence").toMap().value("clippedSampleCount").toString() != "0");
        } else if (scenario != "unstable") {
            QVERIFY(std::abs(range.value("clipLevelDb").toDouble() - (referenceDb - 20 * std::log10(double(0.0025f)))) < 1e-9);
            QCOMPARE(range.value("sufficient").toBool(), true);
        }
        if (scenario == "changed-source")
            source["gain"] = 1;
        if (scenario == "changed-input")
            rate = 16000;
        blocked = scenario == "blocked";
        const auto before = source;
        const auto digest = scenario == "digest" ? QString("changed") : preview.value("digest").toString();
        const bool applied = workspace.applySourceAcousticGain(sourceId, captureId, digest, scenario != "confirmation",
                                                               keep);
        QCOMPARE(applied, accepted);
        if (applied) {
            QCOMPARE(adjustments, 1);
            if (keep) {
                // Keeping a near-zero deviation revalidates the input gain without rounding the software gain.
                QCOMPARE(source.value("gain"), original.value("gain"));
            } else {
                QVERIFY(std::abs(source.value("gain").toDouble() -
                    (referenceDb - 20 * std::log10(0.0025 * scale / 20e-6))) < 0.001);
            }
            QCOMPARE(source.value("offset"), original.value("offset"));
            QCOMPARE(source.value("levelResponse"), original.value("levelResponse"));
            QCOMPARE(source.value("hardwareInputGainSnapshot"), original.value("hardwareInputGainSnapshot"));
            const bool keepPrevious = scenario == "no-gain-control" || scenario == "unobservable-control";
            QCOMPARE(source.value("hardwareInputGainCalibrationSnapshot"), keepPrevious ?
                original.value("hardwareInputGainCalibrationSnapshot") : original.value("hardwareInputGainSnapshot"));
            QVERIFY(!workspace.applySourceAcousticGain(sourceId, captureId, digest, true));
            QCOMPARE(adjustments, 1);
            const auto recheck = workspace.prepareSourceAcousticCheck(sourceId, referenceDb, 1000, 5);
            QVERIFY2(!recheck.isEmpty(), qPrintable(workspace.lastError()));
            QVERIFY(recheck.value("sessionId") != request.value("sessionId"));
            const auto recheckScale = recheck.value("points").toList().first().toMap().value("pascalsPerFullScale").toDouble();
            QVERIFY(std::abs(20 * std::log10(0.0025 * recheckScale / 20e-6) - referenceDb - keptDeviation) < 0.001);
        } else {
            QVERIFY(!workspace.lastError().isEmpty());
            if (scenario == "keep-deviation")
                QVERIFY2(workspace.lastError().contains("deviation"), qPrintable(workspace.lastError()));
            QCOMPARE(adjustments, 0);
            QCOMPARE(source, before);
        }
        QVERIFY(workspace.jobs().isEmpty());
        QVERIFY(workspace.sessions().isEmpty());
    }

    void defaultJobIsNeutralAndNotRecreatedAfterDeletion()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        QString id;
        {
            soundlevel::Workspace workspace(path);
            QVERIFY(workspace.initialize());
            QVERIFY(workspace.ensureDefaultJob());
            QCOMPARE(workspace.jobs().size(), 1);
            const auto job = workspace.jobs().first().toMap();
            id = job.value("id").toString();
            QCOMPARE(job.value("name").toString(), QString("General"));
            QVERIFY(job.value("points").toList().isEmpty());
            const auto profile = job.value("profile").toMap();
            QCOMPARE(profile.value("name").toString(), QString("Free measurement"));
            QVERIFY(profile.value("assessmentRules").toList().isEmpty());
            const auto assessment = soundlevel::Assessment::evaluate(
                QJsonObject::fromVariantMap(profile), {QJsonObject{{"id", "point"}}});
            QCOMPARE(assessment.value("status").toString(), QString("not-assessable"));
            QVERIFY(workspace.ensureDefaultJob());
            QCOMPARE(workspace.jobs().size(), 1);
            QCOMPARE(countRows(path, "events"), 1);
        }
        {
            soundlevel::Workspace workspace(path);
            QVERIFY(workspace.initialize());
            QVERIFY(workspace.ensureDefaultJob());
            QCOMPARE(workspace.jobs().first().toMap().value("id").toString(), id);
            QVERIFY(workspace.deleteJob(id));
            QVERIFY(workspace.jobs().isEmpty());
            QVERIFY(workspace.ensureDefaultJob());
            QVERIFY(workspace.jobs().isEmpty());
        }
        soundlevel::Workspace reopened(path);
        QVERIFY(reopened.initialize());
        QVERIFY(reopened.ensureDefaultJob());
        QVERIFY(reopened.jobs().isEmpty());
    }

    void defaultJobAndRenameAreJournaledAtomically()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        soundlevel::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        withDatabase(path, [](QSqlDatabase &database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("CREATE TRIGGER reject_event BEFORE INSERT ON events "
                               "BEGIN SELECT RAISE(FAIL,'journal test failure'); END"));
        });
        QVERIFY(!workspace.ensureDefaultJob());
        QCOMPARE(countRows(path, "jobs"), 0);
        withDatabase(path, [](QSqlDatabase &database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("DROP TRIGGER reject_event"));
        });
        QVERIFY(workspace.ensureDefaultJob());
        const auto id = workspace.jobs().first().toMap().value("id").toString();
        QVERIFY(workspace.addPoint(id, "FOH", QUuid::createUuid().toString(), chain()));
        QVERIFY(workspace.prepareSession(id, "Measurement", "Operator"));
        const auto session = workspace.sessions().first().toMap();
        QVERIFY(workspace.renameJob(id, "  Festival  "));
        QCOMPARE(workspace.jobs().first().toMap().value("name").toString(), QString("Festival"));
        QCOMPARE(workspace.sessions().first().toMap().value("profile"), session.value("profile"));
        QCOMPARE(workspace.sessions().first().toMap().value("points"), session.value("points"));
        QVERIFY(!workspace.renameJob(id, " "));
        QVERIFY(!workspace.renameJob(id, QString(201, 'x')));
        withDatabase(path, [](QSqlDatabase &database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("CREATE TRIGGER reject_rename BEFORE INSERT ON events "
                               "WHEN NEW.kind='job-renamed' BEGIN SELECT RAISE(FAIL,'blocked'); END"));
        });
        QVERIFY(!workspace.renameJob(id, "Not persisted"));
        QCOMPARE(workspace.jobs().first().toMap().value("name").toString(), QString("Festival"));
        QVERIFY(workspace.reload());
        QCOMPARE(workspace.jobs().first().toMap().value("name").toString(), QString("Festival"));
    }

    void guidedCalibrationDocumentation_data()
    {
        QTest::addColumn<QString>("scenario");
        for (const auto *name : {"valid", "one-sample-over", "request-changed", "clock-invalid",
                                 "stopped-early", "one-sample-short", "no-gain-control", "gain-changed",
                                 "gain-gap", "gain-truncated", "gain-unavailable-prepared-control",
                                 "gain-evidence-missing", "gain-initial-value-mismatch",
                                 "gain-initial-control-mismatch", "gain-expected-control-missing"})
            QTest::newRow(name) << QString::fromLatin1(name);
    }

    void guidedCalibrationDocumentation()
    {
        using namespace soundlevel;
        QFETCH(QString, scenario);
        QTemporaryDir directory;
        const auto databasePath = directory.filePath("workspace.sqlite");
        Workspace workspace(databasePath);
        QVERIFY(workspace.initialize());
        // The prepared control belongs to the bound input channel.
        constexpr int channel = 1;
        auto pointChain = chain();
        auto sourceSnapshot = pointChain.value("sourceSnapshot").toMap();
        sourceSnapshot["hardwareInputGainSnapshot"] = preparedInputGain(scenario != "no-gain-control", channel).toVariantMap();
        sourceSnapshot["hardwareInputGainCalibrationSnapshot"] = QVariantMap{};
        pointChain["sourceSnapshot"] = sourceSnapshot;
        const auto sessionId = addPreparedSession(workspace, {}, pointChain);
        withDatabase(databasePath, [&](QSqlDatabase &db) {
            QSqlQuery query(db);
            query.prepare("UPDATE sessions SET created_utc=? WHERE id=?");
            query.addBindValue(QDateTime::currentDateTimeUtc().addSecs(-30).toString(Qt::ISODateWithMs));
            query.addBindValue(sessionId);
            QVERIFY(query.exec());
        });
        QVERIFY(workspace.reload());
        const auto pointId = workspace.sessions().first().toMap().value("points").toList().first().toMap().value("id").toString();
        workspace.setRecordingSourceResolver([&](const QString &, const QJsonObject &, QJsonObject &binding, QString &) {
            binding = {{"device", "existing"}, {"channel", channel}, {"channels", 2}, {"sampleRate", 8000}};
            return true;
        });
        const auto request = workspace.prepareAcousticCheck(pointId, "pre", 94, 1000, 5);
        QVERIFY2(!request.isEmpty(), qPrintable(workspace.lastError()));
        const auto captureId = request.value("sessionId").toString();
        const auto root = directory.filePath("worker/recordings/" + captureId);
        const auto path = QDir(root).filePath(pointId);
        const auto spec = QJsonObject::fromVariantMap(request.value("points").toList().first().toMap());
        const auto scale = spec.value("pascalsPerFullScale").toDouble();
        const auto began = QDateTime::currentDateTimeUtc().addSecs(-10);
        {
            TimeSeriesArchive archive(path, {QUuid(sessionId), QUuid(pointId), 8000, scale});
            QVERIFY(archive.open());
            const FieldCheckConfiguration configuration{FieldCheckConfiguration::Phase::Pre, 94, 1000};
            SourceArchiveStart start{QUuid(spec.value("sourceId").toString()), spec.value("sourceSnapshot").toObject(),
                                     2, channel, configuration};
            QVERIFY(archive.recordSourceStart(start));
            const auto sampleCount = scenario == "stopped-early" ? 24000 :
                                     scenario == "one-sample-short" ? 39999 :
                                     scenario == "one-sample-over" ? 40001 : 40000;
            const std::vector<float> samples(sampleCount, 0.005f);
            EnergyAccumulator energy(8000, scale);
            energy.addSamples(samples.data(), samples.size());
            EnergyInterval interval;
            interval.sampleCount = samples.size();
            interval.sumSquaredFullScale = energy.result().sumSquaredFullScale;
            interval.peakFullScale = energy.result().peakFullScale;
            interval.utcStartMs = began.toMSecsSinceEpoch();
            QVERIFY(archive.append({interval}));
            FieldCheckAccumulator check(8000, scale, configuration);
            check.addSamples(samples.data(), samples.size());
            QVERIFY(archive.finalize({start.sourceId, start.sourceSnapshot, 2, channel,
                SourceArchiveClosure::Reason::Stopped, quint64(sampleCount), 0, 0, false}));
            QVERIFY(archive.recordFieldCheck(check.result()));
        }
        auto capturedRequest = QJsonObject::fromVariantMap(request);
        if (scenario == "request-changed")
            capturedRequest["operatorName"] = "someone else";
        QFile manifest(QDir(root).filePath("session.json"));
        QVERIFY(manifest.open(QIODevice::WriteOnly));
        const QJsonObject status{{"schema", 1}, {"kind", "unvalidated-recording"},
            {"sessionId", captureId}, {"request", capturedRequest}, {"state", "stopped"},
            {"startedUtc", scenario == "clock-invalid" ? "not-a-clock" : began.toString(Qt::ISODateWithMs)},
            {"updatedUtc", began.addSecs(5).toString(Qt::ISODateWithMs)},
            {"points", calibrationGainPoints(pointId, scenario, channel)}};
        QVERIFY(manifest.write(QJsonDocument(status).toJson()) > 0);
        manifest.close();
        const auto preview = workspace.inspectCapturedPreCheck(pointId, path);
        QVERIFY2(preview.contains("digest"), qPrintable(workspace.lastError()));
        if (scenario == "stopped-early" || scenario == "one-sample-short") {
            QVERIFY(preview.value("inputComplete").toBool());
            QVERIFY(preview.value("stabilityAvailable").toBool());
            QVERIFY(preview.value("durationSeconds").toDouble() < 5);
        }
        const auto guidedPreview = workspace.inspectGuidedCheck(pointId, path, false);
        const bool valid = scenario == "valid" || scenario == "one-sample-over" || scenario == "no-gain-control";
        QCOMPARE(!guidedPreview.isEmpty(), valid);
        if (valid)
            QCOMPARE(guidedPreview.value("digest"), preview.value("digest"));
        else if (scenario == "stopped-early" || scenario == "one-sample-short")
            QVERIFY(workspace.lastError().contains("selected duration"));
        const auto saved = workspace.recordGuidedCheck(pointId, path, preview.value("digest").toString(), false);
        QCOMPARE(saved, valid);
        if (saved) {
            const auto documentedCheck = workspace.sessions().first().toMap().value("points").toList().first().toMap()
                .value("checks").toList().first().toMap();
            const auto documented = documentedCheck.value("observation").toMap();
            QCOMPARE(documented.value("observedUtc").toString(), began.toString(Qt::ISODateWithMs));
            QCOMPARE(documented.value("timeProvenance").toString(), "worker-system-clock-not-independent-clock-validation");
            QCOMPARE(documented.value("operatorName").toString(), "Test operator");
            QCOMPARE(documented.value("calibrator").toString(), chain().value("calibrator").toString());
            if (scenario == "valid") {
                auto currentSource = spec.value("sourceSnapshot").toObject();
                const auto preparedSource = currentSource;
                int adjustments = 0;
                workspace.setAcousticGainAdjuster([&](const QString &, const QJsonObject &expected, double gain,
                                                      bool verified, const QJsonObject &restoreCalibration,
                                                      QJsonObject &updated, QString &error) {
                    if (currentSource != expected) {
                        error = "Source changed";
                        return false;
                    }
                    ++adjustments;
                    currentSource["gain"] = gain;
                    adjustFakeInputGainCalibration(currentSource, verified, restoreCalibration);
                    updated = currentSource;
                    return true;
                });
                const auto checkId = documentedCheck.value("id").toString();
                withDatabase(databasePath, [&](QSqlDatabase &db) {
                    QVERIFY(QSqlQuery(db).exec(
                        "CREATE TRIGGER reject_gain_event BEFORE INSERT ON events "
                        "WHEN NEW.kind='acoustic-gain-adjusted' BEGIN SELECT RAISE(FAIL,'Injected gain audit failure'); END"));
                });
                // A failed audit rolls back the verified gain together with its input-gain calibration state.
                QVERIFY(workspace.applyCapturedGain(pointId, checkId, true).isEmpty());
                QCOMPARE(adjustments, 2);
                QCOMPARE(currentSource, preparedSource);
                withDatabase(databasePath, [&](QSqlDatabase &db) {
                    QVERIFY(QSqlQuery(db).exec("DROP TRIGGER reject_gain_event"));
                });
                const auto adjusted = workspace.applyCapturedGain(pointId, checkId, true);
                QVERIFY2(!adjusted.isEmpty(), qPrintable(workspace.lastError()));
                QCOMPARE(adjustments, 3);
                QVERIFY(currentSource.value("gain") != preparedSource.value("gain"));
                QCOMPARE(currentSource.value("hardwareInputGainCalibrationSnapshot"),
                         QJsonValue(preparedInputGain(true, channel)));
                QCOMPARE(QJsonObject::fromVariantMap(adjusted.value("points").toList().first().toMap()
                             .value("snapshot").toMap().value("chain").toMap().value("sourceSnapshot").toMap()),
                         currentSource);
            }
        } else {
            QVERIFY(!workspace.lastError().isEmpty());
            if (scenario == "stopped-early" || scenario == "one-sample-short")
                QVERIFY(workspace.lastError().contains("selected duration"));
            if (scenario.startsWith("gain-"))
                QVERIFY2(workspace.lastError().contains("gain"), qPrintable(workspace.lastError()));
            QVERIFY(workspace.sessions().first().toMap().value("points").toList().first().toMap()
                .value("checks").toList().isEmpty());
        }
    }

    void guidedLocationCorrection_data()
    {
        QTest::addColumn<QString>("scenario");
        for (const auto *name : {"valid", "no-gain-control", "clipped", "unstable", "signal-changed", "source-changed",
                                 "generator-changed", "too-short", "clock-uncertain", "overlapping", "audit-failure",
                                 "gain-changed", "gain-gap", "gain-evidence-missing"})
            QTest::newRow(name) << QString::fromLatin1(name);
    }

    void guidedLocationCorrection()
    {
        using namespace soundlevel;
        QFETCH(QString, scenario);
        QTemporaryDir directory;
        const auto databasePath = directory.filePath("workspace.sqlite");
        Workspace workspace(databasePath);
        QVERIFY(workspace.initialize());
        auto pointChain = chain();
        auto sourceSnapshot = pointChain.value("sourceSnapshot").toMap();
        sourceSnapshot["hardwareInputGainSnapshot"] =
            preparedInputGain(scenario != "no-gain-control", 1).toVariantMap();
        pointChain["sourceSnapshot"] = sourceSnapshot;
        const auto sessionId = addPreparedSession(workspace, {}, pointChain);
        QVERIFY(!sessionId.isEmpty());
        withDatabase(databasePath, [&](QSqlDatabase &db) {
            QSqlQuery query(db);
            query.prepare("UPDATE sessions SET created_utc=? WHERE id=?");
            query.addBindValue(QDateTime::currentDateTimeUtc().addSecs(-90).toString(Qt::ISODateWithMs));
            query.addBindValue(sessionId);
            QVERIFY(query.exec());
        });
        QVERIFY(workspace.reload());
        const auto original = workspace.sessions().first().toMap();
        const auto point = original.value("points").toList().first().toMap();
        const auto pointId = point.value("id").toString();
        auto source = QJsonObject::fromVariantMap(sourceSnapshot);
        const auto originalSource = source;
        workspace.setRecordingSourceResolver([&](const QString &, const QJsonObject &expected, QJsonObject &binding, QString &error) {
            if (expected != source) {
                error = "source changed";
                return false;
            }
            binding = {{"device", "existing"}, {"channel", 1}, {"channels", 2}, {"sampleRate", 8000}};
            return true;
        });
        int adjustments = 0;
        workspace.setLocationAdjuster([&](const QString &, const QJsonObject &expected, const QJsonObject &location,
                                          QJsonObject &updated, QString &error) {
            if (expected != source) {
                error = "source changed";
                return false;
            }
            ++adjustments;
            if (location.isEmpty())
                source.remove("locationCorrection");
            else
                source["locationCorrection"] = location;
            updated = source;
            return true;
        });
        auto signal = QVariantMap{{"kind", "external-pink-noise"}, {"unchangedConfirmed", true}};
        QVariantMap internalSignal{{"kind", "internal-pink-noise"}, {"type", 0}, {"enabled", true},
            {"gainDb", -40}, {"channels", QVariantList{0}}, {"revision", "0"}};
        workspace.setTestSignalReader([&]() { return internalSignal; });
        if (scenario == "generator-changed")
            signal = {{"kind", "internal-pink-noise"}};
        const auto writeCapture = [&](const QVariantMap &request, bool target) {
            const auto captureId = request.value("sessionId").toString();
            const auto root = directory.filePath("worker/recordings/" + captureId);
            const auto specification = QJsonObject::fromVariantMap(request.value("points").toList().first().toMap());
            const auto scale = specification.value("pascalsPerFullScale").toDouble();
            constexpr int rate = 8000;
            TimeSeriesArchive archive(QDir(root).filePath(pointId), {QUuid(sessionId), QUuid(pointId), rate, scale});
            QVERIFY(archive.open());
            SourceArchiveStart start{QUuid(specification.value("sourceId").toString()),
                specification.value("sourceSnapshot").toObject(), 2, 1, std::nullopt};
            QVERIFY(archive.recordSourceStart(start));
            QVector<EnergyInterval> intervals;
            const auto began = QDateTime::currentDateTimeUtc().addSecs(target ?
                scenario == "overlapping" ? -59 : -30 : -60);
            const auto seconds = target && scenario == "too-short" ? 14 : 15;
            // Device buffers rarely divide one second evenly.
            constexpr quint32 buffer = 683;
            const quint64 total = quint64(seconds) * rate;
            for (quint64 first = 0; first < total; first += buffer) {
                const auto count = quint32(std::min<quint64>(buffer, total - first));
                const auto second = int(first / rate);
                EnergyInterval interval;
                interval.firstSample = first;
                interval.sampleCount = count;
                interval.sumSquaredFullScale = 0.001 * count;
                interval.peakFullScale = std::sqrt(0.001);
                interval.utcStartMs = began.addMSecs(qint64(first * 1000 / rate)).toMSecsSinceEpoch();
                interval.monotonicStartNs = qint64(first * 1000000000 / rate);
                if (target && scenario == "clock-uncertain" && second == 2)
                    interval.quality = EnergyInterval::ClockUncertain;
                const auto aMean = 0.00001 * (target ? std::pow(10.0, 3.5 / 10) : 1.0);
                const auto cMean = 0.00002 * (target ? std::pow(10.0, -2.0 / 10) : 1.0);
                interval.a = {true, aMean * count, std::sqrt(aMean), 0, 0, 0, 0};
                interval.c = {true, cMean * count, std::sqrt(cMean), 0, 0, 0, 0};
                if (target && scenario == "clipped" && second == 2) {
                    interval.clippedSampleCount = 1;
                    interval.sumSquaredFullScale = 1.0 + 0.001 * (count - 1);
                    interval.peakFullScale = 1;
                }
                if (target && scenario == "unstable" && second == 5) {
                    interval.a.sumSquaredFullScale *= 2;
                    interval.a.peakFullScale *= std::sqrt(2.0);
                }
                intervals.append(interval);
            }
            QVERIFY(archive.append(intervals));
            SourceArchiveClosure closure{start.sourceId, start.sourceSnapshot, 2, 1,
                                        SourceArchiveClosure::Reason::Stopped, quint64(seconds * rate), 0, 0, false};
            QVERIFY(archive.finalize(closure));
            QFile file(QDir(root).filePath("session.json"));
            QVERIFY(file.open(QIODevice::WriteOnly));
            const QJsonObject manifest{{"schema", 1}, {"kind", "unvalidated-recording"},
                {"sessionId", captureId}, {"request", QJsonObject::fromVariantMap(request)},
                {"state", "stopped"}, {"startedUtc", began.toString(Qt::ISODateWithMs)},
                {"updatedUtc", began.addSecs(15).toString(Qt::ISODateWithMs)},
                {"points", calibrationGainPoints(pointId,
                    scenario == "no-gain-control" ? scenario : target ? scenario : "valid", 1)}};
            QVERIFY(file.write(QJsonDocument(manifest).toJson()) > 0);
        };
        const auto baseline = workspace.prepareLocationCheck(pointId, "measurement", "FOH", 15, signal);
        QVERIFY2(!baseline.isEmpty(), qPrintable(workspace.lastError()));
        writeCapture(baseline, false);
        auto changedSignal = signal;
        changedSignal["gain"] = -20;
        if (scenario == "signal-changed") {
            QVERIFY(workspace.prepareLocationCheck(pointId, "target", "Front row", 15, changedSignal,
                baseline.value("sessionId").toString()).isEmpty());
            QCOMPARE(source, originalSource);
            return;
        }
        const auto target = workspace.prepareLocationCheck(pointId, "target", "Front row", 15, signal,
                                                           baseline.value("sessionId").toString());
        QVERIFY2(!target.isEmpty(), qPrintable(workspace.lastError()));
        writeCapture(target, true);
        if (scenario == "generator-changed")
            internalSignal["revision"] = "1";
        if (scenario == "source-changed")
            source["gain"] = 1;
        if (scenario == "audit-failure")
            withDatabase(databasePath, [](QSqlDatabase &db) {
                QSqlQuery query(db);
                QVERIFY(query.exec("CREATE TRIGGER reject_location BEFORE INSERT ON events "
                                   "WHEN NEW.kind='location-correction-applied' BEGIN SELECT RAISE(FAIL,'fixture'); END"));
            });
        const auto replacement = workspace.applyCapturedLocation(pointId, baseline.value("sessionId").toString(),
                                                                  target.value("sessionId").toString(), true);
        if (scenario != "valid" && scenario != "no-gain-control") {
            QVERIFY(replacement.isEmpty());
            QVERIFY(!workspace.lastError().isEmpty());
            if (scenario.startsWith("gain-"))
                QVERIFY2(workspace.lastError().contains("gain"), qPrintable(workspace.lastError()));
            QCOMPARE(workspace.sessions().first().toMap(), original);
            if (scenario != "source-changed")
                QCOMPARE(source, originalSource);
            if (scenario == "audit-failure")
                QCOMPARE(adjustments, 2);
            return;
        }
        QVERIFY2(!replacement.isEmpty(), qPrintable(workspace.lastError()));
        const auto location = source.value("locationCorrection").toObject();
        QVERIFY(std::abs(location.value("correctionADb").toDouble() - 3.5) < 1e-10);
        QVERIFY(std::abs(location.value("correctionCDb").toDouble() + 2.0) < 1e-10);
        QCOMPARE(source.value("gain"), originalSource.value("gain"));
        // The correction updates the same measurement and keeps its calibration pre-check.
        QCOMPARE(workspace.sessions().size(), 1);
        QCOMPARE(replacement.value("id"), original.value("id"));
        QCOMPARE(replacement.value("state"), original.value("state"));
        const auto frozen = replacement.value("points").toList();
        QCOMPARE(frozen.first().toMap().value("checks"), point.value("checks"));
        const auto corrected = frozen.first().toMap().value("snapshot").toMap().value("chain").toMap();
        QCOMPARE(corrected.value("audienceLocation").toMap().value("correctionADb").toDouble(), 3.5);
        withDatabase(databasePath, [&](QSqlDatabase &db) {
            QSqlQuery query(db);
            QVERIFY(query.exec("SELECT COUNT(*) FROM events WHERE kind='location-correction-applied'"));
            QVERIFY(query.next());
            QCOMPARE(query.value(0).toInt(), 1);
        });
        const auto replacementPoint = frozen.first().toMap().value("id").toString();
        QVERIFY(workspace.prepareRecording(replacement.value("id").toString(),
            {{replacementPoint, 200.0}}, 1, true).isEmpty());
        QVERIFY(workspace.lastError().contains("shared source correction"));
        const auto disabled = workspace.setLocationEnabled(replacementPoint, false);
        QVERIFY2(!disabled.isEmpty(), qPrintable(workspace.lastError()));
        QCOMPARE(source.value("locationCorrection").toObject().value("correctionADb").toDouble(), 3.5);
        QVERIFY(!source.value("locationCorrection").toObject().value("enabled").toBool());
        const auto inactive = disabled.value("points").toList().first().toMap().value("snapshot").toMap()
            .value("chain").toMap().value("audienceLocation").toMap();
        QCOMPARE(inactive.value("correctionADb").toDouble(), 0.0);
        QCOMPARE(disabled.value("id"), original.value("id"));
        QCOMPARE(workspace.sessions().size(), 1);
        QCOMPARE(disabled.value("points").toList().first().toMap().value("checks"), point.value("checks"));
    }

    void savedProfilesRemainIndependentOfMeasurements()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        QString savedId;
        QVariantMap original;
        {
            soundlevel::Workspace workspace(path);
            QVERIFY(workspace.initialize());
            const QVariantList rules{QVariantMap{{"id", "leq"}, {"metric", "leqADb"},
                {"comparison", "less-or-equal"}, {"limitDb", 95.0}}};
            QVERIFY(workspace.saveProfile("Festival", rules, "Operator policy"));
            savedId = workspace.profiles().last().toMap().value("id").toString();
            QVERIFY(workspace.createJob("Stage", savedId));
            const auto jobId = workspace.jobs().last().toMap().value("id").toString();
            QVERIFY(workspace.addPoint(jobId, "FOH", QUuid::createUuid().toString(), chain()));
            QVERIFY(workspace.prepareSession(jobId, "Show", "Operator"));
            original = workspace.sessions().first().toMap().value("profile").toMap();
            QVERIFY(workspace.saveProfile("Festival revised", {}, "", savedId));
            QCOMPARE(workspace.sessions().first().toMap().value("profile").toMap(), original);
            QCOMPARE(workspace.jobs().first().toMap().value("profile").toMap(), original);
            QVERIFY(workspace.updateJobProfile(jobId, savedId));
            QVERIFY(workspace.prepareSession(jobId, "Next show", "Operator"));
            QCOMPARE(workspace.sessions().last().toMap().value("profile").toMap().value("name").toString(),
                     QString("Festival revised"));
            QVERIFY(!workspace.saveProfile("Bad", rules, "", savedId));
            QVERIFY(!workspace.deleteProfile("custom"));
        }
        soundlevel::Workspace reopened(path);
        QVERIFY(reopened.initialize());
        QCOMPARE(reopened.profiles().last().toMap().value("name").toString(), QString("Festival revised"));
        QCOMPARE(reopened.sessions().first().toMap().value("profile").toMap(), original);
        QVERIFY(reopened.deleteProfile(savedId));
        QCOMPARE(reopened.sessions().first().toMap().value("profile").toMap(), original);
        QVERIFY(!reopened.createJob("Missing template", savedId));
    }

    void deletingJobsIsAtomic_data()
    {
        QTest::addColumn<QString>("failure");
        QTest::newRow("multiple-measurements") << QString();
        QTest::newRow("rollback-after-first-session") << QString("database");
        QTest::newRow("capture-guard") << QString("active");
    }

    void deletingJobsIsAtomic()
    {
        QFETCH(QString, failure);
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        soundlevel::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        const auto first = addPreparedSession(workspace);
        const auto jobId = workspace.jobs().first().toMap().value("id").toString();
        QVERIFY(workspace.prepareSession(jobId, "Second", "Operator"));
        const auto second = workspace.sessions().last().toMap().value("id").toString();
        const auto other = addPreparedSession(workspace);
        QStringList rawFiles, exports;
        const auto prepared = workspace.sessions();
        for (const auto &id : {first, second}) {
            const auto session = *std::find_if(prepared.cbegin(), prepared.cend(),
                [&](const QVariant &entry) { return entry.toMap().value("id").toString() == id; });
            const auto point = session.toMap().value("points").toList().first().toMap().value("id").toString();
            const auto root = directory.filePath("worker/recordings/" + id);
            const auto pointPath = QDir(root).filePath(point);
            QVERIFY(QDir().mkpath(pointPath));
            const auto raw = QDir(pointPath).filePath("00000000000000000000.ofmts");
            {
                soundlevel::TimeSeriesArchive archive(pointPath, {QUuid(id), QUuid(point), 48000, 2.0});
                QVERIFY(archive.open());
                soundlevel::EnergyInterval interval;
                interval.sampleCount = 480;
                interval.sumSquaredFullScale = 4.8;
                interval.peakFullScale = 0.1;
                QVERIFY(archive.append({interval}));
            }
            rawFiles.append(raw);
            QFile report(QDir(pointPath).filePath("report.pdf"));
            QVERIFY(report.open(QIODevice::WriteOnly));
            report.write("retained export");
            exports.append(report.fileName());
            withDatabase(path, [&](QSqlDatabase &database) {
                QSqlQuery query(database);
                query.prepare("INSERT INTO events(job_id,kind,utc,payload) VALUES(?,'session-recording-imported',?,?)");
                query.addBindValue(jobId);
                query.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
                query.addBindValue(QString::fromUtf8(QJsonDocument(QJsonObject{
                    {"sessionId", id}, {"directory", QFileInfo(root).canonicalFilePath()},
                    {"points", QJsonArray{}}}).toJson()));
                QVERIFY(query.exec());
            });
        }
        if (failure == "database") {
            withDatabase(path, [&](QSqlDatabase &database) {
                QSqlQuery query(database);
                QVERIFY(query.exec("CREATE TRIGGER fail_second BEFORE DELETE ON sessions WHEN OLD.id='" +
                                   second + "' BEGIN SELECT RAISE(ABORT,'test'); END"));
            });
        }
        workspace.setSessionDeletionGuard([&](const QStringList &ids, QString &error) {
            if (!ids.contains(first) || !ids.contains(second) || ids.contains(other)) {
                error = "Incorrect capture guard scope";
                return false;
            }
            if (failure == "active") {
                error = "Capture active";
                return false;
            }
            return true;
        });
        QVERIFY(workspace.reload());
        QCOMPARE(workspace.deleteJob(jobId), failure.isEmpty());
        if (failure == "database")
            QVERIFY(workspace.lastError().contains("test"));
        QCOMPARE(workspace.sessions().size(), failure.isEmpty() ? 1 : 3);
        QCOMPARE(workspace.jobs().size(), failure.isEmpty() ? 1 : 2);
        for (const auto &raw : rawFiles)
            QCOMPARE(QFileInfo::exists(raw), !failure.isEmpty());
        for (const auto &report : exports)
            QVERIFY(QFileInfo::exists(report));
        QVERIFY(workspace.reload());
        if (failure.isEmpty()) {
            QVERIFY(!workspace.prepareSession(jobId, "Deleted", "Operator"));
            QCOMPARE(countRows(path, "jobs"), 2); // Retained journal identities.
            const auto emptyJob = workspace.jobs().first().toMap().value("id").toString();
            workspace.setSessionDeletionGuard({});
            QVERIFY(workspace.deleteSession(other));
            QVERIFY(workspace.deleteJob(emptyJob));
            QVERIFY(workspace.jobs().isEmpty());
        }
    }

    void deletingMeasurementsAndRawArchives_data()
    {
        QTest::addColumn<QString>("failure");
        QTest::newRow("delete") << QString();
        QTest::newRow("symbolic-point") << QString("symlink");
        QTest::newRow("database-rollback") << QString("database");
        QTest::newRow("active-capture") << QString("active");
        QTest::newRow("writer-lock") << QString("writer");
        QTest::newRow("foreign-archive") << QString("foreign");
        QTest::newRow("old-schema") << QString("legacy");
        QTest::newRow("old-schema-foreign") << QString("legacy-foreign");
        QTest::newRow("old-schema-damaged") << QString("legacy-checksum");
        QTest::newRow("guided-check-archive") << QString("guided");
        QTest::newRow("guided-old-schema") << QString("guided-legacy");
        QTest::newRow("guided-old-schema-measurement-owner") << QString("guided-legacy-owner");
        QTest::newRow("guided-foreign-archive") << QString("guided-foreign");
        QTest::newRow("guided-database-rollback") << QString("guided-database");
    }

    void deletingMeasurementsAndRawArchives()
    {
        QFETCH(QString, failure);
        QTemporaryDir directory;
        const auto databasePath = directory.filePath("workspace.sqlite");
        soundlevel::Workspace workspace(databasePath);
        QVERIFY(workspace.initialize());
        const auto id = addPreparedSession(workspace);
        QVERIFY(!id.isEmpty());
        const auto session = workspace.sessions().first().toMap();
        const auto pointId = session.value("points").toList().first().toMap().value("id").toString();
        QVERIFY(workspace.recordExternalPreCheck(pointId, preCheck()));
        const auto otherId = addPreparedSession(workspace);
        const auto root = directory.filePath("recording");
        const auto pointPath = QDir(root).filePath(pointId);
        {
            soundlevel::TimeSeriesArchive archive(pointPath,
                {failure == "foreign" || failure == "legacy-foreign" ? QUuid::createUuid() : QUuid(id),
                    QUuid(pointId), 48000, 2.0});
            QVERIFY(archive.open());
            const auto sourceId = QUuid::createUuid();
            const auto sourceSnapshot = QJsonObject::fromVariantMap(chain().value("sourceSnapshot").toMap());
            QVERIFY(archive.recordSourceStart({sourceId, sourceSnapshot, 1, 0, {}}));
            soundlevel::EnergyInterval interval;
            interval.sampleCount = 48000;
            interval.sumSquaredFullScale = 480;
            interval.peakFullScale = 0.1;
            QVERIFY(archive.append({interval}));
            soundlevel::SourceArchiveClosure closure;
            closure.sourceId = sourceId;
            closure.sourceSnapshot = sourceSnapshot;
            closure.channelCount = 1;
            closure.channel = 0;
            closure.observedFrames = 48000;
            QVERIFY(archive.finalize(closure));
        }
        const auto rewriteArchive = [&](const QString &path, const QUuid &owner, bool legacy, bool damaged) {
            QFile file(path);
            QVERIFY(file.open(QIODevice::ReadOnly));
            auto payload = file.readAll().chopped(32);
            file.close();
            payload.replace(22, 16, owner.toRfc4122());
            if (legacy) {
                payload[8] = char(9);
                payload[9] = char(0);
                // Schema 9 has the same ownership header but no 28-byte dose tail per interval.
                payload.chop(28);
            }
            auto digest = QCryptographicHash::hash(payload, QCryptographicHash::Sha256);
            if (damaged)
                digest[0] = char(digest[0] ^ 1);
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QCOMPARE(file.write(payload + digest), payload.size() + digest.size());
        };
        const auto firstChunk = QDir(pointPath).filePath("00000000000000000000.ofmts");
        if (failure.startsWith("legacy"))
            rewriteArchive(firstChunk, failure == "legacy-foreign" ? QUuid::createUuid() : QUuid(id),
                           true, failure == "legacy-checksum");
        QFile manifest(QDir(root).filePath("session.json"));
        QVERIFY(manifest.open(QIODevice::WriteOnly));
        manifest.write(QJsonDocument(QJsonObject{{"request", QJsonObject{{"sessionId", id}}}}).toJson());
        manifest.close();
        const auto reportPath = QDir(pointPath).filePath("exported-report.pdf");
        QFile report(reportPath);
        QVERIFY(report.open(QIODevice::WriteOnly));
        report.write("existing exported report");
        report.close();
        const auto unrelatedPath = QDir(pointPath).filePath("abcdefghijklmnopqrst.ofmts");
        QVERIFY(QFile::copy(reportPath, unrelatedPath));
        const auto operationId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto checkRoot = directory.filePath("worker/recordings/" + operationId);
        const auto checkPoint = QDir(checkRoot).filePath(pointId);
        if (failure.startsWith("guided")) {
            QVERIFY(QDir().mkpath(checkPoint));
            QVERIFY(QFile::copy(QDir(pointPath).filePath("00000000000000000000.ofmts"),
                               QDir(checkPoint).filePath("00000000000000000000.ofmts")));
            rewriteArchive(QDir(checkPoint).filePath("00000000000000000000.ofmts"),
                failure == "guided-foreign" ? QUuid::createUuid()
                    : failure == "guided-legacy-owner" ? QUuid(id) : QUuid(operationId),
                failure.startsWith("guided-legacy"), false);
            workspace.setSessionDeletionGuard([](const QStringList &, QString &) { return true; });
        }
        withDatabase(databasePath, [&](QSqlDatabase &database) {
            QSqlQuery query(database);
            query.prepare("INSERT INTO events(job_id,kind,utc,payload) VALUES(?,'session-recording-imported',?,?)");
            query.addBindValue(session.value("jobId"));
            query.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
            query.addBindValue(QString::fromUtf8(QJsonDocument(QJsonObject{
                {"sessionId", id}, {"directory", QFileInfo(root).canonicalFilePath()}, {"points", QJsonArray{}}}).toJson()));
            QVERIFY(query.exec());
            if (failure.startsWith("guided")) {
                query.prepare("INSERT INTO events(job_id,kind,utc,payload) VALUES(?,'acoustic-check-requested',?,?)");
                query.addBindValue(session.value("jobId"));
                query.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
                query.addBindValue(QString::fromUtf8(QJsonDocument(QJsonObject{
                    {"sessionId", id}, {"request", QJsonObject{{"sessionId", operationId}}}}).toJson()));
                QVERIFY(query.exec());
            }
            if (failure == "database" || failure == "guided-database")
                QVERIFY(query.exec("CREATE TRIGGER prevent_delete BEFORE DELETE ON sessions "
                                   "BEGIN SELECT RAISE(ABORT,'test deletion failure'); END"));
        });
        QVERIFY(workspace.reload());
        if (failure == "symlink") {
            const auto external = directory.filePath("external-data");
            QVERIFY(QDir().rename(pointPath, external));
            QVERIFY(QFile::link(external, pointPath));
        }
        if (failure == "active")
            workspace.setSessionDeletionGuard([](const QStringList &, QString &error) {
                error = "Capture is active";
                return false;
            });
        QLockFile writer(QDir(pointPath).filePath(".writer.lock"));
        if (failure == "writer")
            QVERIFY(writer.tryLock());
        const bool succeeds = failure.isEmpty() || failure == "guided" ||
            failure == "legacy" || failure.startsWith("guided-legacy");
        QCOMPARE(workspace.deleteSession(id), succeeds);
        QVERIFY(QFileInfo::exists(reportPath));
        QVERIFY(QFileInfo::exists(unrelatedPath));
        QCOMPARE(workspace.sessions().last().toMap().value("id").toString(), otherId);
        if (succeeds) {
            QCOMPARE(workspace.sessions().size(), 1);
            QCOMPARE(countRows(databasePath, "field_checks"), 0);
            QVERIFY(!QFileInfo::exists(QDir(pointPath).filePath("00000000000000000000.ofmts")));
            QVERIFY(!QFileInfo::exists(manifest.fileName()));
            QVERIFY(!QFileInfo::exists(QDir(checkPoint).filePath("00000000000000000000.ofmts")));
            if (failure == "guided" || failure.startsWith("guided-legacy")) {
                QFile marker(QDir(checkRoot).filePath("session-deleted.ofmd"));
                QVERIFY(marker.open(QIODevice::ReadOnly));
                QCOMPARE(marker.readAll(), operationId.toUtf8() + '\n');
            }
            QVERIFY(workspace.reload());
            QCOMPARE(workspace.sessions().size(), 1);
        } else {
            QVERIFY(!workspace.lastError().isEmpty());
            QCOMPARE(workspace.sessions().size(), 2);
            QCOMPARE(countRows(databasePath, "field_checks"), 1);
            QVERIFY(QFileInfo::exists(QDir(pointPath).filePath("00000000000000000000.ofmts")));
            QVERIFY(QFileInfo::exists(manifest.fileName()));
            if (failure == "guided-database") {
                QVERIFY(QFileInfo::exists(QDir(checkPoint).filePath("00000000000000000000.ofmts")));
                QVERIFY(!QFileInfo::exists(QDir(checkRoot).filePath("session-deleted.ofmd")));
            }
        }
    }

    void deletingUnconfirmedRecordingIsBlocked()
    {
        QTemporaryDir directory;
        soundlevel::Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());
        const auto id = addPreparedSession(workspace);
        workspace.setRecordingSourceResolver([](const QString &, const QJsonObject &, QJsonObject &binding, QString &) {
            binding = {{"device", "fixture"}, {"channel", 0}, {"channels", 1}, {"sampleRate", 48000}};
            return true;
        });
        const auto point = workspace.sessions().first().toMap().value("points").toList().first().toMap().value("id").toString();
        QVERIFY(!workspace.prepareRecording(id, {{point, 2.0}}, true).isEmpty());
        QVERIFY(!workspace.deleteSession(id));
        QCOMPARE(workspace.sessions().size(), 1);
    }

    void inputGainEventsSurviveRecordingImport_data()
    {
        QTest::addColumn<bool>("evidencePresent");
        QTest::newRow("observed") << true;
        QTest::newRow("missing") << false;
    }

    void inputGainEventsSurviveRecordingImport()
    {
        using namespace soundlevel;
        QFETCH(bool, evidencePresent);
        QTemporaryDir directory;
        const auto databasePath = directory.filePath("workspace.sqlite");
        Workspace workspace(databasePath);
        QVERIFY(workspace.initialize());
        const auto sessionId = addPreparedSession(workspace);
        QVERIFY(!sessionId.isEmpty());
        const auto point = workspace.sessions().first().toMap().value("points").toList().first().toMap();
        const auto pointId = point.value("id").toString();
        workspace.setRecordingSourceResolver([](const QString &, const QJsonObject &, QJsonObject &binding,
                                                QString &) {
            binding = {{"device", "fixture"}, {"channel", 1}, {"channels", 2}, {"sampleRate", 48000}};
            return true;
        });
        const auto request = workspace.prepareRecording(sessionId, {{pointId, 2.0}}, true);
        QVERIFY2(!request.isEmpty(), qPrintable(workspace.lastError()));
        const auto spec = QJsonObject::fromVariantMap(request.value("points").toList().first().toMap());
        const auto root = directory.filePath("recording");
        const auto began = QDateTime::currentDateTimeUtc().addSecs(-2);
        const auto detected = began.addSecs(1);
        {
            TimeSeriesArchive archive(QDir(root).filePath(pointId),
                {QUuid(sessionId), QUuid(pointId), 48000, 2.0});
            QVERIFY(archive.open());
            const auto sourceId = QUuid(spec.value("sourceId").toString());
            const auto sourceSnapshot = spec.value("sourceSnapshot").toObject();
            QVERIFY(archive.recordSourceStart({sourceId, sourceSnapshot, 2, 1, {}}));
            EnergyInterval interval;
            interval.sampleCount = 48000;
            interval.sumSquaredFullScale = 12000;
            interval.peakFullScale = 0.5;
            interval.utcStartMs = began.toMSecsSinceEpoch();
            interval.shortLeqWindowSeconds = 60;
            QVERIFY(archive.append({interval}));
            SourceArchiveClosure closure;
            closure.sourceId = sourceId;
            closure.sourceSnapshot = sourceSnapshot;
            closure.channelCount = 2;
            closure.channel = 1;
            closure.observedFrames = 48000;
            QVERIFY(archive.finalize(closure));
        }
        const QJsonObject gainChange{{"controlId", "test-channel-2"}, {"kind", "gain-changed"},
            {"detectedUtc", detected.toString(Qt::ISODateWithMs)}, {"timing", "detection-time"},
            {"previous", QJsonObject{{"controlId", "test-channel-2"}, {"scope", "channel"},
                {"value", -5.0}, {"unit", "dB"}}},
            {"current", QJsonObject{{"controlId", "test-channel-2"}, {"scope", "channel"},
                {"value", 2.0}, {"unit", "dB"}}}};
        const QJsonObject gainMonitoring{{"schema", 1}, {"method", "periodic-read"},
            {"pollIntervalMs", 100}, {"state", "observed"}, {"events", QJsonArray{gainChange}}};
        QJsonObject pointStatus{{"id", pointId}};
        if (evidencePresent)
            pointStatus["inputGainMonitoring"] = gainMonitoring;
        const QJsonObject manifest{{"schema", 1}, {"kind", "unvalidated-recording"},
            {"sessionId", sessionId}, {"request", QJsonObject::fromVariantMap(request)},
            {"state", "stopped"}, {"startedUtc", began.toString(Qt::ISODateWithMs)},
            {"updatedUtc", began.addSecs(2).toString(Qt::ISODateWithMs)},
            {"points", QJsonArray{pointStatus}}};
        QFile manifestFile(QDir(root).filePath("session.json"));
        QVERIFY(manifestFile.open(QIODevice::WriteOnly));
        QVERIFY(manifestFile.write(QJsonDocument(manifest).toJson()) > 0);
        manifestFile.close();

        QVERIFY2(workspace.importRecordedSession(sessionId, root), qPrintable(workspace.lastError()));
        const auto imported = workspace.sessions().first().toMap().value("recordingEvidence").toMap()
                                  .value("points").toList().first().toMap();
        const auto importedGain = imported.value("inputGainMonitoring").toMap();
        if (evidencePresent) {
            QCOMPARE(importedGain.value("events").toList().size(), 1);
            const auto event = importedGain.value("events").toList().first().toMap();
            QCOMPARE(event.value("kind").toString(), "gain-changed");
            QCOMPARE(event.value("timing").toString(), "detection-time");
        } else {
            QCOMPARE(importedGain.value("state").toString(), "unknown");
            QCOMPARE(importedGain.value("reason").toString(), "monitoring-evidence-missing");
        }
    }

    void deletingEventAudioChecksOwnershipAndRollsBack_data()
    {
        QTest::addColumn<QString>("scenario");
        for (const auto *name : {"valid", "foreign", "orphan", "rollback", "other-workspace"})
            QTest::newRow(name) << QString::fromLatin1(name);
#ifdef Q_OS_UNIX
        QTest::newRow("symbolic-audio") << QString("symbolic");
#endif
    }

    void deletingEventAudioChecksOwnershipAndRollsBack()
    {
        using namespace soundlevel;
        QFETCH(QString, scenario);
        QTemporaryDir directory;
        const auto database = directory.filePath("workspace.sqlite");
        Workspace workspace(database);
        QVERIFY(workspace.initialize());
        const QVariantList rules{QVariantMap{{"id", "peak"}, {"metric", "sampledPeakCDb"},
                                            {"comparison", "less-or-equal"}, {"limitDb", 90.0}}};
        QVERIFY(workspace.createJob("Stage", "custom", rules, "Event threshold"));
        const auto jobId = workspace.jobs().first().toMap().value("id").toString();
        const auto sourceId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        QVERIFY(workspace.addPoint(jobId, "FOH", sourceId, chain()));
        QVERIFY(workspace.prepareSession(jobId, "Show", "Operator"));
        const auto session = workspace.sessions().first().toMap();
        const auto sessionId = session.value("id").toString();
        const auto pointId = session.value("points").toList().first().toMap().value("id").toString();
        QTemporaryDir otherWorkspace;
        const auto root = scenario == "other-workspace" ?
            otherWorkspace.filePath("worker/recordings/" + sessionId) : directory.filePath("recording");
        const auto pointPath = QDir(root).filePath(pointId);
        QVERIFY(QDir().mkpath(pointPath));
        EventAudioRecorder recorder({pointPath, {QUuid(sessionId), QUuid(pointId), 8000, 2.0},
            QUuid(sourceId), 0, QJsonObject::fromVariantMap(session.value("profile").toMap()), {}},
            std::make_shared<EventAudioBudget>(1024 * 1024));
        QVERIFY2(recorder.prepare(), qPrintable(recorder.lastError()));
        EnergyInterval interval;
        interval.sampleCount = 100;
        interval.utcStartMs = QDateTime::currentMSecsSinceEpoch();
        interval.c.available = true;
        interval.c.peakFullScale = 0.5;
        const std::vector<float> samples(100, 0.5f);
        QVERIFY(recorder.consume(interval, samples.data()));
        QVERIFY(recorder.finish());
        const QDir point(pointPath);
        const auto metadataNames = point.entryList({"event-*.ofmea"}, QDir::Files);
        const auto audioNames = point.entryList({"event-*.wav"}, QDir::Files);
        QCOMPARE(metadataNames.size(), 1);
        QCOMPARE(audioNames.size(), 1);
        const auto metadataPath = point.filePath(metadataNames.first());
        const auto audioPath = point.filePath(audioNames.first());
        QString externalPath;
        if (scenario == "symbolic") {
            externalPath = directory.filePath("unrelated.wav");
            QFile external(externalPath);
            QVERIFY(external.open(QIODevice::WriteOnly | QIODevice::NewOnly));
            QCOMPARE(external.write("unrelated"), qint64(9));
            external.close();
            QVERIFY(QFile::remove(audioPath));
            QVERIFY(QFile::link(externalPath, audioPath));
        }
        if (scenario == "foreign") {
            QFile metadata(metadataPath);
            QVERIFY(metadata.open(QIODevice::ReadOnly));
            auto object = QJsonDocument::fromJson(metadata.readAll()).object();
            metadata.close();
            object["sessionPointId"] = QUuid::createUuid().toString(QUuid::WithoutBraces);
            QVERIFY(metadata.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QVERIFY(metadata.write(QJsonDocument(object).toJson()) > 0);
            metadata.close();
        }
        QString orphanPath;
        if (scenario == "orphan") {
            orphanPath = point.filePath("event-" + QUuid::createUuid().toString(QUuid::WithoutBraces) + ".wav");
            QFile orphan(orphanPath);
            QVERIFY(orphan.open(QIODevice::WriteOnly | QIODevice::NewOnly));
        }
        QFile manifest(QDir(root).filePath("session.json"));
        QVERIFY(manifest.open(QIODevice::WriteOnly));
        QVERIFY(manifest.write(QJsonDocument(QJsonObject{
            {"request", QJsonObject{{"sessionId", sessionId}}}}).toJson()) > 0);
        manifest.close();
        withDatabase(database, [&](QSqlDatabase &db) {
            QSqlQuery query(db);
            query.prepare("INSERT INTO events(job_id,kind,utc,payload) VALUES(?,'session-recording-imported',?,?)");
            query.addBindValue(jobId);
            query.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
            query.addBindValue(QString::fromUtf8(QJsonDocument(QJsonObject{{"sessionId", sessionId},
                {"directory", QFileInfo(root).canonicalFilePath()}, {"points", QJsonArray{}}}).toJson()));
            QVERIFY(query.exec());
            if (scenario == "rollback")
                QVERIFY(query.exec("CREATE TRIGGER prevent_event_delete BEFORE DELETE ON sessions "
                                   "BEGIN SELECT RAISE(ABORT,'test rollback'); END"));
        });
        QVERIFY(workspace.reload());
        const bool succeeds = scenario == "valid" || scenario == "other-workspace";
        QCOMPARE(workspace.deleteSession(sessionId), succeeds);
        QCOMPARE(QFileInfo::exists(metadataPath), scenario != "valid");
        QCOMPARE(QFileInfo::exists(audioPath), scenario != "valid");
        if (succeeds) {
            QVERIFY(workspace.sessions().isEmpty());
        } else {
            QVERIFY(!workspace.lastError().isEmpty());
            QCOMPARE(workspace.sessions().size(), 1);
        }
        if (!orphanPath.isEmpty())
            QVERIFY(QFileInfo::exists(orphanPath));
        if (!externalPath.isEmpty()) {
            QFile external(externalPath);
            QVERIFY(external.open(QIODevice::ReadOnly));
            QCOMPARE(external.readAll(), QByteArray("unrelated"));
        }
    }

    void displayNamesPreserveFrozenPreparationAndRequests()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        soundlevel::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        const auto id = addPreparedSession(workspace);
        QVERIFY(!id.isEmpty());
        const auto original = workspace.sessions().first().toMap();
        workspace.setRecordingSourceResolver([](const QString &, const QJsonObject &, QJsonObject &binding, QString &) {
            binding = {{"device", "fixture"}, {"channel", 0}, {"channels", 1}, {"sampleRate", 48000}};
            return true;
        });
        const auto pointId = original.value("points").toList().first().toMap().value("id").toString();
        const auto request = workspace.prepareRecording(id, {{pointId, 2.0}}, true);
        QVERIFY(!request.isEmpty());
        QVERIFY(workspace.renameSession(id, " New display name "));
        QVERIFY(workspace.renameSession(id, "Final display name"));
        const auto renamed = workspace.sessions().first().toMap();
        QCOMPARE(renamed.value("name"), original.value("name"));
        QCOMPARE(renamed.value("displayName").toString(), "Final display name");
        QCOMPARE(renamed.value("points"), original.value("points"));
        QCOMPARE(workspace.recordingRequest(id), request);
        QVERIFY(!workspace.renameSession(id, "  "));
        QVERIFY(!workspace.renameSession("unknown", "Other"));
        QCOMPARE(workspace.sessions().first().toMap().value("displayName").toString(), "Final display name");
        soundlevel::Workspace reopened(path);
        QVERIFY(reopened.initialize());
        QCOMPARE(reopened.sessions().first().toMap().value("displayName").toString(), "Final display name");
        QCOMPARE(reopened.recordingRequest(id), request);
    }

    void recordingScaleUsesFrozenSourceGain()
    {
        QTemporaryDir directory;
        soundlevel::Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());
        QVERIFY(!addPreparedSession(workspace).isEmpty());
        const auto point = workspace.sessions().first().toMap().value("points").toList().first().toMap();
        const auto suggestion = workspace.recordingScaleSuggestion(point.value("id").toString());
        QCOMPARE(suggestion.value("provenance").toString(), "source-gain");
        QCOMPARE(suggestion.value("pascalsPerFullScale").toDouble(), 200.0);
        QCOMPARE(suggestion.value("gainDb").toDouble(), 0.0);
        QVERIFY(workspace.recordingScaleSuggestion("unknown").isEmpty());
    }

    void changingProfilesAndLocationsPreservesExistingPreparations()
    {
        QTemporaryDir directory;
        soundlevel::Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());
        QVERIFY(!addPreparedSession(workspace).isEmpty());
        const auto original = workspace.sessions().first().toMap();
        const auto job = workspace.jobs().first().toMap();
        const auto jobId = job.value("id").toString();
        const auto pointId = job.value("points").toList().first().toMap().value("id").toString();
        QVERIFY(!workspace.updateJobProfile(jobId, "audience-de"));
        QVERIFY(workspace.updateJobProfile(jobId, "din15905-5-2022"));
        QVERIFY(!workspace.prepareSession(jobId, "Missing locations", "Operator"));
        QVariantMap location{
            {"measurementLocation", "Front row"}, {"referenceLocationA", "Front row"},
            {"referenceLocationC", "Front row"}, {"method", "direct"},
            {"correctionADb", 0.0}, {"correctionCDb", 0.0}};
        QVERIFY(workspace.updateAudienceLocation(jobId, pointId, location));
        QVERIFY(workspace.prepareSession(jobId, "Audience measurement", "Operator"));
        QCOMPARE(workspace.sessions().first().toMap().value("profile"), original.value("profile"));
        QCOMPARE(workspace.sessions().first().toMap().value("points"), original.value("points"));
        auto current = workspace.sessions().last().toMap();
        QCOMPARE(current.value("profile").toMap().value("id").toString(), "din15905-5-2022");
        const auto frozenPoints = current.value("points");
        location["method"] = "transfer";
        location["referenceLocationA"] = "At main PA";
        location["correctionADb"] = 2.0;
        QVERIFY(!workspace.updateAudienceLocation(jobId, pointId, location));
        location["evidence"] = "Comparison measurement";
        QVERIFY(workspace.updateAudienceLocation(jobId, pointId, location));
        QCOMPARE(workspace.sessions().last().toMap().value("points"), frozenPoints);
    }

    void customAssessmentIsValidatedAndFrozen()
    {
        QTemporaryDir directory;
        soundlevel::Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());
        const QVariantList rules{QVariantMap{{"id", "leq-a"}, {"metric", "leqADb"},
            {"limitDb", 80.0}, {"comparison", "less-or-equal"}}};
        QVERIFY(!workspace.createJob("Rejected", "custom", rules));
        QVERIFY(workspace.jobs().isEmpty());
        QVERIFY(!workspace.createJob("Rejected", "occupational-eu", rules, "Declared threshold"));
        QVERIFY(workspace.jobs().isEmpty());
        auto invalid = rules.first().toMap();
        invalid["metric"] = "inventedMetric";
        QVERIFY(!workspace.createJob("Rejected", "custom", {invalid}, "Declared threshold"));
        QVERIFY(workspace.jobs().isEmpty());
        QVERIFY(workspace.createJob("Threshold job", "custom", rules, "Operator policy <80>"));
        const auto job = workspace.jobs().first().toMap();
        const auto profile = job.value("profile").toMap();
        QCOMPARE(profile.value("revision").toInt(), 2);
        QCOMPARE(profile.value("assessmentRules").toList(), rules);
        QCOMPARE(profile.value("source").toString(), "Operator policy <80>");
        QVERIFY(workspace.addPoint(job.value("id").toString(), "Point", QUuid::createUuid().toString(), chain()));
        QVERIFY(workspace.prepareSession(job.value("id").toString(), "Measurement", "Operator"));
        QCOMPARE(workspace.sessions().first().toMap().value("profile").toMap(), profile);
        QCOMPARE(workspace.sessions().first().toMap().value("profileAssessment").toMap().value("status").toString(),
                 "not-assessable");
        QVERIFY(workspace.reload());
        QCOMPARE(workspace.sessions().first().toMap().value("profile").toMap(), profile);
    }

    void capturedGainAdjustment_data()
    {
        QTest::addColumn<QString>("scenario");
        for (const auto *name : {"valid", "confirmation", "changed-source", "audit-failure", "clipped", "no-stability"})
            QTest::newRow(name) << QString::fromLatin1(name);
    }

    void capturedGainAdjustment()
    {
        using namespace soundlevel;
        QFETCH(QString, scenario);
        QTemporaryDir directory;
        const auto dbPath = directory.filePath("workspace.sqlite");
        Workspace workspace(dbPath);
        QVERIFY(workspace.initialize());
        const auto sessionId = addPreparedSession(workspace, {QVariantMap{{"id", "peak"}, {"metric", "sampledPeakCDb"},
            {"comparison", "less-or-equal"}, {"limitDb", 150.0}}});
        auto point = workspace.sessions().last().toMap().value("points").toList().first().toMap();
        const auto pointId = point.value("id").toString();
        withDatabase(dbPath, [&](QSqlDatabase database) {
            QSqlQuery query(database);
            query.prepare("UPDATE sessions SET created_utc=? WHERE id=?");
            query.addBindValue(QDateTime::currentDateTimeUtc().addSecs(-60).toString(Qt::ISODateWithMs));
            query.addBindValue(sessionId);
            QVERIFY(query.exec());
        });
        auto currentSource = QJsonObject::fromVariantMap(chain().value("sourceSnapshot").toMap());
        const auto originalSource = currentSource;
        workspace.setRecordingSourceResolver([&](const QString &, const QJsonObject &expected,
                                                  QJsonObject &binding, QString &error) {
            if (expected != currentSource) {
                error = "Source changed";
                return false;
            }
            binding = {{"device", "existing"}, {"channel", 1}, {"channels", 2}, {"sampleRate", 8000}};
            return true;
        });
        int adjustments = 0;
        workspace.setAcousticGainAdjuster([&](const QString &, const QJsonObject &expected, double gain, bool verified,
                                              const QJsonObject &restoreCalibration, QJsonObject &updated,
                                              QString &error) {
            if (currentSource != expected) {
                error = "Source changed";
                return false;
            }
            ++adjustments;
            currentSource["gain"] = gain;
            adjustFakeInputGainCalibration(currentSource, verified, restoreCalibration);
            updated = currentSource;
            return true;
        });
        const auto writeCheck = [&](const QVariantMap &targetPoint, const QString &targetSession,
                                    const QString &path, double scale) {
            const auto snapshot = QJsonObject::fromVariantMap(targetPoint.value("snapshot").toMap());
            constexpr int rate = 8000;
            TimeSeriesArchive archive(path, {QUuid(targetSession), QUuid(targetPoint.value("id").toString()), rate, scale});
            QVERIFY(archive.open());
            SourceArchiveStart start{QUuid(snapshot.value("sourceId").toString()),
                snapshot.value("chain").toObject().value("sourceSnapshot").toObject(),
                2, 1, FieldCheckConfiguration{FieldCheckConfiguration::Phase::Pre, 94.0, 1.0}};
            QVERIFY(archive.recordSourceStart(start));
            FieldCheckAccumulator accumulator(rate, scale, *start.fieldCheck);
            const std::vector<float> samples(scenario == "no-stability" ? rate : 3 * rate,
                                             scenario == "clipped" ? 1.0f : 0.0025f);
            accumulator.addSamples(samples.data(), samples.size());
            const auto energy = accumulator.result().energy;
            EnergyInterval interval;
            interval.sampleCount = energy.sampleCount;
            interval.sumSquaredFullScale = energy.sumSquaredFullScale;
            interval.peakFullScale = energy.peakFullScale;
            interval.clippedSampleCount = energy.clippedSampleCount;
            QVERIFY(archive.append({interval}));
            SourceArchiveClosure closure;
            closure.sourceId = start.sourceId;
            closure.sourceSnapshot = start.sourceSnapshot;
            closure.channelCount = 2;
            closure.channel = 1;
            closure.observedFrames = samples.size();
            QVERIFY(archive.finalize(closure));
            QVERIFY(archive.recordFieldCheck(accumulator.result()));
        };
        const auto capturePath = directory.filePath("capture");
        writeCheck(point, sessionId, capturePath, 200);
        const auto inspected = workspace.inspectCapturedPreCheck(pointId, capturePath);
        QVERIFY2(!inspected.isEmpty(), qPrintable(workspace.lastError()));
        // The calibrator fixes the clip level, so the profile shortfall is known before applying the gain.
        const auto range = inspected.value("measurementRange").toMap();
        if (scenario == "clipped" || scenario == "no-stability") {
            QVERIFY(range.isEmpty());
        } else {
            QVERIFY(std::abs(range.value("clipLevelDb").toDouble() - (94.0 - 20 * std::log10(double(0.0025f)))) < 1e-9);
            QCOMPARE(range.value("sufficient").toBool(), false);
            QCOMPARE(range.value("shortfalls").toList().size(), 1);
        }
        auto documentation = preCheck();
        documentation["observedUtc"] = QDateTime::currentDateTimeUtc().addSecs(-10).toString(Qt::ISODateWithMs);
        documentation["confirmedForThisMeasurement"] = true;
        QVERIFY(workspace.recordCapturedPreCheck(pointId, capturePath, inspected.value("digest").toString(), documentation));
        point = workspace.sessions().last().toMap().value("points").toList().first().toMap();
        QVERIFY(!point.value("checks").toList().last().toMap().value("observation").toMap().contains("measurementRange"));
        const auto originalChecks = point.value("checks");
        const auto checkId = point.value("checks").toList().last().toMap().value("id").toString();
        if (scenario == "changed-source")
            currentSource["gain"] = 1.0;
        const auto beforeSource = currentSource;
        if (scenario == "audit-failure") {
            withDatabase(dbPath, [&](QSqlDatabase database) {
                QVERIFY(QSqlQuery(database).exec(
                    "CREATE TRIGGER reject_gain_event BEFORE INSERT ON events "
                    "WHEN NEW.kind='acoustic-gain-adjusted' BEGIN SELECT RAISE(FAIL,'Injected gain audit failure'); END"));
            });
        }
        const auto replacement = workspace.applyCapturedGain(pointId, checkId, scenario != "confirmation");
        if (scenario != "valid") {
            QVERIFY(replacement.isEmpty());
            QVERIFY(!workspace.lastError().isEmpty());
            QCOMPARE(currentSource, beforeSource);
            QCOMPARE(countRows(dbPath, "sessions"), 1);
            QCOMPARE(adjustments, scenario == "audit-failure" ? 2 : 0);
            QVERIFY(workspace.reload());
            QCOMPARE(workspace.sessions().first().toMap().value("state").toString(), "preparing");
            QCOMPARE(workspace.jobs().first().toMap().value("points").toList().first().toMap()
                         .value("chain").toMap().value("sourceSnapshot").toMap(), originalSource.toVariantMap());
            return;
        }
        QCOMPARE(adjustments, 1);
        QCOMPARE(workspace.sessions().size(), 1);
        QCOMPARE(replacement.value("id").toString(), sessionId);
        QCOMPARE(replacement.value("state").toString(), "preparing");
        const auto newPoint = replacement.value("points").toList().first().toMap();
        QCOMPARE(newPoint.value("id").toString(), pointId);
        const auto keptChecks = newPoint.value("checks").toList();
        QCOMPARE(keptChecks.size(), originalChecks.toList().size());
        for (const auto &check : keptChecks)
            QVERIFY(check.toMap().value("outdated").toBool());
        QCOMPARE(newPoint.value("preCheckStatus").toString(), "missing");
        QVERIFY(workspace.applyCapturedGain(pointId, checkId, true).isEmpty());
        QCOMPARE(adjustments, 1);
        const auto calibration = newPoint.value("snapshot").toMap().value("chain").toMap().value("acousticCalibration").toMap();
        const auto scale = calibration.value("pascalsPerFullScale").toDouble();
        const auto expectedScale = math::Calibration::referencePressurePa * std::pow(10.0, 94.0 / 20) / double(0.0025f);
        QVERIFY(std::abs(scale - expectedScale) < expectedScale * 1e-12);
        QCOMPARE(calibration.value("checkId").toString(), checkId);
        withDatabase(dbPath, [&](QSqlDatabase database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("SELECT payload FROM events WHERE kind='acoustic-gain-adjusted'"));
            QVERIFY(query.next());
            const auto payload = QJsonDocument::fromJson(query.value(0).toByteArray()).object();
            QCOMPARE(payload.value("oldGainDb").toDouble(), originalSource.value("gain").toDouble());
            QCOMPARE(payload.value("newGainDb").toDouble(), currentSource.value("gain").toDouble());
            QCOMPARE(payload.value("outdatedCheckIds").toArray().size(), keptChecks.size());
            QVERIFY(!query.next());
        });
        const auto newSessionId = sessionId;
        const auto newPointId = pointId;
        QVERIFY(workspace.prepareRecording(newSessionId, {{newPointId, scale}}, true).isEmpty());
        const auto request = workspace.prepareAcousticCheck(newPointId, "pre", 94, 1, 3);
        QVERIFY2(!request.isEmpty(), qPrintable(workspace.lastError()));
        QCOMPARE(request.value("points").toList().first().toMap().value("pascalsPerFullScale").toDouble(), scale);
        QVERIFY(workspace.prepareAcousticCheck(newPointId, "post", 94, 1, 3).isEmpty());
        QVERIFY(workspace.prepareAcousticCheck(newPointId, "pre", 94, 5000, 3).isEmpty());
        QVERIFY(workspace.prepareAcousticCheck(newPointId, "pre", 94, 1, 301).isEmpty());
        const auto controlPath = directory.filePath("control");
        const auto wrongScalePath = directory.filePath("wrong-scale");
        writeCheck(newPoint, newSessionId, wrongScalePath, scale * 2);
        QVERIFY(workspace.inspectCapturedPreCheck(newPointId, wrongScalePath).isEmpty());
        writeCheck(newPoint, newSessionId, controlPath, scale);
        const auto control = workspace.inspectCapturedPreCheck(newPointId, controlPath);
        QVERIFY(std::abs(control.value("evidence").toMap().value("deviationDb").toDouble()) < 1e-12);
        // The synthetic observation spans three seconds; retain real chronology at confirmation.
        QTest::qWait(3050);
        documentation["observedUtc"] = QDateTime::currentDateTimeUtc().addSecs(-3).toString(Qt::ISODateWithMs);
        QVERIFY2(workspace.recordCapturedPreCheck(newPointId, controlPath, control.value("digest").toString(), documentation),
                 qPrintable(workspace.lastError()));
        QVERIFY(workspace.prepareRecording(newSessionId, {{newPointId, scale * 2}}, true).isEmpty());
        QVERIFY2(!workspace.prepareRecording(newSessionId, {{newPointId, scale}}, true).isEmpty(),
                 qPrintable(workspace.lastError()));
        Workspace reopened(dbPath);
        QVERIFY(reopened.initialize());
        QCOMPARE(reopened.sessions().size(), 1);
    }

    void unsupportedInputRatesDoNotFreezeOrImportEvidence()
    {
        using namespace soundlevel;
        QTemporaryDir directory;
        const auto databasePath = directory.filePath("workspace.sqlite");
        Workspace workspace(databasePath);
        QVERIFY(workspace.initialize());
        const auto sessionId = addPreparedSession(workspace);
        QVERIFY(!sessionId.isEmpty());
        const auto pointId = workspace.sessions().first().toMap().value("points").toList()
                                 .first().toMap().value("id").toString();
        int rate = 3999;
        workspace.setRecordingSourceResolver([&](const QString &, const QJsonObject &,
                                                  QJsonObject &binding, QString &) {
            binding = {{"device", "existing"}, {"channel", 1}, {"channels", 2}, {"sampleRate", rate}};
            return true;
        });
        const auto eventsBefore = countRows(databasePath, "events");
        const QVariantMap signal{{"kind", "external-pink-noise"}, {"unchangedConfirmed", true}};
        for (const auto invalidRate : {3999, 1536001}) {
            rate = invalidRate;
            QVERIFY(workspace.prepareAcousticCheck(pointId, "pre", 94, 1000, 3).isEmpty());
            QVERIFY(workspace.lastError().contains("sample rate"));
            QVERIFY(workspace.prepareLocationCheck(pointId, "measurement", "FOH", 15, signal).isEmpty());
            QVERIFY(workspace.lastError().contains("sample rate"));
            QVERIFY(workspace.prepareRecording(sessionId, {{pointId, 2.0}}, true).isEmpty());
            QVERIFY(workspace.lastError().contains("sample rate"));
        }
        QCOMPARE(countRows(databasePath, "events"), eventsBefore);
        QCOMPARE(workspace.sessions().first().toMap().value("state").toString(), "preparing");

        const auto checkPath = directory.filePath("low-rate-check");
        const auto writeLowRateArchive = [&](const QString &path) {
            TimeSeriesArchive archive(path, {QUuid(sessionId), QUuid(pointId), 3999, 2.0});
            QVERIFY(archive.open());
            EnergyInterval interval;
            interval.sampleCount = 1;
            interval.sumSquaredFullScale = 0.25;
            interval.peakFullScale = 0.5;
            QVERIFY(archive.append({interval}));
        };
        writeLowRateArchive(checkPath);
        QVERIFY(workspace.inspectCapturedPreCheck(pointId, checkPath).isEmpty());
        QVERIFY(workspace.lastError().contains("sample rate"));

        rate = 4000;
        QVERIFY2(!workspace.prepareAcousticCheck(pointId, "pre", 94, 1000, 3).isEmpty(),
                 qPrintable(workspace.lastError()));
        QVERIFY2(!workspace.prepareLocationCheck(pointId, "measurement", "FOH", 15, signal).isEmpty(),
                 qPrintable(workspace.lastError()));
        const auto request = workspace.prepareRecording(sessionId, {{pointId, 2.0}}, true);
        QVERIFY2(!request.isEmpty(), qPrintable(workspace.lastError()));
        const auto root = directory.filePath("low-rate-recording");
        writeLowRateArchive(QDir(root).filePath(pointId));
        QFile chunk(QDir(root).filePath(pointId + "/00000000000000000000.ofmts"));
        QVERIFY(chunk.open(QIODevice::ReadOnly));
        const auto original = chunk.readAll();
        chunk.close();
        const auto now = QDateTime::currentDateTimeUtc();
        QFile manifest(QDir(root).filePath("session.json"));
        QVERIFY(manifest.open(QIODevice::WriteOnly));
        const QJsonObject terminal{{"schema", 1}, {"kind", "unvalidated-recording"},
            {"sessionId", sessionId}, {"request", QJsonObject::fromVariantMap(request)}, {"state", "stopped"},
            {"startedUtc", now.addSecs(-2).toString(Qt::ISODateWithMs)},
            {"updatedUtc", now.addSecs(-1).toString(Qt::ISODateWithMs)}};
        QVERIFY(manifest.write(QJsonDocument(terminal).toJson()) > 0);
        manifest.close();
        QVERIFY(!workspace.importRecordedSession(sessionId, root));
        QVERIFY(workspace.lastError().contains("sample rate"));
        QCOMPARE(workspace.sessions().first().toMap().value("state").toString(), "recording-requested");
        QVERIFY(chunk.open(QIODevice::ReadOnly));
        QCOMPARE(chunk.readAll(), original);
    }

    void recordingRequestsFreezePreparationWithoutClaimingAcquisition()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        soundlevel::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        const auto sessionId = addPreparedSession(workspace);
        QVERIFY(!sessionId.isEmpty());
        const auto point = workspace.sessions().last().toMap().value("points").toList().first().toMap();
        const auto pointId = point.value("id").toString();
        QVERIFY(workspace.prepareRecording(sessionId, {{pointId, 2.0}}, true).isEmpty());
        workspace.setRecordingSourceResolver([](const QString &, const QJsonObject &, QJsonObject &, QString &error) {
            error = "Existing source changed or uses unsupported ASIO";
            return false;
        });
        QVERIFY(workspace.prepareRecording(sessionId, {{pointId, 2.0}}, true).isEmpty());
        QVERIFY(workspace.lastError().contains("Existing source changed"));
        QCOMPARE(workspace.sessions().last().toMap().value("state").toString(), "preparing");
        workspace.setRecordingSourceResolver([](const QString &, const QJsonObject &snapshot,
                                                QJsonObject &binding, QString &error) {
            if (snapshot != QJsonObject::fromVariantMap(chain().value("sourceSnapshot").toMap())) {
                error = "Snapshot mismatch";
                return false;
            }
            binding = {{"device", "existing"}, {"channel", 1}, {"channels", 2}, {"sampleRate", 48000}};
            return true;
        });
        QVERIFY(workspace.prepareRecording(sessionId, {{pointId, 2.0}}, false).isEmpty());
        QVERIFY(workspace.prepareRecording(sessionId, {}, true).isEmpty());
        QVERIFY(workspace.prepareRecording(sessionId, {{pointId, "2"}}, true).isEmpty());
        QVERIFY(workspace.prepareRecording(sessionId, {{pointId, -1.0}}, true).isEmpty());
        QVERIFY(workspace.prepareRecording(sessionId, {{pointId, 2.0}}, true, 2).isEmpty());
        QVERIFY(workspace.recordExternalPreCheck(pointId, preCheck()));
        const auto request = workspace.prepareRecording(sessionId, {{pointId, 2.0}}, true);
        QVERIFY2(!request.isEmpty(), qPrintable(workspace.lastError()));
        QCOMPARE(request.value("sessionId").toString(), sessionId);
        QCOMPARE(request.value("shortLeqWindowMinutes").toInt(), 1);
        QVERIFY(!request.value("measurementTimeZone").toString().isEmpty());
        QCOMPARE(request.value("points").toList().first().toMap().value("pascalsPerFullScale").toDouble(), 2.0);
        QCOMPARE(request.value("preparation").toMap().value("points").toList().first().toMap().value("checks").toList().size(), 1);
        QCOMPARE(workspace.sessions().last().toMap().value("state").toString(), "recording-requested");
        QCOMPARE(workspace.sessions().last().toMap().value("recording").toBool(), false);
        QVERIFY(!workspace.cancelPreparation(sessionId, "Too late"));
        QVERIFY(!workspace.recordExternalPreCheck(pointId, preCheck()));
        QVERIFY(workspace.inspectCapturedPreCheck(pointId, directory.path()).isEmpty());
        QVERIFY(workspace.lastError().contains("frozen"));
        QVERIFY(workspace.prepareRecording(sessionId, {{pointId, 3.0}}, true).isEmpty());
        QCOMPARE(workspace.recordingRequest(sessionId), request);
        QVERIFY(workspace.exportPreparationReport(sessionId, QUrl::fromLocalFile(directory.path()), "en").isEmpty());
        soundlevel::Workspace reloaded(path);
        QVERIFY(reloaded.initialize());
        QCOMPARE(reloaded.recordingRequest(sessionId), request);
        QCOMPARE(reloaded.sessions().last().toMap().value("state").toString(), "recording-requested");
    }

    void eventAudioRequiresAnOptInBudgetAndSupportedProfile()
    {
        QTemporaryDir directory;
        soundlevel::Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());
        const auto unsupported = addPreparedSession(workspace);
        workspace.setRecordingSourceResolver([](const QString &, const QJsonObject &, QJsonObject &binding, QString &) {
            binding = {{"device", "fixture"}, {"channel", 0}, {"channels", 1}, {"sampleRate", 8000}};
            return true;
        });
        const auto unsupportedPoint = workspace.sessions().last().toMap().value("points").toList().first().toMap()
                                          .value("id").toString();
        QVERIFY(workspace.prepareRecording(unsupported, {{unsupportedPoint, 2.0}}, true, 1, true).isEmpty());
        QVERIFY(workspace.lastError().contains("supported threshold"));
        const QVariantList rules{QVariantMap{{"id", "peak"}, {"metric", "sampledPeakCDb"},
                                            {"comparison", "less-or-equal"}, {"limitDb", 90.0}}};
        QVERIFY(workspace.createJob("Stage", "custom", rules, "Event threshold"));
        const auto jobId = workspace.jobs().last().toMap().value("id").toString();
        QVERIFY(workspace.addPoint(jobId, "FOH", QUuid::createUuid().toString(), chain()));
        QVERIFY(workspace.prepareSession(jobId, "Show", "Operator"));
        const auto session = workspace.sessions().last().toMap();
        const auto id = session.value("id").toString();
        const auto pointId = session.value("points").toList().first().toMap().value("id").toString();
        QVERIFY(workspace.prepareRecording(id, {{pointId, 2.0}}, true, 1, true, 47).isEmpty());
        const auto request = workspace.prepareRecording(id, {{pointId, 2.0}}, true, 1, true, 2 * 1024 * 1024);
        QVERIFY2(!request.isEmpty(), qPrintable(workspace.lastError()));
        const auto options = request.value("eventAudio").toMap();
        QCOMPARE(options.value("enabled").toBool(), true);
        QCOMPARE(options.value("budgetBytes").toString(), QString("2097152"));
        QCOMPARE(workspace.recordingRequest(id), request);
    }

    void recordingRequestAuditFailureDoesNotFreezePreparation()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        soundlevel::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        const auto sessionId = addPreparedSession(workspace);
        QVERIFY(!sessionId.isEmpty());
        const auto id = workspace.sessions().last().toMap().value("points").toList().first().toMap().value("id").toString();
        workspace.setRecordingSourceResolver([](const QString &, const QJsonObject &, QJsonObject &binding, QString &) {
            binding = {{"device", "existing"}, {"channel", 1}, {"channels", 2}, {"sampleRate", 48000}};
            return true;
        });
        withDatabase(path, [](QSqlDatabase &database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("CREATE TRIGGER reject_start BEFORE INSERT ON events "
                               "WHEN NEW.kind='session-recording-requested' BEGIN SELECT RAISE(FAIL,'blocked'); END"));
        });
        QVERIFY(workspace.prepareRecording(sessionId, {{id, 2.0}}, true).isEmpty());
        QVERIFY(workspace.lastError().contains("blocked"));
        QCOMPARE(workspace.sessions().last().toMap().value("state").toString(), "preparing");
        QVERIFY(workspace.cancelPreparation(sessionId, "Still unused"));
    }

    void documentingCapturedPreCheck_data()
    {
        QTest::addColumn<QString>("scenario");
        for (const auto *name : {"valid", "failed-acoustics", "wrong-session", "wrong-point", "wrong-source",
                                 "wrong-snapshot", "post", "pending", "no-intent", "digest", "operator",
                                 "calibrator", "confirmation", "old-time", "future-time", "cancelled",
                                 "changed-after-preview", "event-failure"})
            QTest::newRow(name) << QString::fromLatin1(name);
    }

    void documentingCapturedPreCheck()
    {
        using namespace soundlevel;
        QFETCH(QString, scenario);
        QTemporaryDir directory;
        const auto dbPath = directory.filePath("workspace.sqlite");
        Workspace workspace(dbPath);
        QVERIFY(workspace.initialize());
        const auto sessionId = addPreparedSession(workspace);
        QVERIFY(!sessionId.isEmpty());
        const auto point = workspace.sessions().last().toMap().value("points").toList().first().toMap();
        const auto pointId = point.value("id").toString();
        const auto snapshot = point.value("snapshot").toMap();
        const auto observed = QDateTime::currentDateTimeUtc();
        const auto archivePath = directory.filePath("capture");
        {
            TimeSeriesFormat format{QUuid(sessionId), QUuid(pointId), 48000, 2.0};
            if (scenario == "wrong-session") format.sessionId = QUuid::createUuid();
            if (scenario == "wrong-point") format.sessionPointId = QUuid::createUuid();
            TimeSeriesArchive archive(archivePath, format);
            QVERIFY(archive.open());
            SourceArchiveStart start{QUuid(snapshot.value("sourceId").toString()),
                                     QJsonObject::fromVariantMap(chain().value("sourceSnapshot").toMap()), 2, 1,
                                     FieldCheckConfiguration{}};
            if (scenario == "wrong-source") start.sourceId = QUuid::createUuid();
            if (scenario == "wrong-snapshot") start.sourceSnapshot.insert("gain", 42);
            if (scenario == "post") start.fieldCheck->phase = FieldCheckConfiguration::Phase::Post;
            const auto configuration = *start.fieldCheck;
            if (scenario == "no-intent") start.fieldCheck.reset();
            QVERIFY(archive.recordSourceStart(start));
            const float value = scenario == "failed-acoustics" ? 1.0f : 0.25f;
            FieldCheckAccumulator check(48000, 2.0, configuration);
            const std::vector<float> samples(48, value);
            check.addSamples(samples.data(), samples.size());
            EnergyInterval interval;
            interval.sampleCount = 48;
            interval.sumSquaredFullScale = check.result().energy.sumSquaredFullScale;
            interval.peakFullScale = value;
            interval.clippedSampleCount = check.result().energy.clippedSampleCount;
            QVERIFY(archive.append({interval}));
            SourceArchiveClosure closure;
            closure.sourceId = start.sourceId;
            closure.sourceSnapshot = start.sourceSnapshot;
            closure.channelCount = start.channelCount;
            closure.channel = start.channel;
            closure.observedFrames = 48;
            QVERIFY(archive.finalize(closure));
            if (scenario != "pending")
                QVERIFY(archive.recordFieldCheck(check.result()));
        }
        QTest::qWait(5);
        if (scenario == "cancelled")
            QVERIFY(workspace.cancelPreparation(sessionId, "Test cancellation"));
        const auto preview = workspace.inspectCapturedPreCheck(pointId, archivePath);
        const bool inspectable = scenario == "valid" || scenario == "failed-acoustics" ||
            scenario == "digest" || scenario == "operator" || scenario == "calibrator" ||
            scenario == "confirmation" || scenario == "old-time" || scenario == "future-time" ||
            scenario == "changed-after-preview" || scenario == "event-failure";
        QCOMPARE(!preview.isEmpty(), inspectable);
        auto documentation = preCheck();
        documentation.insert("observedUtc", observed.toString(Qt::ISODateWithMs));
        documentation.insert("confirmedForThisMeasurement", true);
        if (scenario == "operator") documentation.insert("operatorName", "");
        if (scenario == "calibrator") documentation.insert("calibrator", "Another calibrator");
        if (scenario == "confirmation") documentation.insert("confirmedForThisMeasurement", false);
        if (scenario == "old-time") documentation.insert("observedUtc", observed.addDays(-1).toString(Qt::ISODateWithMs));
        if (scenario == "future-time") documentation.insert("observedUtc", observed.addDays(1).toString(Qt::ISODateWithMs));
        if (scenario == "changed-after-preview") {
            QFile file(QDir(archivePath).filePath("field-check.ofmfc"));
            QVERIFY(file.open(QIODevice::ReadWrite));
            const auto bytes = file.readAll();
            QVERIFY(file.seek(bytes.size() - 1));
            QCOMPARE(file.write(QByteArray(1, char(bytes.back() ^ 1))), qint64(1));
        }
        if (scenario == "event-failure")
            withDatabase(dbPath, [&](QSqlDatabase database) {
                QVERIFY(QSqlQuery(database).exec(
                    "CREATE TRIGGER reject_captured_event BEFORE INSERT ON events "
                    "WHEN NEW.kind='captured-pre-check-documented' "
                    "BEGIN SELECT RAISE(FAIL,'Injected audit event failure'); END"));
            });
        const auto digest = scenario == "digest" ? QString("wrong") : preview.value("digest").toString();
        const auto beforeEvents = countRows(dbPath, "events");
        const bool expected = scenario == "valid" || scenario == "failed-acoustics";
        QCOMPARE(workspace.recordCapturedPreCheck(pointId, archivePath, digest, documentation), expected);
        QCOMPARE(countRows(dbPath, "field_checks"), expected ? 1 : 0);
        QCOMPARE(countRows(dbPath, "events"), beforeEvents + (expected ? 1 : 0));
        if (!expected) {
            QVERIFY(!workspace.lastError().isEmpty());
            return;
        }
        QVERIFY(!workspace.recordCapturedPreCheck(pointId, archivePath, digest, documentation));
        QCOMPARE(countRows(dbPath, "field_checks"), 1);
        QCOMPARE(countRows(dbPath, "events"), beforeEvents + 1);
        const auto checks = workspace.sessions().last().toMap().value("points").toList().first().toMap().value("checks").toList();
        const auto record = checks.first().toMap().value("observation").toMap();
        QCOMPARE(record.value("kind").toString(), "captured-observation");
        QCOMPARE(record.value("assessment").toString(), "unassessed");
        QCOMPARE(record.value("capturedDigest").toString(), digest);
        QCOMPARE(record.value("evidence").toMap(), preview.value("evidence").toMap());
        QCOMPARE(record.value("levelsAvailable").toBool(), scenario != "failed-acoustics");
        auto correction = preCheck();
        correction.insert("supersedesId", checks.first().toMap().value("id"));
        correction.insert("reason", "Cannot overwrite captured evidence");
        QVERIFY(!workspace.recordExternalPreCheck(pointId, correction));
        QVERIFY(workspace.reload());
        QCOMPARE(countRows(dbPath, "field_checks"), 1);
        QVERIFY(QFile::remove(QDir(archivePath).filePath("field-check.ofmfc")));
        Workspace reopened(dbPath);
        QVERIFY(reopened.initialize());
        const auto retained = reopened.sessions().last().toMap().value("points").toList().first().toMap()
                                  .value("checks").toList().first().toMap().value("observation").toMap();
        QCOMPARE(retained, record);
    }

    void onlyImplementedProfilesAreSelectable()
    {
        soundlevel::Workspace workspace("unused.sqlite");
        QVERIFY(workspace.profiles().size() >= 2);
        for (const auto &entry : workspace.profiles()) {
            const auto profile = entry.toMap();
            QVERIFY(profile.value("id") != "audience-de");
            QVERIFY(profile.value("id") != "immission-de");
            QVERIFY(profile.value("id") != "occupational-eu");
            const auto revision = profile.value("id") == "eu-2003-10-ec" ? 4 : 3;
            QVERIFY(profile.value("revision").toInt() == revision || profile.value("id") == "custom");
            QVERIFY(!profile.contains("limit"));
        }
    }

    void persistsJobsPointsAndProfileSnapshot()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath("workspace.sqlite");
        QString jobId;
        const auto sourceId = QUuid::createUuid().toString();
        {
            soundlevel::Workspace workspace(path);
            QVERIFY(workspace.initialize());
            QVERIFY(workspace.ready());
            QVERIFY(workspace.jobs().isEmpty());
            QVERIFY(workspace.createJob("  Festival  ", "din15905-5-2022"));
            const auto job = workspace.jobs().first().toMap();
            QCOMPARE(job.value("name").toString(), "Festival");
            jobId = job.value("id").toString();
            QVERIFY(!QUuid(jobId).isNull());
            QVERIFY(job.value("createdUtc").toString().endsWith('Z'));
            QCOMPARE(job.value("state").toString(), "draft");
            QVERIFY(workspace.addPoint(jobId, "  Front of house  ", sourceId, chain()));
            QVERIFY(workspace.lastError().isEmpty());
        }
        {
            soundlevel::Workspace workspace(path);
            QVERIFY(workspace.initialize());
            const auto job = workspace.jobs().first().toMap();
            QCOMPARE(job.value("id").toString(), jobId);
            QCOMPARE(job.value("profile").toMap().value("id").toString(), "din15905-5-2022");
            QCOMPARE(job.value("profile").toMap().value("revision").toInt(), 3);
            const auto point = job.value("points").toList().first().toMap();
            QCOMPARE(point.value("name").toString(), "Front of house");
            QCOMPARE(QUuid(point.value("sourceId").toString()), QUuid(sourceId));
            QCOMPARE(point.value("chain").toMap(), chain());
        }
        QCOMPARE(countRows(path, "events"), 2);
    }

    void refusesInvalidInputsWithoutWrites()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        soundlevel::Workspace workspace(path);
        QVERIFY(!workspace.createJob("Job", "custom"));
        QVERIFY(!workspace.lastError().isEmpty());
        QVERIFY(workspace.initialize());
        QVERIFY(!workspace.createJob(" \t ", "custom"));
        QVERIFY(!workspace.createJob("Job", "invented"));
        QVERIFY(workspace.jobs().isEmpty());
        QVERIFY(workspace.createJob("Job", "custom"));
        const auto id = workspace.jobs().first().toMap().value("id").toString();
        const auto source = QUuid::createUuid().toString();
        QVERIFY(!workspace.addPoint("missing", "Point", source, chain()));
        QVERIFY(!workspace.addPoint(id, "", source, chain()));
        QVERIFY(!workspace.addPoint(id, "Point", "invalid-source", chain()));
        QVERIFY(!workspace.addPoint(id, "Point", source, {}));
        auto missingCalibrator = chain();
        missingCalibrator["calibrator"] = " ";
        QVERIFY(!workspace.addPoint(id, "Point", source, missingCalibrator));
        QCOMPARE(countRows(path, "points"), 0);
        QCOMPARE(countRows(path, "events"), 1);
    }

    void archiveRetainsDataAndRejectsChanges()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        soundlevel::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        QVERIFY(workspace.createJob("Job", "custom"));
        const auto id = workspace.jobs().first().toMap().value("id").toString();
        const auto source = QUuid::createUuid().toString();
        QVERIFY(workspace.addPoint(id, "Point", source, chain()));
        QVERIFY(workspace.archiveDraft(id));
        QCOMPARE(workspace.jobs().first().toMap().value("state").toString(), "archived");
        QVERIFY(!workspace.addPoint(id, "Other", source, chain()));
        QVERIFY(!workspace.archiveDraft(id));
        QVERIFY(!workspace.archiveDraft("missing"));
        QCOMPARE(countRows(path, "jobs"), 1);
        QCOMPARE(countRows(path, "points"), 1);
        QCOMPARE(countRows(path, "events"), 3);
    }

    void journalFailureRollsBackJob()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        soundlevel::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        withDatabase(path, [](QSqlDatabase &database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("CREATE TRIGGER reject_event BEFORE INSERT ON events "
                               "BEGIN SELECT RAISE(FAIL,'journal test failure'); END"));
        });
        QVERIFY(!workspace.createJob("Must not persist", "custom"));
        QVERIFY(workspace.lastError().contains("journal test failure"));
        QVERIFY(workspace.jobs().isEmpty());
        QCOMPARE(countRows(path, "jobs"), 0);
        QCOMPARE(countRows(path, "events"), 0);
    }

    void concurrentViewsObserveSameDataAndArchivedState()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        soundlevel::Workspace first(path), second(path);
        QVERIFY(first.initialize());
        QVERIFY(second.initialize());
        QVERIFY(first.createJob("Shared job", "custom"));
        QVERIFY(second.reload());
        QCOMPARE(second.jobs(), first.jobs());
        const auto id = first.jobs().first().toMap().value("id").toString();
        QVERIFY(second.archiveDraft(id));
        QVERIFY(!first.addPoint(id, "Point", QUuid::createUuid().toString(), chain()));
        QVERIFY(first.reload());
        QCOMPARE(first.jobs(), second.jobs());
    }

    void journalFailureRollsBackPointAndArchive()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        soundlevel::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        QVERIFY(workspace.createJob("Job", "custom"));
        const auto id = workspace.jobs().first().toMap().value("id").toString();
        withDatabase(path, [](QSqlDatabase &database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("CREATE TRIGGER reject_event BEFORE INSERT ON events "
                               "BEGIN SELECT RAISE(FAIL,'journal test failure'); END"));
        });
        QVERIFY(!workspace.addPoint(id, "Point", QUuid::createUuid().toString(), chain()));
        QVERIFY(!workspace.archiveDraft(id));
        QVERIFY(workspace.reload());
        QCOMPARE(workspace.jobs().first().toMap().value("state").toString(), "draft");
        QCOMPARE(countRows(path, "points"), 0);
        QCOMPARE(countRows(path, "events"), 1);
    }

    void incompleteSchemaIsNotAcceptedAsEmptyWorkspace()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        withDatabase(path, [](QSqlDatabase &database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("CREATE TABLE jobs (id TEXT, name TEXT, profile TEXT, created_utc TEXT, state TEXT)"));
            QVERIFY(query.exec("PRAGMA user_version=4"));
        });
        soundlevel::Workspace workspace(path);
        QVERIFY(!workspace.initialize());
        QVERIFY(!workspace.ready());
        QVERIFY(!workspace.lastError().isEmpty());
    }

    void damagedProfileDisablesWorkspace()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        soundlevel::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        QVERIFY(workspace.createJob("Job", "custom"));
        withDatabase(path, [](QSqlDatabase &database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("UPDATE jobs SET profile='invalid json'"));
        });
        QVERIFY(!workspace.reload());
        QVERIFY(!workspace.ready());
        QVERIFY(!workspace.createJob("Other", "custom"));
    }

    void databaseOpenErrorsAreReported()
    {
        QTemporaryDir directory;
        soundlevel::Workspace empty("");
        QVERIFY(!empty.initialize());
        QVERIFY(!empty.lastError().isEmpty());
        soundlevel::Workspace directoryAsDatabase(directory.path());
        QVERIFY(!directoryAsDatabase.initialize());
        QVERIFY(!directoryAsDatabase.ready());
        QVERIFY(!directoryAsDatabase.lastError().isEmpty());
    }

    void sessionsSnapshotChainsAndNeverCopyChecks()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        QString firstSessionId;
        QVariantMap firstPoint;
        {
            soundlevel::Workspace workspace(path);
            QVERIFY(workspace.initialize());
            firstSessionId = addPreparedSession(workspace);
            QVERIFY(!firstSessionId.isEmpty());
            const auto first = workspace.sessions().first().toMap();
            QCOMPARE(first.value("state").toString(), "preparing");
            QCOMPARE(first.value("recording").toBool(), false);
            QCOMPARE(first.value("evidenceStatus").toString(), "unvalidated");
            firstPoint = first.value("points").toList().first().toMap();
            QCOMPARE(firstPoint.value("snapshot").toMap().value("chain").toMap(), chain());
            QCOMPARE(firstPoint.value("preCheckStatus").toString(), "missing");
            QVERIFY(workspace.recordExternalPreCheck(firstPoint.value("id").toString(), preCheck()));
            const auto jobId = first.value("jobId").toString();
            QVERIFY(workspace.addPoint(jobId, "Later point", QUuid::createUuid().toString(), chain()));
            QVERIFY(workspace.prepareSession(jobId, "Second measurement", "Other operator"));
            const auto firstReloaded = workspace.sessions().first().toMap();
            QCOMPARE(firstReloaded.value("points").toList().size(), 1);
            const auto second = workspace.sessions().last().toMap();
            QCOMPARE(second.value("points").toList().size(), 2);
            for (const auto &entry : second.value("points").toList()) {
                const auto point = entry.toMap();
                QCOMPARE(point.value("checks").toList().size(), 0);
                QCOMPARE(point.value("preCheckStatus").toString(), "missing");
                QCOMPARE(point.value("postCheckStatus").toString(), "missing");
            }
        }
        soundlevel::Workspace reopened(path);
        QVERIFY(reopened.initialize());
        QCOMPARE(reopened.sessions().size(), 2);
        const auto first = reopened.sessions().first().toMap();
        QCOMPARE(first.value("id").toString(), firstSessionId);
        const auto point = first.value("points").toList().first().toMap();
        QCOMPARE(point.value("preCheckStatus").toString(), "unassessed");
        QCOMPARE(point.value("postCheckStatus").toString(), "missing");
        const auto observation = point.value("checks").toList().first().toMap().value("observation").toMap();
        QCOMPARE(observation.value("assessment").toString(), "unassessed");
        QCOMPARE(observation.value("kind").toString(), "external-observation");
        QVERIFY(std::abs(observation.value("deviationDb").toDouble() - 0.2) < 1e-10);
    }

    void hardwareInputGainChangesInvalidateAcousticCalibration()
    {
        QTemporaryDir directory;
        soundlevel::Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());

        QJsonObject originalSource{
            {"gain", 0},
            {"hardwareInputGainSnapshot", QJsonObject{{"deviceKey", "usb-mic"},
                                                       {"controlId", "input-volume-db:device"},
                                                       {"valueDb", -5.0}}}
        };
        auto currentSource = originalSource;
        currentSource["hardwareInputGainSnapshot"] =
            QJsonObject{{"deviceKey", "usb-mic"}, {"controlId", "input-volume-db:device"}, {"valueDb", -3.0}};
        auto measurementChain = chain();
        measurementChain["sourceSnapshot"] = originalSource.toVariantMap();
        measurementChain["acousticCalibration"] = QVariantMap{{"pascalsPerFullScale", 200.0}};

        QVERIFY(workspace.createJob("Input gain test", "custom"));
        const auto jobId = workspace.jobs().last().toMap().value("id").toString();
        QVERIFY(workspace.addPoint(jobId, "Point", QUuid::createUuid().toString(), measurementChain));
        workspace.setSourceSnapshotReader([&](const QString &, QJsonObject &snapshot, QString &) {
            snapshot = currentSource;
            return true;
        });
        QVERIFY(workspace.prepareSession(jobId, "Measurement", "Operator"));

        const auto point = workspace.sessions().last().toMap().value("points").toList().first().toMap();
        const auto updatedChain = point.value("snapshot").toMap().value("chain").toMap();
        QVERIFY(!updatedChain.contains("acousticCalibration"));
        QCOMPARE(updatedChain.value("sourceSnapshot").toMap(), currentSource.toVariantMap());
    }

    void invalidSessionPreparationHasNoSideEffects()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        soundlevel::Workspace workspace(path);
        QVERIFY(!workspace.prepareSession("missing", "Measurement", "Operator"));
        QVERIFY(workspace.initialize());
        QVERIFY(workspace.createJob("Job", "custom"));
        const auto jobId = workspace.jobs().first().toMap().value("id").toString();
        QVERIFY(!workspace.prepareSession(jobId, "Measurement", "Operator"));
        QVERIFY(workspace.addPoint(jobId, "Point", QUuid::createUuid().toString(), chain()));
        QVERIFY(!workspace.prepareSession(jobId, " ", "Operator"));
        QVERIFY(!workspace.prepareSession(jobId, "Measurement", " "));
        QVERIFY(!workspace.prepareSession("missing", "Measurement", "Operator"));
        QVERIFY(workspace.sessions().isEmpty());
        QCOMPARE(countRows(path, "sessions"), 0);
        QCOMPARE(countRows(path, "events"), 2);
    }

    void cancellationWithoutReasonIsAllowed()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        soundlevel::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        const auto sessionId = addPreparedSession(workspace);
        QVERIFY(!sessionId.isEmpty());
        // A preparation that never recorded needs no justification to cancel.
        QVERIFY2(workspace.cancelPreparation(sessionId, ""), qPrintable(workspace.lastError()));
        const auto session = workspace.sessions().first().toMap();
        QCOMPARE(session.value("state").toString(), QString("cancelled"));
        // The cancelled preparation keeps its rows, so its history is not lost.
        QCOMPARE(countRows(path, "sessions"), 1);
        QCOMPARE(countRows(path, "session_points"), 1);
    }

    void cancellationRetainsCheckHistoryAndBlocksEdits()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        soundlevel::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        const auto sessionId = addPreparedSession(workspace);
        QVERIFY(!sessionId.isEmpty());
        const auto session = workspace.sessions().first().toMap();
        const auto pointId = session.value("points").toList().first().toMap().value("id").toString();
        const auto jobId = session.value("jobId").toString();
        QVERIFY(workspace.recordExternalPreCheck(pointId, preCheck()));
        QVERIFY(!workspace.archiveDraft(jobId));
        // The reason is optional: a preparation can be cancelled without one.
        QVERIFY(!workspace.cancelPreparation("missing", "Reason"));
        QVERIFY(workspace.cancelPreparation(sessionId, "Test cancellation"));
        QVERIFY(!workspace.recordExternalPreCheck(pointId, preCheck()));
        QVERIFY(!workspace.cancelPreparation(sessionId, "Again"));
        QVERIFY(workspace.archiveDraft(jobId));
        QVERIFY(!workspace.prepareSession(jobId, "Cannot prepare", "Operator"));
        QCOMPARE(countRows(path, "sessions"), 1);
        QCOMPARE(countRows(path, "session_points"), 1);
        QCOMPARE(countRows(path, "field_checks"), 1);
        QCOMPARE(workspace.sessions().first().toMap().value("state").toString(), "cancelled");
    }

    void externalChecksValidateProvenanceAndNumbers()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        soundlevel::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        QVERIFY(!addPreparedSession(workspace).isEmpty());
        const auto pointId = workspace.sessions().first().toMap().value("points").toList()
                .first().toMap().value("id").toString();
        QVERIFY(!workspace.recordExternalPreCheck("missing", preCheck()));
        for (const auto &key : {"operatorName", "calibrator", "evidenceReference"}) {
            auto check = preCheck();
            check[key] = " ";
            QVERIFY(!workspace.recordExternalPreCheck(pointId, check));
        }
        for (const auto &key : {"referenceDb", "measuredDb", "frequencyHz", "durationSeconds", "stabilityDb"}) {
            auto check = preCheck();
            check[key] = std::numeric_limits<double>::quiet_NaN();
            QVERIFY(!workspace.recordExternalPreCheck(pointId, check));
            check[key] = std::numeric_limits<double>::infinity();
            QVERIFY(!workspace.recordExternalPreCheck(pointId, check));
            check[key] = -1.0;
            QVERIFY(!workspace.recordExternalPreCheck(pointId, check));
            check[key] = "94";
            QVERIFY(!workspace.recordExternalPreCheck(pointId, check));
            check[key] = true;
            QVERIFY(!workspace.recordExternalPreCheck(pointId, check));
        }
        for (const auto &date : {"invalid", "2020-01-01T10:00:00.000Z", "2099-01-01T10:00:00.000Z",
                                 "2020-01-01T10:00:00.000"}) {
            auto check = preCheck();
            check["observedUtc"] = date;
            QVERIFY(!workspace.recordExternalPreCheck(pointId, check));
        }
        auto wrongCalibrator = preCheck();
        wrongCalibrator["calibrator"] = "Another calibrator";
        QVERIFY(!workspace.recordExternalPreCheck(pointId, wrongCalibrator));
        auto unfinishedObservation = preCheck();
        unfinishedObservation["durationSeconds"] = 60.0;
        QVERIFY(!workspace.recordExternalPreCheck(pointId, unfinishedObservation));
        QCOMPARE(countRows(path, "field_checks"), 0);
        QVERIFY(workspace.recordExternalPreCheck(pointId, preCheck()));
    }

    void correctionsAreAppendOnlyAndSessionSpecific()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        soundlevel::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        QVERIFY(!addPreparedSession(workspace).isEmpty());
        const auto session = workspace.sessions().first().toMap();
        const auto pointId = session.value("points").toList().first().toMap().value("id").toString();
        QVERIFY(workspace.recordExternalPreCheck(pointId, preCheck()));
        const auto originalId = workspace.sessions().first().toMap().value("points").toList()
                .first().toMap().value("checks").toList().first().toMap().value("id").toString();
        auto correction = preCheck();
        correction["supersedesId"] = originalId;
        QVERIFY(!workspace.recordExternalPreCheck(pointId, correction));
        correction["reason"] = "Corrected transcription";
        correction["measuredDb"] = 94.1;
        QVERIFY(workspace.recordExternalPreCheck(pointId, correction));
        QVERIFY(!workspace.recordExternalPreCheck(pointId, correction));
        QVERIFY(workspace.prepareSession(session.value("jobId").toString(), "Other", "Operator"));
        const auto otherPoint = workspace.sessions().last().toMap().value("points").toList()
                .first().toMap().value("id").toString();
        QVERIFY(!workspace.recordExternalPreCheck(otherPoint, correction));
        QCOMPARE(countRows(path, "field_checks"), 2);
        const auto checks = workspace.sessions().first().toMap().value("points").toList()
                .first().toMap().value("checks").toList();
        QCOMPARE(checks.first().toMap().value("observation").toMap().value("measuredDb").toDouble(), 94.2);
        QCOMPARE(checks.last().toMap().value("observation").toMap().value("measuredDb").toDouble(), 94.1);
        QCOMPARE(checks.last().toMap().value("supersedesId").toString(), originalId);
    }

    void journalFailureRollsBackSessionsChecksAndCancellation()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        soundlevel::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        QVERIFY(!addPreparedSession(workspace).isEmpty());
        const auto session = workspace.sessions().first().toMap();
        const auto pointId = session.value("points").toList().first().toMap().value("id").toString();
        withDatabase(path, [](QSqlDatabase &database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("CREATE TRIGGER reject_event BEFORE INSERT ON events "
                               "BEGIN SELECT RAISE(FAIL,'journal test failure'); END"));
        });
        QVERIFY(!workspace.prepareSession(session.value("jobId").toString(), "Other", "Operator"));
        QVERIFY(!workspace.recordExternalPreCheck(pointId, preCheck()));
        QVERIFY(!workspace.cancelPreparation(session.value("id").toString(), "Reason"));
        QCOMPARE(countRows(path, "sessions"), 1);
        QCOMPARE(countRows(path, "session_points"), 1);
        QCOMPARE(countRows(path, "field_checks"), 0);
        QVERIFY(workspace.reload());
        QCOMPARE(workspace.sessions().first().toMap().value("state").toString(), "preparing");
    }

    void mismatchedWorkspaceSchemaIsRecreated_data()
    {
        QTest::addColumn<int>("storedVersion");
        QTest::newRow("unversioned") << 0;
        QTest::newRow("older") << 3;
        QTest::newRow("newer") << 999;
    }

    void mismatchedWorkspaceSchemaIsRecreated()
    {
        QFETCH(int, storedVersion);
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        {
            soundlevel::Workspace workspace(path);
            QVERIFY(workspace.initialize());
            QVERIFY(!addPreparedSession(workspace).isEmpty());
        }
        withDatabase(path, [&](QSqlDatabase &database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("CREATE TABLE stale (value TEXT)"));
            QVERIFY(query.exec("CREATE TRIGGER stale_guard BEFORE DELETE ON jobs "
                               "BEGIN SELECT RAISE(FAIL,'stale trigger'); END"));
            QVERIFY(query.exec("PRAGMA user_version=" + QString::number(storedVersion)));
        });
        soundlevel::Workspace workspace(path);
        QVERIFY2(workspace.initialize(), qPrintable(workspace.lastError()));
        QVERIFY(workspace.ready());
        QVERIFY(workspace.jobs().isEmpty());
        QVERIFY(workspace.sessions().isEmpty());
        QVERIFY(workspace.createJob("Fresh", "custom"));
        withDatabase(path, [](QSqlDatabase &database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("PRAGMA user_version"));
            QVERIFY(query.next());
            QCOMPARE(query.value(0).toInt(), 4);
            QVERIFY(query.exec("SELECT COUNT(*) FROM sqlite_master WHERE name IN ('stale','stale_guard')"));
            QVERIFY(query.next());
            QCOMPARE(query.value(0).toInt(), 0);
        });
    }
};

QTEST_GUILESS_MAIN(SoundLevelWorkspaceTest)
#include "tst_soundlevelworkspace.moc"
