#include "workspace.h"
#include "assessment/assessment.h"
#include "math/calibration.h"
#include "storage/eventaudioarchive.h"
#include "storage/timeseriesarchive.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QHash>
#include <QLockFile>
#include <QSaveFile>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace workspace
{
namespace
{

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

bool readObject(const QVariant& value, QJsonObject& object)
{
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(value.toString().toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
        return false;
    object = document.object();
    return true;
}

} // namespace

namespace
{

QVariantMap measurementRange(const QJsonObject& profile, const QJsonObject& chain)
{
    return assessment::measurementRange(profile, chain.value("audienceLocation").toObject(),
                                        Workspace::preparedPressureScale(chain))
        .toVariantMap();
}

} // namespace

double Workspace::preparedPressureScale(const QJsonObject& chain)
{
    const auto calibration = chain.value("acousticCalibration").toObject();
    if (calibration.value("pascalsPerFullScale").isDouble())
        return calibration.value("pascalsPerFullScale").toDouble();
    const auto gain = chain.value("sourceSnapshot").toObject().value("gain");
    return gain.isDouble() && std::isfinite(gain.toDouble())
               ? math::Calibration::pressureScaleFromGainDb(gain.toDouble())
               : 0.0;
}

namespace
{

QString readDisplayNames(QSqlDatabase& database, QMap<QString, QString>& displayNames)
{
    QSqlQuery names(database);
    if (!names.exec("SELECT payload FROM events WHERE kind='measurement-display-name' ORDER BY sequence"))
        return Workspace::tr("Cannot read measurement display names: %1").arg(names.lastError().text());
    while (names.next()) {
        QJsonObject payload;
        if (!readObject(names.value(0), payload) || payload.value("measurementId").toString().isEmpty() ||
            payload.value("displayName").toString().trimmed().isEmpty())
            return Workspace::tr("The measurement display-name journal is damaged.");
        displayNames.insert(payload.value("measurementId").toString(), payload.value("displayName").toString());
    }
    if (names.lastError().isValid())
        return Workspace::tr("Cannot finish reading measurement display names: %1").arg(names.lastError().text());
    return {};
}

// Validates the check tables even when there are no measurements yet.
QString validateMeasurementSchema(QSqlDatabase& database)
{
    QSqlQuery schemaQuery(database);
    for (const auto& statement :
         {"SELECT id,measurement_id,job_point_id,snapshot FROM measurement_points LIMIT 0",
          "SELECT id,measurement_point_id,recorded_utc,observation,supersedes_id,reason FROM field_checks LIMIT 0"}) {
        if (!schemaQuery.exec(statement))
            return Workspace::tr("The measurement schema is damaged: %1").arg(schemaQuery.lastError().text());
        schemaQuery.finish();
    }
    return {};
}

QString readFieldChecks(QSqlDatabase& database, const QVariant& measurementPointId, const QJsonArray& outdated,
                        QVariantList& checks)
{
    QSqlQuery checksQuery(database);
    checksQuery.prepare("SELECT id,recorded_utc,observation "
                        "FROM field_checks WHERE measurement_point_id=? ORDER BY rowid");
    checksQuery.addBindValue(measurementPointId);
    if (!checksQuery.exec())
        return Workspace::tr("Cannot read measurement field checks: %1").arg(checksQuery.lastError().text());
    while (checksQuery.next()) {
        QJsonObject observation;
        if (!readObject(checksQuery.value(2), observation))
            return Workspace::tr("A measurement field-check observation is damaged.");
        checks.append(QVariantMap{{"id", checksQuery.value(0)},
                                  {"recordedUtc", checksQuery.value(1)},
                                  {"observation", observation.toVariantMap()},
                                  {"outdated", outdated.contains(checksQuery.value(0).toString())}});
    }
    if (checksQuery.lastError().isValid())
        return Workspace::tr("Cannot finish reading field checks: %1").arg(checksQuery.lastError().text());
    return {};
}

bool hasCurrentCheck(const QVariantList& checks, const QString& phase)
{
    for (const auto& check : checks) {
        if (check.toMap().value("outdated").toBool())
            continue;
        if (check.toMap().value("observation").toMap().value("phase").toString() == phase)
            return true;
    }
    return false;
}

QString readMeasurementPoints(QSqlDatabase& database, const QVariant& measurementId, const QJsonObject& profile,
                              QVariantList& points)
{
    QSqlQuery pointsQuery(database);
    pointsQuery.prepare(
        "SELECT id,job_point_id,snapshot FROM measurement_points WHERE measurement_id=? ORDER BY rowid");
    pointsQuery.addBindValue(measurementId);
    if (!pointsQuery.exec())
        return Workspace::tr("Cannot read measurement chains: %1").arg(pointsQuery.lastError().text());
    while (pointsQuery.next()) {
        QJsonObject snapshot;
        if (!readObject(pointsQuery.value(2), snapshot))
            return Workspace::tr("A measurement's chain snapshot is damaged.");
        QVariantList checks;
        const auto error =
            readFieldChecks(database, pointsQuery.value(0), snapshot.value("outdatedCheckIds").toArray(), checks);
        if (!error.isEmpty())
            return error;
        const bool pre = hasCurrentCheck(checks, "pre");
        const bool post = hasCurrentCheck(checks, "post");
        points.append(QVariantMap{{"id", pointsQuery.value(0)},
                                  {"jobPointId", pointsQuery.value(1)},
                                  {"snapshot", snapshot.toVariantMap()},
                                  {"checks", checks},
                                  {"preCheckStatus", pre ? "unassessed" : "missing"},
                                  {"postCheckStatus", post ? "unassessed" : "missing"},
                                  {"measurementRange", measurementRange(profile, snapshot.value("chain").toObject())}});
    }
    if (pointsQuery.lastError().isValid())
        return Workspace::tr("Cannot finish reading measurement points: %1").arg(pointsQuery.lastError().text());
    return {};
}

QVariantMap assembleMeasurement(const QSqlQuery& row, const QMap<QString, QString>& displayNames,
                                const QJsonObject& profile, const QVariantList& points, bool requested,
                                const QJsonObject& recorded)
{
    return {{"id", row.value(0)},
            {"jobId", row.value(1)},
            {"name", row.value(2)},
            {"operatorName", row.value(3)},
            {"displayName", displayNames.value(row.value(0).toString(), row.value(2).toString())},
            {"createdUtc", row.value(4)},
            {"profile", profile.toVariantMap()},
            {"state", !recorded.isEmpty() ? QVariant("recorded")
                      : requested         ? QVariant("recording-requested")
                                          : row.value(6)},
            {"points", points},
            {"recordingEvidence", recorded.toVariantMap()},
            {"profileAssessment", (recorded.contains("profileAssessment")
                                       ? recorded.value("profileAssessment").toObject()
                                       : assessment::evaluate(profile, recorded.value("points").toArray()))
                                      .toVariantMap()},
            {"evidenceStatus", "unvalidated"},
            {"recording", false}};
}

} // namespace

bool Workspace::loadMeasurements(QVariantList& measurements, const QString& measurementId)
{
    QMap<QString, QString> displayNames;
    if (const auto error = readDisplayNames(m_database, displayNames); !error.isEmpty())
        return fail(error);
    QSqlQuery measurementsQuery(m_database);
    measurementsQuery.prepare("SELECT id,job_id,name,operator,created_utc,profile,state FROM measurements " +
                              (measurementId.isEmpty() ? QString() : QString("WHERE id=? ")) +
                              "ORDER BY created_utc,rowid");
    if (!measurementId.isEmpty())
        measurementsQuery.addBindValue(measurementId);
    if (!measurementsQuery.exec())
        return fail(tr("Cannot read measurements: %1").arg(measurementsQuery.lastError().text()));
    if (const auto error = validateMeasurementSchema(m_database); !error.isEmpty())
        return fail(error);
    while (measurementsQuery.next()) {
        QJsonObject profile;
        if (!readObject(measurementsQuery.value(5), profile))
            return fail(tr("The measurement rule profile is damaged."));
        QVariantList points;
        if (const auto error = readMeasurementPoints(m_database, measurementsQuery.value(0), profile, points);
            !error.isEmpty())
            return fail(error);
        QJsonObject recordingRequest;
        if (!readRecordingRequest(measurementsQuery.value(0).toString(), recordingRequest))
            return false;
        QJsonObject recorded;
        if (!readMeasurementEvent(measurementsQuery.value(0).toString(), "measurement-recording-imported", recorded))
            return false;
        measurements.append(assembleMeasurement(measurementsQuery, displayNames, profile, points,
                                                !recordingRequest.isEmpty(), recorded));
    }
    if (measurementsQuery.lastError().isValid())
        return fail(tr("Cannot finish reading measurements: %1").arg(measurementsQuery.lastError().text()));
    return true;
}

bool Workspace::prepareMeasurement(const QString& jobId, const QString& name, const QString& operatorName)
{
    clearError();
    if (!requireDraft(jobId))
        return false;
    if (name.trimmed().isEmpty() || operatorName.trimmed().isEmpty())
        return fail(tr("A measurement name and operator identification are required."));
    const auto id = newId();
    if (!transact([&]() { return insertPreparation(jobId, name, operatorName, id); }))
        return false;
    return reload();
}

void Workspace::setSourceSnapshotReader(const SourceSnapshotReader& reader)
{
    m_sourceSnapshotReader = reader;
}

void Workspace::setMeasurementDeletionGuard(const MeasurementDeletionGuard& guard)
{
    m_measurementDeletionGuard = guard;
}

bool Workspace::deleteMeasurement(const QString& measurementId)
{
    clearError();
    if (!m_ready || QUuid(measurementId).isNull())
        return fail(tr("Select an existing measurement in a ready workspace."));
    QVariantList measurements;
    if (!loadMeasurements(measurements, measurementId))
        return false;
    if (measurements.isEmpty())
        return fail(tr("The measurement no longer exists."));
    return deleteMeasurements(measurements);
}

bool Workspace::deleteJob(const QString& jobId)
{
    clearError();
    if (!m_ready || QUuid(jobId).isNull())
        return fail(tr("Select an existing job in a ready workspace."));
    QSqlQuery job(m_database);
    job.prepare("SELECT id FROM jobs WHERE id=? AND deleted_utc IS NULL");
    job.addBindValue(jobId);
    if (!job.exec() || !job.next())
        return fail(tr("The job no longer exists."));
    job.finish();
    QVariantList allMeasurements, measurements;
    if (!loadMeasurements(allMeasurements))
        return false;
    for (const auto& value : allMeasurements)
        if (value.toMap().value("jobId").toString() == jobId)
            measurements.append(value);
    return deleteMeasurements(measurements, jobId);
}

struct Workspace::DeletionPlan {
    QDir workspaceRoot;
    QStringList operationIds, roots, measurementIds;
    QHash<QString, QVariantMap> rootMeasurements;
    QHash<QString, QString> operationOwners;
    QStringList files, managedRoots;
    // Held until the deletion finished so no capture can reopen the archives.
    std::vector<std::unique_ptr<QLockFile>> locks;
    QString error;

    QString managedRecording(const QString& id) const { return workspaceRoot.filePath("worker/recordings/" + id); }
};

struct Workspace::StagedDeletion {
    QString suffix;
    QStringList staged, markers;
};

bool Workspace::collectCaptureRequests(const QVariantMap& measurement, const DeletionPlan& plan,
                                       QStringList& operations, QStringList& roots)
{
    const auto measurementId = measurement.value("id").toString();
    QSqlQuery captures(m_database);
    captures.prepare("SELECT payload FROM events WHERE job_id=? AND kind IN "
                     "('acoustic-check-requested','location-check-requested')");
    captures.addBindValue(measurement.value("jobId"));
    if (!captures.exec())
        return fail(tr("Cannot read the measurement's capture requests: %1").arg(captures.lastError().text()));
    while (captures.next()) {
        QJsonObject payload;
        if (!readObject(captures.value(0), payload))
            return fail(tr("An acoustic capture request is damaged."));
        if (payload.value("measurementId").toString() == measurementId) {
            const auto id = payload.value("request").toObject().value("measurementId").toString();
            if (QUuid(id).isNull())
                return fail(tr("An acoustic capture identifier is damaged."));
            operations.append(id);
            roots.append(plan.managedRecording(id));
        }
    }
    if (captures.lastError().isValid())
        return fail(tr("Cannot finish reading capture requests: %1").arg(captures.lastError().text()));
    captures.finish();
    return true;
}

bool Workspace::collectDeletionTargets(const QVariantList& measurements, DeletionPlan& plan)
{
    for (const auto& value : measurements) {
        const auto measurement = value.toMap();
        const auto measurementId = measurement.value("id").toString();
        plan.measurementIds.append(measurementId);
        const auto evidence = measurement.value("recordingEvidence").toMap();
        QStringList measurementOperations{measurementId}, measurementRoots;
        const auto evidenceDirectory = evidence.value("directory").toString();
        // Stored directories are absolute; a copied or moved database must never delete
        // raw data owned by another workspace, so foreign paths fall back to this workspace.
        if (!evidenceDirectory.isEmpty())
            measurementRoots.append(
                QDir::cleanPath(evidenceDirectory).startsWith(plan.workspaceRoot.absolutePath() + '/')
                    ? evidenceDirectory
                    : plan.managedRecording(measurementId));
        if (!collectCaptureRequests(measurement, plan, measurementOperations, measurementRoots))
            return false;
        if (!m_measurementDeletionGuard &&
            (measurement.value("state").toString() == "recording-requested" || measurementOperations.size() > 1))
            return fail(tr("Active or unconfirmed recordings cannot be deleted."));
        if (measurement.value("state").toString() == "recording-requested") {
            measurementRoots.append(plan.managedRecording(measurementId));
        }
        for (const auto& id : measurementOperations) {
            if (plan.operationOwners.contains(id) && plan.operationOwners.value(id) != measurementId)
                return fail(tr("Two measurements share a capture identifier. No files were deleted."));
            plan.operationOwners.insert(id, measurementId);
        }
        for (const auto& root : measurementRoots) {
            if (plan.rootMeasurements.contains(root) &&
                plan.rootMeasurements.value(root).value("id").toString() != measurementId)
                return fail(tr("Two measurements share an archive directory. No files were deleted."));
            plan.rootMeasurements.insert(root, measurement);
        }
        plan.operationIds.append(measurementOperations);
        plan.roots.append(measurementRoots);
    }
    return true;
}

bool Workspace::verifyFrozenEventAudio(const QVariantMap& measurement, const QString& measurementPointId,
                                       const QVector<storage::EventAudioEvidence>& eventAudio)
{
    QVariantMap frozenAudio;
    for (const auto& recorded : measurement.value("recordingEvidence").toMap().value("points").toList()) {
        const auto recordedPoint = recorded.toMap();
        if (recordedPoint.value("id").toString() == measurementPointId)
            frozenAudio = recordedPoint.value("eventAudio").toMap();
    }
    if (!frozenAudio.contains("clips"))
        return true;
    QHash<QString, QString> frozenDigests;
    for (const auto& clipValue : frozenAudio.value("clips").toList()) {
        const auto clip = clipValue.toMap();
        const auto id = clip.value("id").toString();
        const auto digest = clip.value("metadataSha256").toString();
        if (QUuid(id).isNull() || digest.size() != 64 || frozenDigests.contains(id))
            return fail(tr("The frozen event-audio inventory is damaged. No files were deleted."));
        frozenDigests.insert(id, digest);
    }
    if (frozenDigests.size() != eventAudio.size())
        return fail(tr("The event-audio inventory changed. No files were deleted."));
    for (const auto& event : eventAudio)
        if (frozenDigests.value(event.metadata.value("id").toString()) !=
            QString::fromLatin1(event.metadataDigest.toHex()))
            return fail(tr("Event metadata changed after verification. No files were deleted."));
    return true;
}

bool Workspace::collectPointArchiveFiles(const QDir& pointDirectory, QStringList& files)
{
    const auto entries =
        pointDirectory.entryInfoList({"????????????????????.ofmts", "source-start.ofmss", "source-closure.ofmsc",
                                      "field-check.ofmfc", "location-spectrum.ofmls"},
                                     QDir::Files | QDir::Hidden | QDir::System, QDir::Name);
    for (const auto& entry : entries) {
        const auto basename = entry.completeBaseName();
        if (entry.suffix() == "ofmts" && !std::all_of(basename.cbegin(), basename.cend(), [](const QChar character) {
                return character >= '0' && character <= '9';
            }))
            continue;
        if (entry.isSymLink() || !entry.isFile())
            return fail(tr("Refusing to delete a symbolic or non-file archive entry."));
        files.append(entry.absoluteFilePath());
    }
    return true;
}

bool Workspace::inspectDeletionPoint(const QVariantMap& measurement, const QVariantMap& preparedPoint,
                                     const QFileInfo& root, bool managed, DeletionPlan& plan)
{
    const QDir directory(root.absoluteFilePath());
    const auto measurementId = measurement.value("id").toString();
    const auto measurementPointId = preparedPoint.value("id").toString();
    if (QUuid(measurementPointId).isNull())
        return fail(tr("A measurement point identifier is damaged."));
    const QFileInfo point(directory.filePath(measurementPointId));
    if (point.isSymLink())
        return fail(tr("Refusing to delete a symbolic archive directory."));
    if (!point.exists())
        return true;
    if (!point.isDir())
        return fail(tr("The archive point is not a directory."));
    auto lock = std::make_unique<QLockFile>(QDir(point.absoluteFilePath()).filePath(".writer.lock"));
    lock->setStaleLockTime(0);
    if (!lock->tryLock())
        return fail(tr("The raw archive is in use. Stop its capture before deleting the measurement."));
    plan.locks.push_back(std::move(lock));
    const QDir pointDirectory(point.absoluteFilePath());
    if (!collectPointArchiveFiles(pointDirectory, plan.files))
        return false;
    const auto firstPath = pointDirectory.filePath("00000000000000000000.ofmts");
    if (QFileInfo::exists(firstPath)) {
        storage::TimeSeriesFormat identity;
        // Chunks are owned by either the capture identifier of their managed root or the measurement.
        const auto archiveMeasurementId = managed ? QUuid(root.fileName()) : QUuid(measurementId);
        if (!storage::TimeSeriesArchive::readChunkIdentity(firstPath, identity, plan.error) ||
            (identity.measurementId != archiveMeasurementId && identity.measurementId != QUuid(measurementId)) ||
            identity.measurementPointId != QUuid(measurementPointId))
            return fail(tr("The raw archive's identity cannot be verified. No files were deleted."));
    }
    storage::EventAudioIdentity identity;
    identity.measurementId = QUuid(measurementId);
    identity.measurementPointId = QUuid(measurementPointId);
    const auto sourceId = QUuid(preparedPoint.value("snapshot").toMap().value("sourceId").toString());
    if (!sourceId.isNull())
        identity.sourceId = sourceId;
    identity.profileDigest =
        storage::EventAudioArchive::profileDigest(QJsonObject::fromVariantMap(measurement.value("profile").toMap()));
    QVector<storage::EventAudioEvidence> eventAudio;
    if (!storage::EventAudioArchive::inspect(point.absoluteFilePath(), identity, eventAudio, plan.error,
                                             storage::EventAudioArchive::Verification::MetadataOnly))
        return fail(tr("Cannot verify event-audio ownership before deletion: %1").arg(plan.error));
    if (!verifyFrozenEventAudio(measurement, measurementPointId, eventAudio))
        return false;
    for (const auto& event : eventAudio) {
        plan.files.append(event.metadataPath);
        if (!event.audioPath.isEmpty())
            plan.files.append(event.audioPath);
    }
    return true;
}

bool Workspace::inspectDeletionManifest(const QDir& directory, const QString& measurementId, DeletionPlan& plan)
{
    const QFileInfo manifest(directory.filePath("measurement.json"));
    if (manifest.isSymLink())
        return fail(tr("Refusing to delete a symbolic recording manifest."));
    if (manifest.exists()) {
        QFile file(manifest.absoluteFilePath());
        if (!file.open(QIODevice::ReadOnly) || file.size() > 1024 * 1024)
            return fail(tr("Cannot read the recording manifest before deletion."));
        const auto document = QJsonDocument::fromJson(file.readAll());
        const auto id = document.object().value("request").toObject().value("measurementId").toString();
        if (!document.isObject() || plan.operationOwners.value(id) != measurementId)
            return fail(tr("The recording manifest belongs to another measurement. No files were deleted."));
        plan.files.append(manifest.absoluteFilePath());
    }
    return true;
}

bool Workspace::inspectDeletionRoots(DeletionPlan& plan)
{
    for (const auto& rootPath : plan.roots) {
        const auto measurement = plan.rootMeasurements.value(rootPath);
        const auto measurementId = measurement.value("id").toString();
        const QFileInfo root(rootPath);
        if (root.isSymLink() || !root.isAbsolute())
            return fail(tr("Refusing to delete raw archives through a symbolic or relative path."));
        if (!root.exists())
            continue;
        if (!root.isDir() || root.canonicalFilePath() != root.absoluteFilePath())
            return fail(tr("The recording directory changed. No files were deleted."));
        const QDir directory(root.absoluteFilePath());
        const bool managed = plan.operationIds.contains(root.fileName()) &&
                             root.absoluteFilePath() == plan.managedRecording(root.fileName());
        if (managed) {
            const QFileInfo marker(directory.filePath("measurement-deleted.ofmd"));
            if (marker.exists() || marker.isSymLink())
                return fail(tr(
                    "The recording already has a deletion marker. Restore its interrupted deletion before retrying."));
            plan.managedRoots.append(root.absoluteFilePath());
        }
        for (const auto& value : measurement.value("points").toList())
            if (!inspectDeletionPoint(measurement, value.toMap(), root, managed, plan))
                return false;
        if (!inspectDeletionManifest(directory, measurementId, plan))
            return false;
    }
    return true;
}

void Workspace::restoreStagedDeletion(const StagedDeletion& staged)
{
    QStringList failed;
    for (const auto& path : staged.markers)
        if (!QFile::remove(path))
            failed.append(path);
    for (const auto& path : staged.staged)
        if (!QFile::rename(path + staged.suffix, path))
            failed.append(path);
    if (!failed.isEmpty())
        fail(tr("Deletion failed and these raw files could not be restored: %1").arg(failed.join(", ")));
}

// Raw files are only renamed and marked here; they are removed after the database commit.
bool Workspace::stageDeletion(const DeletionPlan& plan, StagedDeletion& staged)
{
    for (const auto& path : plan.files) {
        if (!QFile::rename(path, path + staged.suffix)) {
            fail(tr("Cannot prepare raw file deletion: %1").arg(path));
            restoreStagedDeletion(staged);
            return false;
        }
        staged.staged.append(path);
    }
    for (const auto& root : plan.managedRoots) {
        const auto marker = QDir(root).filePath("measurement-deleted.ofmd");
        QSaveFile file(marker);
        file.setDirectWriteFallback(false);
        const auto bytes = QFileInfo(root).fileName().toUtf8() + '\n';
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
            fail(tr("Cannot mark the managed recording as deleted: %1").arg(file.errorString()));
            restoreStagedDeletion(staged);
            return false;
        }
        staged.markers.append(marker);
    }
    return true;
}

bool Workspace::verifyJobMeasurements(const QString& jobId, QStringList expected)
{
    QSqlQuery query(m_database);
    query.prepare("SELECT id FROM measurements WHERE job_id=? ORDER BY id");
    query.addBindValue(jobId);
    if (!query.exec())
        return fail(tr("Cannot verify the job's measurements: %1").arg(query.lastError().text()));
    QStringList current;
    while (query.next())
        current.append(query.value(0).toString());
    if (query.lastError().isValid())
        return fail(tr("Cannot finish verifying the job's measurements: %1").arg(query.lastError().text()));
    expected.sort();
    if (current != expected)
        return fail(tr("The job changed during deletion. Refresh before retrying."));
    return true;
}

bool Workspace::deleteJobRows(const QString& jobId, qsizetype measurementCount)
{
    QSqlQuery query(m_database);
    query.prepare("DELETE FROM points WHERE job_id=?");
    query.addBindValue(jobId);
    if (!query.exec())
        return fail(tr("Cannot delete the job's points: %1").arg(query.lastError().text()));
    // Keep the job identity for its retained journal, but remove it from planning.
    query.prepare("UPDATE jobs SET state='archived',deleted_utc=? WHERE id=? AND deleted_utc IS NULL");
    query.addBindValue(utcNow());
    query.addBindValue(jobId);
    if (!query.exec() || query.numRowsAffected() != 1)
        return fail(tr("Cannot delete the job: %1").arg(query.lastError().text()));
    return appendEvent(jobId, "job-deleted", {{"measurementCount", static_cast<qint64>(measurementCount)}});
}

// Runs inside the deletion transaction.
bool Workspace::deleteMeasurementRows(const QVariantList& measurements, const QString& deletedJobId, DeletionPlan& plan)
{
    if (!deletedJobId.isEmpty() && !verifyJobMeasurements(deletedJobId, plan.measurementIds))
        return false;
    if (!plan.operationIds.isEmpty() && m_measurementDeletionGuard &&
        !m_measurementDeletionGuard(plan.operationIds, plan.error))
        return fail(plan.error.isEmpty() ? tr("The capture state changed during deletion.") : plan.error);
    QSqlQuery query(m_database);
    for (const auto& value : measurements) {
        const auto measurement = value.toMap();
        const auto measurementId = measurement.value("id").toString();
        for (
            const auto& statement :
            {"DELETE FROM field_checks WHERE measurement_point_id IN (SELECT id FROM measurement_points WHERE measurement_id=?)",
             "DELETE FROM measurement_points WHERE measurement_id=?", "DELETE FROM measurements WHERE id=?"}) {
            query.prepare(statement);
            query.addBindValue(measurementId);
            if (!query.exec())
                return fail(tr("Cannot delete the measurement: %1").arg(query.lastError().text()));
        }
        if (!appendEvent(measurement.value("jobId").toString(), "measurement-deleted",
                         {{"measurementId", measurementId}}))
            return false;
    }
    // Hidden points live only as long as a measurement still references them.
    if (!query.exec("DELETE FROM points WHERE deleted_utc IS NOT NULL AND NOT EXISTS "
                    "(SELECT 1 FROM measurement_points m WHERE m.job_point_id=points.id)"))
        return fail(tr("Cannot remove hidden measurement points: %1").arg(query.lastError().text()));
    return deletedJobId.isEmpty() || deleteJobRows(deletedJobId, measurements.size());
}

bool Workspace::deleteMeasurements(const QVariantList& measurements, const QString& deletedJobId)
{
    DeletionPlan plan;
    plan.workspaceRoot = QDir(QFileInfo(m_databasePath).canonicalPath());
    if (!collectDeletionTargets(measurements, plan))
        return false;
    plan.operationIds.removeDuplicates();
    if (!plan.operationIds.isEmpty() && m_measurementDeletionGuard &&
        !m_measurementDeletionGuard(plan.operationIds, plan.error))
        return fail(plan.error.isEmpty() ? tr("The capture state could not be verified before deletion.") : plan.error);
    plan.roots.removeDuplicates();
    if (!inspectDeletionRoots(plan))
        return false;
    plan.files.removeDuplicates();
    StagedDeletion staged;
    staged.suffix = ".deleting-" + newId();
    if (!stageDeletion(plan, staged))
        return false;
    if (!transact([&]() { return deleteMeasurementRows(measurements, deletedJobId, plan); })) {
        restoreStagedDeletion(staged);
        return false;
    }
    QStringList remaining;
    for (const auto& path : staged.staged)
        if (!QFile::remove(path + staged.suffix))
            remaining.append(path + staged.suffix);
    if (!reload())
        return false;
    if (!remaining.isEmpty())
        return fail((deletedJobId.isEmpty()
                         ? tr("The measurement was removed, but raw file cleanup failed: %1")
                         : tr("The job and its measurements were removed, but raw file cleanup failed: %1"))
                        .arg(remaining.join(", ")));
    return true;
}

bool Workspace::renameMeasurement(const QString& measurementId, const QString& displayName)
{
    clearError();
    if (!m_ready)
        return fail(tr("The workspace is not ready."));
    const auto name = displayName.trimmed();
    if (name.isEmpty() || name.size() > 200)
        return fail(tr("Enter a measurement name containing 1-200 characters."));
    if (!transact([&]() {
            QSqlQuery query(m_database);
            query.prepare("SELECT job_id FROM measurements WHERE id=?");
            query.addBindValue(measurementId);
            if (!query.exec() || !query.next())
                return fail(tr("Select an existing measurement to rename."));
            const auto jobId = query.value(0).toString();
            query.finish();
            return appendEvent(jobId, "measurement-display-name",
                               {{"measurementId", measurementId}, {"displayName", name}});
        }))
        return false;
    return reload();
}

QVariantMap Workspace::recordingScaleSuggestion(const QString& measurementPointId)
{
    clearError();
    if (!m_ready) {
        fail(tr("The workspace is not ready."));
        return {};
    }
    QSqlQuery query(m_database);
    query.prepare("SELECT snapshot FROM measurement_points WHERE id=?");
    query.addBindValue(measurementPointId);
    QJsonObject snapshot;
    if (!query.exec() || !query.next() || !readObject(query.value(0), snapshot)) {
        fail(tr("Cannot read the prepared measurement chain."));
        return {};
    }
    const auto chain = snapshot.value("chain").toObject();
    const auto scale = preparedPressureScale(chain);
    if (!std::isfinite(scale) || scale <= 0) {
        fail(tr("The prepared source has no finite calibration gain."));
        return {};
    }
    const QString provenance = chain.value("acousticCalibration").toObject().value("pascalsPerFullScale").isDouble()
                                   ? QStringLiteral("captured-calibration")
                                   : QStringLiteral("source-gain");
    return {{"pascalsPerFullScale", scale},
            {"provenance", provenance},
            {"gainDb", math::Calibration::gainDbFromPressureScale(scale)}};
}

QJsonObject Workspace::locationSnapshot(QJsonObject location, const QString& pointName)
{
    if (location.isEmpty() || location.value("enabled") == QJsonValue(false)) {
        location["enabled"] = false;
        location["bands"] = QJsonArray{};
        if (location.value("measurementLocation") != QJsonValue(pointName)) {
            location["measurementLocation"] = pointName;
            location["referenceLocation"] = pointName;
            location["method"] = "direct";
            location["evidence"] = "";
            location.remove("captures");
        }
    }
    return location;
}

void Workspace::followSource(QJsonObject& chain, const QJsonObject& source, const QString& pointName)
{
    const auto previous = chain.value("sourceSnapshot").toObject();
    if (source.value("gain") != previous.value("gain"))
        chain.remove("acousticCalibration");
    chain["sourceSnapshot"] = source;
    if (source.contains("locationCorrection"))
        chain["audienceLocation"] = locationSnapshot(source.value("locationCorrection").toObject(), pointName);
    else if (previous.contains("locationCorrection"))
        chain["audienceLocation"] = locationSnapshot({}, pointName);
}

namespace
{

QString readJobProfile(QSqlDatabase& database, const QString& jobId, QVariant& profile, QJsonObject& selectedProfile)
{
    QSqlQuery job(database);
    job.prepare("SELECT profile FROM jobs WHERE id=?");
    job.addBindValue(jobId);
    if (!job.exec() || !job.next())
        return Workspace::tr("Cannot snapshot the job profile: %1").arg(job.lastError().text());
    profile = job.value(0);
    if (!readObject(profile, selectedProfile))
        return Workspace::tr("The job measurement profile is damaged.");
    return {};
}

// A point keeps the source it was configured with. A source that no longer exists is
// never replaced silently; the operator chooses a new input for the point.
QString resolvePointSource(const Workspace::SourceSnapshotReader& reader, const QSqlQuery& points, QJsonObject& current)
{
    QString error;
    if (reader(points.value(2).toString(), current, error))
        return {};
    return Workspace::tr("The input of the point “%1” is no longer available. "
                         "Choose an input for it in the setup before preparing the measurement.")
        .arg(points.value(1).toString());
}

QString storePointChain(QSqlDatabase& database, const QString& jobId, const QVariant& pointId, const QJsonObject& chain)
{
    QSqlQuery update(database);
    update.prepare("UPDATE points SET chain=? WHERE id=? AND job_id=?");
    update.addBindValue(json(chain));
    update.addBindValue(pointId);
    update.addBindValue(jobId);
    if (!update.exec() || update.numRowsAffected() != 1)
        return Workspace::tr("Cannot refresh the job source settings: %1").arg(update.lastError().text());
    return {};
}

QString insertPreparedMeasurement(QSqlDatabase& database, const QString& jobId, const QString& name,
                                  const QString& operatorName, const QString& id, const QVariant& profile,
                                  const QVariantList& snapshots)
{
    QSqlQuery insert(database);
    insert.prepare("INSERT INTO measurements(id,job_id,name,operator,created_utc,profile,state) "
                   "VALUES(?,?,?,?,?,?,'preparing')");
    insert.addBindValue(id);
    insert.addBindValue(jobId);
    insert.addBindValue(name.trimmed());
    insert.addBindValue(operatorName.trimmed());
    insert.addBindValue(utcNow());
    insert.addBindValue(profile);
    if (!insert.exec())
        return Workspace::tr("Cannot prepare measurement: %1").arg(insert.lastError().text());
    for (const auto& entry : snapshots) {
        const auto snapshot = entry.toMap();
        insert.prepare("INSERT INTO measurement_points(id,measurement_id,job_point_id,snapshot) VALUES(?,?,?,?)");
        insert.addBindValue(newId());
        insert.addBindValue(id);
        insert.addBindValue(snapshot.value("jobPointId"));
        insert.addBindValue(json(QJsonObject::fromVariantMap(snapshot)));
        if (!insert.exec())
            return Workspace::tr("Cannot save measurement chain: %1").arg(insert.lastError().text());
    }
    return {};
}

} // namespace

bool Workspace::insertPreparation(const QString& jobId, const QString& name, const QString& operatorName,
                                  const QString& id)
{
    if (!requireDraft(jobId))
        return false;
    QVariant profile;
    QJsonObject selectedProfile;
    if (const auto error = readJobProfile(m_database, jobId, profile, selectedProfile); !error.isEmpty())
        return fail(error);

    QSqlQuery points(m_database);
    points.prepare(
        "SELECT id,name,source_id,chain FROM points WHERE job_id=? AND deleted_utc IS NULL ORDER BY created_utc,id");
    points.addBindValue(jobId);
    if (!points.exec())
        return fail(tr("Cannot snapshot measurement points: %1").arg(points.lastError().text()));
    QVariantList snapshots;
    while (points.next()) {
        QJsonObject chain;
        if (!readObject(points.value(3), chain))
            return fail(tr("Cannot snapshot a damaged measurement chain."));
        if (m_sourceSnapshotReader) {
            QJsonObject current;
            const auto previous = chain.value("sourceSnapshot").toObject();
            if (const auto error = resolvePointSource(m_sourceSnapshotReader, points, current); !error.isEmpty())
                return fail(error);
            if (current != previous) {
                followSource(chain, current, points.value(1).toString());
                if (const auto error = storePointChain(m_database, jobId, points.value(0), chain); !error.isEmpty())
                    return fail(error);
            }
        }
        if (selectedProfile.value("kind") == "audience") {
            const auto problem = assessment::validateAudienceLocation(chain.value("audienceLocation").toObject());
            if (!problem.isEmpty())
                return fail(problem);
        }
        snapshots.append(QVariantMap{{"jobPointId", points.value(0)},
                                     {"name", points.value(1)},
                                     {"sourceId", points.value(2)},
                                     {"chain", chain.toVariantMap()}});
    }
    if (points.lastError().isValid())
        return fail(tr("Cannot finish reading measurement points: %1").arg(points.lastError().text()));
    if (snapshots.isEmpty())
        return fail(tr("Add at least one measurement point before preparing a measurement."));
    if (const auto error = insertPreparedMeasurement(m_database, jobId, name, operatorName, id, profile, snapshots);
        !error.isEmpty())
        return fail(error);
    return appendEvent(jobId, "measurement-prepared", {{"measurementId", id}, {"operator", operatorName.trimmed()}});
}

bool Workspace::cancelPreparation(const QString& measurementId, const QString& reason)
{
    clearError();
    if (!m_ready)
        return fail(tr("The workspace is not ready."));
    if (!transact([&]() {
            if (!requireUnrecordedPreparation(measurementId))
                return false;
            QSqlQuery query(m_database);
            query.prepare("SELECT job_id,state FROM measurements WHERE id=?");
            query.addBindValue(measurementId);
            if (!query.exec())
                return fail(tr("Cannot read measurement preparation: %1").arg(query.lastError().text()));
            if (!query.next() || query.value(1).toString() != "preparing")
                return fail(tr("Only an existing measurement preparation can be cancelled."));
            const auto jobId = query.value(0).toString();
            query.finish();
            query.prepare("UPDATE measurements SET state='cancelled' WHERE id=? AND state='preparing'");
            query.addBindValue(measurementId);
            if (!query.exec() || query.numRowsAffected() != 1)
                return fail(tr("Cannot cancel measurement preparation: %1").arg(query.lastError().text()));
            return appendEvent(jobId, "measurement-preparation-cancelled",
                               {{"measurementId", measurementId}, {"reason", reason.trimmed()}});
        }))
        return false;
    return reload();
}

} // namespace workspace
