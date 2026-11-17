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

bool readObject(const QVariant &value, QJsonObject &object)
{
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(value.toString().toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
        return false;
    object = document.object();
    return true;
}

bool finiteNumber(const QVariantMap &values, const QString &key, double &number)
{
    const auto value = values.value(key);
    if (value.metaType().id() == QMetaType::Bool || value.metaType().id() == QMetaType::QString)
        return false;
    bool ok = false;
    number = value.toDouble(&ok);
    return ok && std::isfinite(number);
}

} // namespace

namespace {

QVariantMap measurementRange(const QJsonObject &profile, const QJsonObject &chain)
{
    const auto calibration = chain.value("acousticCalibration").toObject();
    const auto gain = chain.value("sourceSnapshot").toObject().value("gain");
    const double scale = calibration.value("pascalsPerFullScale").isDouble() ?
        calibration.value("pascalsPerFullScale").toDouble() :
        gain.isDouble() ? math::Calibration::pressureScaleFromGainDb(gain.toDouble()) : 0.0;
    return Assessment::measurementRange(profile, chain.value("audienceLocation").toObject(), scale).toVariantMap();
}

} // namespace

bool Workspace::loadSessions(QVariantList &sessions, const QString &sessionId)
{
    QMap<QString, QString> displayNames;
    QSqlQuery names(m_database);
    if (!names.exec("SELECT payload FROM events WHERE kind='session-display-name' ORDER BY sequence"))
        return fail(tr("Cannot read measurement display names: %1").arg(names.lastError().text()));
    while (names.next()) {
        QJsonObject payload;
        if (!readObject(names.value(0), payload) || payload.value("sessionId").toString().isEmpty() ||
            payload.value("displayName").toString().trimmed().isEmpty())
            return fail(tr("The measurement display-name journal is damaged."));
        displayNames.insert(payload.value("sessionId").toString(), payload.value("displayName").toString());
    }
    if (names.lastError().isValid())
        return fail(tr("Cannot finish reading measurement display names: %1").arg(names.lastError().text()));
    QSqlQuery sessionsQuery(m_database);
    sessionsQuery.prepare("SELECT id,job_id,name,operator,created_utc,profile,state FROM sessions " +
                          (sessionId.isEmpty() ? QString() : QString("WHERE id=? ")) +
                          "ORDER BY created_utc,rowid");
    if (!sessionId.isEmpty())
        sessionsQuery.addBindValue(sessionId);
    if (!sessionsQuery.exec())
        return fail(tr("Cannot read measurement sessions: %1").arg(sessionsQuery.lastError().text()));
    // Validate the check table even when there are no sessions yet.
    QSqlQuery schemaQuery(m_database);
    for (const auto &statement : {
             "SELECT id,session_id,point_id,snapshot FROM session_points LIMIT 0",
             "SELECT id,session_point_id,recorded_utc,observation,supersedes_id,reason FROM field_checks LIMIT 0"}) {
        if (!schemaQuery.exec(statement))
            return fail(tr("The session schema is damaged: %1").arg(schemaQuery.lastError().text()));
        schemaQuery.finish();
    }
    while (sessionsQuery.next()) {
        QJsonObject profile;
        if (!readObject(sessionsQuery.value(5), profile))
            return fail(tr("The session rule profile is damaged."));
        QVariantList points;
        QSqlQuery pointsQuery(m_database);
        pointsQuery.prepare("SELECT id,point_id,snapshot FROM session_points WHERE session_id=? ORDER BY id");
        pointsQuery.addBindValue(sessionsQuery.value(0));
        if (!pointsQuery.exec())
            return fail(tr("Cannot read session measurement chains: %1").arg(pointsQuery.lastError().text()));
        while (pointsQuery.next()) {
            QJsonObject snapshot;
            if (!readObject(pointsQuery.value(2), snapshot))
                return fail(tr("A session measurement-chain snapshot is damaged."));
            QVariantList checks;
            QSqlQuery checksQuery(m_database);
            checksQuery.prepare("SELECT id,recorded_utc,observation,supersedes_id,reason "
                                "FROM field_checks WHERE session_point_id=? ORDER BY rowid");
            checksQuery.addBindValue(pointsQuery.value(0));
            if (!checksQuery.exec())
                return fail(tr("Cannot read session field checks: %1").arg(checksQuery.lastError().text()));
            const auto outdated = snapshot.value("outdatedCheckIds").toArray();
            while (checksQuery.next()) {
                QJsonObject observation;
                if (!readObject(checksQuery.value(2), observation))
                    return fail(tr("A session field-check observation is damaged."));
                checks.append(QVariantMap{{"id", checksQuery.value(0)}, {"recordedUtc", checksQuery.value(1)},
                                           {"observation", observation.toVariantMap()},
                                           {"supersedesId", checksQuery.value(3)}, {"reason", checksQuery.value(4)},
                                           {"outdated", outdated.contains(checksQuery.value(0).toString())}});
            }
            if (checksQuery.lastError().isValid())
                return fail(tr("Cannot finish reading field checks: %1").arg(checksQuery.lastError().text()));
            bool pre = false, post = false;
            for (const auto &check : checks) {
                if (check.toMap().value("outdated").toBool())
                    continue;
                const auto phase = check.toMap().value("observation").toMap().value("phase").toString();
                pre |= phase == "pre";
                post |= phase == "post";
            }
            points.append(QVariantMap{{"id", pointsQuery.value(0)}, {"pointId", pointsQuery.value(1)},
                                      {"snapshot", snapshot.toVariantMap()}, {"checks", checks},
                                      {"preCheckStatus", pre ? "unassessed" : "missing"},
                                      {"postCheckStatus", post ? "unassessed" : "missing"},
                                      {"measurementRange", measurementRange(profile, snapshot.value("chain").toObject())}});
        }
        if (pointsQuery.lastError().isValid())
            return fail(tr("Cannot finish reading session points: %1").arg(pointsQuery.lastError().text()));
        QJsonObject recordingRequest;
        if (!readRecordingRequest(sessionsQuery.value(0).toString(), recordingRequest))
            return false;
        const bool requested = !recordingRequest.isEmpty();
        QJsonObject recorded;
        if (!readSessionEvent(sessionsQuery.value(0).toString(), "session-recording-imported", recorded))
            return false;
        sessions.append(QVariantMap{{"id", sessionsQuery.value(0)}, {"jobId", sessionsQuery.value(1)},
                                    {"name", sessionsQuery.value(2)}, {"operatorName", sessionsQuery.value(3)},
                                    {"displayName", displayNames.value(sessionsQuery.value(0).toString(),
                                                                      sessionsQuery.value(2).toString())},
                                    {"createdUtc", sessionsQuery.value(4)}, {"profile", profile.toVariantMap()},
                                    {"state", !recorded.isEmpty() ? QVariant("recorded") :
                                        requested ? QVariant("recording-requested") : sessionsQuery.value(6)}, {"points", points},
                                    {"recordingEvidence", recorded.toVariantMap()},
                                    {"profileAssessment", (recorded.contains("profileAssessment") ?
                                        recorded.value("profileAssessment").toObject() :
                                        Assessment::evaluate(profile, recorded.value("points").toArray())).toVariantMap()},
                                    {"evidenceStatus", "unvalidated"}, {"recording", false}});
    }
    if (sessionsQuery.lastError().isValid())
        return fail(tr("Cannot finish reading sessions: %1").arg(sessionsQuery.lastError().text()));
    return true;
}

bool Workspace::prepareSession(const QString &jobId, const QString &name, const QString &operatorName)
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

void Workspace::setSourceSnapshotReader(const SourceSnapshotReader &reader)
{
    m_sourceSnapshotReader = reader;
}

void Workspace::setSourceRebindResolver(const SourceRebindResolver &resolver)
{
    m_sourceRebindResolver = resolver;
}

void Workspace::setSessionDeletionGuard(const SessionDeletionGuard &guard)
{
    m_sessionDeletionGuard = guard;
}

bool Workspace::deleteSession(const QString &sessionId)
{
    clearError();
    if (!m_ready || QUuid(sessionId).isNull())
        return fail(tr("Select an existing measurement in a ready workspace."));
    QVariantList sessions;
    if (!loadSessions(sessions, sessionId))
        return false;
    if (sessions.isEmpty())
        return fail(tr("The measurement no longer exists."));
    return deleteSessions(sessions);
}

bool Workspace::deleteJob(const QString &jobId)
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
    QVariantList allSessions, sessions;
    if (!loadSessions(allSessions))
        return false;
    for (const auto &value : allSessions)
        if (value.toMap().value("jobId").toString() == jobId)
            sessions.append(value);
    return deleteSessions(sessions, jobId);
}

bool Workspace::deleteSessions(const QVariantList &sessions, const QString &deletedJobId)
{
    QStringList operationIds, roots, sessionIds;
    QHash<QString, QVariantMap> rootSessions;
    QHash<QString, QString> operationOwners;
    const QDir workspaceRoot(QFileInfo(m_databasePath).canonicalPath());
    const auto managedRecording = [&](const QString &id) {
        return workspaceRoot.filePath("worker/recordings/" + id);
    };
    for (const auto &value : sessions) {
        const auto session = value.toMap();
        const auto sessionId = session.value("id").toString();
        sessionIds.append(sessionId);
        const auto evidence = session.value("recordingEvidence").toMap();
        QStringList sessionOperations{sessionId}, sessionRoots;
        const auto evidenceDirectory = evidence.value("directory").toString();
        // Stored directories are absolute; a copied or moved database must never delete
        // raw data owned by another workspace, so foreign paths fall back to this workspace.
        if (!evidenceDirectory.isEmpty())
            sessionRoots.append(QDir::cleanPath(evidenceDirectory).startsWith(workspaceRoot.absolutePath() + '/') ?
                evidenceDirectory : managedRecording(sessionId));
        QSqlQuery captures(m_database);
        captures.prepare("SELECT payload FROM events WHERE job_id=? AND kind IN "
                         "('acoustic-check-requested','location-check-requested')");
        captures.addBindValue(session.value("jobId"));
        if (!captures.exec())
            return fail(tr("Cannot read the measurement's capture requests: %1").arg(captures.lastError().text()));
        while (captures.next()) {
            QJsonObject payload;
            if (!readObject(captures.value(0), payload))
                return fail(tr("An acoustic capture request is damaged."));
            if (payload.value("sessionId").toString() == sessionId) {
                const auto id = payload.value("request").toObject().value("sessionId").toString();
                if (QUuid(id).isNull())
                    return fail(tr("An acoustic capture identifier is damaged."));
                sessionOperations.append(id);
                sessionRoots.append(managedRecording(id));
            }
        }
        if (captures.lastError().isValid())
            return fail(tr("Cannot finish reading capture requests: %1").arg(captures.lastError().text()));
        captures.finish();
        if (!m_sessionDeletionGuard &&
            (session.value("state").toString() == "recording-requested" || sessionOperations.size() > 1))
            return fail(tr("Active or unconfirmed recordings cannot be deleted."));
        if (session.value("state").toString() == "recording-requested") {
            sessionRoots.append(managedRecording(sessionId));
        }
        for (const auto &id : sessionOperations) {
            if (operationOwners.contains(id) && operationOwners.value(id) != sessionId)
                return fail(tr("Two measurements share a capture identifier. No files were deleted."));
            operationOwners.insert(id, sessionId);
        }
        for (const auto &root : sessionRoots) {
            if (rootSessions.contains(root) && rootSessions.value(root).value("id").toString() != sessionId)
                return fail(tr("Two measurements share an archive directory. No files were deleted."));
            rootSessions.insert(root, session);
        }
        operationIds.append(sessionOperations);
        roots.append(sessionRoots);
    }
    operationIds.removeDuplicates();
    QString error;
    if (!operationIds.isEmpty() && m_sessionDeletionGuard && !m_sessionDeletionGuard(operationIds, error))
        return fail(error.isEmpty() ? tr("The capture state could not be verified before deletion.") : error);
    roots.removeDuplicates();
    QStringList files;
    QStringList managedRoots;
    std::vector<std::unique_ptr<QLockFile>> locks;
    for (const auto &rootPath : roots) {
        const auto session = rootSessions.value(rootPath);
        const auto sessionId = session.value("id").toString();
        const QFileInfo root(rootPath);
        if (root.isSymLink() || !root.isAbsolute())
            return fail(tr("Refusing to delete raw archives through a symbolic or relative path."));
        if (!root.exists())
            continue;
        if (!root.isDir() || root.canonicalFilePath() != root.absoluteFilePath())
            return fail(tr("The recording directory changed. No files were deleted."));
        const QDir directory(root.absoluteFilePath());
        const bool managed = operationIds.contains(root.fileName()) &&
            root.absoluteFilePath() == managedRecording(root.fileName());
        if (managed) {
            const QFileInfo marker(directory.filePath("session-deleted.ofmd"));
            if (marker.exists() || marker.isSymLink())
                return fail(tr("The recording already has a deletion marker. Restore its interrupted deletion before retrying."));
            managedRoots.append(root.absoluteFilePath());
        }
        for (const auto &value : session.value("points").toList()) {
            const auto preparedPoint = value.toMap();
            const auto pointId = preparedPoint.value("id").toString();
            if (QUuid(pointId).isNull())
                return fail(tr("A measurement point identifier is damaged."));
            const QFileInfo point(directory.filePath(pointId));
            if (point.isSymLink())
                return fail(tr("Refusing to delete a symbolic archive directory."));
            if (!point.exists())
                continue;
            if (!point.isDir())
                return fail(tr("The archive point is not a directory."));
            auto lock = std::make_unique<QLockFile>(QDir(point.absoluteFilePath()).filePath(".writer.lock"));
            lock->setStaleLockTime(0);
            if (!lock->tryLock())
                return fail(tr("The raw archive is in use. Stop its capture before deleting the measurement."));
            locks.push_back(std::move(lock));
            const QDir pointDirectory(point.absoluteFilePath());
            const auto entries = pointDirectory.entryInfoList(
                {"????????????????????.ofmts", "source-start.ofmss", "source-closure.ofmsc", "field-check.ofmfc"},
                QDir::Files | QDir::Hidden | QDir::System, QDir::Name);
            for (const auto &entry : entries) {
                const auto basename = entry.completeBaseName();
                if (entry.suffix() == "ofmts" &&
                    !std::all_of(basename.cbegin(), basename.cend(),
                                 [](const QChar character) { return character >= '0' && character <= '9'; }))
                    continue;
                if (entry.isSymLink() || !entry.isFile())
                    return fail(tr("Refusing to delete a symbolic or non-file archive entry."));
                files.append(entry.absoluteFilePath());
            }
            const auto firstPath = pointDirectory.filePath("00000000000000000000.ofmts");
            if (QFileInfo::exists(firstPath)) {
                TimeSeriesFormat identity;
                // Chunks are owned by either the capture identifier of their managed root or the measurement.
                const auto archiveSessionId = managed ? QUuid(root.fileName()) : QUuid(sessionId);
                if (!TimeSeriesArchive::readChunkIdentity(firstPath, identity, error) ||
                    (identity.sessionId != archiveSessionId && identity.sessionId != QUuid(sessionId)) ||
                    identity.sessionPointId != QUuid(pointId))
                    return fail(tr("The raw archive's identity cannot be verified. No files were deleted."));
            }
            EventAudioIdentity identity;
            identity.sessionId = QUuid(sessionId);
            identity.pointId = QUuid(pointId);
            const auto sourceId = QUuid(preparedPoint.value("snapshot").toMap().value("sourceId").toString());
            if (!sourceId.isNull())
                identity.sourceId = sourceId;
            identity.profileDigest = EventAudioArchive::profileDigest(
                QJsonObject::fromVariantMap(session.value("profile").toMap()));
            QVector<EventAudioEvidence> eventAudio;
            if (!EventAudioArchive::inspect(point.absoluteFilePath(), identity, eventAudio, error,
                                            EventAudioArchive::Verification::MetadataOnly))
                return fail(tr("Cannot verify event-audio ownership before deletion: %1").arg(error));
            QVariantMap frozenAudio;
            for (const auto &recorded : session.value("recordingEvidence").toMap().value("points").toList()) {
                const auto recordedPoint = recorded.toMap();
                if (recordedPoint.value("id").toString() == pointId)
                    frozenAudio = recordedPoint.value("eventAudio").toMap();
            }
            if (frozenAudio.contains("clips")) {
                QHash<QString, QString> frozenDigests;
                for (const auto &clipValue : frozenAudio.value("clips").toList()) {
                    const auto clip = clipValue.toMap();
                    const auto id = clip.value("id").toString();
                    const auto digest = clip.value("metadataSha256").toString();
                    if (QUuid(id).isNull() || digest.size() != 64 || frozenDigests.contains(id))
                        return fail(tr("The frozen event-audio inventory is damaged. No files were deleted."));
                    frozenDigests.insert(id, digest);
                }
                if (frozenDigests.size() != eventAudio.size())
                    return fail(tr("The event-audio inventory changed. No files were deleted."));
                for (const auto &event : eventAudio)
                    if (frozenDigests.value(event.metadata.value("id").toString()) !=
                        QString::fromLatin1(event.metadataDigest.toHex()))
                        return fail(tr("Event metadata changed after verification. No files were deleted."));
            }
            for (const auto &event : eventAudio) {
                files.append(event.metadataPath);
                if (!event.audioPath.isEmpty())
                    files.append(event.audioPath);
            }
        }
        const QFileInfo manifest(directory.filePath("session.json"));
        if (manifest.isSymLink())
            return fail(tr("Refusing to delete a symbolic recording manifest."));
        if (manifest.exists()) {
            QFile file(manifest.absoluteFilePath());
            if (!file.open(QIODevice::ReadOnly) || file.size() > 1024 * 1024)
                return fail(tr("Cannot read the recording manifest before deletion."));
            const auto document = QJsonDocument::fromJson(file.readAll());
            const auto id = document.object().value("request").toObject().value("sessionId").toString();
            if (!document.isObject() || operationOwners.value(id) != sessionId)
                return fail(tr("The recording manifest belongs to another measurement. No files were deleted."));
            files.append(manifest.absoluteFilePath());
        }
    }
    files.removeDuplicates();
    const auto suffix = ".deleting-" + newId();
    QStringList staged;
    QStringList markers;
    const auto restore = [&]() {
        QStringList failed;
        for (const auto &path : markers)
            if (!QFile::remove(path))
                failed.append(path);
        for (const auto &path : staged)
            if (!QFile::rename(path + suffix, path))
                failed.append(path);
        if (!failed.isEmpty())
            fail(tr("Deletion failed and these raw files could not be restored: %1").arg(failed.join(", ")));
    };
    for (const auto &path : files) {
        if (!QFile::rename(path, path + suffix)) {
            fail(tr("Cannot prepare raw file deletion: %1").arg(path));
            restore();
            return false;
        }
        staged.append(path);
    }
    for (const auto &root : managedRoots) {
        const auto marker = QDir(root).filePath("session-deleted.ofmd");
        QSaveFile file(marker);
        file.setDirectWriteFallback(false);
        const auto bytes = QFileInfo(root).fileName().toUtf8() + '\n';
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
            fail(tr("Cannot mark the managed recording as deleted: %1").arg(file.errorString()));
            restore();
            return false;
        }
        markers.append(marker);
    }
    if (!transact([&]() {
        QSqlQuery query(m_database);
        if (!deletedJobId.isEmpty()) {
            query.prepare("SELECT id FROM sessions WHERE job_id=? ORDER BY id");
            query.addBindValue(deletedJobId);
            if (!query.exec())
                return fail(tr("Cannot verify the job's measurements: %1").arg(query.lastError().text()));
            QStringList current;
            while (query.next())
                current.append(query.value(0).toString());
            if (query.lastError().isValid())
                return fail(tr("Cannot finish verifying the job's measurements: %1").arg(query.lastError().text()));
            auto expected = sessionIds;
            expected.sort();
            if (current != expected)
                return fail(tr("The job changed during deletion. Refresh before retrying."));
            query.finish();
        }
        if (!operationIds.isEmpty() && m_sessionDeletionGuard && !m_sessionDeletionGuard(operationIds, error))
            return fail(error.isEmpty() ? tr("The capture state changed during deletion.") : error);
        for (const auto &value : sessions) {
            const auto session = value.toMap();
            const auto sessionId = session.value("id").toString();
            for (const auto &statement : {
                 "DELETE FROM field_checks WHERE session_point_id IN (SELECT id FROM session_points WHERE session_id=?)",
                 "DELETE FROM session_points WHERE session_id=?",
                 "DELETE FROM sessions WHERE id=?"}) {
                query.prepare(statement);
                query.addBindValue(sessionId);
                if (!query.exec())
                    return fail(tr("Cannot delete the measurement: %1").arg(query.lastError().text()));
            }
            if (!appendEvent(session.value("jobId").toString(), "session-deleted", {{"sessionId", sessionId}}))
                return false;
        }
        if (!deletedJobId.isEmpty()) {
            query.prepare("DELETE FROM points WHERE job_id=?");
            query.addBindValue(deletedJobId);
            if (!query.exec())
                return fail(tr("Cannot delete the job's points: %1").arg(query.lastError().text()));
            // Keep the job identity for its retained journal, but remove it from planning.
            query.prepare("UPDATE jobs SET state='archived',deleted_utc=? WHERE id=? AND deleted_utc IS NULL");
            query.addBindValue(utcNow());
            query.addBindValue(deletedJobId);
            if (!query.exec() || query.numRowsAffected() != 1)
                return fail(tr("Cannot delete the job: %1").arg(query.lastError().text()));
            if (!appendEvent(deletedJobId, "job-deleted", {{"measurementCount", static_cast<qint64>(sessions.size())}}))
                return false;
        }
        return true;
    })) {
        restore();
        return false;
    }
    QStringList remaining;
    for (const auto &path : staged)
        if (!QFile::remove(path + suffix))
            remaining.append(path + suffix);
    if (!reload())
        return false;
    if (!remaining.isEmpty())
        return fail((deletedJobId.isEmpty() ?
            tr("The measurement was removed, but raw file cleanup failed: %1") :
            tr("The job and its measurements were removed, but raw file cleanup failed: %1")).arg(remaining.join(", ")));
    return true;
}

bool Workspace::renameSession(const QString &sessionId, const QString &displayName)
{
    clearError();
    if (!m_ready)
        return fail(tr("The workspace is not ready."));
    const auto name = displayName.trimmed();
    if (name.isEmpty() || name.size() > 200)
        return fail(tr("Enter a measurement name containing 1-200 characters."));
    if (!transact([&]() {
        QSqlQuery query(m_database);
        query.prepare("SELECT job_id FROM sessions WHERE id=?");
        query.addBindValue(sessionId);
        if (!query.exec() || !query.next())
            return fail(tr("Select an existing measurement to rename."));
        const auto jobId = query.value(0).toString();
        query.finish();
        return appendEvent(jobId, "session-display-name",
                           {{"sessionId", sessionId}, {"displayName", name}});
    }))
        return false;
    return reload();
}

QVariantMap Workspace::recordingScaleSuggestion(const QString &sessionPointId)
{
    clearError();
    if (!m_ready) {
        fail(tr("The workspace is not ready."));
        return {};
    }
    QSqlQuery query(m_database);
    query.prepare("SELECT snapshot FROM session_points WHERE id=?");
    query.addBindValue(sessionPointId);
    QJsonObject snapshot;
    if (!query.exec() || !query.next() || !readObject(query.value(0), snapshot)) {
        fail(tr("Cannot read the prepared measurement chain."));
        return {};
    }
    const auto chain = snapshot.value("chain").toObject();
    const auto calibration = chain.value("acousticCalibration").toObject();
    const auto source = chain.value("sourceSnapshot").toObject();
    double scale = 0;
    QString provenance;
    if (calibration.value("pascalsPerFullScale").isDouble()) {
        scale = calibration.value("pascalsPerFullScale").toDouble();
        provenance = "captured-calibration";
    } else if (source.value("gain").isDouble() && std::isfinite(source.value("gain").toDouble())) {
        scale = math::Calibration::pressureScaleFromGainDb(source.value("gain").toDouble());
        provenance = "source-gain";
    } else {
        fail(tr("The prepared source has no pressure factor or finite source gain. Enter an external factor explicitly."));
        return {};
    }
    if (!std::isfinite(scale) || scale <= 0) {
        fail(tr("The prepared pressure factor must be finite and positive."));
        return {};
    }
    return {{"pascalsPerFullScale", scale}, {"provenance", provenance},
            {"gainDb", math::Calibration::gainDbFromPressureScale(scale)}};
}

QJsonObject Workspace::locationSnapshot(QJsonObject location, const QString &pointName)
{
    if (location.isEmpty() || location.value("enabled") == QJsonValue(false)) {
        location["enabled"] = false;
        location["correctionADb"] = 0;
        location["correctionCDb"] = 0;
        if (location.value("measurementLocation") != QJsonValue(pointName)) {
            location["measurementLocation"] = pointName;
            location["referenceLocationA"] = pointName;
            location["referenceLocationC"] = pointName;
            location["method"] = "direct";
            location["evidence"] = "";
            location.remove("captures");
        }
    }
    return location;
}

bool Workspace::insertPreparation(const QString &jobId, const QString &name, const QString &operatorName,
                                  const QString &id)
{
    if (!requireDraft(jobId))
        return false;
    QSqlQuery job(m_database);
    job.prepare("SELECT profile FROM jobs WHERE id=?");
    job.addBindValue(jobId);
    if (!job.exec() || !job.next())
        return fail(tr("Cannot snapshot the job profile: %1").arg(job.lastError().text()));
    const auto profile = job.value(0);
    QJsonObject selectedProfile;
    if (!readObject(profile, selectedProfile))
        return fail(tr("The job measurement profile is damaged."));
    job.finish();

    QSqlQuery points(m_database);
    points.prepare("SELECT id,name,source_id,chain FROM points WHERE job_id=? ORDER BY created_utc,id");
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
            QString error;
            const auto previous = chain.value("sourceSnapshot").toObject();
            auto sourceId = points.value(2).toString();
            if (!m_sourceSnapshotReader(sourceId, current, error)) {
                // The stored source id no longer resolves, which happens when the
                // analysis source was deleted and created again. The point stays
                // usable: rebind it to a matching source instead of failing.
                QString reboundId;
                QJsonObject rebound;
                QString rebindError;
                if (!m_sourceRebindResolver || !m_sourceRebindResolver(previous, reboundId, rebound, rebindError))
                    return fail(tr("The measurement source for this point is unavailable. "
                                   "Choose a source for the point before preparing the measurement."));
                sourceId = reboundId;
                current = rebound;
                QSqlQuery rebind(m_database);
                rebind.prepare("UPDATE points SET source_id=? WHERE id=? AND job_id=?");
                rebind.addBindValue(QUuid(sourceId).toString(QUuid::WithoutBraces));
                rebind.addBindValue(points.value(0));
                rebind.addBindValue(jobId);
                if (!rebind.exec() || rebind.numRowsAffected() != 1)
                    return fail(tr("Cannot rebind the measurement point: %1").arg(rebind.lastError().text()));
            }
            if (current != previous) {
                if (current.value("gain") != previous.value("gain") ||
                    current.value("hardwareInputGainSnapshot") != previous.value("hardwareInputGainSnapshot"))
                    chain.remove("acousticCalibration");
                chain["sourceSnapshot"] = current;
                if (current.contains("locationCorrection")) {
                    chain["audienceLocation"] = locationSnapshot(current.value("locationCorrection").toObject(),
                                                                points.value(1).toString());
                } else if (previous.contains("locationCorrection")) {
                    chain["audienceLocation"] = locationSnapshot({}, points.value(1).toString());
                }
                QSqlQuery update(m_database);
                update.prepare("UPDATE points SET chain=? WHERE id=? AND job_id=?");
                update.addBindValue(json(chain));
                update.addBindValue(points.value(0));
                update.addBindValue(jobId);
                if (!update.exec() || update.numRowsAffected() != 1)
                    return fail(tr("Cannot refresh the job source settings: %1").arg(update.lastError().text()));
            }
        }
        if (selectedProfile.value("kind") == "audience") {
            const auto problem = Assessment::validateAudienceLocation(chain.value("audienceLocation").toObject());
            if (!problem.isEmpty())
                return fail(problem);
        }
        snapshots.append(QVariantMap{{"pointId", points.value(0)}, {"name", points.value(1)},
                                      {"sourceId", points.value(2)}, {"chain", chain.toVariantMap()}});
    }
    if (points.lastError().isValid())
        return fail(tr("Cannot finish reading measurement points: %1").arg(points.lastError().text()));
    if (snapshots.isEmpty())
        return fail(tr("Add at least one measurement point before preparing a measurement."));
    QSqlQuery insert(m_database);
    insert.prepare("INSERT INTO sessions(id,job_id,name,operator,created_utc,profile,state) "
                   "VALUES(?,?,?,?,?,?,'preparing')");
    insert.addBindValue(id);
    insert.addBindValue(jobId);
    insert.addBindValue(name.trimmed());
    insert.addBindValue(operatorName.trimmed());
    insert.addBindValue(utcNow());
    insert.addBindValue(profile);
    if (!insert.exec())
        return fail(tr("Cannot prepare measurement: %1").arg(insert.lastError().text()));
    for (const auto &entry : snapshots) {
        const auto snapshot = entry.toMap();
        insert.prepare("INSERT INTO session_points(id,session_id,point_id,snapshot) VALUES(?,?,?,?)");
        insert.addBindValue(newId());
        insert.addBindValue(id);
        insert.addBindValue(snapshot.value("pointId"));
        insert.addBindValue(json(QJsonObject::fromVariantMap(snapshot)));
        if (!insert.exec())
            return fail(tr("Cannot save session measurement chain: %1").arg(insert.lastError().text()));
    }
    return appendEvent(jobId, "session-prepared", {{"sessionId", id}, {"operator", operatorName.trimmed()}});
}

bool Workspace::cancelPreparation(const QString &sessionId, const QString &reason)
{
    clearError();
    if (!m_ready)
        return fail(tr("The workspace is not ready."));
    if (!transact([&]() {
        if (!requireUnrecordedPreparation(sessionId))
            return false;
        QSqlQuery query(m_database);
        query.prepare("SELECT job_id,state FROM sessions WHERE id=?");
        query.addBindValue(sessionId);
        if (!query.exec())
            return fail(tr("Cannot read measurement preparation: %1").arg(query.lastError().text()));
        if (!query.next() || query.value(1).toString() != "preparing")
            return fail(tr("Only an existing measurement preparation can be cancelled."));
        const auto jobId = query.value(0).toString();
        query.finish();
        query.prepare("UPDATE sessions SET state='cancelled' WHERE id=? AND state='preparing'");
        query.addBindValue(sessionId);
        if (!query.exec() || query.numRowsAffected() != 1)
            return fail(tr("Cannot cancel measurement preparation: %1").arg(query.lastError().text()));
        return appendEvent(jobId, "session-preparation-cancelled",
                           {{"sessionId", sessionId}, {"reason", reason.trimmed()}});
    }))
        return false;
    return reload();
}

bool Workspace::recordExternalPreCheck(const QString &sessionPointId, const QVariantMap &observation)
{
    return recordExternalCheck(sessionPointId, observation, false);
}

bool Workspace::recordExternalPostCheck(const QString &sessionPointId, const QVariantMap &observation)
{
    return recordExternalCheck(sessionPointId, observation, true);
}

bool Workspace::recordExternalCheck(const QString &sessionPointId, const QVariantMap &observation, bool post)
{
    clearError();
    if (!m_ready)
        return fail(tr("The workspace is not ready."));
    for (const auto &key : {"operatorName", "calibrator", "evidenceReference"}) {
        if (observation.value(key).toString().trimmed().isEmpty())
            return fail(tr("An operator, calibrator identification and external protocol reference are required."));
    }
    double referenceDb, measuredDb, frequencyHz, durationSeconds, stabilityDb;
    if (!finiteNumber(observation, "referenceDb", referenceDb) ||
        !finiteNumber(observation, "measuredDb", measuredDb) ||
        !finiteNumber(observation, "frequencyHz", frequencyHz) ||
        !finiteNumber(observation, "durationSeconds", durationSeconds) ||
        !finiteNumber(observation, "stabilityDb", stabilityDb) ||
        referenceDb < 0 || referenceDb > 200 || measuredDb < 0 || measuredDb > 200 ||
        frequencyHz <= 0 || frequencyHz > 100000 || durationSeconds <= 0 || stabilityDb < 0)
        return fail(tr("Enter finite field-check levels (0-200 dB), positive frequency/duration and nonnegative stability."));
    const auto observed = QDateTime::fromString(observation.value("observedUtc").toString(), Qt::ISODateWithMs);
    if (!observed.isValid() || observed.timeSpec() == Qt::LocalTime ||
        observed > QDateTime::currentDateTimeUtc())
        return fail(tr("The observation time must include a UTC offset and must not be in the future."));
    const double elapsedSeconds = static_cast<double>(observed.msecsTo(QDateTime::currentDateTimeUtc())) / 1000.0;
    if (durationSeconds > elapsedSeconds)
        return fail(tr("The complete observation interval must be in the past; enter its start time and actual duration."));
    const auto supersedes = observation.value("supersedesId").toString();
    const auto reason = observation.value("reason").toString().trimmed();
    if (!supersedes.isEmpty() && reason.isEmpty())
        return fail(tr("A correction must identify the earlier check and document its reason."));
    QJsonObject record{{"kind", "external-observation"}, {"phase", post ? "post" : "pre"},
                       {"operatorName", observation.value("operatorName").toString().trimmed()},
                       {"calibrator", observation.value("calibrator").toString().trimmed()},
                       {"evidenceReference", observation.value("evidenceReference").toString().trimmed()},
                       {"observedUtc", observed.toUTC().toString(Qt::ISODateWithMs)},
                       {"referenceDb", referenceDb}, {"measuredDb", measuredDb},
                       {"deviationDb", measuredDb - referenceDb}, {"frequencyHz", frequencyHz},
                       {"durationSeconds", durationSeconds}, {"stabilityDb", stabilityDb},
                       {"assessment", "unassessed"}};
    const auto checkId = newId();
    if (!transact([&]() {
        QSqlQuery point(m_database);
        point.prepare("SELECT s.id,s.job_id,s.state,p.snapshot,s.created_utc FROM session_points p "
                      "JOIN sessions s ON s.id=p.session_id WHERE p.id=?");
        point.addBindValue(sessionPointId);
        if (!point.exec())
            return fail(tr("Cannot read the session measurement chain: %1").arg(point.lastError().text()));
        if (!point.next() || point.value(2).toString() != "preparing")
            return fail(tr("Pre-check observations require an existing measurement preparation."));
        const auto sessionId = point.value(0).toString();
        if (post) {
            QJsonObject recorded;
            if (!readSessionEvent(sessionId, "session-recording-imported", recorded))
                return false;
            const auto ended = QDateTime::fromString(recorded.value("endedUtc").toString(), Qt::ISODateWithMs);
            if (recorded.isEmpty() || !ended.isValid() || observed < ended)
                return fail(tr("A post-check must start after the verified recording has ended."));
        } else if (!requireUnrecordedPreparation(sessionId)) {
            return false;
        }
        const auto jobId = point.value(1).toString();
        QJsonObject snapshot;
        if (!readObject(point.value(3), snapshot))
            return fail(tr("The session measurement-chain snapshot is damaged."));
        if (snapshot.value("chain").toObject().value("calibrator").toString().trimmed() !=
            record.value("calibrator").toString())
            return fail(tr("The observed calibrator does not match this session's documented chain."));
        const auto created = QDateTime::fromString(point.value(4).toString(), Qt::ISODateWithMs);
        if (!created.isValid() || observed < created)
            return fail(tr("A pre-check must be performed for this measurement, after its preparation was created."));
        point.finish();
        if (!supersedes.isEmpty()) {
            point.prepare("SELECT c.observation FROM field_checks c WHERE c.id=? AND c.session_point_id=? "
                          "AND NOT EXISTS(SELECT 1 FROM field_checks r WHERE r.supersedes_id=c.id)");
            point.addBindValue(supersedes);
            point.addBindValue(sessionPointId);
            if (!point.exec())
                return fail(tr("Cannot read the earlier field check: %1").arg(point.lastError().text()));
            if (!point.next())
                return fail(tr("Corrections may only supersede the latest revision of a check for this session point."));
            QJsonObject earlier;
            if (!readObject(point.value(0), earlier) || earlier.value("kind").toString() != "external-observation" ||
                earlier.value("phase") != record.value("phase"))
                return fail(tr("A correction must retain the evidence type and pre/post phase."));
            point.finish();
        }
        QSqlQuery insert(m_database);
        insert.prepare("INSERT INTO field_checks(id,session_point_id,recorded_utc,observation,supersedes_id,reason) "
                       "VALUES(?,?,?,?,?,?)");
        insert.addBindValue(checkId);
        insert.addBindValue(sessionPointId);
        insert.addBindValue(utcNow());
        insert.addBindValue(json(record));
        insert.addBindValue(supersedes.isEmpty() ? QVariant(QMetaType::fromType<QString>()) : QVariant(supersedes));
        insert.addBindValue(reason.isEmpty() ? QStringLiteral("") : reason);
        if (!insert.exec())
            return fail(tr("Cannot record the external field check: %1").arg(insert.lastError().text()));
        return appendEvent(jobId, post ? "external-post-check-recorded" : "external-pre-check-recorded",
                           {{"sessionId", sessionId}, {"sessionPointId", sessionPointId}, {"checkId", checkId},
                            {"supersedesId", supersedes}, {"reason", reason}});
    }))
        return false;
    return reload();
}

} // namespace soundlevel
