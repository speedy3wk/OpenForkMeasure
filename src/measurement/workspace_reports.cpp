#include "workspace.h"
#include "report/preparationreport.h"
#include "storage/timeseriesarchive.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QUuid>
#include <algorithm>

namespace soundlevel {

QVariantMap Workspace::recordingTimeline(const QString &sessionId, const QString &pointId,
                                        double fromSeconds, double toSeconds, int maxBuckets)
{
    clearError();
    const auto session = std::find_if(m_sessions.cbegin(), m_sessions.cend(), [&](const QVariant &entry) {
        return entry.toMap().value("id").toString() == sessionId;
    });
    if (!m_ready || session == m_sessions.cend() || session->toMap().value("state") != "recorded") {
        fail(tr("Select a verified recording to view its archive."));
        return {{"error", m_lastError}};
    }
    const auto evidence = session->toMap().value("recordingEvidence").toMap();
    const auto points = evidence.value("points").toList();
    const auto point = std::find_if(points.cbegin(), points.cend(), [&](const QVariant &entry) {
        return entry.toMap().value("id").toString() == pointId;
    });
    if (point == points.cend()) {
        fail(tr("Select a point from this verified recording."));
        return {{"error", m_lastError}};
    }
    const auto digest = QByteArray::fromHex(point->toMap().value("lastDigest").toString().toLatin1());
    if (digest.size() != 32) {
        fail(tr("The frozen recording archive digest is invalid."));
        return {{"error", m_lastError}};
    }
    QJsonArray intervals;
    QString error;
    if (!TimeSeriesArchive::timeline(QDir(evidence.value("directory").toString()).filePath(pointId),
                                    fromSeconds, toSeconds, maxBuckets, intervals, error, digest)) {
        fail(tr("Cannot read the verified timeline: %1").arg(error));
        return {{"error", m_lastError}};
    }
    return {{"intervals", intervals.toVariantList()}, {"error", QString()}};
}

bool Workspace::preparationReportSnapshot(const QString &sessionId, const QString &language, QJsonObject &snapshot,
                                          bool recorded)
{
    return transact([&]() {
        QVariantList sessions;
        if (!loadSessions(sessions, sessionId))
            return false;
        if (sessions.size() != 1)
            return fail(tr("Select an existing individual measurement preparation."));
        const auto session = QJsonObject::fromVariantMap(sessions.first().toMap());
        const auto state = session.value("state").toString();
        if (recorded ? state != "recorded" || session.value("recordingEvidence").toObject().isEmpty() :
            (state != "preparing" && state != "cancelled") || session.value("recording").toBool())
            return fail(tr("The selected report does not match this session's verified evidence state."));
        for (const auto &point : session.value("points").toArray()) {
            for (const auto &check : point.toObject().value("checks").toArray()) {
                const auto observation = check.toObject().value("observation").toObject();
                const auto kind = observation.value("kind").toString();
                if ((kind != "external-observation" && kind != "captured-observation") ||
                    (observation.value("phase").toString() != "pre" &&
                     (!recorded || observation.value("phase").toString() != "post")) ||
                    observation.value("assessment").toString() != "unassessed")
                    return fail(tr("A field-check record is not supported by this preparation report."));
            }
        }
        QSqlQuery job(m_database);
        job.prepare("SELECT name FROM jobs WHERE id=?");
        job.addBindValue(session.value("jobId").toString());
        if (!job.exec() || !job.next())
            return fail(tr("Cannot read the report's measurement job: %1").arg(job.lastError().text()));
        const auto jobName = job.value(0).toString();
        job.finish();
        QSqlQuery events(m_database);
        events.prepare("SELECT sequence,kind,utc,payload FROM events WHERE job_id=? ORDER BY sequence");
        events.addBindValue(session.value("jobId").toString());
        if (!events.exec())
            return fail(tr("Cannot read the report journal: %1").arg(events.lastError().text()));
        QJsonArray journal;
        while (events.next()) {
            QJsonParseError error;
            const auto payload = QJsonDocument::fromJson(events.value(3).toString().toUtf8(), &error);
            if (error.error != QJsonParseError::NoError || !payload.isObject())
                return fail(tr("The report journal contains a damaged event."));
            if (payload.object().value("sessionId").toString() == sessionId)
                journal.append(QJsonObject{{"sequence", events.value(0).toString()},
                                           {"kind", events.value(1).toString()}, {"utc", events.value(2).toString()},
                                           {"payload", payload.object()}});
        }
        if (events.lastError().isValid())
            return fail(tr("Cannot finish reading the report journal: %1").arg(events.lastError().text()));
        const auto version = QCoreApplication::applicationVersion();
        snapshot = {{"schema", 1}, {"kind", recorded ? "unvalidated-recording-report" : "unvalidated-preparation-report"},
                    {"reportId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                    {"createdUtc", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                    {"language", language}, {"assessment", "unvalidated"}, {"release", "draft"},
                    {"measurementDataAvailable", recorded}, {"originalArchivesIncluded", false},
                    {"software", QJsonObject{{"name", "OpenForkMeasure"},
                                             {"version", version.isEmpty() ? QJsonValue() : QJsonValue(version)},
                                             {"qtVersion", qVersion()}}},
                    {"job", QJsonObject{{"id", session.value("jobId")}, {"name", jobName}}},
                    {"session", session}, {"journal", journal}};
        if (recorded) {
            QJsonArray timelines;
            const auto evidence = session.value("recordingEvidence").toObject();
            for (const auto &value : evidence.value("points").toArray()) {
                const auto point = value.toObject();
                const auto id = point.value("id").toString();
                const auto path = QDir(evidence.value("directory").toString()).filePath(id);
                if (!QFileInfo::exists(path)) {
                    timelines.append(QJsonObject{{"id", id}, {"available", false},
                        {"reason", "Original archive unavailable; frozen summary results are retained."}});
                    continue;
                }
                TimeSeriesArchive archive(path, {QUuid(sessionId), QUuid(id),
                    quint32(point.value("sampleRate").toInt()), point.value("pascalsPerFullScale").toDouble()});
                if (!archive.open())
                    return fail(tr("Cannot verify the report timeline archive: %1").arg(archive.lastError()));
                const auto recovery = archive.recovery();
                if (!archive.closure() || QString::fromLatin1(recovery.lastDigest.toHex()) != point.value("lastDigest").toString() ||
                    QString::number(recovery.chunkCount) != point.value("chunkCount").toString())
                    return fail(tr("The report timeline archive differs from the frozen recording evidence."));
                QJsonObject timeline;
                QString error;
                if (!archive.reportTimeline(timeline, error))
                    return fail(tr("Cannot calculate the report timeline: %1").arg(error));
                timeline["id"] = id;
                timeline["available"] = true;
                timelines.append(timeline);
            }
            snapshot["reportTimelines"] = timelines;
        }
        return true;
    });
}

QVariantMap Workspace::exportPreparationReport(const QString &sessionId, const QUrl &directory,
                                               const QString &language)
{
    return exportEvidenceReport(sessionId, directory, language, false);
}

QVariantMap Workspace::exportRecordedReport(const QString &sessionId, const QUrl &directory, const QString &language)
{
    return exportEvidenceReport(sessionId, directory, language, true);
}

QVariantMap Workspace::exportEvidenceReport(const QString &sessionId, const QUrl &directory,
                                           const QString &language, bool recorded)
{
    clearError();
    if (!m_ready) {
        fail(tr("The workspace is not ready."));
        return {};
    }
    if (language != "de" && language != "en") {
        fail(tr("Select German or English for the report."));
        return {};
    }
    const QFileInfo target(directory.toLocalFile());
    if (!directory.isLocalFile() || directory.hasQuery() || directory.hasFragment() ||
        !target.isAbsolute() || !target.isDir()) {
        fail(tr("Select an existing local export directory."));
        return {};
    }
    QJsonObject snapshot;
    if (sessionId.isEmpty() || !preparationReportSnapshot(sessionId, language, snapshot, recorded)) {
        if (sessionId.isEmpty())
            fail(tr("Select an existing individual measurement preparation."));
        return {};
    }
    QTemporaryDir staging(QDir(target.canonicalFilePath()).filePath(".ofm-report-XXXXXX"));
    if (!staging.isValid()) {
        fail(tr("Cannot create the report staging directory."));
        return {};
    }
    const auto snapshotBytes = QJsonDocument(snapshot).toJson(QJsonDocument::Compact);
    const auto snapshotDigest = QCryptographicHash::hash(snapshotBytes, QCryptographicHash::Sha256).toHex();
    const auto writeJson = [&](const QString &name, const QByteArray &bytes) {
        QSaveFile file(staging.filePath(name));
        file.setDirectWriteFallback(false);
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
            return fail(tr("Cannot write report file %1: %2").arg(name, file.errorString()));
        return true;
    };
    if (!writeJson("snapshot.json", snapshotBytes))
        return {};
    int pages = 0;
    {
        QSaveFile pdf(staging.filePath("report.pdf"));
        pdf.setDirectWriteFallback(false);
        QString error;
        if (!pdf.open(QIODevice::WriteOnly)) {
            fail(tr("Cannot create the PDF: %1").arg(pdf.errorString()));
            return {};
        }
        if (!writePreparationPdf(pdf, snapshot, snapshotDigest, pages, error)) {
            fail(tr("Cannot render the PDF: %1").arg(error));
            return {};
        }
        if (!pdf.commit()) {
            fail(tr("Cannot commit the PDF: %1").arg(pdf.errorString()));
            return {};
        }
    }
    QJsonArray files;
    for (const auto *name : {"snapshot.json", "report.pdf"}) {
        QFile file(staging.filePath(name));
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file)) {
            fail(tr("Cannot verify exported file %1: %2").arg(name, file.errorString()));
            return {};
        }
        files.append(QJsonObject{{"path", name}, {"bytes", QString::number(file.size())},
                                  {"sha256", QString::fromLatin1(hash.result().toHex())}});
    }
    const auto reportId = snapshot.value("reportId").toString();
    const QJsonObject manifest{{"schema", 1}, {"kind", recorded ? "unvalidated-recording-bundle" : "unvalidated-preparation-bundle"},
                               {"reportId", reportId}, {"snapshotSha256", QString::fromLatin1(snapshotDigest)},
                               {"pdfPages", pages}, {"files", files}, {"signed", false}};
    if (!writeJson("manifest.json", QJsonDocument(manifest).toJson(QJsonDocument::Indented)))
        return {};
    const auto folderName = (recorded ? "ofm-recording-" : "ofm-preparation-") + reportId;
    const auto published = QDir(target.canonicalFilePath()).filePath(folderName);
    if (!QDir().rename(staging.path(), published)) {
        fail(tr("Cannot publish the complete report directory. No report was exported."));
        return {};
    }
    staging.setAutoRemove(false);
    if (!transact([&]() {
        return appendEvent(snapshot.value("session").toObject().value("jobId").toString(),
                           recorded ? "recording-report-exported" : "preparation-report-exported",
                           {{"sessionId", sessionId}, {"reportId", reportId}, {"language", language},
                            {"snapshotSha256", QString::fromLatin1(snapshotDigest)}, {"manifest", manifest}});
    })) {
        const auto journalError = m_lastError;
        bool removed = true;
        for (const auto *name : {"snapshot.json", "report.pdf", "manifest.json"})
            removed = QFile::remove(QDir(published).filePath(name)) && removed;
        removed = QDir().rmdir(published) && removed;
        fail(removed ? tr("Report export was rolled back because its journal entry failed: %1").arg(journalError) :
                       tr("Report journal failed: %1. Unjournaled files remain at %2; inspect them before using or removing them.")
                           .arg(journalError, published));
        return {};
    }
    return {{"reportId", reportId}, {"directory", QUrl::fromLocalFile(published)},
            {"pdf", QUrl::fromLocalFile(QDir(published).filePath("report.pdf"))},
            {"snapshotSha256", QString::fromLatin1(snapshotDigest)}, {"pages", pages}};
}

} // namespace soundlevel
