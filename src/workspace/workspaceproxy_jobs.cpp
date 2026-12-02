#include "workspaceproxy.h"

#include "workspace.h"
#include "remote/remoteclient.h"
#include "worker/workerclient.h"

namespace workspace
{

bool WorkspaceProxy::ensureDefaultJob()
{
    return runCommand(QStringLiteral("ensureDefaultJob"), QJsonObject::fromVariantMap({}));
}

bool WorkspaceProxy::createJob(const QString& name, const QString& profileId, const QVariantList& assessmentRules,
                               const QString& rationale)
{
    return runCommand(QStringLiteral("createJob"), QJsonObject::fromVariantMap({{"name", name}, {"profileId", profileId}, {"assessmentRules", assessmentRules}, {"rationale", rationale}}));
}

bool WorkspaceProxy::renameJob(const QString& jobId, const QString& name)
{
    return runCommand(QStringLiteral("renameJob"), QJsonObject::fromVariantMap({{"jobId", jobId}, {"name", name}}));
}

bool WorkspaceProxy::updateJobDetails(const QString& jobId, const QString& venue, const QString& client)
{
    return runCommand(QStringLiteral("updateJobDetails"), QJsonObject::fromVariantMap({{"jobId", jobId}, {"venue", venue}, {"client", client}}));
}

bool WorkspaceProxy::updateJobProfile(const QString& jobId, const QString& profileId,
                                      const QVariantList& assessmentRules, const QString& rationale)
{
    return runCommand(QStringLiteral("updateJobProfile"), QJsonObject::fromVariantMap({{"jobId", jobId}, {"profileId", profileId}, {"assessmentRules", assessmentRules}, {"rationale", rationale}}));
}

bool WorkspaceProxy::saveProfile(const QString& name, const QVariantList& assessmentRules, const QString& rationale,
                                 const QString& profileId)
{
    return runCommand(QStringLiteral("saveProfile"), QJsonObject::fromVariantMap({{"name", name}, {"assessmentRules", assessmentRules}, {"rationale", rationale}, {"profileId", profileId}}));
}

bool WorkspaceProxy::deleteProfile(const QString& profileId)
{
    return runCommand(QStringLiteral("deleteProfile"), QJsonObject::fromVariantMap({{"profileId", profileId}}));
}

QVariant WorkspaceProxy::reportLayout(const QString& layoutId)
{
    if (m_remoteHost) {
        const auto id = layoutId.isEmpty() ? QStringLiteral("default") : layoutId;
        const auto layout = m_remoteHost->workspaceSnapshotView()->reportLayoutJson(id);
        return layout.isEmpty() ? QVariant() : QVariant(layout.toVariantMap());
    }
    return m_workspace ? m_workspace->reportLayout(layoutId) : QVariantMap();
}

QString WorkspaceProxy::saveReportLayout(const QVariantMap& layout)
{
    return runPayload(QStringLiteral("saveReportLayout"), QJsonObject::fromVariantMap({{"layout", layout}}))
        .value("layoutId")
        .toString();
}

bool WorkspaceProxy::deleteReportLayout(const QString& layoutId)
{
    return runCommand(QStringLiteral("deleteReportLayout"), QJsonObject::fromVariantMap({{"layoutId", layoutId}}));
}

bool WorkspaceProxy::addPoint(const QString& jobId, const QString& name, const QString& sourceId,
                              const QVariantMap& chain)
{
    return runCommand(QStringLiteral("addPoint"), QJsonObject::fromVariantMap({{"jobId", jobId}, {"name", name}, {"sourceId", sourceId}, {"chain", chain}}));
}

bool WorkspaceProxy::updatePoint(const QString& jobId, const QString& jobPointId, const QString& name,
                                 const QString& sourceId, const QVariantMap& chain)
{
    return runCommand(QStringLiteral("updatePoint"), QJsonObject::fromVariantMap({{"jobId", jobId}, {"jobPointId", jobPointId}, {"name", name}, {"sourceId", sourceId}, {"chain", chain}}));
}

bool WorkspaceProxy::deletePoint(const QString& jobId, const QString& jobPointId)
{
    return runCommand(QStringLiteral("deletePoint"), QJsonObject::fromVariantMap({{"jobId", jobId}, {"jobPointId", jobPointId}}));
}

bool WorkspaceProxy::updateAudienceLocation(const QString& jobId, const QString& jobPointId,
                                            const QVariantMap& location)
{
    return runCommand(QStringLiteral("updateAudienceLocation"), QJsonObject::fromVariantMap({{"jobId", jobId}, {"jobPointId", jobPointId}, {"location", location}}));
}

bool WorkspaceProxy::archiveDraft(const QString& jobId)
{
    return runCommand(QStringLiteral("archiveDraft"), QJsonObject::fromVariantMap({{"jobId", jobId}}));
}

bool WorkspaceProxy::prepareMeasurement(const QString& jobId, const QString& name, const QString& operatorName)
{
    return runCommand(QStringLiteral("prepareMeasurement"), QJsonObject::fromVariantMap({{"jobId", jobId}, {"name", name}, {"operatorName", operatorName}}));
}

bool WorkspaceProxy::renameMeasurement(const QString& measurementId, const QString& displayName)
{
    return runCommand(QStringLiteral("renameMeasurement"), QJsonObject::fromVariantMap({{"measurementId", measurementId}, {"displayName", displayName}}));
}

bool WorkspaceProxy::cancelPreparation(const QString& measurementId, const QString& reason)
{
    return runCommand(QStringLiteral("cancelPreparation"), QJsonObject::fromVariantMap({{"measurementId", measurementId}, {"reason", reason}}));
}

QVariant WorkspaceProxy::prepareRecording(const QString& measurementId, bool confirmedUnvalidated,
                                          bool eventAudioEnabled, qint64 eventAudioBudgetBytes)
{
    return runPayload(QStringLiteral("prepareRecording"), QJsonObject::fromVariantMap({{"measurementId", measurementId},
                       {"confirmedUnvalidated", confirmedUnvalidated},
                       {"eventAudioEnabled", eventAudioEnabled},
                       {"eventAudioBudgetBytes", eventAudioBudgetBytes}}));
}

bool WorkspaceProxy::importRecordedMeasurement(const QString& measurementId, const QString& directory)
{
    return runCommand(QStringLiteral("importRecordedMeasurement"), QJsonObject::fromVariantMap({{"measurementId", measurementId}, {"directory", directory}}));
}

QVariant WorkspaceProxy::recordingScaleSuggestion(const QString& measurementPointId)
{
    return runPayload(QStringLiteral("recordingScaleSuggestion"), QJsonObject::fromVariantMap({{"measurementPointId", measurementPointId}}));
}

QVariant WorkspaceProxy::recordingRequest(const QString& measurementId)
{
    return runPayload(QStringLiteral("recordingRequest"), QJsonObject::fromVariantMap({{"measurementId", measurementId}}));
}

QString WorkspaceProxy::recordingTimeline(const QString& measurementId, const QString& measurementPointId,
                                          double fromSeconds, double toSeconds, int maxBuckets)
{
    const auto requestId = nextRequestId();
    m_lastRequestId = requestId;
    emit lastRequestIdChanged();
    if (!m_remoteHost) {
        if (!m_workspace) {
            QMetaObject::invokeMethod(
                this,
                [this, requestId, measurementId, measurementPointId]() {
                    emit recordingTimelineFinished(
                        requestId, measurementId, measurementPointId,
                        QVariantMap{{"error", tr("The measurement workspace is unavailable.")}});
                },
                Qt::QueuedConnection);
            return requestId;
        }
        // Resolve the archive location here; only the archive read runs on the thread pool.
        const auto read = m_workspace->prepareRecordingTimeline(measurementId, measurementPointId, fromSeconds,
                                                                toSeconds, maxBuckets);
        auto* watcher = new QFutureWatcher<QVariantMap>(this);
        connect(watcher, &QFutureWatcherBase::finished, this,
                [this, watcher, workspace = QPointer<Workspace>(m_workspace), requestId, measurementId,
                 measurementPointId]() {
                    const auto result = workspace
                                            ? workspace->completeRecordingTimeline(watcher->result())
                                            : QVariantMap{{"error", tr("The measurement workspace is unavailable.")}};
                    watcher->deleteLater();
                    emit recordingTimelineFinished(requestId, measurementId, measurementPointId, result);
                });
        watcher->setFuture(QtConcurrent::run([read]() { return Workspace::readRecordingTimeline(read); }));
        return requestId;
    }
    const auto remoteRequestId =
        m_remoteHost->recordingTimeline(measurementId, measurementPointId, fromSeconds, toSeconds);
    if (remoteRequestId.isEmpty()) {
        const auto error = tr("Remote timeline is unavailable.");
        QMetaObject::invokeMethod(
            this,
            [this, requestId, measurementId, measurementPointId, error]() {
                emit recordingTimelineFinished(requestId, measurementId, measurementPointId, {{"error", error}});
            },
            Qt::QueuedConnection);
        return requestId;
    }
    m_pendingTimelines.insert(remoteRequestId, {requestId, measurementId, measurementPointId});
    return requestId;
}

bool WorkspaceProxy::updateTimelineSource(const QVariantMap& point, const QVariantList& intervals, bool historical,
                                          const QVariantMap& location, const QVariantMap& assessment)
{
    auto values = point;
    values.insert("assessment", assessment);
    return m_timelineSource && m_timelineSource->update(values, intervals, historical, location);
}

bool WorkspaceProxy::updateRecordingTimelineSource(const QString& measurementId, const QString& measurementPointId,
                                                   const QVariantMap& assessment, const QVariantMap& location)
{
    if (!m_timelineSource || !m_worker || m_remoteHost)
        return false;
    const auto recording = m_worker->recordingFor(measurementId);
    for (const auto& point : recording.points) {
        if (point.id != measurementPointId)
            continue;
        auto pointMap = point.toJson().toVariantMap();
        const auto intervals = pointMap.take("timeline").toList();
        pointMap.insert("assessment", assessment);
        return m_timelineSource->update(pointMap, intervals, false, location);
    }
    return false;
}

double WorkspaceProxy::recordingTimelineEnd(const QString& measurementId, const QString& measurementPointId) const
{
    const auto recording = recordingSnapshots().forMeasurement(measurementId);
    for (const auto& point : recording.points) {
        if (point.id != measurementPointId)
            continue;
        return point.timeline.isEmpty() ? 0 : point.timeline.last().toObject().value("endSeconds").toDouble();
    }
    return 0;
}

void WorkspaceProxy::setObservedTimelineSource(const Shared::Source& source, bool recording)
{
    if (m_timelineSource)
        m_timelineSource->setLiveSource(source, recording);
}

void WorkspaceProxy::clearObservedTimelineSource()
{
    if (m_timelineSource)
        m_timelineSource->setLiveSource({});
}

void WorkspaceProxy::setTimelineCursor(double seconds)
{
    if (m_timelineSource)
        m_timelineSource->setCursorSeconds(seconds);
}

void WorkspaceProxy::clearTimelineSource()
{
    if (!m_timelineSource)
        return;
    m_timelineSource->setActive(false);
}

} // namespace workspace
