#include <QtTest>
#include <QJsonDocument>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QUuid>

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
};

QTEST_GUILESS_MAIN(SoundLevelWorkspaceTest)
#include "tst_soundlevelworkspace.moc"
