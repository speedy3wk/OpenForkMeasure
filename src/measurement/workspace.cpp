#include "workspace.h"
#include "assessment.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>

namespace soundlevel {
namespace {

QString newId()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString utcNow()
{
    return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
}

QString json(const QJsonObject &object)
{
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

} // namespace

Workspace::Workspace(const QString &databasePath, QObject *parent)
    : QObject(parent), m_databasePath(databasePath)
{
}

Workspace::~Workspace()
{
    if (m_database.isValid()) {
        const auto connection = m_database.connectionName();
        m_database.close();
        m_database = QSqlDatabase();
        QSqlDatabase::removeDatabase(connection);
    }
}

bool Workspace::ready() const { return m_ready; }
QString Workspace::lastError() const { return m_lastError; }
QVariantList Workspace::jobs() const { return m_jobs; }
QVariantList Workspace::sessions() const { return m_sessions; }

QVariantList Workspace::profiles() const
{
    return Assessment::profileCatalog().toVariantList();
}

bool Workspace::fail(const QString &message)
{
    qWarning().noquote() << "Sound-level workspace:" << message;
    m_lastError = message;
    emit lastErrorChanged();
    return false;
}

void Workspace::clearError()
{
    if (!m_lastError.isEmpty()) {
        m_lastError.clear();
        emit lastErrorChanged();
    }
}

bool Workspace::initialize()
{
    if (m_ready)
        return true;
    clearError();
    m_schemaAccepted = false;
    if (m_databasePath.isEmpty())
        return fail(tr("No workspace database path was provided."));
    if (!QDir().mkpath(QFileInfo(m_databasePath).absolutePath()))
        return fail(tr("Cannot create the workspace directory."));
    if (!m_database.isValid()) {
        m_database = QSqlDatabase::addDatabase("QSQLITE", "soundlevel-" + newId());
        m_database.setDatabaseName(m_databasePath);
        m_database.setConnectOptions("QSQLITE_BUSY_TIMEOUT=5000");
    }
    if (!m_database.open())
        return fail(tr("Cannot open the workspace database: %1").arg(m_database.lastError().text()));

    QSqlQuery query(m_database);
    if (!query.exec("PRAGMA foreign_keys=ON") ||
        !query.exec("PRAGMA user_version") || !query.next())
        return fail(tr("Cannot read the workspace schema: %1").arg(query.lastError().text()));
    const auto version = query.value(0).toInt();
    query.finish();
    if (version < 0 || version > 2)
        return fail(tr("Unsupported workspace schema version: %1. The database was not changed.").arg(version));
    if (!query.exec("PRAGMA journal_mode=WAL") || !query.next())
        return fail(tr("Cannot configure durable workspace storage: %1").arg(query.lastError().text()));
    const auto journalMode = query.value(0).toString();
    query.finish();
    if (journalMode.compare("wal", Qt::CaseInsensitive) != 0)
        return fail(tr("The workspace database does not support WAL storage."));
    if (!query.exec("PRAGMA synchronous=FULL"))
        return fail(tr("Cannot configure durable workspace storage: %1").arg(query.lastError().text()));

    if (version == 0) {
        if (!transact([&]() {
            const QStringList statements = {
                "CREATE TABLE jobs (id TEXT PRIMARY KEY, name TEXT NOT NULL, "
                "profile TEXT NOT NULL, created_utc TEXT NOT NULL, "
                "state TEXT NOT NULL CHECK(state IN ('draft','archived')))",
                "CREATE TABLE points (id TEXT PRIMARY KEY, job_id TEXT NOT NULL REFERENCES jobs(id), "
                "name TEXT NOT NULL, source_id TEXT NOT NULL, chain TEXT NOT NULL, created_utc TEXT NOT NULL)",
                "CREATE TABLE events (sequence INTEGER PRIMARY KEY AUTOINCREMENT, "
                "job_id TEXT NOT NULL REFERENCES jobs(id), kind TEXT NOT NULL, "
                "utc TEXT NOT NULL, payload TEXT NOT NULL)",
                "PRAGMA user_version=1"
            };
            for (const auto &statement : statements) {
                if (!query.exec(statement))
                    return fail(tr("Cannot create workspace schema: %1").arg(query.lastError().text()));
            }
            return true;
        })) {
            return false;
        }
    }
    if (version < 2 && !migrateSessions())
        return false;
    m_schemaAccepted = true;
    return reload();
}

bool Workspace::reload()
{
    clearError();
    if (m_ready) {
        m_ready = false;
        emit readyChanged();
    }
    if (!m_database.isOpen())
        return fail(tr("The workspace database is not open."));
    if (!m_schemaAccepted)
        return fail(tr("The workspace schema has not been accepted. Initialize the workspace first."));
    QSqlQuery schemaQuery(m_database);
    for (const auto &statement : {
             "SELECT id,job_id,name,source_id,chain,created_utc FROM points LIMIT 0",
             "SELECT sequence,job_id,kind,utc,payload FROM events LIMIT 0"}) {
        if (!schemaQuery.exec(statement))
            return fail(tr("The workspace schema is damaged: %1").arg(schemaQuery.lastError().text()));
        schemaQuery.finish();
    }
    QVariantList loaded;
    QSqlQuery jobsQuery(m_database);
    if (!jobsQuery.exec("SELECT id,name,profile,created_utc,state FROM jobs ORDER BY created_utc,rowid"))
        return fail(tr("Cannot read measurement jobs: %1").arg(jobsQuery.lastError().text()));
    while (jobsQuery.next()) {
        QJsonParseError parseError;
        const auto profile = QJsonDocument::fromJson(jobsQuery.value(2).toString().toUtf8(), &parseError);
        if (parseError.error != QJsonParseError::NoError || !profile.isObject())
            return fail(tr("The stored rule profile is damaged."));
        QVariantList points;
        QSqlQuery pointsQuery(m_database);
        pointsQuery.prepare("SELECT id,name,source_id,chain FROM points WHERE job_id=? ORDER BY created_utc,id");
        pointsQuery.addBindValue(jobsQuery.value(0));
        if (!pointsQuery.exec())
            return fail(tr("Cannot read measurement points: %1").arg(pointsQuery.lastError().text()));
        while (pointsQuery.next()) {
            const auto chain = QJsonDocument::fromJson(pointsQuery.value(3).toString().toUtf8(), &parseError);
            if (parseError.error != QJsonParseError::NoError || !chain.isObject())
                return fail(tr("The stored measurement chain is damaged."));
            points.append(QVariantMap{{"id", pointsQuery.value(0)}, {"name", pointsQuery.value(1)},
                                      {"sourceId", pointsQuery.value(2)}, {"chain", chain.object().toVariantMap()}});
        }
        if (pointsQuery.lastError().isValid())
            return fail(tr("Cannot finish reading measurement points: %1").arg(pointsQuery.lastError().text()));
        loaded.append(QVariantMap{{"id", jobsQuery.value(0)}, {"name", jobsQuery.value(1)},
                                  {"profile", profile.object().toVariantMap()}, {"createdUtc", jobsQuery.value(3)},
                                  {"state", jobsQuery.value(4)}, {"points", points}});
    }
    if (jobsQuery.lastError().isValid())
        return fail(tr("Cannot finish reading measurement jobs: %1").arg(jobsQuery.lastError().text()));
    QVariantList sessions;
    if (!loadSessions(sessions))
        return false;
    m_jobs = loaded;
    m_sessions = sessions;
    if (!m_ready) {
        m_ready = true;
        emit readyChanged();
    }
    emit jobsChanged();
    emit sessionsChanged();
    return true;
}

bool Workspace::transact(const std::function<bool()> &write)
{
    if (!m_database.transaction())
        return fail(tr("Cannot start workspace transaction: %1").arg(m_database.lastError().text()));
    if (!write()) {
        if (!m_database.rollback())
            qWarning() << "Sound-level workspace rollback failed:" << m_database.lastError();
        return false;
    }
    if (!m_database.commit()) {
        const auto error = m_database.lastError().text();
        if (!m_database.rollback())
            qWarning() << "Sound-level workspace rollback failed:" << m_database.lastError();
        return fail(tr("Cannot commit workspace transaction: %1").arg(error));
    }
    return true;
}

bool Workspace::appendEvent(const QString &jobId, const QString &kind, const QJsonObject &payload)
{
    QSqlQuery query(m_database);
    query.prepare("INSERT INTO events(job_id,kind,utc,payload) VALUES(?,?,?,?)");
    query.addBindValue(jobId);
    query.addBindValue(kind);
    query.addBindValue(utcNow());
    query.addBindValue(json(payload));
    if (!query.exec())
        return fail(tr("Cannot write workspace journal: %1").arg(query.lastError().text()));
    return true;
}

bool Workspace::selectProfile(const QString &profileId, const QVariantList &assessmentRules,
                              const QString &rationale, QVariantMap &selectedProfile)
{
    for (const auto &entry : profiles()) {
        const auto profile = entry.toMap();
        if (profile.value("id").toString() == profileId)
            selectedProfile = profile;
    }
    if (selectedProfile.isEmpty())
        return fail(tr("Select an available rule profile."));
    if (!assessmentRules.isEmpty()) {
        if (profileId != "custom" || rationale.trimmed().isEmpty())
            return fail(tr("Custom thresholds require the custom profile and a documented rationale."));
        selectedProfile["assessmentRules"] = assessmentRules;
        selectedProfile["source"] = rationale.trimmed();
        const auto error = Assessment::validateProfile(QJsonObject::fromVariantMap(selectedProfile));
        if (!error.isEmpty())
            return fail(tr("Invalid assessment profile: %1").arg(error));
    } else if (!rationale.trimmed().isEmpty()) {
        return fail(tr("A custom assessment rationale needs at least one threshold."));
    }
    return true;
}

bool Workspace::createJob(const QString &name, const QString &profileId,
                          const QVariantList &assessmentRules, const QString &rationale)
{
    clearError();
    if (!m_ready)
        return fail(tr("Initialize the workspace before creating a job."));
    if (name.trimmed().isEmpty())
        return fail(tr("A job name is required."));
    QVariantMap selectedProfile;
    if (!selectProfile(profileId, assessmentRules, rationale, selectedProfile))
        return false;
    const auto id = newId();
    if (!transact([&]() {
        QSqlQuery query(m_database);
        query.prepare("INSERT INTO jobs(id,name,profile,created_utc,state) VALUES(?,?,?,?,'draft')");
        query.addBindValue(id);
        query.addBindValue(name.trimmed());
        query.addBindValue(json(QJsonObject::fromVariantMap(selectedProfile)));
        query.addBindValue(utcNow());
        if (!query.exec())
            return fail(tr("Cannot create measurement job: %1").arg(query.lastError().text()));
        return appendEvent(id, "job-created", {{"profileId", profileId}});
    }))
        return false;
    return reload();
}

bool Workspace::updateJobProfile(const QString &jobId, const QString &profileId,
                                 const QVariantList &rules, const QString &rationale)
{
    clearError();
    QVariantMap profile;
    if (!requireDraft(jobId) || !selectProfile(profileId, rules, rationale, profile))
        return false;
    if (!transact([&]() {
        if (!requireDraft(jobId))
            return false;
        QSqlQuery query(m_database);
        query.prepare("UPDATE jobs SET profile=? WHERE id=? AND state='draft'");
        query.addBindValue(json(QJsonObject::fromVariantMap(profile)));
        query.addBindValue(jobId);
        if (!query.exec() || query.numRowsAffected() != 1)
            return fail(tr("Cannot update measurement profile: %1").arg(query.lastError().text()));
        return appendEvent(jobId, "job-profile-updated", {{"profile", QJsonObject::fromVariantMap(profile)}});
    }))
        return false;
    return reload();
}

bool Workspace::requireDraft(const QString &jobId)
{
    if (!m_ready)
        return fail(tr("The workspace is not ready."));
    QSqlQuery query(m_database);
    query.prepare("SELECT state FROM jobs WHERE id=?");
    query.addBindValue(jobId);
    if (!query.exec())
        return fail(tr("Cannot read job state: %1").arg(query.lastError().text()));
    if (!query.next())
        return fail(tr("The measurement job does not exist."));
    if (query.value(0).toString() != "draft")
        return fail(tr("Archived drafts cannot be changed."));
    return true;
}

bool Workspace::addPoint(const QString &jobId, const QString &name,
                         const QString &sourceId, const QVariantMap &chain)
{
    clearError();
    if (!requireDraft(jobId))
        return false;
    if (name.trimmed().isEmpty() || QUuid(sourceId).isNull())
        return fail(tr("A point name and a valid measurement source are required."));
    for (const auto &key : {"microphone", "interface", "calibrator"}) {
        if (chain.value(key).toString().trimmed().isEmpty())
            return fail(tr("Document the microphone, audio interface and calibrator before adding a point."));
    }
    if (chain.contains("audienceLocation")) {
        const auto problem = Assessment::validateAudienceLocation(
            QJsonObject::fromVariantMap(chain.value("audienceLocation").toMap()));
        if (!problem.isEmpty())
            return fail(problem);
    }
    const auto id = newId();
    if (!transact([&]() {
        if (!requireDraft(jobId))
            return false;
        QSqlQuery query(m_database);
        query.prepare("INSERT INTO points(id,job_id,name,source_id,chain,created_utc) VALUES(?,?,?,?,?,?)");
        query.addBindValue(id);
        query.addBindValue(jobId);
        query.addBindValue(name.trimmed());
        query.addBindValue(QUuid(sourceId).toString(QUuid::WithoutBraces));
        query.addBindValue(json(QJsonObject::fromVariantMap(chain)));
        query.addBindValue(utcNow());
        if (!query.exec())
            return fail(tr("Cannot add measurement point: %1").arg(query.lastError().text()));
        return appendEvent(jobId, "point-added", {{"pointId", id}});
    }))
        return false;
    return reload();
}

bool Workspace::archiveDraft(const QString &jobId)
{
    clearError();
    if (!requireDraft(jobId))
        return false;
    if (!transact([&]() {
        if (!requireDraft(jobId))
            return false;
        QSqlQuery query(m_database);
        query.prepare("SELECT id FROM sessions WHERE job_id=? AND state='preparing' LIMIT 1");
        query.addBindValue(jobId);
        if (!query.exec())
            return fail(tr("Cannot read session preparations: %1").arg(query.lastError().text()));
        if (query.next())
            return fail(tr("Cancel all session preparations before archiving this draft."));
        query.finish();
        query.prepare("UPDATE jobs SET state='archived' WHERE id=? AND state='draft'");
        query.addBindValue(jobId);
        if (!query.exec() || query.numRowsAffected() != 1)
            return fail(tr("Cannot archive draft: %1").arg(query.lastError().text()));
        return appendEvent(jobId, "draft-archived", {});
    }))
        return false;
    return reload();
}

bool Workspace::updateAudienceLocation(const QString &jobId, const QString &pointId, const QVariantMap &location)
{
    clearError();
    const auto jsonLocation = QJsonObject::fromVariantMap(location);
    const auto problem = Assessment::validateAudienceLocation(jsonLocation);
    if (!problem.isEmpty())
        return fail(problem);
    if (!requireDraft(jobId))
        return false;
    if (!transact([&]() {
        if (!requireDraft(jobId))
            return false;
        QSqlQuery query(m_database);
        query.prepare("SELECT chain FROM points WHERE id=? AND job_id=?");
        query.addBindValue(pointId);
        query.addBindValue(jobId);
        if (!query.exec() || !query.next())
            return fail(tr("Select an existing measurement point."));
        QJsonParseError error;
        const auto document = QJsonDocument::fromJson(query.value(0).toString().toUtf8(), &error);
        if (error.error != QJsonParseError::NoError || !document.isObject())
            return fail(tr("The measurement point's chain is damaged."));
        auto chain = document.object();
        chain["audienceLocation"] = jsonLocation;
        query.finish();
        query.prepare("UPDATE points SET chain=? WHERE id=? AND job_id=?");
        query.addBindValue(json(chain));
        query.addBindValue(pointId);
        query.addBindValue(jobId);
        if (!query.exec() || query.numRowsAffected() != 1)
            return fail(tr("Cannot update the audience measurement locations: %1").arg(query.lastError().text()));
        return appendEvent(jobId, "point-location-updated", {{"pointId", pointId}, {"audienceLocation", jsonLocation}});
    }))
        return false;
    return reload();
}

} // namespace soundlevel
