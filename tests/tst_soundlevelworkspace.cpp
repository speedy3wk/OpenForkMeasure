#include <QtTest>
#include <QJsonDocument>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QUuid>
#include <cmath>
#include <limits>

#include "measurement/workspace.h"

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

QString addPreparedSession(soundlevel::Workspace &workspace)
{
    if (!workspace.createJob("Session job", "custom"))
        return {};
    const auto jobId = workspace.jobs().last().toMap().value("id").toString();
    if (!workspace.addPoint(jobId, "Point", QUuid::createUuid().toString(), chain()) ||
        !workspace.prepareSession(jobId, "Measurement", "Test operator"))
        return {};
    return workspace.sessions().last().toMap().value("id").toString();
}

} // namespace

class SoundLevelWorkspaceTest : public QObject
{
    Q_OBJECT

private slots:
    void profilesAreExplicitlyUnvalidated()
    {
        soundlevel::Workspace workspace("unused.sqlite");
        QCOMPARE(workspace.profiles().size(), 4);
        for (const auto &entry : workspace.profiles()) {
            const auto profile = entry.toMap();
            QCOMPARE(profile.value("validation").toString(), "unvalidated");
            QCOMPARE(profile.value("revision").toInt(), 1);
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
            QVERIFY(workspace.createJob("  Festival  ", "audience-de"));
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
            QCOMPARE(job.value("profile").toMap().value("id").toString(), "audience-de");
            QCOMPARE(job.value("profile").toMap().value("validation").toString(), "unvalidated");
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

    void futureSchemaIsRejectedWithoutSchemaChanges()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        withDatabase(path, [](QSqlDatabase &database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("PRAGMA user_version=999"));
        });
        soundlevel::Workspace workspace(path);
        QVERIFY(!workspace.initialize());
        QVERIFY(!workspace.ready());
        QVERIFY(workspace.lastError().contains("999"));
        QVERIFY(!workspace.reload());
        QVERIFY(!workspace.ready());
        QVERIFY(!workspace.createJob("Must not create", "custom"));
        withDatabase(path, [](QSqlDatabase &database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("PRAGMA user_version"));
            QVERIFY(query.next());
            QCOMPARE(query.value(0).toInt(), 999);
            QVERIFY(query.exec("SELECT COUNT(*) FROM sqlite_master WHERE type='table'"));
            QVERIFY(query.next());
            QCOMPARE(query.value(0).toInt(), 0);
        });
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
            QVERIFY(query.exec("PRAGMA user_version=1"));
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
        QVERIFY(!workspace.cancelPreparation(sessionId, " "));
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

    void migratesVersionOneWithoutDiscardingDrafts()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("workspace.sqlite");
        {
            soundlevel::Workspace workspace(path);
            QVERIFY(workspace.initialize());
            QVERIFY(workspace.createJob("Existing draft", "custom"));
        }
        withDatabase(path, [](QSqlDatabase &database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("DROP TABLE field_checks"));
            QVERIFY(query.exec("DROP TABLE session_points"));
            QVERIFY(query.exec("DROP TABLE sessions"));
            QVERIFY(query.exec("PRAGMA user_version=1"));
        });
        soundlevel::Workspace workspace(path);
        QVERIFY(workspace.initialize());
        QCOMPARE(workspace.jobs().first().toMap().value("name").toString(), "Existing draft");
        QCOMPARE(countRows(path, "sessions"), 0);
        QCOMPARE(countRows(path, "events"), 1);
        withDatabase(path, [](QSqlDatabase &database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("PRAGMA user_version"));
            QVERIFY(query.next());
            QCOMPARE(query.value(0).toInt(), 2);
        });
    }
};

QTEST_GUILESS_MAIN(SoundLevelWorkspaceTest)
#include "tst_soundlevelworkspace.moc"
