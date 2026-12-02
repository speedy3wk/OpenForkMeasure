#include "workspace.h"
#include "report/measurementreport.h"
#include "report/reportlayout.h"
#include "report/reportfiles.h"
#include "report/reporttranslator.h"
#include "storage/eventaudioarchive.h"
#include "storage/timeseriesarchive.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDebug>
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

namespace workspace
{

namespace
{

constexpr int MaxSavedReportLayouts = 64;

QString newReportLayoutId()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QVariantMap layoutDetails(const report::ReportLayout& layout)
{
    return {{"id", layout.id()},
            {"name", layout.name()},
            {"builtIn", layout.id() == report::ReportLayout::defaultId()},
            {"sha256", QString::fromLatin1(layout.sha256())},
            {"layout", layout.toJson().toVariantMap()}};
}

} // namespace

QVariantList Workspace::reportLayoutDetails() const
{
    QVariantList layouts;
    report::ReportLayout builtIn;
    QString error;
    if (report::ReportLayout::builtIn(builtIn, error))
        layouts.append(layoutDetails(builtIn));
    else
        qWarning().noquote() << "Workspace:" << error;
    for (const auto& layout : m_savedReportLayouts)
        layouts.append(layoutDetails(layout));
    return layouts;
}

QVariantList Workspace::reportLayouts() const
{
    QVariantList layouts;
    for (const auto& entry : reportLayoutDetails()) {
        const auto details = entry.toMap();
        layouts.append(QVariantMap{
            {"id", details.value("id")}, {"name", details.value("name")}, {"builtIn", details.value("builtIn")}});
    }
    return layouts;
}

bool Workspace::loadSavedReportLayouts(QVector<report::ReportLayout>& layouts)
{
    QSqlQuery query(m_database);
    if (!query.exec("SELECT id,definition FROM saved_report_layouts ORDER BY rowid"))
        return fail(tr("Cannot read saved report layouts: %1").arg(query.lastError().text()));
    while (query.next()) {
        report::ReportLayout layout;
        QString error;
        if (!report::ReportLayout::parse(query.value(1).toString().toUtf8(), layout, error) ||
            layout.id() != query.value(0).toString() || QUuid(layout.id()).isNull())
            return fail(tr("A saved report layout is damaged: %1").arg(error));
        layouts.append(layout);
    }
    if (query.lastError().isValid())
        return fail(tr("Cannot finish reading saved report layouts: %1").arg(query.lastError().text()));
    return true;
}

bool Workspace::resolveReportLayout(const QString& layoutId, report::ReportLayout& layout)
{
    if (layoutId.isEmpty() || layoutId == report::ReportLayout::defaultId()) {
        QString error;
        return report::ReportLayout::builtIn(layout, error) || fail(error);
    }
    for (const auto& saved : std::as_const(m_savedReportLayouts)) {
        if (saved.id() == layoutId) {
            layout = saved;
            return true;
        }
    }
    return fail(tr("Select an existing report layout."));
}

QVariantMap Workspace::reportLayout(const QString& layoutId)
{
    clearError();
    report::ReportLayout layout;
    if (!resolveReportLayout(layoutId, layout))
        return {};
    return layoutDetails(layout);
}

QString Workspace::saveReportLayout(const QVariantMap& definition)
{
    clearError();
    if (!m_ready) {
        fail(tr("The workspace is not ready."));
        return {};
    }
    auto object = QJsonObject::fromVariantMap(definition);
    const bool create = object.value("id").toString().isEmpty();
    const auto id = create ? newReportLayoutId() : object.value("id").toString();
    if (id == report::ReportLayout::defaultId()) {
        fail(tr("The built-in report layout cannot be changed."));
        return {};
    }
    if (QUuid(id).isNull()) {
        fail(tr("Select an existing saved report layout."));
        return {};
    }
    if (create && m_savedReportLayouts.size() >= MaxSavedReportLayouts) {
        fail(tr("At most %1 report layouts can be saved.").arg(MaxSavedReportLayouts));
        return {};
    }
    object["id"] = id;
    report::ReportLayout layout;
    QString problem;
    if (!report::ReportLayout::fromJson(object, layout, problem)) {
        fail(tr("Invalid report layout: %1").arg(problem));
        return {};
    }
    if (!transact([&]() {
            QSqlQuery query(m_database);
            query.prepare(create ? "INSERT INTO saved_report_layouts(definition,id) VALUES(?,?)"
                                 : "UPDATE saved_report_layouts SET definition=? WHERE id=?");
            query.addBindValue(QString::fromUtf8(layout.canonicalJson()));
            query.addBindValue(id);
            if (!query.exec() || query.numRowsAffected() != 1)
                return fail(create ? tr("Cannot save the report layout: %1").arg(query.lastError().text())
                                   : tr("Select an existing saved report layout."));
            return true;
        }))
        return {};
    return reload() ? id : QString();
}

bool Workspace::deleteReportLayout(const QString& layoutId)
{
    clearError();
    if (layoutId == report::ReportLayout::defaultId())
        return fail(tr("The built-in report layout cannot be deleted."));
    if (!m_ready || QUuid(layoutId).isNull())
        return fail(tr("Only saved custom report layouts can be deleted in a ready workspace."));
    if (!transact([&]() {
            QSqlQuery query(m_database);
            query.prepare("DELETE FROM saved_report_layouts WHERE id=?");
            query.addBindValue(layoutId);
            if (!query.exec() || query.numRowsAffected() != 1)
                return fail(tr("Cannot delete the saved report layout: %1").arg(query.lastError().text()));
            return true;
        }))
        return false;
    return reload();
}

Workspace::TimelineRead Workspace::prepareRecordingTimeline(const QString& measurementId,
                                                            const QString& measurementPointId, double fromSeconds,
                                                            double toSeconds, int maxBuckets)
{
    clearError();
    TimelineRead read;
    read.fromSeconds = fromSeconds;
    read.toSeconds = toSeconds;
    read.maxBuckets = maxBuckets;
    const auto measurement = std::find_if(m_measurements.cbegin(), m_measurements.cend(), [&](const QVariant& entry) {
        return entry.toMap().value("id").toString() == measurementId;
    });
    if (!m_ready || measurement == m_measurements.cend() || measurement->toMap().value("state") != "recorded") {
        fail(tr("Select a verified recording to view its archive."));
        read.error = m_lastError;
        return read;
    }
    const auto evidence = measurement->toMap().value("recordingEvidence").toMap();
    const auto points = evidence.value("points").toList();
    const auto point = std::find_if(points.cbegin(), points.cend(), [&](const QVariant& entry) {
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

QVariantMap Workspace::readRecordingTimeline(const TimelineRead& read)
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

QVariantMap Workspace::completeRecordingTimeline(const QVariantMap& result)
{
    if (!result.contains("readError"))
        return result;
    fail(tr("Cannot read the verified timeline: %1").arg(result.value("readError").toString()));
    return {{"error", m_lastError}};
}

QVariantMap Workspace::recordingTimeline(const QString& measurementId, const QString& measurementPointId,
                                         double fromSeconds, double toSeconds, int maxBuckets)
{
    return completeRecordingTimeline(readRecordingTimeline(
        prepareRecordingTimeline(measurementId, measurementPointId, fromSeconds, toSeconds, maxBuckets)));
}

bool Workspace::resolveClippingDirectory(const QString& measurementId, const QString& measurementPointId,
                                         QString& state, QString& directory)
{
    const auto measurement = std::find_if(m_measurements.cbegin(), m_measurements.cend(), [&](const QVariant& entry) {
        return entry.toMap().value("id").toString() == measurementId;
    });
    state = measurement == m_measurements.cend() ? QString() : measurement->toMap().value("state").toString();
    if (!m_ready || (state != "recording-requested" && state != "recorded") || QUuid(measurementPointId).isNull() ||
        QUuid(measurementPointId).toString(QUuid::WithoutBraces) != measurementPointId) {
        fail(tr("Select a recorded measurement point."));
        return false;
    }
    const auto root =
        state == "recorded"
            ? measurement->toMap().value("recordingEvidence").toMap().value("directory").toString()
            : QDir(QFileInfo(m_databasePath).canonicalPath()).filePath("worker/recordings/" + measurementId);
    directory = QDir(root).filePath(measurementPointId);
    return true;
}

QVariantMap Workspace::clippingEvents(const QString& measurementId, const QString& measurementPointId)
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

QString Workspace::clippingEventsAsync(const QString& measurementId, const QString& measurementPointId)
{
    clearError();
    QString state, directory;
    if (!resolveClippingDirectory(measurementId, measurementPointId, state, directory))
        return {};
    // A running scan is not an error: the caller polls again, and a workspace error would flash in unrelated dialogs.
    if (m_clippingScansRunning >= 1)
        return {};
    const bool live = state == "recording-requested";
    const auto requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (live && !QFileInfo::exists(directory)) {
        QMetaObject::invokeMethod(
            this,
            [this, requestId]() {
                emit clippingEventsFinished(requestId, {{"events", QVariantList()}, {"error", QString()}});
            },
            Qt::QueuedConnection);
        return requestId;
    }
    // The cursor travels with the scan and returns through the watcher, so the
    // cached copy is never touched from the pool thread.
    auto scan = std::make_shared<storage::TimeSeriesArchive::ClippingScan>(
        live ? m_clippingScans.value(directory) : storage::TimeSeriesArchive::ClippingScan{});
    auto promise = std::make_shared<QPromise<QVariantMap>>();
    promise->start();
    auto* watcher = new QFutureWatcher<QVariantMap>(this);
    ++m_clippingScansRunning;
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, this,
            [this, watcher, requestId, measurementId, state, directory, live, scan]() {
                const auto result = watcher->result();
                --m_clippingScansRunning;
                watcher->deleteLater();
                const auto current =
                    std::find_if(m_measurements.cbegin(), m_measurements.cend(), [&](const QVariant& entry) {
                        return entry.toMap().value("id").toString() == measurementId;
                    });
                const bool unchanged =
                    m_ready && current != m_measurements.cend() && current->toMap().value("state").toString() == state;
                if (live) {
                    if (unchanged && result.value("error").toString().isEmpty())
                        m_clippingScans.insert(directory, *scan);
                    else
                        m_clippingScans.remove(directory);
                    while (m_clippingScans.size() > 8)
                        m_clippingScans.erase(m_clippingScans.cbegin());
                }
                emit clippingEventsFinished(
                    requestId,
                    unchanged ? result
                              : QVariantMap{{"error", tr("The measurement changed during the clipping scan. Retry.")}});
            });
    watcher->setFuture(promise->future());
    QThreadPool::globalInstance()->start([promise, scan, directory]() {
        QString error;
        if (!storage::TimeSeriesArchive::scanClippingEvents(directory, *scan, error)) {
            promise->addResult(QVariantMap{{"error", tr("Cannot read the clipping events: %1").arg(error)}});
        } else {
            promise->addResult(QVariantMap{{"events", scan->occurrences().toVariantList()}, {"error", QString()}});
        }
        promise->finish();
    });
    return requestId;
}

namespace
{

bool reportMeasurementMatchesState(const QJsonObject& measurement, bool recorded)
{
    const auto state = measurement.value("state").toString();
    return !(recorded ? state != "recorded" || measurement.value("recordingEvidence").toObject().isEmpty()
                      : (state != "preparing" && state != "cancelled") || measurement.value("recording").toBool());
}

bool reportFieldChecksSupported(const QJsonObject& measurement, bool recorded)
{
    for (const auto& point : measurement.value("points").toArray()) {
        for (const auto& check : point.toObject().value("checks").toArray()) {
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

bool readReportJobName(QSqlDatabase& database, const QString& jobId, QString& jobName, QString& error)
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

bool readReportJobDetails(QSqlDatabase& database, const QString& jobId, QJsonObject& details, QString& error)
{
    QSqlQuery job(database);
    job.prepare("SELECT venue,client FROM jobs WHERE id=?");
    job.addBindValue(jobId);
    if (!job.exec() || !job.next()) {
        error = Workspace::tr("Cannot read the report's measurement job: %1").arg(job.lastError().text());
        return false;
    }
    details = {{"venue", job.value(0).toString()}, {"client", job.value(1).toString()}};
    return true;
}

bool readReportJournal(QSqlDatabase& database, const QString& jobId, const QString& measurementId, QJsonArray& journal,
                       QString& error)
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
                                       {"kind", events.value(1).toString()},
                                       {"utc", events.value(2).toString()},
                                       {"payload", payload.object()}});
    }
    if (events.lastError().isValid()) {
        error = Workspace::tr("Cannot finish reading the report journal: %1").arg(events.lastError().text());
        return false;
    }
    return true;
}

QJsonObject reportSnapshotBase(const QJsonObject& measurement, const QString& language, bool recorded,
                               const QString& jobName, const QJsonArray& journal)
{
    const auto version = QCoreApplication::applicationVersion();
    return {{"schema", 1},
            {"kind", "unvalidated-measurement-report"},
            {"reportId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
            {"createdUtc", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
            {"language", language},
            {"assessment", "unvalidated"},
            {"release", "draft"},
            {"measurementDataAvailable", recorded},
            {"originalArchivesIncluded", false},
            {"software", QJsonObject{{"name", "OpenForkMeasure"},
                                     {"version", version.isEmpty() ? QJsonValue() : QJsonValue(version)},
                                     {"qtVersion", qVersion()}}},
            {"job", QJsonObject{{"id", measurement.value("jobId")}, {"name", jobName}}},
            {"measurement", measurement},
            {"journal", journal}};
}

// Verifies the frozen archive against the recording evidence before deriving the timeline from it.
bool reportPointTimeline(const QString& measurementId, const QJsonObject& evidence, const QJsonObject& point,
                         quint64 binSeconds, QJsonObject& timeline, QString& error)
{
    const auto id = point.value("id").toString();
    const auto path = QDir(evidence.value("directory").toString()).filePath(id);
    if (!QFileInfo::exists(path)) {
        timeline = QJsonObject{{"id", id},
                               {"available", false},
                               {"reason", "Original archive unavailable; frozen summary results are retained."}};
        return true;
    }
    storage::TimeSeriesArchive archive(path,
                                       {QUuid(measurementId), QUuid(id), quint32(point.value("sampleRate").toInt()),
                                        point.value("pascalsPerFullScale").toDouble()});
    if (!archive.open()) {
        error = Workspace::tr("Cannot verify the report timeline archive: %1").arg(archive.lastError());
        return false;
    }
    const auto recovery = archive.recovery();
    if (!archive.closure() ||
        QString::fromLatin1(recovery.lastDigest.toHex()) != point.value("lastDigest").toString() ||
        QString::number(recovery.chunkCount) != point.value("chunkCount").toString()) {
        error = Workspace::tr("The report timeline archive differs from the frozen recording evidence.");
        return false;
    }
    QString readError;
    if (!archive.reportTimeline(timeline, readError, binSeconds)) {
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

bool reportTimelines(const QString& measurementId, const QJsonObject& measurement, quint64 binSeconds,
                     QJsonArray& timelines, QString& error)
{
    const auto evidence = measurement.value("recordingEvidence").toObject();
    for (const auto& value : evidence.value("points").toArray()) {
        QJsonObject timeline;
        if (!reportPointTimeline(measurementId, evidence, value.toObject(), binSeconds, timeline, error))
            return false;
        timelines.append(timeline);
    }
    return true;
}

} // namespace

bool Workspace::readExportSource(const QString& measurementId, bool recorded, QVariantMap& measurement,
                                 QString& jobName)
{
    QVariantList measurements;
    if (!loadMeasurements(measurements, measurementId))
        return false;
    if (measurements.size() != 1)
        return fail(tr("Select an existing individual measurement preparation."));
    measurement = measurements.first().toMap();
    if (!reportMeasurementMatchesState(QJsonObject::fromVariantMap(measurement), recorded))
        return fail(tr("The selected export does not match this measurement's verified evidence state."));
    QString error;
    return readReportJobName(m_database, measurement.value("jobId").toString(), jobName, error) || fail(error);
}

bool Workspace::measurementReportBase(const QString& measurementId, const QString& language, bool recorded,
                                      QJsonObject& snapshot, QVariantMap& measurement)
{
    return transact([&]() {
        QString jobName, error;
        if (!readExportSource(measurementId, recorded, measurement, jobName))
            return false;
        const auto frozen = QJsonObject::fromVariantMap(measurement);
        if (!reportFieldChecksSupported(frozen, recorded))
            return fail(tr("A field-check record is not supported by this measurement report."));
        QJsonArray journal;
        if (!readReportJournal(m_database, frozen.value("jobId").toString(), measurementId, journal, error))
            return fail(error);
        QJsonObject details;
        if (!readReportJobDetails(m_database, frozen.value("jobId").toString(), details, error))
            return fail(error);
        snapshot = reportSnapshotBase(frozen, language, recorded, jobName, journal);
        auto job = snapshot.value("job").toObject();
        for (auto it = details.begin(); it != details.end(); ++it)
            job.insert(it.key(), it.value());
        snapshot["job"] = job;
        return true;
    });
}

// Everything the worker phase needs, copied out of the workspace so that phase never touches it.
struct ReportExportJob {
    ExportKind kind = ExportKind::Report;
    QString measurementId;
    QString jobId;
    QString language;
    report::ReportLayout layout;
    QString targetPath;
    QString baseName;
    QString createdUtc;
    bool recorded = false;
    // Only a report has a snapshot.
    QJsonObject snapshot;
    QVariantMap measurement;
    QMap<QString, QSet<QString>> clipSelection;
    QMap<QString, storage::EventAudioInventory> inventories;
    std::shared_ptr<QTemporaryDir> staging;
    // Filled by the worker phase.
    QByteArray snapshotDigest;
    int pages = 0;
    QJsonArray files;
    QJsonArray audioClips;
    QJsonObject manifest;

    QString snapshotName() const { return baseName + QStringLiteral(".json"); }
    QString pdfName() const { return baseName + QStringLiteral(".pdf"); }
    bool isReport() const { return kind == ExportKind::Report; }
};

namespace
{

bool parseEventClipSelection(const QVariantList& clips, QMap<QString, QSet<QString>>& selected)
{
    const auto canonicalId = [](const QString& id) {
        return !QUuid(id).isNull() && QUuid(id).toString(QUuid::WithoutBraces) == id;
    };
    for (const auto& entry : clips) {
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
    std::function<bool(const QString& measurementPointId, storage::EventAudioInventory& inventory, QString& state)>;

// An empty error means the loader already reported the failure.
bool loadFrozenEventAudioInventories(const QMap<QString, QSet<QString>>& selected,
                                     const EventAudioInventoryLoader& load,
                                     QMap<QString, storage::EventAudioInventory>& inventories, QString& error)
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
        for (const auto& id : it.value()) {
            if (!inventory.frozenDigests.contains(id)) {
                error = Workspace::tr("A selected event clip is not in the frozen recording inventory.");
                return false;
            }
        }
        inventories.insert(it.key(), inventory);
    }
    return true;
}

// Clip files keep their archive names (event-<clip ID>.wav and .ofmea); the report does not rename them.
bool stageEventAudioPoint(const QString& stagingPath, const QString& measurementPointId, const QSet<QString>& clipIds,
                          const storage::EventAudioInventory& inventory, QJsonArray& files, QJsonArray& exportedClips,
                          QString& error)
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
    for (const auto& id : std::as_const(ids)) {
        const auto event = std::find_if(events.cbegin(), events.cend(), [&](const storage::EventAudioEvidence& item) {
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
        for (const auto& value : copied) {
            auto file = value.toObject();
            file["path"] = "event-audio/" + measurementPointId + "/" + file.value("path").toString();
            files.append(file);
        }
        exportedClips.append(QJsonObject{{"measurementPointId", measurementPointId},
                                         {"clipId", id},
                                         {"state", event->metadata.value("state")},
                                         {"integrity", "verified-copy"},
                                         {"samplesSha256", event->metadata.value("samplesSha256")},
                                         {"metadataSha256", QString::fromLatin1(event->metadataDigest.toHex())},
                                         {"linkProblem", event->linkProblem}});
    }
    return true;
}

QString writeReportFile(const QString& path, const QString& name, const QByteArray& bytes)
{
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        return Workspace::tr("Cannot write report file %1: %2").arg(name, file.errorString());
    return {};
}

QString writeReportPdf(const QString& path, const QJsonObject& snapshot, const QByteArray& snapshotDigest,
                       const report::ReportLayout& layout, int& pages)
{
    QSaveFile pdf(path);
    pdf.setDirectWriteFallback(false);
    QString error;
    if (!pdf.open(QIODevice::WriteOnly))
        return Workspace::tr("Cannot create the PDF: %1").arg(pdf.errorString());
    if (!report::writeMeasurementReportPdf(pdf, snapshot, snapshotDigest, layout, pages, error))
        return Workspace::tr("Cannot render the PDF: %1").arg(error);
    if (!pdf.commit())
        return Workspace::tr("Cannot commit the PDF: %1").arg(pdf.errorString());
    return {};
}

QString hashStagedReportFiles(const QTemporaryDir& staging, const QStringList& names, QJsonArray& files)
{
    for (const auto& name : names) {
        QFile file(staging.filePath(name));
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file))
            return Workspace::tr("Cannot verify exported file %1: %2").arg(name, file.errorString());
        files.append(QJsonObject{{"path", name},
                                 {"bytes", QString::number(file.size())},
                                 {"sha256", QString::fromLatin1(hash.result().toHex())}});
    }
    return {};
}

bool removeUnjournaledReport(const QString& published, const QJsonArray& files, const QJsonArray& audioClips)
{
    bool removed = true;
    for (const auto& entry : files)
        removed = QFile::remove(QDir(published).filePath(entry.toObject().value("path").toString())) && removed;
    removed = QFile::remove(QDir(published).filePath("manifest.json")) && removed;
    QSet<QString> pointIds;
    for (const auto& clip : audioClips)
        pointIds.insert(clip.toObject().value("measurementPointId").toString());
    for (const auto& measurementPointId : std::as_const(pointIds))
        removed = QDir().rmdir(QDir(published).filePath("event-audio/" + measurementPointId)) && removed;
    if (!audioClips.isEmpty())
        removed = QDir().rmdir(QDir(published).filePath("event-audio")) && removed;
    return QDir().rmdir(published) && removed;
}

QString exportRequestError(ExportKind kind, const QUrl& directory, const QFileInfo& target, const QString& language)
{
    if (kind == ExportKind::Report && !report::isAvailableLanguage(language))
        return Workspace::tr("Select a supported language for the report.");
    if (!directory.isLocalFile() || directory.hasQuery() || directory.hasFragment() || !target.isAbsolute() ||
        !target.isDir())
        return Workspace::tr("Select an existing local export directory.");
    return {};
}

// Worker phase: stages the verified event clips inside the report staging directory.
QString stageReportEventAudio(ReportExportJob& job)
{
    const auto root = job.staging->filePath("event-audio");
    if (!QDir().mkdir(root))
        return Workspace::tr("Cannot create the event-audio export staging directory.");
    QJsonArray files;
    for (auto it = job.clipSelection.cbegin(); it != job.clipSelection.cend(); ++it) {
        QString error;
        if (!stageEventAudioPoint(root, it.key(), it.value(), job.inventories.value(it.key()), files, job.audioClips,
                                  error))
            return error;
    }
    job.files = files;
    return {};
}

QString writeReportBundle(ReportExportJob& job)
{
    const auto snapshotBytes = QJsonDocument(job.snapshot).toJson(QJsonDocument::Compact);
    job.snapshotDigest = QCryptographicHash::hash(snapshotBytes, QCryptographicHash::Sha256).toHex();
    auto error = writeReportFile(job.staging->filePath(job.snapshotName()), job.snapshotName(), snapshotBytes);
    if (error.isEmpty())
        error = writeReportPdf(job.staging->filePath(job.pdfName()), job.snapshot, job.snapshotDigest, job.layout,
                               job.pages);
    QJsonArray hashed;
    if (error.isEmpty())
        error = hashStagedReportFiles(*job.staging, {job.snapshotName(), job.pdfName()}, hashed);
    if (!error.isEmpty())
        return error;
    for (const auto& file : std::as_const(job.files))
        hashed.append(file);
    job.files = hashed;
    return {};
}

QJsonObject exportManifest(const ReportExportJob& job)
{
    if (job.isReport())
        return {{"schema", 1},
                {"kind", "unvalidated-measurement-report-bundle"},
                {"reportId", job.snapshot.value("reportId")},
                {"snapshotSha256", QString::fromLatin1(job.snapshotDigest)},
                {"rendering", QJsonObject{{"templateSet", report::templateSetId()},
                                          {"templateSha256", QString::fromLatin1(report::templateSetDigest())},
                                          {"catalogSha256", QString::fromLatin1(report::catalogDigest(job.language))},
                                          {"language", job.language},
                                          {"layoutId", job.layout.id()},
                                          {"layoutSha256", QString::fromLatin1(job.layout.sha256())},
                                          {"layout", job.layout.toJson()}}},
                {"pdfPages", job.pages},
                {"files", job.files},
                {"signed", false}};
    return {{"schema", 1},
            {"kind", "measurement-event-audio-bundle"},
            {"measurementId", job.measurementId},
            {"createdUtc", job.createdUtc},
            {"eventClips", job.audioClips},
            {"files", job.files},
            {"signed", false}};
}

QString writeExportManifest(ReportExportJob& job)
{
    job.manifest = exportManifest(job);
    const auto error = writeReportFile(job.staging->filePath("manifest.json"), "manifest.json",
                                       QJsonDocument(job.manifest).toJson(QJsonDocument::Indented));
    if (!error.isEmpty())
        return error;
    QString failedPath;
    if (!report::applyPublishPermissions(job.staging->path(), failedPath))
        return Workspace::tr("Cannot set the permissions of %1.").arg(failedPath);
    return {};
}

// Worker phase: reads the archives, renders and hashes everything in the staging directory. It uses only
// the job, never the workspace or its database, so it runs on a pool thread or inline.
QString stageReport(ReportExportJob& job)
{
    if (job.isReport() && job.recorded) {
        QJsonArray timelines;
        QString error;
        if (!reportTimelines(job.measurementId, job.snapshot.value("measurement").toObject(),
                             quint64(job.layout.historySeconds()), timelines, error))
            return error;
        job.snapshot["reportTimelines"] = timelines;
    }
    if (!job.clipSelection.isEmpty()) {
        if (const auto error = stageReportEventAudio(job); !error.isEmpty())
            return error;
        if (job.isReport())
            job.snapshot["exportedEventClips"] = job.audioClips;
    }
    if (job.isReport()) {
        if (const auto error = writeReportBundle(job); !error.isEmpty())
            return error;
    }
    return writeExportManifest(job);
}

} // namespace

bool Workspace::prepareReportEventAudio(const QString& measurementId, const QVariantList& clips, ReportExportJob& job)
{
    if (!job.recorded || clips.isEmpty() || clips.size() > 4096) {
        fail(job.recorded ? tr("Select 1-4096 event clips.")
                          : tr("Select a verified stopped recording for event-audio export."));
        return false;
    }
    if (!parseEventClipSelection(clips, job.clipSelection)) {
        fail(tr("Each selected event clip must have a unique point and clip ID."));
        return false;
    }
    QString inventoryError;
    const auto loadInventory = [&](const QString& measurementPointId, storage::EventAudioInventory& inventory,
                                   QString& state) {
        return eventAudioInventory(measurementId, measurementPointId, inventory, state);
    };
    if (!loadFrozenEventAudioInventories(job.clipSelection, loadInventory, job.inventories, inventoryError)) {
        if (!inventoryError.isEmpty())
            fail(inventoryError);
        return false;
    }
    return true;
}

// Freezes the measurement a report or an event-audio export is made from; a report also snapshots it.
bool Workspace::prepareExportSource(ReportExportJob& job)
{
    if (job.isReport()) {
        if (!measurementReportBase(job.measurementId, job.language, job.recorded, job.snapshot, job.measurement))
            return false;
        job.createdUtc = job.snapshot.value("createdUtc").toString();
        job.jobId = job.snapshot.value("job").toObject().value("id").toString();
        job.baseName = report::reportBaseName(job.snapshot.value("job").toObject().value("name").toString(),
                                              job.measurement.value("displayName").toString(), job.createdUtc);
        return true;
    }
    QString jobName;
    if (!transact([&]() { return readExportSource(job.measurementId, true, job.measurement, jobName); }))
        return false;
    job.createdUtc = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    job.jobId = job.measurement.value("jobId").toString();
    job.baseName = report::reportBaseName(jobName, job.measurement.value("displayName").toString(), job.createdUtc,
                                          QStringLiteral("events"));
    return true;
}

std::shared_ptr<ReportExportJob> Workspace::prepareReportExport(ExportKind kind, const QString& measurementId,
                                                                const QUrl& directory, const QString& language,
                                                                bool recorded, const QVariantList& clips,
                                                                const QString& layoutId)
{
    clearError();
    if (!m_ready || m_reportExports) {
        fail(m_ready ? tr("An export is already running.") : tr("The workspace is not ready."));
        return {};
    }
    const QFileInfo target(directory.toLocalFile());
    if (const auto requestError = exportRequestError(kind, directory, target, language); !requestError.isEmpty()) {
        fail(requestError);
        return {};
    }
    if (measurementId.isEmpty()) {
        fail(tr("Select an existing individual measurement preparation."));
        return {};
    }
    auto job = std::make_shared<ReportExportJob>();
    if (kind == ExportKind::Report && !resolveReportLayout(layoutId, job->layout))
        return {};
    job->kind = kind;
    job->measurementId = measurementId;
    job->language = language;
    job->recorded = recorded || kind == ExportKind::EventAudio;
    job->targetPath = target.canonicalFilePath();
    if (!prepareExportSource(*job) ||
        ((!clips.isEmpty() || kind == ExportKind::EventAudio) && !prepareReportEventAudio(measurementId, clips, *job)))
        return {};
    if (job->isReport())
        job->snapshot["eventAudioIncluded"] = !clips.isEmpty();
    job->staging = std::make_shared<QTemporaryDir>(QDir(job->targetPath).filePath(".ofm-report-XXXXXX"));
    if (!job->staging->isValid()) {
        fail(tr("Cannot create the export staging directory."));
        return {};
    }
    return job;
}

bool Workspace::reportSourceUnchanged(const ReportExportJob& job)
{
    QVariantList current;
    return m_ready && loadMeasurements(current, job.measurementId) && current.size() == 1 &&
           current.first().toMap() == job.measurement;
}

// The journal entry is the last step of publishing; without it the published folder is rolled back.
bool Workspace::journalExport(const ReportExportJob& job)
{
    if (!job.isReport()) {
        return transact([&]() {
            return appendEvent(job.jobId, "measurement-event-audio-exported",
                               {{"measurementId", job.measurementId}, {"manifest", job.manifest}});
        });
    }
    return transact([&]() {
        return appendEvent(job.jobId, "measurement-report-exported",
                           {{"measurementId", job.measurementId},
                            {"reportId", job.snapshot.value("reportId").toString()},
                            {"language", job.language},
                            {"snapshotSha256", QString::fromLatin1(job.snapshotDigest)},
                            {"manifest", job.manifest}});
    });
}

QVariantMap Workspace::publishReport(ReportExportJob& job, const QString& stagingError)
{
    const bool report = job.isReport();
    const auto failed = [this](const QString& message) {
        fail(message);
        return QVariantMap{{"error", message}};
    };
    if (!stagingError.isEmpty())
        return failed(stagingError);
    if (!reportSourceUnchanged(job))
        return failed(report ? tr("The measurement changed during the report export. Retry.")
                             : tr("The measurement changed during the event-audio export. Retry."));
    const auto published = report::claimUniqueDirectory(
        job.targetPath, job.baseName, [&job](const QString& path) { return QDir().rename(job.staging->path(), path); });
    if (published.isEmpty())
        return failed(report ? tr("Cannot publish the complete report directory. No report was exported.")
                             : tr("Cannot publish the complete event-audio directory. No event audio was exported."));
    job.staging->setAutoRemove(false);
    if (!journalExport(job)) {
        const auto journalError = m_lastError;
        const bool removed = removeUnjournaledReport(published, job.files, job.audioClips);
        const auto what = report ? tr("Report export") : tr("Event-audio export");
        return failed(
            removed
                ? tr("%1 was rolled back because its journal entry failed: %2").arg(what, journalError)
                : tr("%1 journal failed: %2. Unjournaled files remain at %3; inspect them before using or removing them.")
                      .arg(what, journalError, published));
    }
    QVariantMap result{{"kind", report ? "report" : "event-audio"},
                       {"directory", QUrl::fromLocalFile(published)},
                       {"clipCount", static_cast<int>(job.audioClips.size())}};
    if (!report)
        return result;
    result["reportId"] = job.snapshot.value("reportId").toString();
    result["pdf"] = QUrl::fromLocalFile(QDir(published).filePath(job.pdfName()));
    result["snapshot"] = QUrl::fromLocalFile(QDir(published).filePath(job.snapshotName()));
    result["snapshotSha256"] = QString::fromLatin1(job.snapshotDigest);
    result["pages"] = job.pages;
    result["eventAudioIncluded"] = !job.clipSelection.isEmpty();
    return result;
}

bool Workspace::reportExportRunning() const
{
    return m_reportExports > 0;
}

void Workspace::setExportStagingHook(std::function<void()> hook)
{
    m_exportStagingHook = std::move(hook);
}

QString Workspace::startExport(const std::shared_ptr<ReportExportJob>& job)
{
    if (!job)
        return {};
    const auto requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto promise = std::make_shared<QPromise<QString>>();
    promise->start();
    auto* watcher = new QFutureWatcher<QString>(this);
    ++m_reportExports;
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, job, requestId]() {
        const auto stagingError = watcher->result();
        watcher->deleteLater();
        --m_reportExports;
        emit reportExportFinished(requestId, publishReport(*job, stagingError));
    });
    watcher->setFuture(promise->future());
    m_exportPool.start([promise, job, hook = m_exportStagingHook]() {
        if (hook)
            hook();
        promise->addResult(stageReport(*job));
        promise->finish();
    });
    return requestId;
}

QString Workspace::exportReportAsync(const QString& measurementId, const QUrl& directory, const QString& language,
                                     bool recorded, const QVariantList& clips, const QString& layoutId)
{
    return startExport(
        prepareReportExport(ExportKind::Report, measurementId, directory, language, recorded, clips, layoutId));
}

QString Workspace::exportEventAudioAsync(const QString& measurementId, const QUrl& directory, const QVariantList& clips)
{
    return startExport(prepareReportExport(ExportKind::EventAudio, measurementId, directory, {}, true, clips));
}

bool Workspace::appendExportableClips(const QString& measurementId, const QVariantMap& point, QVariantList& clips)
{
    const auto evidenceClips = point.value("eventAudio").toMap().value("clips").toList();
    if (evidenceClips.isEmpty())
        return true;
    const auto measurementPointId = point.value("id").toString();
    storage::EventAudioInventory inventory;
    QString state;
    if (!eventAudioInventory(measurementId, measurementPointId, inventory, state))
        return false;
    for (const auto& entry : evidenceClips) {
        const auto clip = entry.toMap();
        const auto id = clip.value("id").toString();
        if (clip.value("audioCreated").toBool() && inventory.frozenDigests.contains(id) &&
            (clip.value("state") == "complete" || clip.value("state") == "partial"))
            clips.append(QVariantMap{{"measurementPointId", measurementPointId}, {"clipId", id}});
    }
    return true;
}

QVariantMap Workspace::exportableEventClips(const QString& measurementId)
{
    clearError();
    const auto measurement = std::find_if(m_measurements.cbegin(), m_measurements.cend(), [&](const QVariant& entry) {
        return entry.toMap().value("id").toString() == measurementId;
    });
    QVariantList clips;
    if (m_ready && measurement != m_measurements.cend() && measurement->toMap().value("state") == "recorded") {
        const auto points = measurement->toMap().value("recordingEvidence").toMap().value("points").toList();
        for (const auto& point : points) {
            if (!appendExportableClips(measurementId, point.toMap(), clips))
                return {{"clips", QVariantList()}, {"count", 0}, {"error", m_lastError}};
        }
    }
    const auto count = static_cast<int>(clips.size());
    if (count > 4096) {
        fail(
            tr("This recording has %1 event clips; at most 4096 can be exported at once. Select clips in Events instead.")
                .arg(count));
        return {{"clips", QVariantList()}, {"count", count}, {"error", m_lastError}};
    }
    return {{"clips", clips}, {"count", count}, {"error", QString()}};
}

QVariantMap Workspace::exportReportBlocking(const QString& measurementId, const QUrl& directory,
                                            const QString& language, bool recorded, const QString& layoutId)
{
    const auto job =
        prepareReportExport(ExportKind::Report, measurementId, directory, language, recorded, {}, layoutId);
    if (!job)
        return {};
    const auto result = publishReport(*job, stageReport(*job));
    return result.contains("error") ? QVariantMap() : result;
}

QVariantMap Workspace::exportMeasurementReport(const QString& measurementId, const QUrl& directory,
                                               const QString& language, const QString& layoutId)
{
    return exportReportBlocking(measurementId, directory, language, false, layoutId);
}

QVariantMap Workspace::exportRecordedReport(const QString& measurementId, const QUrl& directory,
                                            const QString& language, const QString& layoutId)
{
    return exportReportBlocking(measurementId, directory, language, true, layoutId);
}

} // namespace workspace
