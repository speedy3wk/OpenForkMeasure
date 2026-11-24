#include "workspace.h"
#include "report/measurementreport.h"
#include "storage/eventaudioarchive.h"
#include "storage/timeseriesarchive.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPromise>
#include <QSaveFile>
#include <QSet>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QUuid>
#include <algorithm>
#include <functional>
#include <memory>
#include <optional>

namespace workspace {

Workspace::TimelineRead Workspace::prepareRecordingTimeline(const QString &measurementId,
                                                            const QString &measurementPointId, double fromSeconds,
                                                            double toSeconds, int maxBuckets)
{
    clearError();
    TimelineRead read;
    read.fromSeconds = fromSeconds;
    read.toSeconds = toSeconds;
    read.maxBuckets = maxBuckets;
    const auto measurement = std::find_if(m_measurements.cbegin(), m_measurements.cend(), [&](const QVariant &entry) {
        return entry.toMap().value("id").toString() == measurementId;
    });
    if (!m_ready || measurement == m_measurements.cend() || measurement->toMap().value("state") != "recorded") {
        fail(tr("Select a verified recording to view its archive."));
        read.error = m_lastError;
        return read;
    }
    const auto evidence = measurement->toMap().value("recordingEvidence").toMap();
    const auto points = evidence.value("points").toList();
    const auto point = std::find_if(points.cbegin(), points.cend(), [&](const QVariant &entry) {
        return entry.toMap().value("id").toString() == measurementPointId;
    });
    if (point == points.cend()) {
        fail(tr("Select a point from this verified recording."));
        read.error = m_lastError;
        return read;
    }
    read.digest = QByteArray::fromHex(point->toMap().value("lastDigest").toString().toLatin1());
    if (read.digest.size() != 32) {
        fail(tr("The frozen recording archive digest is invalid."));
        read.error = m_lastError;
        return read;
    }
    // A null zone was not captured; clock-window curves are then unavailable.
    const auto zoneValue = evidence.value("measurementTimeZone");
    read.zoneCaptured = zoneValue.typeId() == QMetaType::QString;
    if (read.zoneCaptured)
        read.zone = QTimeZone(zoneValue.toString().toUtf8());
    read.directory = QDir(evidence.value("directory").toString()).filePath(measurementPointId);
    return read;
}

QVariantMap Workspace::readRecordingTimeline(const TimelineRead &read)
{
    if (!read.error.isEmpty())
        return {{"error", read.error}};
    QJsonArray intervals;
    QString error;
    if (!storage::TimeSeriesArchive::timeline(read.directory, read.fromSeconds, read.toSeconds, read.maxBuckets,
                                              intervals, error, read.digest, read.zone, read.zoneCaptured))
        return {{"readError", error}};
    return {{"intervals", intervals.toVariantList()}, {"error", QString()}};
}

QVariantMap Workspace::completeRecordingTimeline(const QVariantMap &result)
{
    if (!result.contains("readError"))
        return result;
    fail(tr("Cannot read the verified timeline: %1").arg(result.value("readError").toString()));
    return {{"error", m_lastError}};
}

QVariantMap Workspace::recordingTimeline(const QString &measurementId, const QString &measurementPointId,
                                        double fromSeconds, double toSeconds, int maxBuckets)
{
    return completeRecordingTimeline(readRecordingTimeline(
        prepareRecordingTimeline(measurementId, measurementPointId, fromSeconds, toSeconds, maxBuckets)));
}

bool Workspace::resolveClippingDirectory(const QString &measurementId, const QString &measurementPointId,
                                         QString &state, QString &directory)
{
    const auto measurement = std::find_if(m_measurements.cbegin(), m_measurements.cend(), [&](const QVariant &entry) {
        return entry.toMap().value("id").toString() == measurementId;
    });
    state = measurement == m_measurements.cend() ? QString() : measurement->toMap().value("state").toString();
    if (!m_ready || (state != "recording-requested" && state != "recorded") ||
        QUuid(measurementPointId).isNull() || QUuid(measurementPointId).toString(QUuid::WithoutBraces) != measurementPointId) {
        fail(tr("Select a recorded measurement point."));
        return false;
    }
    const auto root = state == "recorded" ?
        measurement->toMap().value("recordingEvidence").toMap().value("directory").toString() :
        QDir(QFileInfo(m_databasePath).canonicalPath()).filePath("worker/recordings/" + measurementId);
    directory = QDir(root).filePath(measurementPointId);
    return true;
}

QVariantMap Workspace::clippingEvents(const QString &measurementId, const QString &measurementPointId)
{
    clearError();
    QString state, directory;
    if (!resolveClippingDirectory(measurementId, measurementPointId, state, directory))
        return {{"error", m_lastError}};
    QJsonArray events;
    QString error;
    if (state == "recording-requested" && !QFileInfo::exists(directory))
        return {{"events", QVariantList()}, {"error", QString()}};
    if (!storage::TimeSeriesArchive::clippingEvents(directory, events, error)) {
        fail(tr("Cannot read the clipping events: %1").arg(error));
        return {{"error", m_lastError}};
    }
    return {{"events", events.toVariantList()}, {"error", QString()}};
}

QString Workspace::clippingEventsAsync(const QString &measurementId, const QString &measurementPointId)
{
    clearError();
    QString state, directory;
    if (!resolveClippingDirectory(measurementId, measurementPointId, state, directory))
        return {};
    if (m_clippingScansRunning >= 1) {
        fail(tr("Clipping events are already being read. Wait for the current scan."));
        return {};
    }
    const bool live = state == "recording-requested";
    const auto requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (live && !QFileInfo::exists(directory)) {
        QMetaObject::invokeMethod(this, [this, requestId]() {
            emit clippingEventsFinished(requestId, {{"events", QVariantList()}, {"error", QString()}});
        }, Qt::QueuedConnection);
        return requestId;
    }
    // The cursor travels with the scan and returns through the watcher, so the
    // cached copy is never touched from the pool thread.
    auto scan = std::make_shared<storage::TimeSeriesArchive::ClippingScan>(
        live ? m_clippingScans.value(directory) : storage::TimeSeriesArchive::ClippingScan{});
    auto promise = std::make_shared<QPromise<QVariantMap>>();
    promise->start();
    auto *watcher = new QFutureWatcher<QVariantMap>(this);
    ++m_clippingScansRunning;
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, this,
            [this, watcher, requestId, measurementId, state, directory, live, scan]() {
        const auto result = watcher->result();
        --m_clippingScansRunning;
        watcher->deleteLater();
        const auto current = std::find_if(m_measurements.cbegin(), m_measurements.cend(), [&](const QVariant &entry) {
            return entry.toMap().value("id").toString() == measurementId;
        });
        const bool unchanged = m_ready && current != m_measurements.cend() &&
                               current->toMap().value("state").toString() == state;
        if (live) {
            if (unchanged && result.value("error").toString().isEmpty())
                m_clippingScans.insert(directory, *scan);
            else
                m_clippingScans.remove(directory);
            while (m_clippingScans.size() > 8)
                m_clippingScans.erase(m_clippingScans.cbegin());
        }
        emit clippingEventsFinished(requestId, unchanged ? result :
            QVariantMap{{"error", tr("The measurement changed during the clipping scan. Retry.")}});
    });
    watcher->setFuture(promise->future());
    QThreadPool::globalInstance()->start([promise, scan, directory]() {
        QString error;
        if (!storage::TimeSeriesArchive::scanClippingEvents(directory, *scan, error)) {
            promise->addResult(QVariantMap{{"error",
                tr("Cannot read the clipping events: %1").arg(error)}});
        } else {
            promise->addResult(QVariantMap{{"events", scan->occurrences().toVariantList()},
                                           {"error", QString()}});
        }
        promise->finish();
    });
    return requestId;
}

namespace {

bool reportMeasurementMatchesState(const QJsonObject &measurement, bool recorded)
{
    const auto state = measurement.value("state").toString();
    return !(recorded ? state != "recorded" || measurement.value("recordingEvidence").toObject().isEmpty() :
             (state != "preparing" && state != "cancelled") || measurement.value("recording").toBool());
}

bool reportFieldChecksSupported(const QJsonObject &measurement, bool recorded)
{
    for (const auto &point : measurement.value("points").toArray()) {
        for (const auto &check : point.toObject().value("checks").toArray()) {
            const auto observation = check.toObject().value("observation").toObject();
            const auto kind = observation.value("kind").toString();
            if (kind != "captured-observation" ||
                (observation.value("phase").toString() != "pre" &&
                 (!recorded || observation.value("phase").toString() != "post")) ||
                observation.value("assessment").toString() != "unassessed")
                return false;
        }
    }
    return true;
}

bool readReportJobName(QSqlDatabase &database, const QString &jobId, QString &jobName, QString &error)
{
    QSqlQuery job(database);
    job.prepare("SELECT name FROM jobs WHERE id=?");
    job.addBindValue(jobId);
    if (!job.exec() || !job.next()) {
        error = Workspace::tr("Cannot read the report's measurement job: %1").arg(job.lastError().text());
        return false;
    }
    jobName = job.value(0).toString();
    return true;
}

bool readReportJournal(QSqlDatabase &database, const QString &jobId, const QString &measurementId,
                       QJsonArray &journal, QString &error)
{
    QSqlQuery events(database);
    events.prepare("SELECT sequence,kind,utc,payload FROM events WHERE job_id=? ORDER BY sequence");
    events.addBindValue(jobId);
    if (!events.exec()) {
        error = Workspace::tr("Cannot read the report journal: %1").arg(events.lastError().text());
        return false;
    }
    while (events.next()) {
        QJsonParseError parseError;
        const auto payload = QJsonDocument::fromJson(events.value(3).toString().toUtf8(), &parseError);
        if (parseError.error != QJsonParseError::NoError || !payload.isObject()) {
            error = Workspace::tr("The report journal contains a damaged event.");
            return false;
        }
        if (payload.object().value("measurementId").toString() == measurementId)
            journal.append(QJsonObject{{"sequence", events.value(0).toString()},
                                       {"kind", events.value(1).toString()}, {"utc", events.value(2).toString()},
                                       {"payload", payload.object()}});
    }
    if (events.lastError().isValid()) {
        error = Workspace::tr("Cannot finish reading the report journal: %1").arg(events.lastError().text());
        return false;
    }
    return true;
}

QJsonObject reportSnapshotBase(const QJsonObject &measurement, const QString &language, bool recorded,
                               const QString &jobName, const QJsonArray &journal)
{
    const auto version = QCoreApplication::applicationVersion();
    return {{"schema", 1}, {"kind", "unvalidated-measurement-report"},
            {"reportId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
            {"createdUtc", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
            {"language", language}, {"assessment", "unvalidated"}, {"release", "draft"},
            {"measurementDataAvailable", recorded}, {"originalArchivesIncluded", false},
            {"software", QJsonObject{{"name", "OpenForkMeasure"},
                                     {"version", version.isEmpty() ? QJsonValue() : QJsonValue(version)},
                                     {"qtVersion", qVersion()}}},
            {"job", QJsonObject{{"id", measurement.value("jobId")}, {"name", jobName}}},
            {"measurement", measurement}, {"journal", journal}};
}

// Verifies the frozen archive against the recording evidence before deriving the timeline from it.
bool reportPointTimeline(const QString &measurementId, const QJsonObject &evidence, const QJsonObject &point,
                         QJsonObject &timeline, QString &error)
{
    const auto id = point.value("id").toString();
    const auto path = QDir(evidence.value("directory").toString()).filePath(id);
    if (!QFileInfo::exists(path)) {
        timeline = QJsonObject{{"id", id}, {"available", false},
            {"reason", "Original archive unavailable; frozen summary results are retained."}};
        return true;
    }
    storage::TimeSeriesArchive archive(path, {QUuid(measurementId), QUuid(id),
        quint32(point.value("sampleRate").toInt()), point.value("pascalsPerFullScale").toDouble()});
    if (!archive.open()) {
        error = Workspace::tr("Cannot verify the report timeline archive: %1").arg(archive.lastError());
        return false;
    }
    const auto recovery = archive.recovery();
    if (!archive.closure() || QString::fromLatin1(recovery.lastDigest.toHex()) != point.value("lastDigest").toString() ||
        QString::number(recovery.chunkCount) != point.value("chunkCount").toString()) {
        error = Workspace::tr("The report timeline archive differs from the frozen recording evidence.");
        return false;
    }
    QString readError;
    if (!archive.reportTimeline(timeline, readError)) {
        error = Workspace::tr("Cannot calculate the report timeline: %1").arg(readError);
        return false;
    }
    QJsonArray clipping;
    if (!storage::TimeSeriesArchive::clippingEvents(path, clipping, readError)) {
        error = Workspace::tr("Cannot read the clipping events: %1").arg(readError);
        return false;
    }
    timeline["clipping"] = clipping;
    timeline["id"] = id;
    timeline["available"] = true;
    return true;
}

bool reportTimelines(const QString &measurementId, const QJsonObject &measurement, QJsonArray &timelines,
                     QString &error)
{
    const auto evidence = measurement.value("recordingEvidence").toObject();
    for (const auto &value : evidence.value("points").toArray()) {
        QJsonObject timeline;
        if (!reportPointTimeline(measurementId, evidence, value.toObject(), timeline, error))
            return false;
        timelines.append(timeline);
    }
    return true;
}

} // namespace

bool Workspace::measurementReportSnapshot(const QString &measurementId, const QString &language, QJsonObject &snapshot,
                                          bool recorded)
{
    return transact([&]() {
        QVariantList measurements;
        if (!loadMeasurements(measurements, measurementId))
            return false;
        if (measurements.size() != 1)
            return fail(tr("Select an existing individual measurement preparation."));
        const auto measurement = QJsonObject::fromVariantMap(measurements.first().toMap());
        if (!reportMeasurementMatchesState(measurement, recorded))
            return fail(tr("The selected report does not match this measurement's verified evidence state."));
        if (!reportFieldChecksSupported(measurement, recorded))
            return fail(tr("A field-check record is not supported by this measurement report."));
        const auto jobId = measurement.value("jobId").toString();
        QString jobName, error;
        QJsonArray journal;
        if (!readReportJobName(m_database, jobId, jobName, error) ||
            !readReportJournal(m_database, jobId, measurementId, journal, error))
            return fail(error);
        snapshot = reportSnapshotBase(measurement, language, recorded, jobName, journal);
        if (recorded) {
            QJsonArray timelines;
            if (!reportTimelines(measurementId, measurement, timelines, error))
                return fail(error);
            snapshot["reportTimelines"] = timelines;
        }
        return true;
    });
}

QVariantMap Workspace::exportMeasurementReport(const QString &measurementId, const QUrl &directory,
                                               const QString &language)
{
    return exportEvidenceReport(measurementId, directory, language, false);
}

QVariantMap Workspace::exportRecordedReport(const QString &measurementId, const QUrl &directory, const QString &language)
{
    return exportEvidenceReport(measurementId, directory, language, true);
}

namespace {

std::optional<QVariantMap> findMeasurement(const QVariantList &measurements, const QString &measurementId)
{
    const auto entry = std::find_if(measurements.cbegin(), measurements.cend(), [&](const QVariant &candidate) {
        return candidate.toMap().value("id").toString() == measurementId;
    });
    if (entry == measurements.cend())
        return std::nullopt;
    return entry->toMap();
}

bool validEventAudioExportRequest(const QUrl &directory, const QFileInfo &target, const QString &language,
                                  const QVariantList &clips)
{
    return (language == "de" || language == "en") && directory.isLocalFile() && !directory.hasQuery() &&
           !directory.hasFragment() && target.isAbsolute() && target.isDir() && !clips.isEmpty() &&
           clips.size() <= 4096;
}

bool parseEventClipSelection(const QVariantList &clips, QMap<QString, QSet<QString>> &selected)
{
    const auto canonicalId = [](const QString &id) {
        return !QUuid(id).isNull() && QUuid(id).toString(QUuid::WithoutBraces) == id;
    };
    for (const auto &entry : clips) {
        const auto clip = entry.toMap();
        const auto measurementPointId = clip.value("measurementPointId").toString();
        const auto clipId = clip.value("clipId").toString();
        if (!canonicalId(measurementPointId) || !canonicalId(clipId) || selected[measurementPointId].contains(clipId))
            return false;
        selected[measurementPointId].insert(clipId);
    }
    return true;
}

using EventAudioInventoryLoader =
    std::function<bool(const QString &measurementPointId, storage::EventAudioInventory &inventory, QString &state)>;

// An empty error means the loader already reported the failure.
bool loadFrozenEventAudioInventories(const QMap<QString, QSet<QString>> &selected,
                                     const EventAudioInventoryLoader &load,
                                     QMap<QString, storage::EventAudioInventory> &inventories, QString &error)
{
    for (auto it = selected.cbegin(); it != selected.cend(); ++it) {
        storage::EventAudioInventory inventory;
        QString state;
        if (!load(it.key(), inventory, state))
            return false;
        if (!inventory.frozen || state != "recorded") {
            error = Workspace::tr("Event-audio export requires an imported stopped recording.");
            return false;
        }
        for (const auto &id : it.value()) {
            if (!inventory.frozenDigests.contains(id)) {
                error = Workspace::tr("A selected event clip is not in the frozen recording inventory.");
                return false;
            }
        }
        inventories.insert(it.key(), inventory);
    }
    return true;
}

bool stageEventAudioPoint(const QString &stagingPath, const QString &measurementPointId, const QSet<QString> &clipIds,
                          const storage::EventAudioInventory &inventory, QJsonArray &files, QJsonArray &exportedClips,
                          QString &error)
{
    QVector<storage::EventAudioEvidence> events;
    if (!storage::EventAudioArchive::inspectInventory(inventory, events, error))
        return false;
    if (!QDir(stagingPath).mkdir(measurementPointId)) {
        error = Workspace::tr("Cannot create an event-audio point directory.");
        return false;
    }
    auto ids = clipIds.values();
    std::sort(ids.begin(), ids.end());
    for (const auto &id : std::as_const(ids)) {
        const auto event = std::find_if(events.cbegin(), events.cend(), [&](const storage::EventAudioEvidence &item) {
            return item.metadata.value("id").toString() == id;
        });
        if (event == events.cend()) {
            error = Workspace::tr("A selected event clip is unavailable.");
            return false;
        }
        QJsonArray copied;
        if (!storage::EventAudioArchive::copyVerifiedClip(*event, QDir(stagingPath).filePath(measurementPointId),
                                                          copied, error))
            return false;
        for (const auto &value : copied) {
            auto file = value.toObject();
            file["path"] = "event-audio/" + measurementPointId + "/" + file.value("path").toString();
            files.append(file);
        }
        exportedClips.append(QJsonObject{{"measurementPointId", measurementPointId}, {"clipId", id},
            {"state", event->metadata.value("state")}, {"integrity", "verified-copy"},
            {"samplesSha256", event->metadata.value("samplesSha256")},
            {"metadataSha256", QString::fromLatin1(event->metadataDigest.toHex())},
            {"linkProblem", event->linkProblem}});
    }
    return true;
}

QVariantMap stageEventAudioClips(const QString &stagingPath, const QMap<QString, QSet<QString>> &selected,
                                 const QMap<QString, storage::EventAudioInventory> &inventories)
{
    QJsonArray files, exportedClips;
    for (auto it = selected.cbegin(); it != selected.cend(); ++it) {
        QString error;
        if (!stageEventAudioPoint(stagingPath, it.key(), it.value(), inventories.value(it.key()), files,
                                  exportedClips, error))
            return {{"error", error}};
    }
    return {{"files", files.toVariantList()}, {"clips", exportedClips.toVariantList()}, {"error", QString()}};
}

} // namespace

QString Workspace::exportRecordedReportWithEventAudioAsync(const QString &measurementId, const QUrl &directory,
                                                          const QString &language, const QVariantList &clips)
{
    clearError();
    if (!m_ready || m_eventAudioExports) {
        fail(m_ready ? tr("An event-audio export is already running.") : tr("The workspace is not ready."));
        return {};
    }
    const QFileInfo target(directory.toLocalFile());
    if (!validEventAudioExportRequest(directory, target, language, clips)) {
        fail(tr("Select an existing export directory, language and 1-4096 event clips."));
        return {};
    }
    const auto measurement = findMeasurement(m_measurements, measurementId);
    if (!measurement || measurement->value("state").toString() != "recorded") {
        fail(tr("Select a verified stopped recording for event-audio export."));
        return {};
    }
    const auto frozenEvidence = measurement->value("recordingEvidence").toMap();
    QMap<QString, QSet<QString>> selected;
    if (!parseEventClipSelection(clips, selected)) {
        fail(tr("Each selected event clip must have a unique point and clip ID."));
        return {};
    }
    QMap<QString, storage::EventAudioInventory> inventories;
    QString inventoryError;
    const auto loadInventory = [&](const QString &measurementPointId, storage::EventAudioInventory &inventory,
                                   QString &state) {
        return eventAudioInventory(measurementId, measurementPointId, inventory, state);
    };
    if (!loadFrozenEventAudioInventories(selected, loadInventory, inventories, inventoryError)) {
        if (!inventoryError.isEmpty())
            fail(inventoryError);
        return {};
    }
    auto staging = std::make_shared<QTemporaryDir>(QDir(target.canonicalFilePath()).filePath(".ofm-audio-XXXXXX"));
    if (!staging->isValid()) {
        fail(tr("Cannot create the event-audio export staging directory."));
        return {};
    }
    const auto requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto promise = std::make_shared<QPromise<QVariantMap>>();
    promise->start();
    auto *watcher = new QFutureWatcher<QVariantMap>(this);
    ++m_eventAudioExports;
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, this,
            [this, watcher, staging, requestId, measurementId, frozenEvidence, directory, language]() {
        auto result = watcher->result();
        if (result.value("error").toString().isEmpty()) {
            const auto current = findMeasurement(m_measurements, measurementId);
            if (!m_ready || !current || current->value("state").toString() != "recorded" ||
                current->value("recordingEvidence").toMap() != frozenEvidence) {
                result = {{"error", tr("The measurement changed during event-audio export. Retry.")}};
            } else {
                result = exportEvidenceReport(measurementId, directory, language, true, staging->path(),
                    QJsonArray::fromVariantList(result.value("files").toList()),
                    QJsonArray::fromVariantList(result.value("clips").toList()));
                if (result.isEmpty())
                    result = {{"error", m_lastError}};
            }
        }
        if (!QFileInfo::exists(staging->path()))
            staging->setAutoRemove(false);
        if (!result.value("error").toString().isEmpty())
            fail(result.value("error").toString());
        --m_eventAudioExports;
        watcher->deleteLater();
        emit eventAudioExportFinished(requestId, result);
    });
    watcher->setFuture(promise->future());
    QThreadPool::globalInstance()->start([promise, staging, selected, inventories]() {
        promise->addResult(stageEventAudioClips(staging->path(), selected, inventories));
        promise->finish();
    });
    return requestId;
}

namespace {

QString writeReportFile(const QString &path, const QString &name, const QByteArray &bytes)
{
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        return Workspace::tr("Cannot write report file %1: %2").arg(name, file.errorString());
    return {};
}

QString writeReportPdf(const QString &path, const QJsonObject &snapshot, const QByteArray &snapshotDigest, int &pages)
{
    QSaveFile pdf(path);
    pdf.setDirectWriteFallback(false);
    QString error;
    if (!pdf.open(QIODevice::WriteOnly))
        return Workspace::tr("Cannot create the PDF: %1").arg(pdf.errorString());
    if (!report::writeMeasurementReportPdf(pdf, snapshot, snapshotDigest, pages, error))
        return Workspace::tr("Cannot render the PDF: %1").arg(error);
    if (!pdf.commit())
        return Workspace::tr("Cannot commit the PDF: %1").arg(pdf.errorString());
    return {};
}

QString hashStagedReportFiles(const QTemporaryDir &staging, QJsonArray &files)
{
    for (const auto *name : {"snapshot.json", "report.pdf"}) {
        QFile file(staging.filePath(name));
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file))
            return Workspace::tr("Cannot verify exported file %1: %2").arg(name, file.errorString());
        files.append(QJsonObject{{"path", name}, {"bytes", QString::number(file.size())},
                                  {"sha256", QString::fromLatin1(hash.result().toHex())}});
    }
    return {};
}

bool removeUnjournaledReport(const QString &published, const QJsonArray &files, const QJsonArray &audioClips,
                             bool includeAudio)
{
    bool removed = true;
    for (const auto &entry : files)
        removed = QFile::remove(QDir(published).filePath(entry.toObject().value("path").toString())) && removed;
    removed = QFile::remove(QDir(published).filePath("manifest.json")) && removed;
    QSet<QString> pointIds;
    for (const auto &clip : audioClips)
        pointIds.insert(clip.toObject().value("measurementPointId").toString());
    for (const auto &measurementPointId : std::as_const(pointIds))
        removed = QDir().rmdir(QDir(published).filePath("event-audio/" + measurementPointId)) && removed;
    if (includeAudio)
        removed = QDir().rmdir(QDir(published).filePath("event-audio")) && removed;
    return QDir().rmdir(published) && removed;
}

QString reportRequestError(const QUrl &directory, const QFileInfo &target, const QString &language)
{
    if (language != "de" && language != "en")
        return Workspace::tr("Select German or English for the report.");
    if (!directory.isLocalFile() || directory.hasQuery() || directory.hasFragment() ||
        !target.isAbsolute() || !target.isDir())
        return Workspace::tr("Select an existing local export directory.");
    return {};
}

} // namespace

QVariantMap Workspace::exportEvidenceReport(const QString &measurementId, const QUrl &directory,
                                           const QString &language, bool recorded, const QString &audioStaging,
                                           const QJsonArray &audioFiles, const QJsonArray &audioClips)
{
    clearError();
    if (!m_ready) {
        fail(tr("The workspace is not ready."));
        return {};
    }
    const QFileInfo target(directory.toLocalFile());
    if (const auto requestError = reportRequestError(directory, target, language); !requestError.isEmpty()) {
        fail(requestError);
        return {};
    }
    QJsonObject snapshot;
    if (measurementId.isEmpty() || !measurementReportSnapshot(measurementId, language, snapshot, recorded)) {
        if (measurementId.isEmpty())
            fail(tr("Select an existing individual measurement preparation."));
        return {};
    }
    const bool includeAudio = !audioStaging.isEmpty();
    if ((!recorded && includeAudio) || (includeAudio && (audioFiles.isEmpty() || audioClips.isEmpty())) ||
        (!includeAudio && (!audioFiles.isEmpty() || !audioClips.isEmpty()))) {
        fail(tr("The staged event-audio export is incomplete."));
        return {};
    }
    snapshot["eventAudioIncluded"] = includeAudio;
    if (includeAudio)
        snapshot["exportedEventClips"] = audioClips;
    QTemporaryDir staging(QDir(target.canonicalFilePath()).filePath(".ofm-report-XXXXXX"));
    if (!staging.isValid()) {
        fail(tr("Cannot create the report staging directory."));
        return {};
    }
    const auto snapshotBytes = QJsonDocument(snapshot).toJson(QJsonDocument::Compact);
    const auto snapshotDigest = QCryptographicHash::hash(snapshotBytes, QCryptographicHash::Sha256).toHex();
    int pages = 0;
    QString stagingError = writeReportFile(staging.filePath("snapshot.json"), "snapshot.json", snapshotBytes);
    if (stagingError.isEmpty())
        stagingError = writeReportPdf(staging.filePath("report.pdf"), snapshot, snapshotDigest, pages);
    if (stagingError.isEmpty() && includeAudio && !QDir().rename(audioStaging, staging.filePath("event-audio")))
        stagingError = tr("Cannot add verified event audio to the report staging directory.");
    QJsonArray files;
    if (stagingError.isEmpty())
        stagingError = hashStagedReportFiles(staging, files);
    if (!stagingError.isEmpty()) {
        fail(stagingError);
        return {};
    }
    for (const auto &file : audioFiles)
        files.append(file);
    const auto reportId = snapshot.value("reportId").toString();
    const QJsonObject manifest{{"schema", 1}, {"kind", "unvalidated-measurement-report-bundle"},
                               {"reportId", reportId}, {"snapshotSha256", QString::fromLatin1(snapshotDigest)},
                               {"pdfPages", pages}, {"files", files}, {"signed", false}};
    if (const auto manifestError = writeReportFile(staging.filePath("manifest.json"), "manifest.json",
                                                   QJsonDocument(manifest).toJson(QJsonDocument::Indented));
        !manifestError.isEmpty()) {
        fail(manifestError);
        return {};
    }
    const auto folderName = "ofm-report-" + reportId;
    const auto published = QDir(target.canonicalFilePath()).filePath(folderName);
    if (!QDir().rename(staging.path(), published)) {
        fail(tr("Cannot publish the complete report directory. No report was exported."));
        return {};
    }
    staging.setAutoRemove(false);
    if (!transact([&]() {
        return appendEvent(snapshot.value("measurement").toObject().value("jobId").toString(),
                           "measurement-report-exported",
                           {{"measurementId", measurementId}, {"reportId", reportId}, {"language", language},
                            {"snapshotSha256", QString::fromLatin1(snapshotDigest)}, {"manifest", manifest}});
    })) {
        const auto journalError = m_lastError;
        const bool removed = removeUnjournaledReport(published, files, audioClips, includeAudio);
        fail(removed ? tr("Report export was rolled back because its journal entry failed: %1").arg(journalError) :
                       tr("Report journal failed: %1. Unjournaled files remain at %2; inspect them before using or removing them.")
                           .arg(journalError, published));
        return {};
    }
    return {{"reportId", reportId}, {"directory", QUrl::fromLocalFile(published)},
            {"pdf", QUrl::fromLocalFile(QDir(published).filePath("report.pdf"))},
            {"snapshotSha256", QString::fromLatin1(snapshotDigest)}, {"pages", pages},
            {"eventAudioIncluded", includeAudio}};
}

} // namespace workspace
