#include "workspace.h"
#include "assessment/assessment.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSqlError>
#include <QSqlQuery>
#include <QThread>
#include <QUuid>
#include <cmath>
#include <limits>

namespace workspace
{
namespace
{

constexpr int WorkspaceSchemaVersion = 7;
constexpr int MaximumJobDetailLength = 200;

QString newId()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString utcNow()
{
    return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
}

QString json(const QJsonObject& object)
{
    return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

QString savedProfileProblem(const QJsonObject& profile)
{
    const auto name = profile.value("name").toString().trimmed();
    const auto revision = profile.value("templateRevision").toDouble();
    if (name.isEmpty() || name.size() > 200 || !std::isfinite(revision) || revision < 1 ||
        revision > std::numeric_limits<int>::max() || std::floor(revision) != revision)
        return "Invalid saved profile name or template revision.";
    auto definition = profile;
    definition.remove("templateRevision");
    for (const auto& entry : assessment::profileCatalog()) {
        const auto original = entry.toObject();
        if (original.value("id") == "custom") {
            definition["name"] = original.value("name");
            if (definition == original)
                return {};
        }
    }
    return assessment::validateProfile(definition);
}

} // namespace

Workspace::Workspace(const QString& databasePath, QObject* parent) : QObject(parent), m_databasePath(databasePath)
{
    m_exportPool.setMaxThreadCount(1);
    m_exportPool.setThreadPriority(QThread::LowPriority);
    connect(this, &Workspace::jobsChanged, this, [this]() { m_jobEntriesDirty = true; });
    connect(this, &Workspace::profilesChanged, this, [this]() { m_profileEntriesDirty = true; });
    connect(this, &Workspace::reportLayoutsChanged, this, [this]() { m_reportLayoutEntriesDirty = true; });
}

Workspace::~Workspace()
{
    // A running export stages into its own temporary directory and publishes only from the finished slot,
    // which no longer runs; waiting here lets the staging task end before the job is released.
    m_exportPool.clear();
    m_exportPool.waitForDone();
    if (m_database.isValid()) {
        const auto connection = m_database.connectionName();
        m_database.close();
        m_database = QSqlDatabase();
        QSqlDatabase::removeDatabase(connection);
    }
}

bool Workspace::ready() const
{
    return m_ready;
}
QString Workspace::lastError() const
{
    return m_lastError;
}
QVariantList Workspace::jobs() const
{
    return m_jobs;
}
QVariantList Workspace::measurements() const
{
    return m_measurements;
}

QQmlListProperty<Measurement> Workspace::measurementEntries()
{
    return {this, &m_measurementEntries,
            [](QQmlListProperty<Measurement>* list) { return static_cast<QList<Measurement*>*>(list->data)->size(); },
            [](QQmlListProperty<Measurement>* list, qsizetype index) {
                return static_cast<QList<Measurement*>*>(list->data)->at(index);
            }};
}

void Workspace::syncMeasurementEntries()
{
    QHash<QString, Measurement*> existing;
    existing.reserve(m_measurementEntries.size());
    for (auto* measurement : std::as_const(m_measurementEntries))
        existing.insert(measurement->id(), measurement);
    QList<Measurement*> next;
    next.reserve(m_measurements.size());
    for (const auto& entry : m_measurements) {
        const auto map = entry.toMap();
        auto* measurement = existing.take(map.value("id").toString());
        if (!measurement)
            measurement = new Measurement(this);
        measurement->updateFromVariantMap(map);
        next.append(measurement);
    }
    for (auto* obsolete : std::as_const(existing))
        obsolete->deleteLater();
    m_measurementEntries = std::move(next);
}

QVariantList Workspace::profiles() const
{
    auto catalog = assessment::profileCatalog().toVariantList();
    catalog.append(m_savedProfiles);
    return catalog;
}

QList<Job> Workspace::jobEntries() const
{
    if (m_jobEntriesDirty) {
        QList<Job> result;
        result.reserve(m_jobs.size());
        for (const auto& entry : m_jobs)
            result.append(Job::fromVariantMap(entry.toMap()));
        m_cachedJobEntries = std::move(result);
        m_jobEntriesDirty = false;
    }
    return m_cachedJobEntries;
}

QList<Profile> Workspace::profileEntries() const
{
    if (m_profileEntriesDirty) {
        QList<Profile> result;
        const auto entries = profiles();
        result.reserve(entries.size());
        for (const auto& entry : entries)
            result.append(Profile::fromVariantMap(entry.toMap()));
        m_cachedProfileEntries = std::move(result);
        m_profileEntriesDirty = false;
    }
    return m_cachedProfileEntries;
}

QList<ReportLayoutEntry> Workspace::reportLayoutEntries() const
{
    if (m_reportLayoutEntriesDirty) {
        QList<ReportLayoutEntry> result;
        const auto entries = reportLayouts();
        result.reserve(entries.size());
        for (const auto& entry : entries) {
            const auto layout = entry.toMap();
            result.append(
                {layout.value("id").toString(), layout.value("name").toString(), layout.value("builtIn").toBool()});
        }
        m_cachedReportLayoutEntries = std::move(result);
        m_reportLayoutEntriesDirty = false;
    }
    return m_cachedReportLayoutEntries;
}

QList<MetricCatalogEntry> Workspace::metricCatalogEntries() const
{
    if (m_cachedMetricCatalogEntries.isEmpty()) {
        QList<MetricCatalogEntry> result;
        const auto entries = assessment::metricCatalog();
        result.reserve(entries.size());
        for (const auto& entry : entries) {
            const auto obj = entry.toObject();
            MetricCatalogEntry metric;
            metric.id = obj.value("id").toString();
            metric.label = obj.value("label").toString();
            metric.unit = obj.value("unit").toString();
            metric.correction = obj.value("correction").toString();
            metric.basis = obj.value("basis").toString();
            metric.customRule = obj.value("customRule").toBool();
            metric.audienceRule = obj.value("audienceRule").toBool();
            metric.recordingAvailable = obj.value("recordingAvailable").toBool();
            metric.observationAvailable = obj.value("observationAvailable").toBool();
            metric.eventTriggerAvailable = obj.value("eventTriggerAvailable").toBool();
            metric.eventTriggerBasis = obj.value("eventTriggerBasis").toString();
            metric.observationBasis = obj.value("observationBasis").toString();
            metric.windowConfiguration = obj.value("windowConfiguration").toString();
            metric.assessmentBasis = obj.value("assessmentBasis").toString();
            for (const auto& value : obj.value("windowOptionsMinutes").toArray())
                metric.windowOptionsMinutes.append(value.toInt());
            result.append(metric);
        }
        m_cachedMetricCatalogEntries = std::move(result);
    }
    return m_cachedMetricCatalogEntries;
}

QStringList Workspace::availableChartTypes(const QString& profileId) const
{
    QJsonObject profile;
    if (!profileId.isEmpty()) {
        for (const auto& entry : assessment::profileCatalog()) {
            const auto candidate = entry.toObject();
            if (candidate.value("id").toString() == profileId) {
                profile = candidate;
                break;
            }
        }
    }
    return assessment::availableChartTypes(profile);
}

QVariantList Workspace::metricCatalog() const
{
    return assessment::metricCatalog().toVariantList();
}

bool Workspace::fail(const QString& message)
{
    qWarning().noquote() << "Workspace:" << message;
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

bool Workspace::resetSchema()
{
    QSqlQuery query(m_database);
    if (!query.exec("PRAGMA foreign_keys=OFF"))
        return fail(tr("Cannot reset the workspace database: %1").arg(query.lastError().text()));
    if (!query.exec("SELECT type, name FROM sqlite_master WHERE name NOT GLOB 'sqlite_*' "
                    "AND type IN ('table','view','trigger')"))
        return fail(tr("Cannot inspect the workspace database: %1").arg(query.lastError().text()));
    QList<QPair<QString, QString>> objects;
    while (query.next())
        objects.append({query.value(0).toString().toUpper(), query.value(1).toString()});
    query.finish();
    for (const auto& [type, name] : std::as_const(objects)) {
        if (!query.exec(QStringLiteral("DROP %1 IF EXISTS \"%2\"").arg(type, QString(name).replace('"', "\"\""))))
            return fail(tr("Cannot reset the workspace database: %1").arg(query.lastError().text()));
    }
    return true;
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
        m_database = QSqlDatabase::addDatabase("QSQLITE", "workspace-" + newId());
        m_database.setDatabaseName(m_databasePath);
        m_database.setConnectOptions("QSQLITE_BUSY_TIMEOUT=5000");
    }
    if (!m_database.open())
        return fail(tr("Cannot open the workspace database: %1").arg(m_database.lastError().text()));

    QSqlQuery query(m_database);
    if (!query.exec("PRAGMA user_version") || !query.next())
        return fail(tr("Cannot read the workspace schema: %1").arg(query.lastError().text()));
    const bool current = query.value(0).toInt() == WorkspaceSchemaVersion;
    query.finish();
    // No released format exists yet: any other schema is discarded and recreated.
    if (!current && !resetSchema())
        return false;
    if (!query.exec("PRAGMA foreign_keys=ON"))
        return fail(tr("Cannot configure the workspace database: %1").arg(query.lastError().text()));
    if (!query.exec("PRAGMA journal_mode=WAL") || !query.next())
        return fail(tr("Cannot configure durable workspace storage: %1").arg(query.lastError().text()));
    const auto journalMode = query.value(0).toString();
    query.finish();
    if (journalMode.compare("wal", Qt::CaseInsensitive) != 0)
        return fail(tr("The workspace database does not support WAL storage."));
    if (!query.exec("PRAGMA synchronous=FULL"))
        return fail(tr("Cannot configure durable workspace storage: %1").arg(query.lastError().text()));

    if (!current) {
        if (!transact([&]() {
                const QStringList statements = {
                    "CREATE TABLE jobs (id TEXT PRIMARY KEY, name TEXT NOT NULL, "
                    "profile TEXT NOT NULL, created_utc TEXT NOT NULL, venue TEXT NOT NULL DEFAULT '', "
                    "client TEXT NOT NULL DEFAULT '', "
                    "state TEXT NOT NULL CHECK(state IN ('draft','archived')), deleted_utc TEXT)",
                    "CREATE TABLE points (id TEXT PRIMARY KEY, job_id TEXT NOT NULL REFERENCES jobs(id), "
                    "name TEXT NOT NULL, source_id TEXT NOT NULL, chain TEXT NOT NULL, created_utc TEXT NOT NULL, deleted_utc TEXT)",
                    "CREATE TABLE events (sequence INTEGER PRIMARY KEY AUTOINCREMENT, "
                    "job_id TEXT NOT NULL REFERENCES jobs(id), kind TEXT NOT NULL, "
                    "utc TEXT NOT NULL, payload TEXT NOT NULL)",
                    "CREATE TABLE measurements (id TEXT PRIMARY KEY, job_id TEXT NOT NULL REFERENCES jobs(id), "
                    "name TEXT NOT NULL, operator TEXT NOT NULL, created_utc TEXT NOT NULL, "
                    "profile TEXT NOT NULL, state TEXT NOT NULL CHECK(state IN ('preparing','cancelled')))",
                    "CREATE TABLE measurement_points (id TEXT PRIMARY KEY, measurement_id TEXT NOT NULL REFERENCES measurements(id), "
                    "job_point_id TEXT NOT NULL REFERENCES points(id), snapshot TEXT NOT NULL, UNIQUE(measurement_id,job_point_id))",
                    "CREATE TABLE field_checks (id TEXT PRIMARY KEY, "
                    "measurement_point_id TEXT NOT NULL REFERENCES measurement_points(id), "
                    "recorded_utc TEXT NOT NULL, observation TEXT NOT NULL, "
                    "supersedes_id TEXT UNIQUE REFERENCES field_checks(id), reason TEXT NOT NULL)",
                    "CREATE INDEX measurements_job ON measurements(job_id)",
                    "CREATE INDEX measurement_points_measurement ON measurement_points(measurement_id)",
                    "CREATE INDEX field_checks_point ON field_checks(measurement_point_id)",
                    "CREATE TABLE saved_profiles (id TEXT PRIMARY KEY, definition TEXT NOT NULL)",
                    "CREATE TABLE saved_report_layouts (id TEXT PRIMARY KEY, definition TEXT NOT NULL)",
                    QStringLiteral("PRAGMA user_version=%1").arg(WorkspaceSchemaVersion)};
                for (const auto& statement : statements) {
                    if (!query.exec(statement))
                        return fail(tr("Cannot create workspace schema: %1").arg(query.lastError().text()));
                }
                return true;
            })) {
            return false;
        }
    }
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
    for (const auto& statement : {"SELECT id,job_id,name,source_id,chain,created_utc,deleted_utc FROM points LIMIT 0",
                                  "SELECT sequence,job_id,kind,utc,payload FROM events LIMIT 0"}) {
        if (!schemaQuery.exec(statement))
            return fail(tr("The workspace schema is damaged: %1").arg(schemaQuery.lastError().text()));
        schemaQuery.finish();
    }
    QVariantList loaded;
    QSqlQuery jobsQuery(m_database);
    if (!jobsQuery.exec(
            "SELECT id,name,profile,created_utc,state,venue,client FROM jobs WHERE deleted_utc IS NULL ORDER BY created_utc,rowid"))
        return fail(tr("Cannot read measurement jobs: %1").arg(jobsQuery.lastError().text()));
    while (jobsQuery.next()) {
        QJsonParseError parseError;
        const auto profile = QJsonDocument::fromJson(jobsQuery.value(2).toString().toUtf8(), &parseError);
        if (parseError.error != QJsonParseError::NoError || !profile.isObject())
            return fail(tr("The stored rule profile is damaged."));
        QVariantList points;
        QSqlQuery pointsQuery(m_database);
        pointsQuery.prepare(
            "SELECT id,name,source_id,chain FROM points WHERE job_id=? AND deleted_utc IS NULL ORDER BY created_utc,id");
        pointsQuery.addBindValue(jobsQuery.value(0));
        if (!pointsQuery.exec())
            return fail(tr("Cannot read measurement points: %1").arg(pointsQuery.lastError().text()));
        while (pointsQuery.next()) {
            const auto chain = QJsonDocument::fromJson(pointsQuery.value(3).toString().toUtf8(), &parseError);
            if (parseError.error != QJsonParseError::NoError || !chain.isObject())
                return fail(tr("The stored measurement chain is damaged."));
            points.append(QVariantMap{{"id", pointsQuery.value(0)},
                                      {"name", pointsQuery.value(1)},
                                      {"sourceId", pointsQuery.value(2)},
                                      {"chain", chain.object().toVariantMap()}});
        }
        if (pointsQuery.lastError().isValid())
            return fail(tr("Cannot finish reading measurement points: %1").arg(pointsQuery.lastError().text()));
        loaded.append(QVariantMap{{"id", jobsQuery.value(0)},
                                  {"name", jobsQuery.value(1)},
                                  {"profile", profile.object().toVariantMap()},
                                  {"createdUtc", jobsQuery.value(3)},
                                  {"state", jobsQuery.value(4)},
                                  {"venue", jobsQuery.value(5)},
                                  {"client", jobsQuery.value(6)},
                                  {"points", points}});
    }
    if (jobsQuery.lastError().isValid())
        return fail(tr("Cannot finish reading measurement jobs: %1").arg(jobsQuery.lastError().text()));
    QVariantList measurements;
    if (!loadMeasurements(measurements))
        return false;
    QVariantList savedProfiles;
    QSqlQuery profilesQuery(m_database);
    if (!profilesQuery.exec("SELECT id,definition FROM saved_profiles ORDER BY rowid"))
        return fail(tr("Cannot read saved profiles: %1").arg(profilesQuery.lastError().text()));
    while (profilesQuery.next()) {
        QJsonParseError error;
        const auto document = QJsonDocument::fromJson(profilesQuery.value(1).toString().toUtf8(), &error);
        const auto problem = savedProfileProblem(document.object());
        if (error.error != QJsonParseError::NoError || !document.isObject() || !problem.isEmpty() ||
            document.object().value("id") != "custom" || QUuid(profilesQuery.value(0).toString()).isNull())
            return fail(tr("A saved profile is damaged: %1").arg(problem));
        auto profile = document.object().toVariantMap();
        profile["id"] = profilesQuery.value(0);
        profile["saved"] = true;
        savedProfiles.append(profile);
    }
    if (profilesQuery.lastError().isValid())
        return fail(tr("Cannot finish reading saved profiles: %1").arg(profilesQuery.lastError().text()));
    QVector<report::ReportLayout> savedReportLayouts;
    if (!loadSavedReportLayouts(savedReportLayouts))
        return false;
    m_jobs = loaded;
    describeCalibrationStates(measurements);
    m_measurements = measurements;
    m_savedProfiles = savedProfiles;
    m_savedReportLayouts = savedReportLayouts;
    if (!m_ready) {
        m_ready = true;
        emit readyChanged();
    }
    syncMeasurementEntries();
    emit jobsChanged();
    emit measurementsChanged();
    emit profilesChanged();
    emit reportLayoutsChanged();
    return true;
}

bool Workspace::transact(const std::function<bool()>& write)
{
    if (!m_database.transaction())
        return fail(tr("Cannot start workspace transaction: %1").arg(m_database.lastError().text()));
    if (!write()) {
        if (!m_database.rollback())
            qWarning() << "Workspace rollback failed:" << m_database.lastError();
        return false;
    }
    if (!m_database.commit()) {
        const auto error = m_database.lastError().text();
        if (!m_database.rollback())
            qWarning() << "Workspace rollback failed:" << m_database.lastError();
        return fail(tr("Cannot commit workspace transaction: %1").arg(error));
    }
    return true;
}

bool Workspace::appendEvent(const QString& jobId, const QString& kind, const QJsonObject& payload)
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

bool Workspace::selectProfile(const QString& profileId, const QVariantList& assessmentRules, const QString& rationale,
                              QVariantMap& selectedProfile)
{
    for (const auto& entry : profiles()) {
        const auto profile = entry.toMap();
        if (profile.value("id").toString() == profileId)
            selectedProfile = profile;
    }
    if (selectedProfile.isEmpty())
        return fail(tr("Select an available rule profile."));
    if (selectedProfile.take("saved").toBool()) {
        selectedProfile["templateId"] = profileId;
        selectedProfile["id"] = "custom";
    } else if (profileId == "custom" && assessmentRules.isEmpty()) {
        selectedProfile["name"] = tr("Free measurement");
    }
    if (!assessmentRules.isEmpty()) {
        if (selectedProfile.value("id") != "custom" || rationale.trimmed().isEmpty())
            return fail(tr("Custom thresholds require the custom profile and a documented rationale."));
        selectedProfile["assessmentRules"] = assessmentRules;
        selectedProfile["source"] = rationale.trimmed();
        const auto error = assessment::validateProfile(QJsonObject::fromVariantMap(selectedProfile));
        if (!error.isEmpty())
            return fail(tr("Invalid assessment profile: %1").arg(error));
    } else if (!rationale.trimmed().isEmpty()) {
        return fail(tr("A custom assessment rationale needs at least one threshold."));
    }
    return true;
}

bool Workspace::saveProfile(const QString& name, const QVariantList& rules, const QString& rationale,
                            const QString& profileId)
{
    clearError();
    if (!m_ready)
        return fail(tr("The workspace is not ready."));
    if (name.trimmed().isEmpty() || name.trimmed().size() > 200)
        return fail(tr("Enter a profile name containing 1-200 characters."));
    QVariantMap profile;
    if (!selectProfile("custom", rules, rationale, profile))
        return false;
    const auto id = profileId.isEmpty() ? newId() : profileId;
    if (QUuid(id).isNull())
        return fail(tr("Built-in profiles cannot be changed."));
    if (!transact([&]() {
            QSqlQuery query(m_database);
            int revision = 1;
            if (!profileId.isEmpty()) {
                query.prepare("SELECT definition FROM saved_profiles WHERE id=?");
                query.addBindValue(id);
                if (!query.exec() || !query.next())
                    return fail(tr("Select an existing saved profile."));
                const auto original = QJsonDocument::fromJson(query.value(0).toString().toUtf8()).object();
                bool valid = false;
                const auto storedRevision = original.value("templateRevision").toDouble();
                valid = std::isfinite(storedRevision) && std::floor(storedRevision) == storedRevision &&
                        storedRevision >= 1 && storedRevision <= std::numeric_limits<int>::max();
                const int previous = valid ? static_cast<int>(storedRevision) : 0;
                if (!valid || previous < 1 || previous == std::numeric_limits<int>::max())
                    return fail(tr("The saved profile revision is invalid."));
                revision = previous + 1;
                query.finish();
            }
            profile["name"] = name.trimmed();
            profile["templateRevision"] = revision;
            const auto problem = savedProfileProblem(QJsonObject::fromVariantMap(profile));
            if (!problem.isEmpty())
                return fail(tr("Invalid saved profile: %1").arg(problem));
            query.prepare(profileId.isEmpty() ? "INSERT INTO saved_profiles(definition,id) VALUES(?,?)"
                                              : "UPDATE saved_profiles SET definition=? WHERE id=?");
            query.addBindValue(json(QJsonObject::fromVariantMap(profile)));
            query.addBindValue(id);
            if (!query.exec() || query.numRowsAffected() != 1)
                return fail(tr("Cannot save the profile: %1").arg(query.lastError().text()));
            return true;
        }))
        return false;
    return reload();
}

bool Workspace::deleteProfile(const QString& profileId)
{
    clearError();
    if (!m_ready || QUuid(profileId).isNull())
        return fail(tr("Only saved custom profiles can be deleted in a ready workspace."));
    if (!transact([&]() {
            QSqlQuery query(m_database);
            query.prepare("DELETE FROM saved_profiles WHERE id=?");
            query.addBindValue(profileId);
            if (!query.exec() || query.numRowsAffected() != 1)
                return fail(tr("Cannot delete the saved profile: %1").arg(query.lastError().text()));
            return true;
        }))
        return false;
    return reload();
}

bool Workspace::ensureDefaultJob()
{
    clearError();
    if (!m_ready)
        return fail(tr("Initialize the workspace before creating a job."));
    QVariantMap profile;
    if (!selectProfile("custom", {}, {}, profile))
        return false;
    const auto id = newId();
    bool created = false;
    if (!transact([&]() {
            QSqlQuery query(m_database);
            query.prepare("INSERT INTO jobs(id,name,profile,created_utc,state) "
                          "SELECT ?,?,?,?,'draft' WHERE NOT EXISTS(SELECT 1 FROM jobs)");
            query.addBindValue(id);
            query.addBindValue(tr("General"));
            query.addBindValue(json(QJsonObject::fromVariantMap(profile)));
            query.addBindValue(utcNow());
            if (!query.exec())
                return fail(tr("Cannot create the default measurement job: %1").arg(query.lastError().text()));
            created = query.numRowsAffected() == 1;
            return !created || appendEvent(id, "job-created", {{"profileId", "custom"}});
        }))
        return false;
    return created || m_jobs.isEmpty() ? reload() : true;
}

bool Workspace::createJob(const QString& name, const QString& profileId, const QVariantList& assessmentRules,
                          const QString& rationale)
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

bool Workspace::renameJob(const QString& jobId, const QString& name)
{
    clearError();
    const auto trimmed = name.trimmed();
    if (trimmed.isEmpty() || trimmed.size() > 200)
        return fail(tr("Enter a job name containing 1-200 characters."));
    if (!requireDraft(jobId))
        return false;
    if (!transact([&]() {
            if (!requireDraft(jobId))
                return false;
            QSqlQuery query(m_database);
            query.prepare("UPDATE jobs SET name=? WHERE id=? AND state='draft' AND deleted_utc IS NULL");
            query.addBindValue(trimmed);
            query.addBindValue(jobId);
            if (!query.exec() || query.numRowsAffected() != 1)
                return fail(tr("Cannot rename measurement job: %1").arg(query.lastError().text()));
            return appendEvent(jobId, "job-renamed", {{"name", trimmed}});
        }))
        return false;
    return reload();
}

bool Workspace::updateJobDetails(const QString& jobId, const QString& venue, const QString& client)
{
    clearError();
    // An empty entry is stored as empty text, never as NULL.
    const auto stored = [](const QString& text) {
        const auto trimmed = text.trimmed();
        return trimmed.isNull() ? QStringLiteral("") : trimmed;
    };
    const auto trimmedVenue = stored(venue), trimmedClient = stored(client);
    if (trimmedVenue.size() > MaximumJobDetailLength || trimmedClient.size() > MaximumJobDetailLength)
        return fail(tr("Enter at most %1 characters for the venue and the client.").arg(MaximumJobDetailLength));
    if (!requireDraft(jobId))
        return false;
    if (!transact([&]() {
            if (!requireDraft(jobId))
                return false;
            QSqlQuery query(m_database);
            query.prepare("UPDATE jobs SET venue=?,client=? WHERE id=? AND state='draft' AND deleted_utc IS NULL");
            query.addBindValue(trimmedVenue);
            query.addBindValue(trimmedClient);
            query.addBindValue(jobId);
            if (!query.exec() || query.numRowsAffected() != 1)
                return fail(tr("Cannot update the job details: %1").arg(query.lastError().text()));
            return appendEvent(jobId, "job-details-updated", {{"venue", trimmedVenue}, {"client", trimmedClient}});
        }))
        return false;
    return reload();
}

bool Workspace::updateJobProfile(const QString& jobId, const QString& profileId, const QVariantList& rules,
                                 const QString& rationale)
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

bool Workspace::requireDraft(const QString& jobId)
{
    if (!m_ready)
        return fail(tr("The workspace is not ready."));
    QSqlQuery query(m_database);
    query.prepare("SELECT state FROM jobs WHERE id=? AND deleted_utc IS NULL");
    query.addBindValue(jobId);
    if (!query.exec())
        return fail(tr("Cannot read job state: %1").arg(query.lastError().text()));
    if (!query.next())
        return fail(tr("The measurement job does not exist."));
    if (query.value(0).toString() != "draft")
        return fail(tr("Archived drafts cannot be changed."));
    return true;
}

bool Workspace::addPoint(const QString& jobId, const QString& name, const QString& sourceId, const QVariantMap& chain)
{
    clearError();
    if (!requireDraft(jobId))
        return false;
    if (name.trimmed().isEmpty() || QUuid(sourceId).isNull())
        return fail(tr("A point name and a valid input source are required."));
    for (const auto& key : {"microphone", "interface", "calibrator"}) {
        if (chain.value(key).toString().trimmed().isEmpty())
            return fail(tr("Document the microphone, audio interface and calibrator before adding a point."));
    }
    if (chain.contains("audienceLocation")) {
        const auto problem =
            assessment::validateAudienceLocation(QJsonObject::fromVariantMap(chain.value("audienceLocation").toMap()));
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
            return appendEvent(jobId, "point-added", {{"jobPointId", id}});
        }))
        return false;
    return reload();
}

bool Workspace::archiveDraft(const QString& jobId)
{
    clearError();
    if (!requireDraft(jobId))
        return false;
    if (!transact([&]() {
            if (!requireDraft(jobId))
                return false;
            QSqlQuery query(m_database);
            query.prepare("SELECT id FROM measurements WHERE job_id=? AND state='preparing' LIMIT 1");
            query.addBindValue(jobId);
            if (!query.exec())
                return fail(tr("Cannot read measurement preparations: %1").arg(query.lastError().text()));
            if (query.next())
                return fail(tr("Cancel all measurement preparations before archiving this draft."));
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

bool Workspace::updatePoint(const QString& jobId, const QString& jobPointId, const QString& name,
                            const QString& sourceId, const QVariantMap& chain)
{
    clearError();
    if (!requireDraft(jobId))
        return false;
    if (name.trimmed().isEmpty() || QUuid(sourceId).isNull())
        return fail(tr("A point name and a valid input source are required."));
    for (const auto& key : {"microphone", "interface", "calibrator"}) {
        if (chain.value(key).toString().trimmed().isEmpty())
            return fail(tr("Document the microphone, audio interface and calibrator before saving a point."));
    }
    if (chain.contains("audienceLocation")) {
        const auto problem =
            assessment::validateAudienceLocation(QJsonObject::fromVariantMap(chain.value("audienceLocation").toMap()));
        if (!problem.isEmpty())
            return fail(problem);
    }
    if (!transact([&]() {
            if (!requireDraft(jobId))
                return false;
            QSqlQuery query(m_database);
            query.prepare("SELECT source_id FROM points WHERE id=? AND job_id=? AND deleted_utc IS NULL");
            query.addBindValue(jobPointId);
            query.addBindValue(jobId);
            if (!query.exec() || !query.next())
                return fail(tr("Select an existing measurement point."));
            const auto previousSourceId = query.value(0).toString();
            query.finish();
            const auto newSourceId = QUuid(sourceId).toString(QUuid::WithoutBraces);
            query.prepare(
                "UPDATE points SET name=?,source_id=?,chain=? WHERE id=? AND job_id=? AND deleted_utc IS NULL");
            query.addBindValue(name.trimmed());
            query.addBindValue(newSourceId);
            query.addBindValue(json(QJsonObject::fromVariantMap(chain)));
            query.addBindValue(jobPointId);
            query.addBindValue(jobId);
            if (!query.exec() || query.numRowsAffected() != 1)
                return fail(tr("Select an existing measurement point."));
            query.finish();
            if (previousSourceId != newSourceId &&
                !movePreparationsToSource(jobId, jobPointId, newSourceId, QJsonObject::fromVariantMap(chain)))
                return false;
            return appendEvent(jobId, "point-updated", {{"jobPointId", jobPointId}});
        }))
        return false;
    return reload();
}

bool Workspace::deletePoint(const QString& jobId, const QString& jobPointId)
{
    clearError();
    if (!requireDraft(jobId))
        return false;
    if (!transact([&]() {
            if (!requireDraft(jobId))
                return false;
            QSqlQuery query(m_database);
            // A preparation that is not recorded yet still follows its points, so the point
            // stays until that preparation is cancelled or recorded. Recorded and cancelled
            // measurements keep their own frozen snapshot and do not hold the point.
            query.prepare("SELECT m.id,m.name FROM measurement_points p JOIN measurements m ON m.id=p.measurement_id "
                          "WHERE p.job_point_id=? AND m.state='preparing' ORDER BY m.created_utc,m.rowid");
            query.addBindValue(jobPointId);
            if (!query.exec())
                return fail(tr("Cannot read the point's measurement references: %1").arg(query.lastError().text()));
            QList<QPair<QString, QString>> preparations;
            while (query.next())
                preparations.append({query.value(0).toString(), query.value(1).toString()});
            query.finish();
            for (const auto& [measurementId, measurementName] : std::as_const(preparations)) {
                QJsonObject recorded;
                if (!readMeasurementEvent(measurementId, "measurement-recording-imported", recorded))
                    return false;
                if (recorded.isEmpty())
                    return fail(
                        tr("This point is used by the unrecorded measurement “%1”. Cancel that preparation or finish its recording first.")
                            .arg(measurementName));
            }
            // A point no measurement ever referenced is removed. Otherwise it is only hidden, so the
            // measurements that used it keep their reference; deleting the last of them removes it.
            query.prepare("UPDATE points SET deleted_utc=? WHERE id=? AND job_id=? AND deleted_utc IS NULL");
            query.addBindValue(utcNow());
            query.addBindValue(jobPointId);
            query.addBindValue(jobId);
            if (!query.exec() || query.numRowsAffected() != 1)
                return fail(tr("Select an existing measurement point."));
            query.finish();
            query.prepare("DELETE FROM points WHERE id=? AND NOT EXISTS "
                          "(SELECT 1 FROM measurement_points WHERE job_point_id=points.id)");
            query.addBindValue(jobPointId);
            if (!query.exec())
                return fail(tr("Cannot remove the measurement point: %1").arg(query.lastError().text()));
            return appendEvent(jobId, "point-deleted", {{"jobPointId", jobPointId}});
        }))
        return false;
    return reload();
}

bool Workspace::updateAudienceLocation(const QString& jobId, const QString& jobPointId, const QVariantMap& location)
{
    clearError();
    const auto jsonLocation = QJsonObject::fromVariantMap(location);
    const auto problem = assessment::validateAudienceLocation(jsonLocation);
    if (!problem.isEmpty())
        return fail(problem);
    if (!requireDraft(jobId))
        return false;
    if (!transact([&]() {
            if (!requireDraft(jobId))
                return false;
            QSqlQuery query(m_database);
            query.prepare("SELECT chain FROM points WHERE id=? AND job_id=? AND deleted_utc IS NULL");
            query.addBindValue(jobPointId);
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
            query.prepare("UPDATE points SET chain=? WHERE id=? AND job_id=? AND deleted_utc IS NULL");
            query.addBindValue(json(chain));
            query.addBindValue(jobPointId);
            query.addBindValue(jobId);
            if (!query.exec() || query.numRowsAffected() != 1)
                return fail(tr("Cannot update the audience measurement locations: %1").arg(query.lastError().text()));
            return appendEvent(jobId, "point-location-updated",
                               {{"jobPointId", jobPointId}, {"audienceLocation", jsonLocation}});
        }))
        return false;
    return reload();
}

} // namespace workspace
