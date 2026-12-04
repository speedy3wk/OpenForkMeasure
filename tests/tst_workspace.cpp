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
#include "workspacejson.h"
#include "source/calibrationchain.h"
#include "assessment/assessment.h"
#include "audio/capture/eventaudiorecorder.h"
#include "storage/timeseriesarchive.h"
#include "capturedcheck.h"

namespace
{

QJsonObject reportLayoutDefinition(const QString& name, bool metadata = true)
{
    return {{"schema", 1},
            {"name", name},
            {"sections",
             QJsonArray{QJsonObject{{"id", "metadata"}, {"enabled", metadata}}, QJsonObject{{"id", "integrity"}},
                        QJsonObject{{"id", "summary"}}, QJsonObject{{"id", "points"}, {"enabled", false}}}},
            {"options", QJsonObject{{"points", QJsonObject{{"history", false}}}}}};
}

QJsonObject chain()
{
    return {{"microphone", "Microphone / serial 123"},
            {"interface", "Interface / serial 456"},
            {"calibrator", "Calibrator / serial 789"},
            {"sourceSnapshot", QJsonObject{{"gain", 0}, {"dataChannel", 1}}}};
}

void withDatabase(const QString& path, const std::function<void(QSqlDatabase&)>& action)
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

int countRows(const QString& path, const QString& table)
{
    int count = -1;
    withDatabase(path, [&](QSqlDatabase& database) {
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
    return {{"operatorName", "Test operator"},
            {"calibrator", chain().value("calibrator").toString()},
            {"evidenceReference", "Test record"},
            {"observedUtc", QDateTime::currentDateTimeUtc().addMSecs(-1).toString(Qt::ISODateWithMs)}};
}

QString addPreparedMeasurement(workspace::Workspace& workspace, const QVariantList& rules = {})
{
    if (!workspace.createJob("Measurement job", "custom", QJsonArray::fromVariantList(rules),
                             rules.isEmpty() ? QString() : QString("Test limits")))
        return {};
    const auto jobId = testsupport::jobJson(workspace).last().toMap().value("id").toString();
    if (!workspace.addPoint(jobId, "Point", QUuid::createUuid().toString(), chain()) ||
        !workspace.prepareMeasurement(jobId, "Measurement", "Test operator"))
        return {};
    return testsupport::measurementJson(workspace).last().toMap().value("id").toString();
}

} // namespace

class WorkspaceTest : public QObject
{
    Q_OBJECT

private slots:
    void recordingStateQuestions()
    {
        using State = RecordingState::State;
        for (const auto state : {State::Stopped, State::Incomplete, State::Failed, State::Interrupted})
            QVERIFY(workspace::Recording::isEnded(state));
        for (const auto state :
             {State::Unknown, State::Starting, State::Recording, State::Stopping, State::PersistenceError})
            QVERIFY(!workspace::Recording::isEnded(state));

        for (const auto state : {State::Stopped, State::Incomplete, State::Interrupted})
            QVERIFY(workspace::Recording::isReviewable(state));
        for (const auto state : {State::Unknown, State::Starting, State::Recording, State::Stopping, State::Failed,
                                 State::PersistenceError})
            QVERIFY(!workspace::Recording::isReviewable(state));

        for (const auto state : {State::Recording, State::Stopped, State::Incomplete})
            QVERIFY(workspace::Recording::isConfirmed(state));
        for (const auto state : {State::Unknown, State::Starting, State::Stopping, State::Failed, State::Interrupted,
                                 State::PersistenceError})
            QVERIFY(!workspace::Recording::isConfirmed(state));
    }

    void locationCorrectionAvailabilityFollowsMeasuredEvidence()
    {
        const auto direct =
            workspace::LocationCorrection::fromJson(QJsonObject::fromVariantMap({{"enabled", false},
                                                                                 {"method", "direct"},
                                                                                 {"measurementLocation", "FOH"},
                                                                                 {"referenceLocation", "FOH"},
                                                                                 {"bands", QVariantList{}}}));
        QVERIFY(!direct.available());
        QVERIFY(!direct.enabled);

        const auto measured = workspace::LocationCorrection::fromJson(
            QJsonObject::fromVariantMap({{"enabled", true},
                                         {"method", "transfer"},
                                         {"measurementLocation", "FOH"},
                                         {"referenceLocation", "Audience"},
                                         {"bands", QVariantList{QVariantMap{{"frequency", 1000.0}}}}}));
        QVERIFY(measured.available());
        QVERIFY(measured.enabled);
    }

    void emptyRecordingCommandIsNotARealRemoteRequest()
    {
        QVERIFY(workspace::RecordingCommand{}.id.isEmpty());
        workspace::RecordingCommand command;
        command.measurementId = QStringLiteral("measurement");
        command.id = QStringLiteral("request");
        command.state = QStringLiteral("unknown");
        QVERIFY(!command.id.isEmpty());
        QCOMPARE(command.stateValue(), RecordingCommandState::Unknown);
    }

    void sourceCalibrationWithoutPreparation_data()
    {
        QTest::addColumn<QString>("scenario");
        QTest::addColumn<double>("referenceDb");
        QTest::newRow("94-dB") << QString("valid") << 94.0;
        QTest::newRow("114-dB") << QString("valid") << 114.0;
        for (const auto* name : {"confirmation", "changed-source", "changed-input", "blocked", "digest", "clipped",
                                 "unstable", "short", "request-changed", "input-volume", "input-volume-changed"})
            QTest::newRow(name) << QString(name) << 94.0;
    }

    void sourceCalibrationWithoutPreparation()
    {
        QFETCH(QString, scenario);
        QFETCH(double, referenceDb);
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());
        const auto sourceId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        QJsonObject source{{"gain", 0}, {"offset", -3}, {"levelResponse", 0}};
        const auto original = source;
        int rate = 8000, adjustments = 0;
        bool blocked = false;
        workspace.setSourceSnapshotReader([&](const QString&, QJsonObject& snapshot, QString&) {
            snapshot = source;
            return true;
        });
        workspace.setCalibrationSourceResolver(
            [&](const QString&, const QJsonObject& expected, QJsonObject& binding, QString& error) {
                if (source != expected) {
                    error = "Source changed";
                    return false;
                }
                binding = {{"device", "existing"}, {"channel", 0}, {"channels", 1}, {"sampleRate", rate}};
                return true;
            });
        workspace.setSourceActivityGuard([&](const QString&, QString& error) {
            error = blocked ? "Source in use" : QString();
            return !blocked;
        });
        workspace.setAcousticGainAdjuster([&](const QString&, const QJsonObject& expected, double gain,
                                              const std::optional<QJsonObject>& restore, QJsonObject& updated,
                                              QString& error) {
            if (source != expected) {
                error = "Source changed";
                return false;
            }
            ++adjustments;
            source["gain"] = gain;
            if (restore && restore->isEmpty())
                source.remove("lastCalibration");
            else
                source["lastCalibration"] = restore ? *restore : QJsonObject{{"aligned", gain}};
            updated = source;
            return true;
        });
        const auto request = workspace.prepareSourceAcousticCheck(sourceId, referenceDb, 1000, 5);
        QVERIFY2(!request.isEmpty(), qPrintable(workspace.lastError()));
        QVERIFY(testsupport::jobJson(workspace).isEmpty());
        QVERIFY(testsupport::measurementJson(workspace).isEmpty());
        const auto captureId = request.value("measurementId").toString();
        const auto root = directory.filePath("worker/recordings/" + captureId);
        const auto path = QDir(root).filePath(sourceId);
        const auto spec = request.value("points").toArray().first().toObject();
        const auto scale = spec.value("pascalsPerFullScale").toDouble();
        {
            storage::TimeSeriesArchive archive(path, {QUuid(captureId), QUuid(sourceId), 8000, scale});
            QVERIFY(archive.open());
            const math::FieldCheckConfiguration configuration{math::FieldCheckConfiguration::Phase::Pre, referenceDb,
                                                              1000};
            const storage::SourceArchiveStart start{QUuid(sourceId), original, 1, 0, configuration};
            QVERIFY(archive.recordSourceStart(start));
            std::vector<float> samples(scenario == "short" ? 24000 : 40000, scenario == "clipped" ? 1.0f : 0.0025f);
            if (scenario == "unstable")
                std::fill(samples.begin() + 16000, samples.end(), 0.005f);
            math::FieldCheckAccumulator accumulator(8000, scale, configuration);
            accumulator.addSamples(samples.data(), samples.size());
            const auto energy = accumulator.result().energy;
            math::EnergyInterval interval;
            interval.sampleCount = energy.sampleCount;
            interval.sumSquaredFullScale = energy.sumSquaredFullScale;
            interval.peakFullScale = energy.peakFullScale;
            interval.clippedSampleCount = energy.clippedSampleCount;
            QVERIFY(archive.append({interval}));
            QVERIFY(archive.finalize({QUuid(sourceId), original, 1, 0, storage::SourceArchiveClosure::Reason::Stopped,
                                      quint64(samples.size()), 0, 0, false}));
            QVERIFY(archive.recordFieldCheck(accumulator.result()));
        }
        auto capturedRequest = request;
        if (scenario == "request-changed")
            capturedRequest["operatorName"] = "Changed";
        const auto began = QDateTime::currentDateTimeUtc().addSecs(-10);
        QJsonObject manifestData{{"schema", 1},
                                 {"kind", "unvalidated-recording"},
                                 {"measurementId", captureId},
                                 {"request", capturedRequest},
                                 {"state", "stopped"},
                                 {"startedUtc", began.toString(Qt::ISODateWithMs)},
                                 {"updatedUtc", began.addSecs(5).toString(Qt::ISODateWithMs)}};
        const QJsonObject volume{{"device", 4.0}};
        if (scenario.startsWith("input-volume")) {
            QJsonArray changes;
            if (scenario == "input-volume-changed")
                changes.append(QJsonObject{{"utc", began.addSecs(2).toString(Qt::ISODateWithMs)},
                                           {"from", QJsonObject{{"device", 2.0}}},
                                           {"to", volume}});
            manifestData["points"] = QJsonArray{QJsonObject{
                {"id", sourceId},
                {"inputGain", QJsonObject{{"start", changes.isEmpty() ? volume : QJsonObject{{"device", 2.0}}},
                                          {"end", volume},
                                          {"changes", changes},
                                          {"omittedChanges", 0}}}}};
        }
        QFile manifest(QDir(root).filePath("measurement.json"));
        QVERIFY(manifest.open(QIODevice::WriteOnly));
        QVERIFY(manifest.write(QJsonDocument(manifestData).toJson()) > 0);
        manifest.close();
        const auto preview = workspace.inspectSourceAcousticCheck(sourceId, captureId);
        if (scenario == "short" || scenario == "request-changed" || scenario == "input-volume-changed") {
            QVERIFY(preview.isEmpty());
            QVERIFY(!workspace.lastError().isEmpty());
            QCOMPARE(adjustments, 0);
            return;
        }
        QVERIFY2(preview.contains("digest"), qPrintable(workspace.lastError()));
        // Analysis has no profile: the preview reports only the corrected clip level.
        const auto range = preview.value("measurementRange").toObject();
        if (scenario == "clipped") {
            QVERIFY(range.isEmpty());
            QVERIFY(preview.value("evidence").toObject().value("clippedSampleCount").toString() != "0");
        } else if (scenario != "unstable") {
            QVERIFY(std::abs(range.value("clipLevelDb").toDouble() - (referenceDb - 20 * std::log10(double(0.0025f)))) <
                    1e-9);
            QCOMPARE(range.value("sufficient").toBool(), true);
        }
        if (scenario == "changed-source")
            source["gain"] = 1;
        if (scenario == "changed-input")
            rate = 16000;
        blocked = scenario == "blocked";
        const auto before = source;
        const auto digest = scenario == "digest" ? QString("changed") : preview.value("digest").toString();
        const bool applied = workspace.applySourceAcousticGain(sourceId, captureId, digest, scenario != "confirmation");
        if (scenario == "input-volume") {
            QCOMPARE(preview.value("inputGainText").toString(), QString("4.0 dB"));
        } else {
            QVERIFY(!preview.contains("inputGainText"));
        }
        QCOMPARE(applied, scenario == "valid" || scenario == "input-volume");
        if (applied)
            QCOMPARE(source.value("lastCalibration").toObject(), (QJsonObject{{"aligned", source.value("gain")}}));
        if (applied) {
            QCOMPARE(adjustments, 1);
            QVERIFY(std::abs(source.value("gain").toDouble() -
                             (referenceDb - 20 * std::log10(0.0025 * scale / 20e-6))) < 0.001);
            QCOMPARE(source.value("offset"), original.value("offset"));
            QCOMPARE(source.value("levelResponse"), original.value("levelResponse"));
            QVERIFY(!workspace.applySourceAcousticGain(sourceId, captureId, digest, true));
            QCOMPARE(adjustments, 1);
            const auto recheck = workspace.prepareSourceAcousticCheck(sourceId, referenceDb, 1000, 5);
            QVERIFY2(!recheck.isEmpty(), qPrintable(workspace.lastError()));
            QVERIFY(recheck.value("measurementId") != request.value("measurementId"));
            const auto recheckScale =
                recheck.value("points").toArray().first().toObject().value("pascalsPerFullScale").toDouble();
            QVERIFY(std::abs(20 * std::log10(0.0025 * recheckScale / 20e-6) - referenceDb) < 0.001);
        } else {
            QVERIFY(!workspace.lastError().isEmpty());
            QCOMPARE(adjustments, 0);
            QCOMPARE(source, before);
        }
        QVERIFY(testsupport::jobJson(workspace).isEmpty());
        QVERIFY(testsupport::measurementJson(workspace).isEmpty());
    }

    void appWideCalibrationState_data()
    {
        QTest::addColumn<QString>("scenario");
        for (const auto* name :
             {"unchanged", "gain-changed", "rate-changed", "volume-changed", "unstable", "deviation"})
            QTest::newRow(name) << QString(name);
    }

    // An Analysis calibration documents every preparation of its source while the chain is unchanged.
    void appWideCalibrationState()
    {
        QFETCH(QString, scenario);
        QTemporaryDir directory;
        const auto databasePath = directory.filePath("workspace.sqlite");
        workspace::Workspace workspace(databasePath);
        QVERIFY(workspace.initialize());
        const auto sourceId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const float level = 0.0025f;
        // The calibrated gain maps the synthetic level exactly onto the 94 dB calibrator.
        const double gain = 94.0 - (140.0 + 20 * std::log10(double(level)));
        QJsonObject source{{"gain", gain}, {"dataChannel", 0}, {"deviceName", "USB"}};
        int rate = 8000;
        QJsonObject volume{{"device", 2.0}}, record;
        const auto liveChain = [&]() { return calibrationchain::of(source, rate, volume); };
        const auto resolver = [&](const QString&, const QJsonObject&, QJsonObject& binding, QString&) {
            binding = {{"device", "existing"}, {"channel", 0}, {"channels", 1}, {"sampleRate", rate}};
            return true;
        };
        workspace.setSourceSnapshotReader([&](const QString&, QJsonObject& snapshot, QString&) {
            snapshot = source;
            return true;
        });
        workspace.setCalibrationSourceResolver(resolver);
        workspace.setRecordingSourceResolver(resolver);
        workspace.setCalibrationStateReader(
            [&](const QString&) { return QJsonObject{{"chain", liveChain()}, {"lastCalibration", record}}; });
        workspace.setCalibrationRecorder([&](const QString&, const QString& captureId, QString&) {
            record = {{"chain", liveChain()}, {"captureId", captureId}};
            return true;
        });

        // Prepared before the calibration: the status follows the source live.
        QVERIFY(workspace.createJob("Job", "custom", {}, {}));
        const auto jobId = testsupport::jobJson(workspace).last().toMap().value("id").toString();
        QVERIFY(workspace.addPoint(jobId, "Point", sourceId, chain()));
        QVERIFY(workspace.prepareMeasurement(jobId, "Measurement", "Test operator"));
        const auto measurementId = testsupport::measurementJson(workspace).last().toMap().value("id").toString();
        const auto firstPoint = [&]() {
            return testsupport::measurementJson(workspace).last().toMap().value("points").toList().first().toMap();
        };
        const auto measurementPointId = firstPoint().value("id").toString();
        QCOMPARE(firstPoint().value("preCheckStatus").toString(), QString("missing"));
        QCOMPARE(firstPoint().value("calibrationState").toString(), QString("missing"));

        const auto request = workspace.prepareSourceAcousticCheck(sourceId, 94, 1000, 5);
        QVERIFY2(!request.isEmpty(), qPrintable(workspace.lastError()));
        const auto captureId = request.value("measurementId").toString();
        const auto root = directory.filePath("worker/recordings/" + captureId);
        const auto scale = request.value("points").toArray().first().toObject().value("pascalsPerFullScale").toDouble();
        {
            storage::TimeSeriesArchive archive(QDir(root).filePath(sourceId),
                                               {QUuid(captureId), QUuid(sourceId), 8000, scale});
            QVERIFY(archive.open());
            const math::FieldCheckConfiguration configuration{math::FieldCheckConfiguration::Phase::Pre, 94, 1000};
            QVERIFY(archive.recordSourceStart({QUuid(sourceId), source, 1, 0, configuration}));
            std::vector<float> samples(40000, scenario == "deviation" ? 2 * level : level);
            if (scenario == "unstable")
                std::fill(samples.begin() + 16000, samples.end(), 2 * level);
            math::FieldCheckAccumulator accumulator(8000, scale, configuration);
            accumulator.addSamples(samples.data(), samples.size());
            const auto energy = accumulator.result().energy;
            math::EnergyInterval interval;
            interval.sampleCount = energy.sampleCount;
            interval.sumSquaredFullScale = energy.sumSquaredFullScale;
            interval.peakFullScale = energy.peakFullScale;
            QVERIFY(archive.append({interval}));
            QVERIFY(archive.finalize({QUuid(sourceId), source, 1, 0, storage::SourceArchiveClosure::Reason::Stopped,
                                      quint64(samples.size()), 0, 0, false}));
            QVERIFY(archive.recordFieldCheck(accumulator.result()));
        }
        const auto began = QDateTime::currentDateTimeUtc().addSecs(-10);
        QFile manifest(QDir(root).filePath("measurement.json"));
        QVERIFY(manifest.open(QIODevice::WriteOnly));
        QVERIFY(manifest.write(
                    QJsonDocument(
                        QJsonObject{{"schema", 1},
                                    {"kind", "unvalidated-recording"},
                                    {"measurementId", captureId},
                                    {"request", request},
                                    {"state", "stopped"},
                                    {"points", QJsonArray{QJsonObject{
                                                   {"id", sourceId},
                                                   {"inputGain", QJsonObject{{"start", volume}, {"end", volume}}}}}},
                                    {"startedUtc", began.toString(Qt::ISODateWithMs)},
                                    {"updatedUtc", began.addSecs(5).toString(Qt::ISODateWithMs)}})
                        .toJson()) > 0);
        manifest.close();
        const auto preview = workspace.inspectSourceAcousticCheck(sourceId, captureId);
        QVERIFY2(preview.contains("digest"), qPrintable(workspace.lastError()));
        const auto digest = preview.value("digest").toString();
        QVERIFY(!workspace.confirmSourceCalibration(sourceId, captureId, "changed"));
        const bool confirmed = workspace.confirmSourceCalibration(sourceId, captureId, digest);
        QCOMPARE(confirmed, scenario != "unstable" && scenario != "deviation");
        if (!confirmed) {
            QVERIFY(record.isEmpty());
            return;
        }
        QCOMPARE(record.value("captureId").toString(), captureId);
        workspace.refreshCalibrationStates();
        QCOMPARE(firstPoint().value("preCheckStatus").toString(), QString("unassessed"));
        QCOMPARE(firstPoint().value("calibrationState").toString(), QString("calibrated"));
        QVERIFY(firstPoint().value("checks").toList().isEmpty());

        // A changed chain shows the point as not calibrated; undoing the change restores it.
        const auto eventsBefore = countRows(databasePath, "events");
        const auto original = source;
        if (scenario == "gain-changed")
            source["gain"] = gain + 1;
        else if (scenario == "rate-changed")
            rate = 16000;
        else if (scenario == "volume-changed")
            volume = {{"device", 4.0}};
        workspace.refreshCalibrationStates();
        const bool changed = scenario != "unchanged";
        QCOMPARE(firstPoint().value("preCheckStatus").toString(), QString(changed ? "missing" : "unassessed"));
        QCOMPARE(firstPoint().value("calibrationState").toString(), QString(changed ? "outdated" : "calibrated"));
        // The reason names what changed since the calibration.
        QCOMPARE(firstPoint().value("calibrationChanges").toString().isEmpty(), !changed);
        // The preparation follows source changes until recording; each change is journaled.
        QCOMPARE(firstPoint().value("snapshot").toMap().value("chain").toMap().value("sourceSnapshot").toMap(),
                 source.toVariantMap());
        QCOMPARE(countRows(databasePath, "events"), eventsBefore + (scenario == "gain-changed" ? 1 : 0));
        if (changed) {
            // An undocumented calibration does not block the recording; the report states it.
            QVERIFY2(!workspace.prepareRecording(measurementId, true).isEmpty(), qPrintable(workspace.lastError()));
            QVERIFY(firstPoint().value("checks").toList().isEmpty());
            return;
        }
        source = original;

        // Recording documents the matching calibration for the measurement.
        QVERIFY2(!workspace.prepareRecording(measurementId, true).isEmpty(), qPrintable(workspace.lastError()));
        const auto checks = firstPoint().value("checks").toList();
        QCOMPARE(checks.size(), 1);
        const auto observation = checks.first().toMap().value("observation").toMap();
        QCOMPARE(observation.value("provenance").toString(), QString("source-calibration"));
        QCOMPARE(observation.value("evidenceReference").toString(), captureId);
    }

    void defaultJobIsNeutralAndNotRecreatedAfterDeletion()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        QString id;
        {
            workspace::Workspace workspace(path);
            QVERIFY(workspace.initialize());
            QVERIFY(workspace.ensureDefaultJob());
            QCOMPARE(testsupport::jobJson(workspace).size(), 1);
            const auto job = testsupport::jobJson(workspace).first().toMap();
            id = job.value("id").toString();
            QCOMPARE(job.value("name").toString(), QString("General"));
            QVERIFY(job.value("points").toList().isEmpty());
            const auto profile = job.value("profile").toMap();
            QCOMPARE(profile.value("name").toString(), QString("Free measurement"));
            QVERIFY(profile.value("assessmentRules").toList().isEmpty());
            const auto assessment =
                assessment::evaluate(QJsonObject::fromVariantMap(profile), {QJsonObject{{"id", "point"}}});
            QCOMPARE(assessment.value("status").toString(), QString("not-assessable"));
            QVERIFY(workspace.ensureDefaultJob());
            QCOMPARE(testsupport::jobJson(workspace).size(), 1);
            QCOMPARE(countRows(path, "events"), 1);
        }
        {
            workspace::Workspace workspace(path);
            QVERIFY(workspace.initialize());
            QVERIFY(workspace.ensureDefaultJob());
            QCOMPARE(testsupport::jobJson(workspace).first().toMap().value("id").toString(), id);
            QVERIFY(workspace.deleteJob(id));
            QVERIFY(testsupport::jobJson(workspace).isEmpty());
            QVERIFY(workspace.ensureDefaultJob());
            QVERIFY(testsupport::jobJson(workspace).isEmpty());
        }
        workspace::Workspace reopened(path);
        QVERIFY(reopened.initialize());
        QVERIFY(reopened.ensureDefaultJob());
        QVERIFY(testsupport::jobJson(reopened).isEmpty());
    }

    void defaultJobAndRenameAreJournaledAtomically()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        workspace::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        withDatabase(path, [](QSqlDatabase& database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("CREATE TRIGGER reject_event BEFORE INSERT ON events "
                               "BEGIN SELECT RAISE(FAIL,'journal test failure'); END"));
        });
        QVERIFY(!workspace.ensureDefaultJob());
        QCOMPARE(countRows(path, "jobs"), 0);
        withDatabase(path, [](QSqlDatabase& database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("DROP TRIGGER reject_event"));
        });
        QVERIFY(workspace.ensureDefaultJob());
        const auto id = testsupport::jobJson(workspace).first().toMap().value("id").toString();
        QVERIFY(workspace.addPoint(id, "FOH", QUuid::createUuid().toString(), chain()));
        QVERIFY(workspace.prepareMeasurement(id, "Measurement", "Operator"));
        const auto measurement = testsupport::measurementJson(workspace).first().toMap();
        QVERIFY(workspace.renameJob(id, "  Festival  "));
        QCOMPARE(testsupport::jobJson(workspace).first().toMap().value("name").toString(), QString("Festival"));
        QCOMPARE(testsupport::measurementJson(workspace).first().toMap().value("profile"),
                 measurement.value("profile"));
        QCOMPARE(testsupport::measurementJson(workspace).first().toMap().value("points"), measurement.value("points"));
        QVERIFY(!workspace.renameJob(id, " "));
        QVERIFY(!workspace.renameJob(id, QString(201, 'x')));
        withDatabase(path, [](QSqlDatabase& database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("CREATE TRIGGER reject_rename BEFORE INSERT ON events "
                               "WHEN NEW.kind='job-renamed' BEGIN SELECT RAISE(FAIL,'blocked'); END"));
        });
        QVERIFY(!workspace.renameJob(id, "Not persisted"));
        QCOMPARE(testsupport::jobJson(workspace).first().toMap().value("name").toString(), QString("Festival"));
        QVERIFY(workspace.reload());
        QCOMPARE(testsupport::jobJson(workspace).first().toMap().value("name").toString(), QString("Festival"));
    }

    void jobDetailsAreOptionalTrimmedAndJournaled()
    {
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());
        QVERIFY(workspace.ensureDefaultJob());
        const auto id = testsupport::jobJson(workspace).first().toMap().value("id").toString();
        QCOMPARE(testsupport::jobJson(workspace).first().toMap().value("venue").toString(), QString());
        QCOMPARE(testsupport::jobJson(workspace).first().toMap().value("client").toString(), QString());
        QVERIFY(workspace.updateJobDetails(id, "  Town hall ", " Culture office"));
        QCOMPARE(testsupport::jobJson(workspace).first().toMap().value("venue").toString(), QString("Town hall"));
        QCOMPARE(testsupport::jobJson(workspace).first().toMap().value("client").toString(), QString("Culture office"));
        QVERIFY(!workspace.updateJobDetails(id, QString(201, 'x'), {}));
        QVERIFY2(workspace.updateJobDetails(id, {}, {}), qPrintable(workspace.lastError()));
        QCOMPARE(testsupport::jobJson(workspace).first().toMap().value("venue").toString(), QString());
        QVERIFY(!workspace.updateJobDetails("missing", "Hall", {}));
        QVERIFY(workspace.reload());
        QCOMPARE(testsupport::jobJson(workspace).first().toMap().value("client").toString(), QString());
    }

    void guidedCalibrationDocumentation_data()
    {
        QTest::addColumn<QString>("scenario");
        for (const auto* name :
             {"valid", "one-sample-over", "request-changed", "clock-invalid", "stopped-early", "one-sample-short"})
            QTest::newRow(name) << QString::fromLatin1(name);
    }

    void guidedCalibrationDocumentation()
    {
        QFETCH(QString, scenario);
        QTemporaryDir directory;
        const auto databasePath = directory.filePath("workspace.sqlite");
        workspace::Workspace workspace(databasePath);
        QVERIFY(workspace.initialize());
        const auto measurementId = addPreparedMeasurement(workspace);
        withDatabase(databasePath, [&](QSqlDatabase& db) {
            QSqlQuery query(db);
            query.prepare("UPDATE measurements SET created_utc=? WHERE id=?");
            query.addBindValue(QDateTime::currentDateTimeUtc().addSecs(-30).toString(Qt::ISODateWithMs));
            query.addBindValue(measurementId);
            QVERIFY(query.exec());
        });
        QVERIFY(workspace.reload());
        const auto measurementPointId = testsupport::measurementJson(workspace)
                                            .first()
                                            .toMap()
                                            .value("points")
                                            .toList()
                                            .first()
                                            .toMap()
                                            .value("id")
                                            .toString();
        workspace.setRecordingSourceResolver([](const QString&, const QJsonObject&, QJsonObject& binding, QString&) {
            binding = {{"device", "existing"}, {"channel", 1}, {"channels", 2}, {"sampleRate", 8000}};
            return true;
        });
        const auto request = workspace.prepareAcousticCheck(measurementPointId, "pre", 94, 1000, 5);
        QVERIFY2(!request.isEmpty(), qPrintable(workspace.lastError()));
        const auto captureId = request.value("measurementId").toString();
        const auto root = directory.filePath("worker/recordings/" + captureId);
        const auto path = QDir(root).filePath(measurementPointId);
        const auto spec = request.value("points").toArray().first().toObject();
        const auto scale = spec.value("pascalsPerFullScale").toDouble();
        const auto began = QDateTime::currentDateTimeUtc().addSecs(-10);
        {
            storage::TimeSeriesArchive archive(path, {QUuid(measurementId), QUuid(measurementPointId), 8000, scale});
            QVERIFY(archive.open());
            const math::FieldCheckConfiguration configuration{math::FieldCheckConfiguration::Phase::Pre, 94, 1000};
            storage::SourceArchiveStart start{QUuid(spec.value("sourceId").toString()),
                                              spec.value("sourceSnapshot").toObject(), 2, 1, configuration};
            QVERIFY(archive.recordSourceStart(start));
            const auto sampleCount = scenario == "stopped-early"      ? 24000
                                     : scenario == "one-sample-short" ? 39999
                                     : scenario == "one-sample-over"  ? 40001
                                                                      : 40000;
            const std::vector<float> samples(sampleCount, 0.005f);
            math::EnergyAccumulator energy(8000, scale);
            energy.addSamples(samples.data(), samples.size());
            math::EnergyInterval interval;
            interval.sampleCount = samples.size();
            interval.sumSquaredFullScale = energy.result().sumSquaredFullScale;
            interval.peakFullScale = energy.result().peakFullScale;
            interval.utcStartMs = began.toMSecsSinceEpoch();
            QVERIFY(archive.append({interval}));
            math::FieldCheckAccumulator check(8000, scale, configuration);
            check.addSamples(samples.data(), samples.size());
            QVERIFY(
                archive.finalize({start.sourceId, start.sourceSnapshot, 2, 1,
                                  storage::SourceArchiveClosure::Reason::Stopped, quint64(sampleCount), 0, 0, false}));
            QVERIFY(archive.recordFieldCheck(check.result()));
        }
        auto capturedRequest = request;
        if (scenario == "request-changed")
            capturedRequest["operatorName"] = "someone else";
        QFile manifest(QDir(root).filePath("measurement.json"));
        QVERIFY(manifest.open(QIODevice::WriteOnly));
        const QJsonObject status{
            {"schema", 1},
            {"kind", "unvalidated-recording"},
            {"measurementId", captureId},
            {"request", capturedRequest},
            {"state", "stopped"},
            {"startedUtc", scenario == "clock-invalid" ? "not-a-clock" : began.toString(Qt::ISODateWithMs)},
            {"updatedUtc", began.addSecs(5).toString(Qt::ISODateWithMs)}};
        QVERIFY(manifest.write(QJsonDocument(status).toJson()) > 0);
        manifest.close();
        const auto preview = workspace.inspectCapturedPreCheck(measurementPointId, path);
        QVERIFY2(preview.contains("digest"), qPrintable(workspace.lastError()));
        if (scenario == "stopped-early" || scenario == "one-sample-short") {
            QVERIFY(preview.value("inputComplete").toBool());
            QVERIFY(preview.value("stabilityAvailable").toBool());
            QVERIFY(preview.value("durationSeconds").toDouble() < 5);
        }
        const auto guidedPreview = workspace.inspectGuidedCheck(measurementPointId, path, false);
        const bool valid = scenario == "valid" || scenario == "one-sample-over";
        QCOMPARE(!guidedPreview.isEmpty(), valid);
        if (valid)
            QCOMPARE(guidedPreview.value("digest"), preview.value("digest"));
        else if (scenario == "stopped-early" || scenario == "one-sample-short")
            QVERIFY(workspace.lastError().contains("selected duration"));
        const auto saved =
            workspace.recordGuidedCheck(measurementPointId, path, preview.value("digest").toString(), false);
        QCOMPARE(saved, valid);
        if (saved) {
            const auto documented = testsupport::measurementJson(workspace)
                                        .first()
                                        .toMap()
                                        .value("points")
                                        .toList()
                                        .first()
                                        .toMap()
                                        .value("checks")
                                        .toList()
                                        .first()
                                        .toMap()
                                        .value("observation")
                                        .toMap();
            QCOMPARE(documented.value("observedUtc").toString(), began.toString(Qt::ISODateWithMs));
            QCOMPARE(documented.value("timeProvenance").toString(),
                     "worker-system-clock-not-independent-clock-validation");
            QCOMPARE(documented.value("operatorName").toString(), "Test operator");
            QCOMPARE(documented.value("calibrator").toString(), chain().value("calibrator").toString());
        } else {
            QVERIFY(!workspace.lastError().isEmpty());
            if (scenario == "stopped-early" || scenario == "one-sample-short")
                QVERIFY(workspace.lastError().contains("selected duration"));
        }
    }

    void guidedLocationCorrection_data()
    {
        QTest::addColumn<QString>("scenario");
        for (const auto* name :
             {"valid", "clipped", "unstable", "drifting", "untested", "signal-changed", "source-changed",
              "generator-changed", "too-short", "clock-uncertain", "overlapping", "audit-failure"})
            QTest::newRow(name) << QString::fromLatin1(name);
    }

    void guidedLocationCorrection()
    {
        QFETCH(QString, scenario);
        QTemporaryDir directory;
        const auto databasePath = directory.filePath("workspace.sqlite");
        workspace::Workspace workspace(databasePath);
        QVERIFY(workspace.initialize());
        const auto measurementId = addPreparedMeasurement(workspace);
        QVERIFY(!measurementId.isEmpty());
        withDatabase(databasePath, [&](QSqlDatabase& db) {
            QSqlQuery query(db);
            query.prepare("UPDATE measurements SET created_utc=? WHERE id=?");
            query.addBindValue(QDateTime::currentDateTimeUtc().addSecs(-90).toString(Qt::ISODateWithMs));
            query.addBindValue(measurementId);
            QVERIFY(query.exec());
        });
        QVERIFY(workspace.reload());
        const auto original = testsupport::measurementJson(workspace).first().toMap();
        const auto point = original.value("points").toList().first().toMap();
        const auto measurementPointId = point.value("id").toString();
        auto source = chain().value("sourceSnapshot").toObject();
        const auto originalSource = source;
        workspace.setRecordingSourceResolver(
            [&](const QString&, const QJsonObject& expected, QJsonObject& binding, QString& error) {
                if (expected != source) {
                    error = "source changed";
                    return false;
                }
                binding = {{"device", "existing"}, {"channel", 1}, {"channels", 2}, {"sampleRate", 8000}};
                return true;
            });
        int adjustments = 0;
        workspace.setLocationAdjuster([&](const QString&, const QJsonObject& expected, const QJsonObject& location,
                                          QJsonObject& updated, QString& error) {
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
        QVariantMap internalSignal{
            {"kind", "internal-pink-noise"}, {"type", 0},      {"enabled", true}, {"gainDb", -40},
            {"channels", QVariantList{0}},   {"revision", "0"}};
        workspace.setTestSignalReader([&]() { return QJsonObject::fromVariantMap(internalSignal); });
        if (scenario == "generator-changed")
            signal = {{"kind", "internal-pink-noise"}};
        const auto writeCapture = [&](const QJsonObject& request, bool target) {
            const auto captureId = request.value("measurementId").toString();
            const auto root = directory.filePath("worker/recordings/" + captureId);
            const auto specification = request.value("points").toArray().first().toObject();
            const auto scale = specification.value("pascalsPerFullScale").toDouble();
            constexpr int rate = 8000;
            storage::TimeSeriesArchive archive(QDir(root).filePath(measurementPointId),
                                               {QUuid(measurementId), QUuid(measurementPointId), rate, scale});
            QVERIFY(archive.open());
            storage::SourceArchiveStart start{QUuid(specification.value("sourceId").toString()),
                                              specification.value("sourceSnapshot").toObject(), 2, 1, std::nullopt};
            QVERIFY(archive.recordSourceStart(start));
            QVector<math::EnergyInterval> intervals;
            const auto began =
                QDateTime::currentDateTimeUtc().addSecs(target ? scenario == "overlapping" ? -59 : -30 : -60);
            const auto seconds = target && scenario == "too-short" ? 14 : 15;
            // Device buffers rarely divide one second evenly.
            constexpr quint32 buffer = 683;
            const quint64 total = quint64(seconds) * rate;
            for (quint64 first = 0; first < total; first += buffer) {
                const auto count = quint32(std::min<quint64>(buffer, total - first));
                const auto second = int(first / rate);
                math::EnergyInterval interval;
                interval.firstSample = first;
                interval.sampleCount = count;
                interval.sumSquaredFullScale = 0.001 * count;
                interval.peakFullScale = std::sqrt(0.001);
                interval.utcStartMs = began.addMSecs(qint64(first * 1000 / rate)).toMSecsSinceEpoch();
                interval.monotonicStartNs = qint64(first * 1000000000 / rate);
                if (target && scenario == "clock-uncertain" && second == 2)
                    interval.quality = math::EnergyInterval::ClockUncertain;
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
            storage::SourceArchiveClosure closure{start.sourceId,
                                                  start.sourceSnapshot,
                                                  2,
                                                  1,
                                                  storage::SourceArchiveClosure::Reason::Stopped,
                                                  quint64(seconds * rate),
                                                  0,
                                                  0,
                                                  false};
            QVERIFY(archive.finalize(closure));
            QVector<math::LocationBand> bands;
            for (const auto frequency : math::LocationCorrection::BandFrequencies) {
                // Twenty segments without a trend have 95 reverse arrangements on average.
                math::LocationBand band{frequency, 0.0, target ? -60.0 : -63.5};
                band.independentEstimates = 40;
                if (scenario != "untested") {
                    band.segments = 20;
                    band.reverseArrangements = target && scenario == "drifting" ? 10 : 95;
                }
                bands.append(band);
            }
            QVERIFY(archive.recordLocationSpectrum(bands));
            QFile file(QDir(root).filePath("measurement.json"));
            QVERIFY(file.open(QIODevice::WriteOnly));
            const QJsonObject manifest{{"schema", 1},
                                       {"kind", "unvalidated-recording"},
                                       {"measurementId", captureId},
                                       {"request", request},
                                       {"state", "stopped"},
                                       {"startedUtc", began.toString(Qt::ISODateWithMs)},
                                       {"updatedUtc", began.addSecs(15).toString(Qt::ISODateWithMs)}};
            QVERIFY(file.write(QJsonDocument(manifest).toJson()) > 0);
        };
        const auto baseline = workspace.prepareLocationCheck(measurementPointId, "measurement", "FOH", 15,
                                                             QJsonObject::fromVariantMap(signal));
        QVERIFY2(!baseline.isEmpty(), qPrintable(workspace.lastError()));
        writeCapture(baseline, false);
        auto changedSignal = signal;
        changedSignal["gain"] = -20;
        if (scenario == "signal-changed") {
            QVERIFY(workspace
                        .prepareLocationCheck(measurementPointId, "target", "Front row", 15,
                                              QJsonObject::fromVariantMap(changedSignal),
                                              baseline.value("measurementId").toString())
                        .isEmpty());
            QCOMPARE(source, originalSource);
            return;
        }
        const auto target = workspace.prepareLocationCheck(measurementPointId, "target", "Front row", 15,
                                                           QJsonObject::fromVariantMap(signal),
                                                           baseline.value("measurementId").toString());
        if (scenario == "untested") {
            // The baseline is inspected when the target is prepared and is too short for the trend test.
            QVERIFY(target.isEmpty());
            QVERIFY(workspace.lastError().contains("too short"));
            QCOMPARE(source, originalSource);
            return;
        }
        QVERIFY2(!target.isEmpty(), qPrintable(workspace.lastError()));
        writeCapture(target, true);
        if (scenario == "generator-changed")
            internalSignal["revision"] = "1";
        if (scenario == "source-changed")
            source["gain"] = 1;
        if (scenario == "audit-failure")
            withDatabase(databasePath, [](QSqlDatabase& db) {
                QSqlQuery query(db);
                QVERIFY(
                    query.exec("CREATE TRIGGER reject_location BEFORE INSERT ON events "
                               "WHEN NEW.kind='location-correction-applied' BEGIN SELECT RAISE(FAIL,'fixture'); END"));
            });
        const auto replacement =
            workspace
                .applyCapturedLocation(measurementPointId, baseline.value("measurementId").toString(),
                                       target.value("measurementId").toString(), true)
                .toVariantMap();
        if (scenario != "valid") {
            QVERIFY(replacement.isEmpty());
            QVERIFY(!workspace.lastError().isEmpty());
            QCOMPARE(testsupport::measurementJson(workspace).first().toMap(), original);
            if (scenario != "source-changed")
                QCOMPARE(source, originalSource);
            if (scenario == "audit-failure")
                QCOMPARE(adjustments, 2);
            return;
        }
        QVERIFY2(!replacement.isEmpty(), qPrintable(workspace.lastError()));
        const auto location = source.value("locationCorrection").toObject();
        const auto correction = math::LocationCorrection::fromJson(location);
        // The synthetic transfer is flat, so every curve receives the same correction.
        QVERIFY(std::abs(correction.correctionDb(Weighting::A) - 3.5) < 1e-10);
        QVERIFY(std::abs(correction.correctionDb(Weighting::C) - 3.5) < 1e-10);
        QVERIFY(std::abs(correction.correctionDb(Weighting::Z) - 3.5) < 1e-10);
        QCOMPARE(location.value("bands").toArray().size(), int(math::LocationCorrection::BandFrequencies.size()));
        QCOMPARE(source.value("gain"), originalSource.value("gain"));
        // The correction updates the same measurement and keeps its calibration pre-check.
        QCOMPARE(testsupport::measurementJson(workspace).size(), 1);
        QCOMPARE(replacement.value("id"), original.value("id"));
        QCOMPARE(replacement.value("state"), original.value("state"));
        const auto frozen = replacement.value("points").toList();
        QCOMPARE(frozen.first().toMap().value("checks"), point.value("checks"));
        const auto corrected = frozen.first().toMap().value("snapshot").toMap().value("chain").toMap();
        QCOMPARE(
            math::LocationCorrection::fromJson(QJsonObject::fromVariantMap(corrected.value("audienceLocation").toMap()))
                .correctionDb(Weighting::A),
            3.5);
        withDatabase(databasePath, [&](QSqlDatabase& db) {
            QSqlQuery query(db);
            QVERIFY(query.exec("SELECT COUNT(*) FROM events WHERE kind='location-correction-applied'"));
            QVERIFY(query.next());
            QCOMPARE(query.value(0).toInt(), 1);
        });
        const auto replacementPoint = frozen.first().toMap().value("id").toString();
        QVERIFY(workspace.prepareRecording(replacement.value("id").toString(), true).isEmpty());
        QVERIFY(workspace.lastError().contains("shared source correction"));
        const auto disabled = workspace.setLocationEnabled(replacementPoint, false).toVariantMap();
        QVERIFY2(!disabled.isEmpty(), qPrintable(workspace.lastError()));
        // Disabling keeps the measured transfer but stops applying it.
        const auto stored = source.value("locationCorrection").toObject();
        QVERIFY(!stored.value("enabled").toBool());
        QCOMPARE(stored.value("bands").toArray().size(), int(math::LocationCorrection::BandFrequencies.size()));
        QCOMPARE(math::LocationCorrection::fromJson(stored).correctionDb(Weighting::A), 0.0);
        const auto inactive = disabled.value("points")
                                  .toList()
                                  .first()
                                  .toMap()
                                  .value("snapshot")
                                  .toMap()
                                  .value("chain")
                                  .toMap()
                                  .value("audienceLocation")
                                  .toMap();
        QCOMPARE(math::LocationCorrection::fromJson(QJsonObject::fromVariantMap(inactive)).correctionDb(Weighting::A),
                 0.0);
        QCOMPARE(disabled.value("id"), original.value("id"));
        QCOMPARE(testsupport::measurementJson(workspace).size(), 1);
        QCOMPARE(disabled.value("points").toList().first().toMap().value("checks"), point.value("checks"));
    }

    void measurementsListTheirPointsInTheOrderOfTheJob()
    {
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());
        QVERIFY(workspace.createJob("Order", "custom"));
        const auto jobId = testsupport::jobJson(workspace).last().toMap().value("id").toString();
        for (const auto& name : {"Stage", "FOH", "Box", "Delay", "Balcony", "Rear", "Side", "Wing"})
            QVERIFY(workspace.addPoint(jobId, name, QUuid::createUuid().toString(), chain()));
        QStringList jobOrder;
        for (const auto& point : testsupport::jobJson(workspace).last().toMap().value("points").toList())
            jobOrder.append(point.toMap().value("id").toString());
        QCOMPARE(jobOrder.size(), 8);
        for (int run = 0; run < 3; ++run) {
            QVERIFY(workspace.prepareMeasurement(jobId, "Run " + QString::number(run), "Operator"));
            QStringList order;
            for (const auto& point : testsupport::measurementJson(workspace).last().toMap().value("points").toList())
                order.append(point.toMap().value("jobPointId").toString());
            QCOMPARE(order, jobOrder);
            QVERIFY(workspace.cancelPreparation(
                testsupport::measurementJson(workspace).last().toMap().value("id").toString(), "Next"));
        }
    }

    void savedProfilesRemainIndependentOfMeasurements()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        QString savedId;
        QVariantMap original;
        {
            workspace::Workspace workspace(path);
            QVERIFY(workspace.initialize());
            const QVariantList rules{
                QVariantMap{{"id", "leq"}, {"metric", "leqADb"}, {"comparison", "less-or-equal"}, {"limitDb", 95.0}}};
            QVERIFY(workspace.saveProfile("Festival", QJsonArray::fromVariantList(rules), "Operator policy"));
            savedId = testsupport::profileJson(workspace).last().toMap().value("id").toString();
            QVERIFY(workspace.createJob("Stage", savedId));
            const auto jobId = testsupport::jobJson(workspace).last().toMap().value("id").toString();
            QVERIFY(workspace.addPoint(jobId, "FOH", QUuid::createUuid().toString(), chain()));
            QVERIFY(workspace.prepareMeasurement(jobId, "Show", "Operator"));
            original = testsupport::measurementJson(workspace).first().toMap().value("profile").toMap();
            QVERIFY(workspace.saveProfile("Festival revised", {}, "", savedId));
            QCOMPARE(testsupport::measurementJson(workspace).first().toMap().value("profile").toMap(), original);
            QCOMPARE(testsupport::jobJson(workspace).first().toMap().value("profile").toMap(), original);
            QVERIFY(workspace.updateJobProfile(jobId, savedId));
            QVERIFY(workspace.prepareMeasurement(jobId, "Next show", "Operator"));
            QCOMPARE(testsupport::measurementJson(workspace)
                         .last()
                         .toMap()
                         .value("profile")
                         .toMap()
                         .value("name")
                         .toString(),
                     QString("Festival revised"));
            QVERIFY(!workspace.saveProfile("Bad", QJsonArray::fromVariantList(rules), "", savedId));
            QVERIFY(!workspace.deleteProfile("custom"));
        }
        workspace::Workspace reopened(path);
        QVERIFY(reopened.initialize());
        QCOMPARE(testsupport::profileJson(reopened).last().toMap().value("name").toString(),
                 QString("Festival revised"));
        QCOMPARE(testsupport::measurementJson(reopened).first().toMap().value("profile").toMap(), original);
        QVERIFY(reopened.deleteProfile(savedId));
        QCOMPARE(testsupport::measurementJson(reopened).first().toMap().value("profile").toMap(), original);
        QVERIFY(!reopened.createJob("Missing template", savedId));
    }

    void reportLayoutsAreSavedListedAndProtected()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        QString customId;
        {
            workspace::Workspace workspace(path);
            QVERIFY(workspace.initialize());
            auto layouts = workspace.reportLayouts();
            QCOMPARE(layouts.size(), 1);
            QCOMPARE(layouts.first().id, QString("default"));
            QCOMPARE(layouts.first().name, QString("Default"));
            QVERIFY(layouts.first().builtIn);
            const auto builtIn = workspace.reportLayout("default");
            QCOMPARE(workspace.reportLayout({}), builtIn);
            QVERIFY(builtIn.value("builtIn").toBool());
            QCOMPARE(builtIn.value("layout").toObject().value("sections").toArray().size(), 7);

            customId = workspace.saveReportLayout(reportLayoutDefinition("  Short  "));
            QVERIFY2(!QUuid(customId).isNull(), qPrintable(workspace.lastError()));
            layouts = workspace.reportLayouts();
            QCOMPARE(layouts.size(), 2);
            QCOMPARE(layouts.first().id, QString("default"));
            QCOMPARE(layouts.last().id, customId);
            QCOMPARE(layouts.last().name, QString("Short"));
            QVERIFY(!layouts.last().builtIn);
            const auto custom = workspace.reportLayout(customId);
            QVERIFY(!custom.value("builtIn").toBool());
            QCOMPARE(custom.value("layout").toObject().value("id").toString(), customId);
            QCOMPARE(
                custom.value("layout").toObject().value("sections").toArray().first().toObject().value("id").toString(),
                QString("metadata"));
            QVERIFY(!custom.value("layout")
                         .toObject()
                         .value("options")
                         .toObject()
                         .value("points")
                         .toObject()
                         .value("history")
                         .toBool());
            QCOMPARE(custom.value("sha256").toString().size(), 64);
            QCOMPARE(workspace.reportLayoutDetails().last().toObject(), custom);

            // An update keeps the id and replaces the definition.
            auto changed = reportLayoutDefinition("Renamed");
            changed["id"] = customId;
            QCOMPARE(workspace.saveReportLayout(changed), customId);
            QCOMPARE(workspace.reportLayouts().size(), 2);
            QCOMPARE(workspace.reportLayout(customId).value("name").toString(), QString("Renamed"));

            // Invalid definitions are rejected by the layout validation and change nothing.
            QVERIFY(workspace.saveReportLayout(reportLayoutDefinition("Broken", false)).isEmpty());
            QVERIFY2(workspace.lastError().contains("cannot be disabled"), qPrintable(workspace.lastError()));
            QVERIFY(workspace.saveReportLayout({{"schema", 1}, {"name", "No sections"}}).isEmpty());
            QCOMPARE(workspace.reportLayouts().size(), 2);

            // The built-in layout can be neither overwritten nor deleted; unknown layouts are refused.
            auto overwrite = reportLayoutDefinition("Mine");
            overwrite["id"] = "default";
            QVERIFY(workspace.saveReportLayout(overwrite).isEmpty());
            QVERIFY(workspace.lastError().contains("built-in"));
            overwrite["id"] = QUuid::createUuid().toString(QUuid::WithoutBraces);
            QVERIFY(workspace.saveReportLayout(overwrite).isEmpty());
            QVERIFY(!workspace.deleteReportLayout("default"));
            QVERIFY(workspace.lastError().contains("built-in"));
            QVERIFY(!workspace.deleteReportLayout(QUuid::createUuid().toString(QUuid::WithoutBraces)));
            QVERIFY(workspace.reportLayout("missing").isEmpty());
            QVERIFY(!workspace.lastError().isEmpty());
            QCOMPARE(workspace.reportLayouts().size(), 2);
        }
        workspace::Workspace reopened(path);
        QVERIFY(reopened.initialize());
        QCOMPARE(reopened.reportLayouts().size(), 2);
        QCOMPARE(reopened.reportLayout(customId).value("name").toString(), QString("Renamed"));
        QVERIFY2(reopened.deleteReportLayout(customId), qPrintable(reopened.lastError()));
        QCOMPARE(reopened.reportLayouts().size(), 1);
        QVERIFY(reopened.reportLayout(customId).isEmpty());
        QVERIFY(!reopened.deleteReportLayout(customId));
    }

    void savedReportLayoutsAreLimitedAndValidatedWhenLoaded()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        workspace::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        for (int i = 0; i < 64; ++i)
            QVERIFY2(!workspace.saveReportLayout(reportLayoutDefinition(QString("Layout %1").arg(i))).isEmpty(),
                     qPrintable(workspace.lastError()));
        QVERIFY(workspace.saveReportLayout(reportLayoutDefinition("One too many")).isEmpty());
        QCOMPARE(workspace.reportLayouts().size(), 65);
        const auto id = workspace.reportLayouts().last().id;
        withDatabase(path, [&](QSqlDatabase& database) {
            QSqlQuery query(database);
            query.prepare("UPDATE saved_report_layouts SET definition='{}' WHERE id=?");
            query.addBindValue(id);
            QVERIFY(query.exec());
        });
        QVERIFY(!workspace.reload());
        QVERIFY(workspace.lastError().contains("report layout is damaged"));
        QVERIFY(!workspace.ready());
    }

    void deletingJobsIsAtomic_data()
    {
        QTest::addColumn<QString>("failure");
        QTest::newRow("multiple-measurements") << QString();
        QTest::newRow("rollback-after-first-measurement") << QString("database");
        QTest::newRow("capture-guard") << QString("active");
    }

    void deletingJobsIsAtomic()
    {
        QFETCH(QString, failure);
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        workspace::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        const auto first = addPreparedMeasurement(workspace);
        const auto jobId = testsupport::jobJson(workspace).first().toMap().value("id").toString();
        QVERIFY(workspace.prepareMeasurement(jobId, "Second", "Operator"));
        const auto second = testsupport::measurementJson(workspace).last().toMap().value("id").toString();
        const auto other = addPreparedMeasurement(workspace);
        QStringList rawFiles, exports;
        const auto prepared = testsupport::measurementJson(workspace);
        for (const auto& id : {first, second}) {
            const auto measurement = *std::find_if(prepared.cbegin(), prepared.cend(), [&](const QVariant& entry) {
                return entry.toMap().value("id").toString() == id;
            });
            const auto point = measurement.toMap().value("points").toList().first().toMap().value("id").toString();
            const auto root = directory.filePath("worker/recordings/" + id);
            const auto pointPath = QDir(root).filePath(point);
            QVERIFY(QDir().mkpath(pointPath));
            const auto raw = QDir(pointPath).filePath("00000000000000000000.ofmts");
            {
                storage::TimeSeriesArchive archive(pointPath, {QUuid(id), QUuid(point), 48000, 2.0});
                QVERIFY(archive.open());
                math::EnergyInterval interval;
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
            withDatabase(path, [&](QSqlDatabase& database) {
                QSqlQuery query(database);
                query.prepare(
                    "INSERT INTO events(job_id,kind,utc,payload) VALUES(?,'measurement-recording-imported',?,?)");
                query.addBindValue(jobId);
                query.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
                query.addBindValue(
                    QString::fromUtf8(QJsonDocument(QJsonObject{{"measurementId", id},
                                                                {"directory", QFileInfo(root).canonicalFilePath()},
                                                                {"points", QJsonArray{}}})
                                          .toJson()));
                QVERIFY(query.exec());
            });
        }
        if (failure == "database") {
            withDatabase(path, [&](QSqlDatabase& database) {
                QSqlQuery query(database);
                QVERIFY(query.exec("CREATE TRIGGER fail_second BEFORE DELETE ON measurements WHEN OLD.id='" + second +
                                   "' BEGIN SELECT RAISE(ABORT,'test'); END"));
            });
        }
        workspace.setMeasurementDeletionGuard([&](const QStringList& ids, QString& error) {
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
        QCOMPARE(testsupport::measurementJson(workspace).size(), failure.isEmpty() ? 1 : 3);
        QCOMPARE(testsupport::jobJson(workspace).size(), failure.isEmpty() ? 1 : 2);
        for (const auto& raw : rawFiles)
            QCOMPARE(QFileInfo::exists(raw), !failure.isEmpty());
        for (const auto& report : exports)
            QVERIFY(QFileInfo::exists(report));
        QVERIFY(workspace.reload());
        if (failure.isEmpty()) {
            QVERIFY(!workspace.prepareMeasurement(jobId, "Deleted", "Operator"));
            QCOMPARE(countRows(path, "jobs"), 2); // Retained journal identities.
            const auto emptyJob = testsupport::jobJson(workspace).first().toMap().value("id").toString();
            workspace.setMeasurementDeletionGuard({});
            QVERIFY(workspace.deleteMeasurement(other));
            QVERIFY(workspace.deleteJob(emptyJob));
            QVERIFY(testsupport::jobJson(workspace).isEmpty());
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
        workspace::Workspace workspace(databasePath);
        QVERIFY(workspace.initialize());
        const auto id = addPreparedMeasurement(workspace);
        QVERIFY(!id.isEmpty());
        const auto measurement = testsupport::measurementJson(workspace).first().toMap();
        const auto measurementPointId = measurement.value("points").toList().first().toMap().value("id").toString();
        QVERIFY(testsupport::recordCapturedPreCheck(workspace, measurementPointId, directory.path(), preCheck()));
        const auto otherId = addPreparedMeasurement(workspace);
        const auto root = directory.filePath("recording");
        const auto pointPath = QDir(root).filePath(measurementPointId);
        {
            storage::TimeSeriesArchive archive(
                pointPath, {failure == "foreign" || failure == "legacy-foreign" ? QUuid::createUuid() : QUuid(id),
                            QUuid(measurementPointId), 48000, 2.0});
            QVERIFY(archive.open());
            const auto sourceId = QUuid::createUuid();
            const auto sourceSnapshot = chain().value("sourceSnapshot").toObject();
            QVERIFY(archive.recordSourceStart({sourceId, sourceSnapshot, 1, 0, {}}));
            math::EnergyInterval interval;
            interval.sampleCount = 48000;
            interval.sumSquaredFullScale = 480;
            interval.peakFullScale = 0.1;
            QVERIFY(archive.append({interval}));
            storage::SourceArchiveClosure closure;
            closure.sourceId = sourceId;
            closure.sourceSnapshot = sourceSnapshot;
            closure.channelCount = 1;
            closure.channel = 0;
            closure.observedFrames = 48000;
            QVERIFY(archive.finalize(closure));
            QVERIFY(archive.recordLocationSpectrum({{1000.0, 0.0, 60.0}}));
        }
        const auto rewriteArchive = [&](const QString& path, const QUuid& owner, bool legacy, bool damaged) {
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
            rewriteArchive(firstChunk, failure == "legacy-foreign" ? QUuid::createUuid() : QUuid(id), true,
                           failure == "legacy-checksum");
        QFile manifest(QDir(root).filePath("measurement.json"));
        QVERIFY(manifest.open(QIODevice::WriteOnly));
        manifest.write(QJsonDocument(QJsonObject{{"request", QJsonObject{{"measurementId", id}}}}).toJson());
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
        const auto checkPoint = QDir(checkRoot).filePath(measurementPointId);
        if (failure.startsWith("guided")) {
            QVERIFY(QDir().mkpath(checkPoint));
            QVERIFY(QFile::copy(QDir(pointPath).filePath("00000000000000000000.ofmts"),
                                QDir(checkPoint).filePath("00000000000000000000.ofmts")));
            rewriteArchive(QDir(checkPoint).filePath("00000000000000000000.ofmts"),
                           failure == "guided-foreign"        ? QUuid::createUuid()
                           : failure == "guided-legacy-owner" ? QUuid(id)
                                                              : QUuid(operationId),
                           failure.startsWith("guided-legacy"), false);
            workspace.setMeasurementDeletionGuard([](const QStringList&, QString&) { return true; });
        }
        withDatabase(databasePath, [&](QSqlDatabase& database) {
            QSqlQuery query(database);
            query.prepare("INSERT INTO events(job_id,kind,utc,payload) VALUES(?,'measurement-recording-imported',?,?)");
            query.addBindValue(measurement.value("jobId"));
            query.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
            query.addBindValue(
                QString::fromUtf8(QJsonDocument(QJsonObject{{"measurementId", id},
                                                            {"directory", QFileInfo(root).canonicalFilePath()},
                                                            {"points", QJsonArray{}}})
                                      .toJson()));
            QVERIFY(query.exec());
            if (failure.startsWith("guided")) {
                query.prepare("INSERT INTO events(job_id,kind,utc,payload) VALUES(?,'acoustic-check-requested',?,?)");
                query.addBindValue(measurement.value("jobId"));
                query.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
                query.addBindValue(QString::fromUtf8(
                    QJsonDocument(
                        QJsonObject{{"measurementId", id}, {"request", QJsonObject{{"measurementId", operationId}}}})
                        .toJson()));
                QVERIFY(query.exec());
            }
            if (failure == "database" || failure == "guided-database")
                QVERIFY(query.exec("CREATE TRIGGER prevent_delete BEFORE DELETE ON measurements "
                                   "BEGIN SELECT RAISE(ABORT,'test deletion failure'); END"));
        });
        QVERIFY(workspace.reload());
        auto retainedPointPath = pointPath;
        if (failure == "symlink") {
            const auto external = directory.filePath("external-data");
            QVERIFY(QDir().rename(pointPath, external));
            QVERIFY(QFile::link(external, pointPath));
            retainedPointPath = external;
        }
        if (failure == "active")
            workspace.setMeasurementDeletionGuard([](const QStringList&, QString& error) {
                error = "Capture is active";
                return false;
            });
        QLockFile writer(QDir(pointPath).filePath(".writer.lock"));
        if (failure == "writer")
            QVERIFY(writer.tryLock());
        const bool succeeds =
            failure.isEmpty() || failure == "guided" || failure == "legacy" || failure.startsWith("guided-legacy");
        QCOMPARE(workspace.deleteMeasurement(id), succeeds);
        QVERIFY(QFileInfo::exists(QDir(retainedPointPath).filePath(QFileInfo(reportPath).fileName())));
        QVERIFY(QFileInfo::exists(QDir(retainedPointPath).filePath(QFileInfo(unrelatedPath).fileName())));
        QCOMPARE(testsupport::measurementJson(workspace).last().toMap().value("id").toString(), otherId);
        if (succeeds) {
            QCOMPARE(testsupport::measurementJson(workspace).size(), 1);
            QCOMPARE(countRows(databasePath, "field_checks"), 0);
            QVERIFY(!QFileInfo::exists(QDir(pointPath).filePath("00000000000000000000.ofmts")));
            QVERIFY(!QFileInfo::exists(QDir(pointPath).filePath("location-spectrum.ofmls")));
            QVERIFY(!QFileInfo::exists(manifest.fileName()));
            QVERIFY(!QFileInfo::exists(QDir(checkPoint).filePath("00000000000000000000.ofmts")));
            if (failure == "guided" || failure.startsWith("guided-legacy")) {
                QFile marker(QDir(checkRoot).filePath("measurement-deleted.ofmd"));
                QVERIFY(marker.open(QIODevice::ReadOnly));
                QCOMPARE(marker.readAll(), operationId.toUtf8() + '\n');
            }
            QVERIFY(workspace.reload());
            QCOMPARE(testsupport::measurementJson(workspace).size(), 1);
        } else {
            QVERIFY(!workspace.lastError().isEmpty());
            QCOMPARE(testsupport::measurementJson(workspace).size(), 2);
            QCOMPARE(countRows(databasePath, "field_checks"), 1);
            QVERIFY(QFileInfo::exists(QDir(retainedPointPath).filePath("00000000000000000000.ofmts")));
            QVERIFY(QFileInfo::exists(manifest.fileName()));
            if (failure == "guided-database") {
                QVERIFY(QFileInfo::exists(QDir(checkPoint).filePath("00000000000000000000.ofmts")));
                QVERIFY(!QFileInfo::exists(QDir(checkRoot).filePath("measurement-deleted.ofmd")));
            }
        }
    }

    void deletingUnconfirmedRecordingIsBlocked()
    {
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());
        const auto id = addPreparedMeasurement(workspace);
        workspace.setRecordingSourceResolver([](const QString&, const QJsonObject&, QJsonObject& binding, QString&) {
            binding = {{"device", "fixture"}, {"channel", 0}, {"channels", 1}, {"sampleRate", 48000}};
            return true;
        });
        const auto point = testsupport::measurementJson(workspace)
                               .first()
                               .toMap()
                               .value("points")
                               .toList()
                               .first()
                               .toMap()
                               .value("id")
                               .toString();
        QVERIFY(!workspace.prepareRecording(id, true).isEmpty());
        QVERIFY(!workspace.deleteMeasurement(id));
        QCOMPARE(testsupport::measurementJson(workspace).size(), 1);
    }

    void deletingEventAudioChecksOwnershipAndRollsBack_data()
    {
        QTest::addColumn<QString>("scenario");
        for (const auto* name : {"valid", "foreign", "orphan", "rollback", "other-workspace"})
            QTest::newRow(name) << QString::fromLatin1(name);
#ifdef Q_OS_UNIX
        QTest::newRow("symbolic-audio") << QString("symbolic");
#endif
    }

    void deletingEventAudioChecksOwnershipAndRollsBack()
    {
        QFETCH(QString, scenario);
        QTemporaryDir directory;
        const auto database = directory.filePath("workspace.sqlite");
        workspace::Workspace workspace(database);
        QVERIFY(workspace.initialize());
        const QVariantList rules{QVariantMap{
            {"id", "peak"}, {"metric", "sampledPeakCDb"}, {"comparison", "less-or-equal"}, {"limitDb", 90.0}}};
        QVERIFY(workspace.createJob("Stage", "custom", QJsonArray::fromVariantList(rules), "Event threshold"));
        const auto jobId = testsupport::jobJson(workspace).first().toMap().value("id").toString();
        const auto sourceId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        QVERIFY(workspace.addPoint(jobId, "FOH", sourceId, chain()));
        QVERIFY(workspace.prepareMeasurement(jobId, "Show", "Operator"));
        const auto measurement = testsupport::measurementJson(workspace).first().toMap();
        const auto measurementId = measurement.value("id").toString();
        const auto measurementPointId = measurement.value("points").toList().first().toMap().value("id").toString();
        QTemporaryDir otherWorkspace;
        const auto root = scenario == "other-workspace" ? otherWorkspace.filePath("worker/recordings/" + measurementId)
                                                        : directory.filePath("recording");
        const auto pointPath = QDir(root).filePath(measurementPointId);
        QVERIFY(QDir().mkpath(pointPath));
        audio::EventAudioRecorder recorder({pointPath,
                                            {QUuid(measurementId), QUuid(measurementPointId), 8000, 2.0},
                                            QUuid(sourceId),
                                            0,
                                            QJsonObject::fromVariantMap(measurement.value("profile").toMap()),
                                            {}},
                                           std::make_shared<audio::EventAudioBudget>(1024 * 1024));
        QVERIFY2(recorder.prepare(), qPrintable(recorder.lastError()));
        math::EnergyInterval interval;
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
            object["measurementPointId"] = QUuid::createUuid().toString(QUuid::WithoutBraces);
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
        QFile manifest(QDir(root).filePath("measurement.json"));
        QVERIFY(manifest.open(QIODevice::WriteOnly));
        QVERIFY(manifest.write(
                    QJsonDocument(QJsonObject{{"request", QJsonObject{{"measurementId", measurementId}}}}).toJson()) >
                0);
        manifest.close();
        withDatabase(database, [&](QSqlDatabase& db) {
            QSqlQuery query(db);
            query.prepare("INSERT INTO events(job_id,kind,utc,payload) VALUES(?,'measurement-recording-imported',?,?)");
            query.addBindValue(jobId);
            query.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
            query.addBindValue(
                QString::fromUtf8(QJsonDocument(QJsonObject{{"measurementId", measurementId},
                                                            {"directory", QFileInfo(root).canonicalFilePath()},
                                                            {"points", QJsonArray{}}})
                                      .toJson()));
            QVERIFY(query.exec());
            if (scenario == "rollback")
                QVERIFY(query.exec("CREATE TRIGGER prevent_event_delete BEFORE DELETE ON measurements "
                                   "BEGIN SELECT RAISE(ABORT,'test rollback'); END"));
        });
        QVERIFY(workspace.reload());
        const bool succeeds = scenario == "valid" || scenario == "other-workspace";
        QCOMPARE(workspace.deleteMeasurement(measurementId), succeeds);
        QCOMPARE(QFileInfo::exists(metadataPath), scenario != "valid");
        QCOMPARE(QFileInfo::exists(audioPath), scenario != "valid");
        if (succeeds) {
            QVERIFY(testsupport::measurementJson(workspace).isEmpty());
        } else {
            QVERIFY(!workspace.lastError().isEmpty());
            QCOMPARE(testsupport::measurementJson(workspace).size(), 1);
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
        workspace::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        const auto id = addPreparedMeasurement(workspace);
        QVERIFY(!id.isEmpty());
        const auto original = testsupport::measurementJson(workspace).first().toMap();
        workspace.setRecordingSourceResolver([](const QString&, const QJsonObject&, QJsonObject& binding, QString&) {
            binding = {{"device", "fixture"}, {"channel", 0}, {"channels", 1}, {"sampleRate", 48000}};
            return true;
        });
        const auto measurementPointId = original.value("points").toList().first().toMap().value("id").toString();
        const auto request = workspace.prepareRecording(id, true);
        QVERIFY(!request.isEmpty());
        QVERIFY(workspace.renameMeasurement(id, " New display name "));
        QVERIFY(workspace.renameMeasurement(id, "Final display name"));
        const auto renamed = testsupport::measurementJson(workspace).first().toMap();
        QCOMPARE(renamed.value("name"), original.value("name"));
        QCOMPARE(renamed.value("displayName").toString(), "Final display name");
        QCOMPARE(renamed.value("points"), original.value("points"));
        QCOMPARE(workspace.recordingRequest(id), request);
        QVERIFY(!workspace.renameMeasurement(id, "  "));
        QVERIFY(!workspace.renameMeasurement("unknown", "Other"));
        QCOMPARE(testsupport::measurementJson(workspace).first().toMap().value("displayName").toString(),
                 "Final display name");
        workspace::Workspace reopened(path);
        QVERIFY(reopened.initialize());
        QCOMPARE(testsupport::measurementJson(reopened).first().toMap().value("displayName").toString(),
                 "Final display name");
        QCOMPARE(reopened.recordingRequest(id), request);
    }

    void recordingScaleUsesFrozenSourceGain()
    {
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());
        QVERIFY(!addPreparedMeasurement(workspace).isEmpty());
        const auto point =
            testsupport::measurementJson(workspace).first().toMap().value("points").toList().first().toMap();
        const auto suggestion = workspace.recordingScaleSuggestion(point.value("id").toString());
        QCOMPARE(suggestion.value("provenance").toString(), "source-gain");
        QCOMPARE(suggestion.value("pascalsPerFullScale").toDouble(), 200.0);
        QCOMPARE(suggestion.value("gainDb").toDouble(), 0.0);
        QVERIFY(workspace.recordingScaleSuggestion("unknown").isEmpty());
    }

    void changingProfilesAndLocationsPreservesExistingPreparations()
    {
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());
        QVERIFY(!addPreparedMeasurement(workspace).isEmpty());
        const auto original = testsupport::measurementJson(workspace).first().toMap();
        const auto job = testsupport::jobJson(workspace).first().toMap();
        const auto jobId = job.value("id").toString();
        const auto jobPointId = job.value("points").toList().first().toMap().value("id").toString();
        QVERIFY(!workspace.updateJobProfile(jobId, "audience-de"));
        QVERIFY(workspace.updateJobProfile(jobId, "din15905-5-2022"));
        QVERIFY(!workspace.prepareMeasurement(jobId, "Missing locations", "Operator"));
        QVariantMap location{{"measurementLocation", "Front row"},
                             {"referenceLocation", "Front row"},
                             {"method", "direct"},
                             {"bands", QVariantList{}}};
        QVERIFY(workspace.updateAudienceLocation(jobId, jobPointId, QJsonObject::fromVariantMap(location)));
        QVERIFY(workspace.prepareMeasurement(jobId, "Audience measurement", "Operator"));
        QCOMPARE(testsupport::measurementJson(workspace).first().toMap().value("profile"), original.value("profile"));
        QCOMPARE(testsupport::measurementJson(workspace).first().toMap().value("points"), original.value("points"));
        auto current = testsupport::measurementJson(workspace).last().toMap();
        QCOMPARE(current.value("profile").toMap().value("id").toString(), "din15905-5-2022");
        const auto frozenPoints = current.value("points");
        location["method"] = "transfer";
        location["referenceLocation"] = "At main PA";
        location["bands"] =
            QVariantList{QVariantMap{{"frequencyHz", 1000.0}, {"transferDb", 2.0}, {"monitorDb", -60.0}}};
        QVERIFY(!workspace.updateAudienceLocation(jobId, jobPointId, QJsonObject::fromVariantMap(location)));
        location["evidence"] = "Comparison measurement";
        QVERIFY(workspace.updateAudienceLocation(jobId, jobPointId, QJsonObject::fromVariantMap(location)));
        QCOMPARE(testsupport::measurementJson(workspace).last().toMap().value("points"), frozenPoints);
    }

    void customAssessmentIsValidatedAndFrozen()
    {
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());
        const QVariantList rules{
            QVariantMap{{"id", "leq-a"}, {"metric", "leqADb"}, {"limitDb", 80.0}, {"comparison", "less-or-equal"}}};
        QVERIFY(!workspace.createJob("Rejected", "custom", QJsonArray::fromVariantList(rules)));
        QVERIFY(testsupport::jobJson(workspace).isEmpty());
        QVERIFY(!workspace.createJob("Rejected", "occupational-eu", QJsonArray::fromVariantList(rules),
                                     "Declared threshold"));
        QVERIFY(testsupport::jobJson(workspace).isEmpty());
        auto invalid = rules.first().toMap();
        invalid["metric"] = "inventedMetric";
        QVERIFY(
            !workspace.createJob("Rejected", "custom", {QJsonObject::fromVariantMap(invalid)}, "Declared threshold"));
        QVERIFY(testsupport::jobJson(workspace).isEmpty());
        QVERIFY(
            workspace.createJob("Threshold job", "custom", QJsonArray::fromVariantList(rules), "Operator policy <80>"));
        const auto job = testsupport::jobJson(workspace).first().toMap();
        const auto profile = job.value("profile").toMap();
        QCOMPARE(profile.value("revision").toInt(), 2);
        QCOMPARE(profile.value("assessmentRules").toList(), rules);
        QCOMPARE(profile.value("source").toString(), "Operator policy <80>");
        QVERIFY(workspace.addPoint(job.value("id").toString(), "Point", QUuid::createUuid().toString(), chain()));
        QVERIFY(workspace.prepareMeasurement(job.value("id").toString(), "Measurement", "Operator"));
        QCOMPARE(testsupport::measurementJson(workspace).first().toMap().value("profile").toMap(), profile);
        QCOMPARE(testsupport::measurementJson(workspace)
                     .first()
                     .toMap()
                     .value("profileAssessment")
                     .toMap()
                     .value("status")
                     .toString(),
                 "not-assessable");
        QVERIFY(workspace.reload());
        QCOMPARE(testsupport::measurementJson(workspace).first().toMap().value("profile").toMap(), profile);
    }

    void capturedGainAdjustment_data()
    {
        QTest::addColumn<QString>("scenario");
        for (const auto* name : {"valid", "confirmation", "changed-source", "audit-failure", "clipped", "no-stability"})
            QTest::newRow(name) << QString::fromLatin1(name);
    }

    void capturedGainAdjustment()
    {
        QFETCH(QString, scenario);
        QTemporaryDir directory;
        const auto dbPath = directory.filePath("workspace.sqlite");
        workspace::Workspace workspace(dbPath);
        QVERIFY(workspace.initialize());
        const auto measurementId = addPreparedMeasurement(
            workspace,
            {QVariantMap{
                {"id", "peak"}, {"metric", "sampledPeakCDb"}, {"comparison", "less-or-equal"}, {"limitDb", 150.0}}});
        auto point = testsupport::measurementJson(workspace).last().toMap().value("points").toList().first().toMap();
        const auto measurementPointId = point.value("id").toString();
        withDatabase(dbPath, [&](QSqlDatabase database) {
            QSqlQuery query(database);
            query.prepare("UPDATE measurements SET created_utc=? WHERE id=?");
            query.addBindValue(QDateTime::currentDateTimeUtc().addSecs(-60).toString(Qt::ISODateWithMs));
            query.addBindValue(measurementId);
            QVERIFY(query.exec());
        });
        auto currentSource = chain().value("sourceSnapshot").toObject();
        const auto originalSource = currentSource;
        workspace.setRecordingSourceResolver(
            [&](const QString&, const QJsonObject& expected, QJsonObject& binding, QString& error) {
                if (expected != currentSource) {
                    error = "Source changed";
                    return false;
                }
                binding = {{"device", "existing"}, {"channel", 1}, {"channels", 2}, {"sampleRate", 8000}};
                return true;
            });
        int adjustments = 0;
        workspace.setAcousticGainAdjuster([&](const QString&, const QJsonObject& expected, double gain,
                                              const std::optional<QJsonObject>& restore, QJsonObject& updated,
                                              QString& error) {
            if (currentSource != expected) {
                error = "Source changed";
                return false;
            }
            ++adjustments;
            currentSource["gain"] = gain;
            if (restore && restore->isEmpty())
                currentSource.remove("lastCalibration");
            else
                currentSource["lastCalibration"] = restore ? *restore : QJsonObject{{"aligned", gain}};
            updated = currentSource;
            return true;
        });
        const auto writeCheck = [&](const QVariantMap& targetPoint, const QString& targetMeasurement,
                                    const QString& path, double scale) {
            const auto snapshot = QJsonObject::fromVariantMap(targetPoint.value("snapshot").toMap());
            constexpr int rate = 8000;
            storage::TimeSeriesArchive archive(
                path, {QUuid(targetMeasurement), QUuid(targetPoint.value("id").toString()), rate, scale});
            QVERIFY(archive.open());
            storage::SourceArchiveStart start{
                QUuid(snapshot.value("sourceId").toString()),
                snapshot.value("chain").toObject().value("sourceSnapshot").toObject(), 2, 1,
                math::FieldCheckConfiguration{math::FieldCheckConfiguration::Phase::Pre, 94.0, 1.0}};
            QVERIFY(archive.recordSourceStart(start));
            math::FieldCheckAccumulator accumulator(rate, scale, *start.fieldCheck);
            const std::vector<float> samples(scenario == "no-stability" ? rate : 3 * rate,
                                             scenario == "clipped" ? 1.0f : 0.0025f);
            accumulator.addSamples(samples.data(), samples.size());
            const auto energy = accumulator.result().energy;
            math::EnergyInterval interval;
            interval.sampleCount = energy.sampleCount;
            interval.sumSquaredFullScale = energy.sumSquaredFullScale;
            interval.peakFullScale = energy.peakFullScale;
            interval.clippedSampleCount = energy.clippedSampleCount;
            QVERIFY(archive.append({interval}));
            storage::SourceArchiveClosure closure;
            closure.sourceId = start.sourceId;
            closure.sourceSnapshot = start.sourceSnapshot;
            closure.channelCount = 2;
            closure.channel = 1;
            closure.observedFrames = samples.size();
            QVERIFY(archive.finalize(closure));
            QVERIFY(archive.recordFieldCheck(accumulator.result()));
        };
        const auto capturePath = directory.filePath("capture");
        writeCheck(point, measurementId, capturePath, 200);
        const auto inspected = workspace.inspectCapturedPreCheck(measurementPointId, capturePath);
        QVERIFY2(!inspected.isEmpty(), qPrintable(workspace.lastError()));
        // The calibrator fixes the clip level, so the profile shortfall is known before applying the gain.
        const auto range = inspected.value("measurementRange").toObject();
        if (scenario == "clipped" || scenario == "no-stability") {
            QVERIFY(range.isEmpty());
        } else {
            QVERIFY(std::abs(range.value("clipLevelDb").toDouble() - (94.0 - 20 * std::log10(double(0.0025f)))) < 1e-9);
            QCOMPARE(range.value("sufficient").toBool(), false);
            QCOMPARE(range.value("shortfalls").toArray().size(), 1);
        }
        auto documentation = preCheck();
        documentation["observedUtc"] = QDateTime::currentDateTimeUtc().addSecs(-10).toString(Qt::ISODateWithMs);
        documentation["confirmedForThisMeasurement"] = true;
        QVERIFY(workspace.recordCapturedPreCheck(measurementPointId, capturePath, inspected.value("digest").toString(),
                                                 QJsonObject::fromVariantMap(documentation)));
        point = testsupport::measurementJson(workspace).last().toMap().value("points").toList().first().toMap();
        QVERIFY(
            !point.value("checks").toList().last().toMap().value("observation").toMap().contains("measurementRange"));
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
        const auto replacement = workspace.applyCapturedGain(measurementPointId, checkId, scenario != "confirmation");
        if (scenario != "valid") {
            QVERIFY(replacement.isEmpty());
            QVERIFY(!workspace.lastError().isEmpty());
            QCOMPARE(currentSource, beforeSource);
            QCOMPARE(countRows(dbPath, "measurements"), 1);
            QCOMPARE(adjustments, scenario == "audit-failure" ? 2 : 0);
            QVERIFY(workspace.reload());
            QCOMPARE(testsupport::measurementJson(workspace).first().toMap().value("state").toString(), "preparing");
            QCOMPARE(testsupport::jobJson(workspace)
                         .first()
                         .toMap()
                         .value("points")
                         .toList()
                         .first()
                         .toMap()
                         .value("chain")
                         .toMap()
                         .value("sourceSnapshot")
                         .toMap(),
                     originalSource.toVariantMap());
            return;
        }
        QCOMPARE(adjustments, 1);
        QCOMPARE(testsupport::measurementJson(workspace).size(), 1);
        QCOMPARE(replacement.value("id").toString(), measurementId);
        QCOMPARE(replacement.value("state").toString(), "preparing");
        const auto newPoint = replacement.value("points").toArray().first().toObject().toVariantMap();
        QCOMPARE(newPoint.value("id").toString(), measurementPointId);
        const auto keptChecks = newPoint.value("checks").toList();
        QCOMPARE(keptChecks.size(), originalChecks.toList().size());
        for (const auto& check : keptChecks)
            QVERIFY(check.toMap().value("outdated").toBool());
        QCOMPARE(newPoint.value("preCheckStatus").toString(), "missing");
        QVERIFY(workspace.applyCapturedGain(measurementPointId, checkId, true).isEmpty());
        QCOMPARE(adjustments, 1);
        const auto calibration =
            newPoint.value("snapshot").toMap().value("chain").toMap().value("acousticCalibration").toMap();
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
        const auto newMeasurementId = measurementId;
        const auto newPointId = measurementPointId;
        QVERIFY(workspace.prepareRecording(newMeasurementId, true).isEmpty());
        const auto request = workspace.prepareAcousticCheck(newPointId, "pre", 94, 1, 3);
        QVERIFY2(!request.isEmpty(), qPrintable(workspace.lastError()));
        QCOMPARE(request.value("points").toArray().first().toObject().value("pascalsPerFullScale").toDouble(), scale);
        QVERIFY(workspace.prepareAcousticCheck(newPointId, "post", 94, 1, 3).isEmpty());
        QVERIFY(workspace.prepareAcousticCheck(newPointId, "pre", 94, 5000, 3).isEmpty());
        QVERIFY(workspace.prepareAcousticCheck(newPointId, "pre", 94, 1, 301).isEmpty());
        const auto controlPath = directory.filePath("control");
        const auto wrongScalePath = directory.filePath("wrong-scale");
        writeCheck(newPoint, newMeasurementId, wrongScalePath, scale * 2);
        QVERIFY(workspace.inspectCapturedPreCheck(newPointId, wrongScalePath).isEmpty());
        writeCheck(newPoint, newMeasurementId, controlPath, scale);
        const auto control = workspace.inspectCapturedPreCheck(newPointId, controlPath);
        QVERIFY(std::abs(control.value("evidence").toObject().value("deviationDb").toDouble()) < 1e-12);
        // The synthetic observation spans three seconds; retain real chronology at confirmation.
        QTest::qWait(3050);
        documentation["observedUtc"] = QDateTime::currentDateTimeUtc().addSecs(-3).toString(Qt::ISODateWithMs);
        QVERIFY2(workspace.recordCapturedPreCheck(newPointId, controlPath, control.value("digest").toString(),
                                                  QJsonObject::fromVariantMap(documentation)),
                 qPrintable(workspace.lastError()));
        const auto recordingRequest = workspace.prepareRecording(newMeasurementId, true);
        QVERIFY2(!recordingRequest.isEmpty(), qPrintable(workspace.lastError()));
        QCOMPARE(recordingRequest.value("points").toArray().first().toObject().value("pascalsPerFullScale").toDouble(),
                 scale);
        workspace::Workspace reopened(dbPath);
        QVERIFY(reopened.initialize());
        QCOMPARE(testsupport::measurementJson(reopened).size(), 1);
    }

    void unsupportedInputRatesDoNotFreezeOrImportEvidence()
    {
        QTemporaryDir directory;
        const auto databasePath = directory.filePath("workspace.sqlite");
        workspace::Workspace workspace(databasePath);
        QVERIFY(workspace.initialize());
        const auto measurementId = addPreparedMeasurement(workspace);
        QVERIFY(!measurementId.isEmpty());
        const auto measurementPointId = testsupport::measurementJson(workspace)
                                            .first()
                                            .toMap()
                                            .value("points")
                                            .toList()
                                            .first()
                                            .toMap()
                                            .value("id")
                                            .toString();
        int rate = 3999;
        workspace.setRecordingSourceResolver([&](const QString&, const QJsonObject&, QJsonObject& binding, QString&) {
            binding = {{"device", "existing"}, {"channel", 1}, {"channels", 2}, {"sampleRate", rate}};
            return true;
        });
        const auto eventsBefore = countRows(databasePath, "events");
        const QJsonObject signal{{"kind", "external-pink-noise"}, {"unchangedConfirmed", true}};
        for (const auto invalidRate : {3999, 1536001}) {
            rate = invalidRate;
            QVERIFY(workspace.prepareAcousticCheck(measurementPointId, "pre", 94, 1000, 3).isEmpty());
            QVERIFY(workspace.lastError().contains("sample rate"));
            QVERIFY(workspace.prepareLocationCheck(measurementPointId, "measurement", "FOH", 15, signal).isEmpty());
            QVERIFY(workspace.lastError().contains("sample rate"));
            QVERIFY(workspace.prepareRecording(measurementId, true).isEmpty());
            QVERIFY(workspace.lastError().contains("sample rate"));
        }
        QCOMPARE(countRows(databasePath, "events"), eventsBefore);
        QCOMPARE(testsupport::measurementJson(workspace).first().toMap().value("state").toString(), "preparing");

        const auto checkPath = directory.filePath("low-rate-check");
        const auto writeLowRateArchive = [&](const QString& path) {
            storage::TimeSeriesArchive archive(path, {QUuid(measurementId), QUuid(measurementPointId), 3999, 2.0});
            QVERIFY(archive.open());
            math::EnergyInterval interval;
            interval.sampleCount = 1;
            interval.sumSquaredFullScale = 0.25;
            interval.peakFullScale = 0.5;
            QVERIFY(archive.append({interval}));
        };
        writeLowRateArchive(checkPath);
        QVERIFY(workspace.inspectCapturedPreCheck(measurementPointId, checkPath).isEmpty());
        QVERIFY(workspace.lastError().contains("sample rate"));

        rate = 4000;
        QVERIFY2(!workspace.prepareAcousticCheck(measurementPointId, "pre", 94, 1000, 3).isEmpty(),
                 qPrintable(workspace.lastError()));
        QVERIFY2(!workspace.prepareLocationCheck(measurementPointId, "measurement", "FOH", 15, signal).isEmpty(),
                 qPrintable(workspace.lastError()));
        const auto request = workspace.prepareRecording(measurementId, true);
        QVERIFY2(!request.isEmpty(), qPrintable(workspace.lastError()));
        const auto root = directory.filePath("low-rate-recording");
        writeLowRateArchive(QDir(root).filePath(measurementPointId));
        QFile chunk(QDir(root).filePath(measurementPointId + "/00000000000000000000.ofmts"));
        QVERIFY(chunk.open(QIODevice::ReadOnly));
        const auto original = chunk.readAll();
        chunk.close();
        const auto now = QDateTime::currentDateTimeUtc();
        QFile manifest(QDir(root).filePath("measurement.json"));
        QVERIFY(manifest.open(QIODevice::WriteOnly));
        const QJsonObject terminal{{"schema", 1},
                                   {"kind", "unvalidated-recording"},
                                   {"measurementId", measurementId},
                                   {"request", request},
                                   {"state", "stopped"},
                                   {"startedUtc", now.addSecs(-2).toString(Qt::ISODateWithMs)},
                                   {"updatedUtc", now.addSecs(-1).toString(Qt::ISODateWithMs)}};
        QVERIFY(manifest.write(QJsonDocument(terminal).toJson()) > 0);
        manifest.close();
        QSignalSpy importFinished(&workspace, &workspace::Workspace::recordingImportFinished);
        QVERIFY(workspace.importRecordedMeasurementAsync(measurementId, root));
        QTRY_COMPARE(importFinished.count(), 1);
        QVERIFY(!importFinished.constFirst().at(1).toBool());
        QVERIFY(workspace.lastError().contains("sample rate"));
        QCOMPARE(testsupport::measurementJson(workspace).first().toMap().value("state").toString(),
                 "recording-requested");
        QVERIFY(chunk.open(QIODevice::ReadOnly));
        QCOMPARE(chunk.readAll(), original);
    }

    void recordingRequestsFreezePreparationWithoutClaimingAcquisition()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        workspace::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        const auto measurementId = addPreparedMeasurement(workspace);
        QVERIFY(!measurementId.isEmpty());
        const auto point =
            testsupport::measurementJson(workspace).last().toMap().value("points").toList().first().toMap();
        const auto measurementPointId = point.value("id").toString();
        QVERIFY(workspace.prepareRecording(measurementId, true).isEmpty());
        workspace.setRecordingSourceResolver([](const QString&, const QJsonObject&, QJsonObject&, QString& error) {
            error = "Existing source changed or uses unsupported ASIO";
            return false;
        });
        QVERIFY(workspace.prepareRecording(measurementId, true).isEmpty());
        QVERIFY(workspace.lastError().contains("Existing source changed"));
        QCOMPARE(testsupport::measurementJson(workspace).last().toMap().value("state").toString(), "preparing");
        workspace.setRecordingSourceResolver(
            [](const QString&, const QJsonObject& snapshot, QJsonObject& binding, QString& error) {
                if (snapshot != chain().value("sourceSnapshot").toObject()) {
                    error = "Snapshot mismatch";
                    return false;
                }
                binding = {{"device", "existing"}, {"channel", 1}, {"channels", 2}, {"sampleRate", 48000}};
                return true;
            });
        QVERIFY(workspace.prepareRecording(measurementId, false).isEmpty());
        QVERIFY(testsupport::recordCapturedPreCheck(workspace, measurementPointId, directory.path(), preCheck()));
        const auto request = workspace.prepareRecording(measurementId, true);
        QVERIFY2(!request.isEmpty(), qPrintable(workspace.lastError()));
        QCOMPARE(request.value("measurementId").toString(), measurementId);
        QVERIFY(!request.contains("shortLeqWindowMinutes"));
        QVERIFY(!request.value("measurementTimeZone").toString().isEmpty());
        // The frozen factor is the prepared source gain's, not a separately entered value.
        QCOMPARE(request.value("points").toArray().first().toObject().value("pascalsPerFullScale").toDouble(),
                 math::Calibration::pressureScaleFromGainDb(0.0));
        QCOMPARE(request.value("preparation")
                     .toObject()
                     .value("points")
                     .toArray()
                     .first()
                     .toObject()
                     .value("checks")
                     .toArray()
                     .size(),
                 1);
        QCOMPARE(testsupport::measurementJson(workspace).last().toMap().value("state").toString(),
                 "recording-requested");
        QCOMPARE(testsupport::measurementJson(workspace).last().toMap().value("recording").toBool(), false);
        QVERIFY(!workspace.cancelPreparation(measurementId, "Too late"));
        QVERIFY(!testsupport::recordCapturedPreCheck(workspace, measurementPointId, directory.path(), preCheck()));
        QVERIFY(workspace.inspectCapturedPreCheck(measurementPointId, directory.path()).isEmpty());
        QVERIFY(workspace.lastError().contains("frozen"));
        QVERIFY(workspace.prepareRecording(measurementId, true).isEmpty());
        QCOMPARE(workspace.recordingRequest(measurementId), request);
        QVERIFY(
            workspace.exportMeasurementReport(measurementId, QUrl::fromLocalFile(directory.path()), "en").isEmpty());
        workspace::Workspace reloaded(path);
        QVERIFY(reloaded.initialize());
        QCOMPARE(reloaded.recordingRequest(measurementId), request);
        QCOMPARE(testsupport::measurementJson(reloaded).last().toMap().value("state").toString(),
                 "recording-requested");
    }

    void eventAudioRequiresAnOptInBudgetAndSupportedProfile()
    {
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());
        const auto unsupported = addPreparedMeasurement(workspace);
        workspace.setRecordingSourceResolver([](const QString&, const QJsonObject&, QJsonObject& binding, QString&) {
            binding = {{"device", "fixture"}, {"channel", 0}, {"channels", 1}, {"sampleRate", 8000}};
            return true;
        });
        const auto unsupportedPoint = testsupport::measurementJson(workspace)
                                          .last()
                                          .toMap()
                                          .value("points")
                                          .toList()
                                          .first()
                                          .toMap()
                                          .value("id")
                                          .toString();
        QVERIFY(workspace.prepareRecording(unsupported, true, true).isEmpty());
        QVERIFY(workspace.lastError().contains("supported threshold"));
        const QVariantList rules{QVariantMap{
            {"id", "peak"}, {"metric", "sampledPeakCDb"}, {"comparison", "less-or-equal"}, {"limitDb", 90.0}}};
        QVERIFY(workspace.createJob("Stage", "custom", QJsonArray::fromVariantList(rules), "Event threshold"));
        const auto jobId = testsupport::jobJson(workspace).last().toMap().value("id").toString();
        QVERIFY(workspace.addPoint(jobId, "FOH", QUuid::createUuid().toString(), chain()));
        QVERIFY(workspace.prepareMeasurement(jobId, "Show", "Operator"));
        const auto measurement = testsupport::measurementJson(workspace).last().toMap();
        const auto id = measurement.value("id").toString();
        const auto measurementPointId = measurement.value("points").toList().first().toMap().value("id").toString();
        QVERIFY(workspace.prepareRecording(id, true, true, 47).isEmpty());
        const auto request = workspace.prepareRecording(id, true, true, 2 * 1024 * 1024);
        QVERIFY2(!request.isEmpty(), qPrintable(workspace.lastError()));
        const auto options = request.value("eventAudio").toObject();
        QCOMPARE(options.value("enabled").toBool(), true);
        QCOMPARE(options.value("budgetBytes").toString(), QString("2097152"));
        QCOMPARE(workspace.recordingRequest(id), request);
    }

    void recordingRequestAuditFailureDoesNotFreezePreparation()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        workspace::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        const auto measurementId = addPreparedMeasurement(workspace);
        QVERIFY(!measurementId.isEmpty());
        const auto id = testsupport::measurementJson(workspace)
                            .last()
                            .toMap()
                            .value("points")
                            .toList()
                            .first()
                            .toMap()
                            .value("id")
                            .toString();
        workspace.setRecordingSourceResolver([](const QString&, const QJsonObject&, QJsonObject& binding, QString&) {
            binding = {{"device", "existing"}, {"channel", 1}, {"channels", 2}, {"sampleRate", 48000}};
            return true;
        });
        withDatabase(path, [](QSqlDatabase& database) {
            QSqlQuery query(database);
            QVERIFY(
                query.exec("CREATE TRIGGER reject_start BEFORE INSERT ON events "
                           "WHEN NEW.kind='measurement-recording-requested' BEGIN SELECT RAISE(FAIL,'blocked'); END"));
        });
        QVERIFY(workspace.prepareRecording(measurementId, true).isEmpty());
        QVERIFY(workspace.lastError().contains("blocked"));
        QCOMPARE(testsupport::measurementJson(workspace).last().toMap().value("state").toString(), "preparing");
        QVERIFY(workspace.cancelPreparation(measurementId, "Still unused"));
    }

    void documentingCapturedPreCheck_data()
    {
        QTest::addColumn<QString>("scenario");
        for (const auto* name :
             {"valid", "failed-acoustics", "wrong-measurement", "wrong-point", "wrong-source", "wrong-snapshot", "post",
              "pending", "no-intent", "digest", "operator", "calibrator", "confirmation", "old-time", "future-time",
              "cancelled", "changed-after-preview", "event-failure"})
            QTest::newRow(name) << QString::fromLatin1(name);
    }

    void documentingCapturedPreCheck()
    {
        QFETCH(QString, scenario);
        QTemporaryDir directory;
        const auto dbPath = directory.filePath("workspace.sqlite");
        workspace::Workspace workspace(dbPath);
        QVERIFY(workspace.initialize());
        const auto measurementId = addPreparedMeasurement(workspace);
        QVERIFY(!measurementId.isEmpty());
        const auto point =
            testsupport::measurementJson(workspace).last().toMap().value("points").toList().first().toMap();
        const auto measurementPointId = point.value("id").toString();
        const auto snapshot = point.value("snapshot").toMap();
        const auto observed = QDateTime::currentDateTimeUtc();
        const auto archivePath = directory.filePath("capture");
        {
            storage::TimeSeriesFormat format{QUuid(measurementId), QUuid(measurementPointId), 48000, 2.0};
            if (scenario == "wrong-measurement")
                format.measurementId = QUuid::createUuid();
            if (scenario == "wrong-point")
                format.measurementPointId = QUuid::createUuid();
            storage::TimeSeriesArchive archive(archivePath, format);
            QVERIFY(archive.open());
            storage::SourceArchiveStart start{QUuid(snapshot.value("sourceId").toString()),
                                              chain().value("sourceSnapshot").toObject(), 2, 1,
                                              math::FieldCheckConfiguration{}};
            if (scenario == "wrong-source")
                start.sourceId = QUuid::createUuid();
            if (scenario == "wrong-snapshot")
                start.sourceSnapshot.insert("gain", 42);
            if (scenario == "post")
                start.fieldCheck->phase = math::FieldCheckConfiguration::Phase::Post;
            const auto configuration = *start.fieldCheck;
            if (scenario == "no-intent")
                start.fieldCheck.reset();
            QVERIFY(archive.recordSourceStart(start));
            const float value = scenario == "failed-acoustics" ? 1.0f : 0.25f;
            math::FieldCheckAccumulator check(48000, 2.0, configuration);
            const std::vector<float> samples(48, value);
            check.addSamples(samples.data(), samples.size());
            math::EnergyInterval interval;
            interval.sampleCount = 48;
            interval.sumSquaredFullScale = check.result().energy.sumSquaredFullScale;
            interval.peakFullScale = value;
            interval.clippedSampleCount = check.result().energy.clippedSampleCount;
            QVERIFY(archive.append({interval}));
            storage::SourceArchiveClosure closure;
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
            QVERIFY(workspace.cancelPreparation(measurementId, "Test cancellation"));
        const auto preview = workspace.inspectCapturedPreCheck(measurementPointId, archivePath);
        const bool inspectable = scenario == "valid" || scenario == "failed-acoustics" || scenario == "digest" ||
                                 scenario == "operator" || scenario == "calibrator" || scenario == "confirmation" ||
                                 scenario == "old-time" || scenario == "future-time" ||
                                 scenario == "changed-after-preview" || scenario == "event-failure";
        QCOMPARE(!preview.isEmpty(), inspectable);
        auto documentation = preCheck();
        documentation.insert("observedUtc", observed.toString(Qt::ISODateWithMs));
        documentation.insert("confirmedForThisMeasurement", true);
        if (scenario == "operator")
            documentation.insert("operatorName", "");
        if (scenario == "calibrator")
            documentation.insert("calibrator", "Another calibrator");
        if (scenario == "confirmation")
            documentation.insert("confirmedForThisMeasurement", false);
        if (scenario == "old-time")
            documentation.insert("observedUtc", observed.addDays(-1).toString(Qt::ISODateWithMs));
        if (scenario == "future-time")
            documentation.insert("observedUtc", observed.addDays(1).toString(Qt::ISODateWithMs));
        if (scenario == "changed-after-preview") {
            QFile file(QDir(archivePath).filePath("field-check.ofmfc"));
            QVERIFY(file.open(QIODevice::ReadWrite));
            const auto bytes = file.readAll();
            QVERIFY(file.seek(bytes.size() - 1));
            QCOMPARE(file.write(QByteArray(1, char(bytes.back() ^ 1))), qint64(1));
        }
        if (scenario == "event-failure")
            withDatabase(dbPath, [&](QSqlDatabase database) {
                QVERIFY(QSqlQuery(database).exec("CREATE TRIGGER reject_captured_event BEFORE INSERT ON events "
                                                 "WHEN NEW.kind='captured-pre-check-documented' "
                                                 "BEGIN SELECT RAISE(FAIL,'Injected audit event failure'); END"));
            });
        const auto digest = scenario == "digest" ? QString("wrong") : preview.value("digest").toString();
        const auto beforeEvents = countRows(dbPath, "events");
        const bool expected = scenario == "valid" || scenario == "failed-acoustics";
        QCOMPARE(workspace.recordCapturedPreCheck(measurementPointId, archivePath, digest,
                                                  QJsonObject::fromVariantMap(documentation)),
                 expected);
        QCOMPARE(countRows(dbPath, "field_checks"), expected ? 1 : 0);
        QCOMPARE(countRows(dbPath, "events"), beforeEvents + (expected ? 1 : 0));
        if (!expected) {
            QVERIFY(!workspace.lastError().isEmpty());
            return;
        }
        QVERIFY(!workspace.recordCapturedPreCheck(measurementPointId, archivePath, digest,
                                                  QJsonObject::fromVariantMap(documentation)));
        QCOMPARE(countRows(dbPath, "field_checks"), 1);
        QCOMPARE(countRows(dbPath, "events"), beforeEvents + 1);
        const auto checks = testsupport::measurementJson(workspace)
                                .last()
                                .toMap()
                                .value("points")
                                .toList()
                                .first()
                                .toMap()
                                .value("checks")
                                .toList();
        const auto record = checks.first().toMap().value("observation").toMap();
        QCOMPARE(record.value("kind").toString(), "captured-observation");
        QCOMPARE(record.value("assessment").toString(), "unassessed");
        QCOMPARE(record.value("capturedDigest").toString(), digest);
        QCOMPARE(record.value("evidence").toMap(), preview.value("evidence").toObject().toVariantMap());
        QCOMPARE(record.value("levelsAvailable").toBool(), scenario != "failed-acoustics");
        QVERIFY(workspace.reload());
        QCOMPARE(countRows(dbPath, "field_checks"), 1);
        QVERIFY(QFile::remove(QDir(archivePath).filePath("field-check.ofmfc")));
        workspace::Workspace reopened(dbPath);
        QVERIFY(reopened.initialize());
        const auto retained = testsupport::measurementJson(reopened)
                                  .last()
                                  .toMap()
                                  .value("points")
                                  .toList()
                                  .first()
                                  .toMap()
                                  .value("checks")
                                  .toList()
                                  .first()
                                  .toMap()
                                  .value("observation")
                                  .toMap();
        QCOMPARE(retained, record);
    }

    void onlyImplementedProfilesAreSelectable()
    {
        workspace::Workspace workspace("unused.sqlite");
        QVERIFY(testsupport::profileJson(workspace).size() >= 2);
        for (const auto& entry : testsupport::profileJson(workspace)) {
            const auto profile = entry.toMap();
            QVERIFY(profile.value("id") != "audience-de");
            QVERIFY(profile.value("id") != "immission-de");
            QVERIFY(profile.value("id") != "occupational-eu");
            const auto id = profile.value("id");
            const auto revision = id == "eu-2003-10-ec"     ? 5
                                  : id == "din15905-5-2022" ? 5
                                  : id == "osha-1910-95"    ? 4
                                                            : 3;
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
            workspace::Workspace workspace(path);
            QVERIFY(workspace.initialize());
            QVERIFY(workspace.ready());
            QVERIFY(testsupport::jobJson(workspace).isEmpty());
            QVERIFY(workspace.createJob("  Festival  ", "din15905-5-2022"));
            const auto job = testsupport::jobJson(workspace).first().toMap();
            QCOMPARE(job.value("name").toString(), "Festival");
            jobId = job.value("id").toString();
            QVERIFY(!QUuid(jobId).isNull());
            QVERIFY(job.value("createdUtc").toString().endsWith('Z'));
            QCOMPARE(job.value("state").toString(), "draft");
            QVERIFY(workspace.addPoint(jobId, "  Front of house  ", sourceId, chain()));
            QVERIFY(workspace.lastError().isEmpty());
        }
        {
            workspace::Workspace workspace(path);
            QVERIFY(workspace.initialize());
            const auto job = testsupport::jobJson(workspace).first().toMap();
            QCOMPARE(job.value("id").toString(), jobId);
            QCOMPARE(job.value("profile").toMap().value("id").toString(), "din15905-5-2022");
            QCOMPARE(job.value("profile").toMap().value("revision").toInt(), 5);
            const auto point = job.value("points").toList().first().toMap();
            QCOMPARE(point.value("name").toString(), "Front of house");
            QCOMPARE(QUuid(point.value("sourceId").toString()), QUuid(sourceId));
            QCOMPARE(point.value("chain").toMap(), chain().toVariantMap());
        }
        QCOMPARE(countRows(path, "events"), 2);
    }

    void refusesInvalidInputsWithoutWrites()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        workspace::Workspace workspace(path);
        QVERIFY(!workspace.createJob("Job", "custom"));
        QVERIFY(!workspace.lastError().isEmpty());
        QVERIFY(workspace.initialize());
        QVERIFY(!workspace.createJob(" \t ", "custom"));
        QVERIFY(!workspace.createJob("Job", "invented"));
        QVERIFY(testsupport::jobJson(workspace).isEmpty());
        QVERIFY(workspace.createJob("Job", "custom"));
        const auto id = testsupport::jobJson(workspace).first().toMap().value("id").toString();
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
        workspace::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        QVERIFY(workspace.createJob("Job", "custom"));
        const auto id = testsupport::jobJson(workspace).first().toMap().value("id").toString();
        const auto source = QUuid::createUuid().toString();
        QVERIFY(workspace.addPoint(id, "Point", source, chain()));
        QVERIFY(workspace.archiveDraft(id));
        QCOMPARE(testsupport::jobJson(workspace).first().toMap().value("state").toString(), "archived");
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
        workspace::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        withDatabase(path, [](QSqlDatabase& database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("CREATE TRIGGER reject_event BEFORE INSERT ON events "
                               "BEGIN SELECT RAISE(FAIL,'journal test failure'); END"));
        });
        QVERIFY(!workspace.createJob("Must not persist", "custom"));
        QVERIFY(workspace.lastError().contains("journal test failure"));
        QVERIFY(testsupport::jobJson(workspace).isEmpty());
        QCOMPARE(countRows(path, "jobs"), 0);
        QCOMPARE(countRows(path, "events"), 0);
    }

    void concurrentViewsObserveSameDataAndArchivedState()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        workspace::Workspace first(path), second(path);
        QVERIFY(first.initialize());
        QVERIFY(second.initialize());
        QVERIFY(first.createJob("Shared job", "custom"));
        QVERIFY(second.reload());
        QCOMPARE(testsupport::jobJson(second), testsupport::jobJson(first));
        const auto id = testsupport::jobJson(first).first().toMap().value("id").toString();
        QVERIFY(second.archiveDraft(id));
        QVERIFY(!first.addPoint(id, "Point", QUuid::createUuid().toString(), chain()));
        QVERIFY(first.reload());
        QCOMPARE(testsupport::jobJson(first), testsupport::jobJson(second));
    }

    void journalFailureRollsBackPointAndArchive()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        workspace::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        QVERIFY(workspace.createJob("Job", "custom"));
        const auto id = testsupport::jobJson(workspace).first().toMap().value("id").toString();
        withDatabase(path, [](QSqlDatabase& database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("CREATE TRIGGER reject_event BEFORE INSERT ON events "
                               "BEGIN SELECT RAISE(FAIL,'journal test failure'); END"));
        });
        QVERIFY(!workspace.addPoint(id, "Point", QUuid::createUuid().toString(), chain()));
        QVERIFY(!workspace.archiveDraft(id));
        QVERIFY(workspace.reload());
        QCOMPARE(testsupport::jobJson(workspace).first().toMap().value("state").toString(), "draft");
        QCOMPARE(countRows(path, "points"), 0);
        QCOMPARE(countRows(path, "events"), 1);
    }

    void incompleteSchemaIsNotAcceptedAsEmptyWorkspace()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        withDatabase(path, [](QSqlDatabase& database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("CREATE TABLE jobs (id TEXT, name TEXT, profile TEXT, created_utc TEXT, state TEXT)"));
            QVERIFY(query.exec("PRAGMA user_version=7"));
        });
        workspace::Workspace workspace(path);
        QVERIFY(!workspace.initialize());
        QVERIFY(!workspace.ready());
        QVERIFY(!workspace.lastError().isEmpty());
    }

    void damagedProfileDisablesWorkspace()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        workspace::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        QVERIFY(workspace.createJob("Job", "custom"));
        withDatabase(path, [](QSqlDatabase& database) {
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
        workspace::Workspace empty("");
        QVERIFY(!empty.initialize());
        QVERIFY(!empty.lastError().isEmpty());
        workspace::Workspace directoryAsDatabase(directory.path());
        QVERIFY(!directoryAsDatabase.initialize());
        QVERIFY(!directoryAsDatabase.ready());
        QVERIFY(!directoryAsDatabase.lastError().isEmpty());
    }

    void measurementsSnapshotChainsAndNeverCopyChecks()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        QString firstMeasurementId;
        QVariantMap firstPoint;
        {
            workspace::Workspace workspace(path);
            QVERIFY(workspace.initialize());
            firstMeasurementId = addPreparedMeasurement(workspace);
            QVERIFY(!firstMeasurementId.isEmpty());
            const auto first = testsupport::measurementJson(workspace).first().toMap();
            QCOMPARE(first.value("state").toString(), "preparing");
            QCOMPARE(first.value("recording").toBool(), false);
            QCOMPARE(first.value("evidenceStatus").toString(), "unvalidated");
            firstPoint = first.value("points").toList().first().toMap();
            QCOMPARE(firstPoint.value("snapshot").toMap().value("chain").toMap(), chain().toVariantMap());
            QCOMPARE(firstPoint.value("preCheckStatus").toString(), "missing");
            QVERIFY(testsupport::recordCapturedPreCheck(workspace, firstPoint.value("id").toString(), directory.path(),
                                                        preCheck()));
            const auto jobId = first.value("jobId").toString();
            QVERIFY(workspace.addPoint(jobId, "Later point", QUuid::createUuid().toString(), chain()));
            QVERIFY(workspace.prepareMeasurement(jobId, "Second measurement", "Other operator"));
            const auto firstReloaded = testsupport::measurementJson(workspace).first().toMap();
            QCOMPARE(firstReloaded.value("points").toList().size(), 1);
            const auto second = testsupport::measurementJson(workspace).last().toMap();
            QCOMPARE(second.value("points").toList().size(), 2);
            for (const auto& entry : second.value("points").toList()) {
                const auto point = entry.toMap();
                QCOMPARE(point.value("checks").toList().size(), 0);
                QCOMPARE(point.value("preCheckStatus").toString(), "missing");
                QCOMPARE(point.value("postCheckStatus").toString(), "missing");
            }
        }
        workspace::Workspace reopened(path);
        QVERIFY(reopened.initialize());
        QCOMPARE(testsupport::measurementJson(reopened).size(), 2);
        const auto first = testsupport::measurementJson(reopened).first().toMap();
        QCOMPARE(first.value("id").toString(), firstMeasurementId);
        const auto point = first.value("points").toList().first().toMap();
        QCOMPARE(point.value("preCheckStatus").toString(), "unassessed");
        QCOMPARE(point.value("postCheckStatus").toString(), "missing");
        const auto observation = point.value("checks").toList().first().toMap().value("observation").toMap();
        QCOMPARE(observation.value("assessment").toString(), "unassessed");
        QCOMPARE(observation.value("kind").toString(), "captured-observation");
    }

    void invalidMeasurementPreparationHasNoSideEffects()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        workspace::Workspace workspace(path);
        QVERIFY(!workspace.prepareMeasurement("missing", "Measurement", "Operator"));
        QVERIFY(workspace.initialize());
        QVERIFY(workspace.createJob("Job", "custom"));
        const auto jobId = testsupport::jobJson(workspace).first().toMap().value("id").toString();
        QVERIFY(!workspace.prepareMeasurement(jobId, "Measurement", "Operator"));
        QVERIFY(workspace.addPoint(jobId, "Point", QUuid::createUuid().toString(), chain()));
        QVERIFY(!workspace.prepareMeasurement(jobId, " ", "Operator"));
        QVERIFY(!workspace.prepareMeasurement(jobId, "Measurement", " "));
        QVERIFY(!workspace.prepareMeasurement("missing", "Measurement", "Operator"));
        QVERIFY(testsupport::measurementJson(workspace).isEmpty());
        QCOMPARE(countRows(path, "measurements"), 0);
        QCOMPARE(countRows(path, "events"), 2);
    }

    void cancellationWithoutReasonIsAllowed()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        workspace::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        const auto measurementId = addPreparedMeasurement(workspace);
        QVERIFY(!measurementId.isEmpty());
        // A preparation that never recorded needs no justification to cancel.
        QVERIFY2(workspace.cancelPreparation(measurementId, ""), qPrintable(workspace.lastError()));
        const auto measurement = testsupport::measurementJson(workspace).first().toMap();
        QCOMPARE(measurement.value("state").toString(), QString("cancelled"));
        // The cancelled preparation keeps its rows, so its history is not lost.
        QCOMPARE(countRows(path, "measurements"), 1);
        QCOMPARE(countRows(path, "measurement_points"), 1);
    }

    void cancellationRetainsCheckHistoryAndBlocksEdits()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        workspace::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        const auto measurementId = addPreparedMeasurement(workspace);
        QVERIFY(!measurementId.isEmpty());
        const auto measurement = testsupport::measurementJson(workspace).first().toMap();
        const auto measurementPointId = measurement.value("points").toList().first().toMap().value("id").toString();
        const auto jobId = measurement.value("jobId").toString();
        QVERIFY(testsupport::recordCapturedPreCheck(workspace, measurementPointId, directory.path(), preCheck()));
        QVERIFY(!workspace.archiveDraft(jobId));
        // The reason is optional: a preparation can be cancelled without one.
        QVERIFY(!workspace.cancelPreparation("missing", "Reason"));
        QVERIFY(workspace.cancelPreparation(measurementId, "Test cancellation"));
        QVERIFY(!testsupport::recordCapturedPreCheck(workspace, measurementPointId, directory.path(), preCheck()));
        QVERIFY(!workspace.cancelPreparation(measurementId, "Again"));
        QVERIFY(workspace.archiveDraft(jobId));
        QVERIFY(!workspace.prepareMeasurement(jobId, "Cannot prepare", "Operator"));
        QCOMPARE(countRows(path, "measurements"), 1);
        QCOMPARE(countRows(path, "measurement_points"), 1);
        QCOMPARE(countRows(path, "field_checks"), 1);
        QCOMPARE(testsupport::measurementJson(workspace).first().toMap().value("state").toString(), "cancelled");
    }

    void journalFailureRollsBackMeasurementsChecksAndCancellation()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        workspace::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        QVERIFY(!addPreparedMeasurement(workspace).isEmpty());
        const auto measurement = testsupport::measurementJson(workspace).first().toMap();
        const auto measurementPointId = measurement.value("points").toList().first().toMap().value("id").toString();
        withDatabase(path, [](QSqlDatabase& database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("CREATE TRIGGER reject_event BEFORE INSERT ON events "
                               "BEGIN SELECT RAISE(FAIL,'journal test failure'); END"));
        });
        QVERIFY(!workspace.prepareMeasurement(measurement.value("jobId").toString(), "Other", "Operator"));
        QVERIFY(!testsupport::recordCapturedPreCheck(workspace, measurementPointId, directory.path(), preCheck()));
        QVERIFY(!workspace.cancelPreparation(measurement.value("id").toString(), "Reason"));
        QCOMPARE(countRows(path, "measurements"), 1);
        QCOMPARE(countRows(path, "measurement_points"), 1);
        QCOMPARE(countRows(path, "field_checks"), 0);
        QVERIFY(workspace.reload());
        QCOMPARE(testsupport::measurementJson(workspace).first().toMap().value("state").toString(), "preparing");
    }

    void hiddenPointsLiveAsLongAsAMeasurementReferencesThem()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        workspace::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        const auto measurementId = addPreparedMeasurement(workspace);
        QVERIFY(!measurementId.isEmpty());
        const auto jobId = testsupport::jobJson(workspace).last().toMap().value("id").toString();
        const auto pointId = testsupport::jobJson(workspace)
                                 .last()
                                 .toMap()
                                 .value("points")
                                 .toList()
                                 .first()
                                 .toMap()
                                 .value("id")
                                 .toString();
        QVERIFY2(workspace.cancelPreparation(measurementId, "Test"), qPrintable(workspace.lastError()));
        QVERIFY2(workspace.deletePoint(jobId, pointId), qPrintable(workspace.lastError()));
        // The cancelled measurement still references the hidden point.
        QCOMPARE(countRows(path, "points"), 1);
        QVERIFY2(workspace.deleteMeasurement(measurementId), qPrintable(workspace.lastError()));
        QCOMPARE(countRows(path, "points"), 0);
        // A point that no measurement ever used is removed at once.
        QVERIFY(workspace.addPoint(jobId, "Unused", QUuid::createUuid().toString(), chain()));
        const auto unusedId = testsupport::jobJson(workspace)
                                  .last()
                                  .toMap()
                                  .value("points")
                                  .toList()
                                  .first()
                                  .toMap()
                                  .value("id")
                                  .toString();
        QVERIFY(workspace.deletePoint(jobId, unusedId));
        QCOMPARE(countRows(path, "points"), 0);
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
            workspace::Workspace workspace(path);
            QVERIFY(workspace.initialize());
            QVERIFY(!addPreparedMeasurement(workspace).isEmpty());
        }
        withDatabase(path, [&](QSqlDatabase& database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("CREATE TABLE stale (value TEXT)"));
            QVERIFY(query.exec("CREATE TRIGGER stale_guard BEFORE DELETE ON jobs "
                               "BEGIN SELECT RAISE(FAIL,'stale trigger'); END"));
            QVERIFY(query.exec("PRAGMA user_version=" + QString::number(storedVersion)));
        });
        workspace::Workspace workspace(path);
        QVERIFY2(workspace.initialize(), qPrintable(workspace.lastError()));
        QVERIFY(workspace.ready());
        QVERIFY(testsupport::jobJson(workspace).isEmpty());
        QVERIFY(testsupport::measurementJson(workspace).isEmpty());
        QVERIFY(workspace.createJob("Fresh", "custom"));
        withDatabase(path, [](QSqlDatabase& database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("PRAGMA user_version"));
            QVERIFY(query.next());
            QCOMPARE(query.value(0).toInt(), 7);
            QVERIFY(query.exec("SELECT COUNT(*) FROM sqlite_master WHERE name IN ('stale','stale_guard')"));
            QVERIFY(query.next());
            QCOMPARE(query.value(0).toInt(), 0);
        });
    }
};

QTEST_GUILESS_MAIN(WorkspaceTest)
#include "tst_workspace.moc"
