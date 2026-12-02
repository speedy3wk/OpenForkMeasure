#include "workspaceproxy.h"

#include "workspace.h"
#include "remote/remoteclient.h"
#include "worker/workerclient.h"

namespace workspace {

bool WorkspaceProxy::ensureDefaultJob()
{
    return runCommand(QStringLiteral("ensureDefaultJob"), {},
                      [this]() { return m_workspace->ensureDefaultJob(); });
}

bool WorkspaceProxy::createJob(const QString &name, const QString &profileId,
                                  const QVariantList &assessmentRules, const QString &rationale)
{
    return runCommand(QStringLiteral("createJob"),
                      {{"name", name}, {"profileId", profileId},
                       {"assessmentRules", assessmentRules}, {"rationale", rationale}},
                      [this, name, profileId, assessmentRules, rationale]() {
                          return m_workspace->createJob(name, profileId, assessmentRules, rationale);
                      });
}

bool WorkspaceProxy::renameJob(const QString &jobId, const QString &name)
{
    return runCommand(QStringLiteral("renameJob"), {{"jobId", jobId}, {"name", name}},
                      [this, jobId, name]() { return m_workspace->renameJob(jobId, name); });
}

bool WorkspaceProxy::updateJobDetails(const QString &jobId, const QString &venue, const QString &client)
{
    return runCommand(QStringLiteral("updateJobDetails"), {{"jobId", jobId}, {"venue", venue}, {"client", client}},
                      [this, jobId, venue, client]() { return m_workspace->updateJobDetails(jobId, venue, client); });
}

bool WorkspaceProxy::updateJobProfile(const QString &jobId, const QString &profileId,
                                         const QVariantList &assessmentRules, const QString &rationale)
{
    return runCommand(QStringLiteral("updateJobProfile"),
                      {{"jobId", jobId}, {"profileId", profileId},
                       {"assessmentRules", assessmentRules}, {"rationale", rationale}},
                      [this, jobId, profileId, assessmentRules, rationale]() {
                          return m_workspace->updateJobProfile(jobId, profileId, assessmentRules, rationale);
                      });
}

bool WorkspaceProxy::saveProfile(const QString &name, const QVariantList &assessmentRules,
                                    const QString &rationale, const QString &profileId)
{
    return runCommand(QStringLiteral("saveProfile"),
                      {{"name", name}, {"assessmentRules", assessmentRules},
                       {"rationale", rationale}, {"profileId", profileId}},
                      [this, name, assessmentRules, rationale, profileId]() {
                          return m_workspace->saveProfile(name, assessmentRules, rationale, profileId);
                      });
}

bool WorkspaceProxy::deleteProfile(const QString &profileId)
{
    return runCommand(QStringLiteral("deleteProfile"), {{"profileId", profileId}},
                      [this, profileId]() { return m_workspace->deleteProfile(profileId); });
}

QVariant WorkspaceProxy::reportLayout(const QString &layoutId)
{
    if (m_remoteHost) {
        const auto id = layoutId.isEmpty() ? QStringLiteral("default") : layoutId;
        for (const auto &entry : m_remoteHost->workspaceSnapshot().value("reportLayouts").toList()) {
            if (entry.toMap().value("id").toString() == id)
                return entry.toMap();
        }
        return {};
    }
    return m_workspace ? m_workspace->reportLayout(layoutId) : QVariantMap();
}

QString WorkspaceProxy::saveReportLayout(const QVariantMap &layout)
{
    QString id;
    runCommand(QStringLiteral("saveReportLayout"), {{"layout", layout}},
               [this, layout, &id]() {
                   id = m_workspace->saveReportLayout(layout);
                   return !id.isEmpty();
               }, true);
    return id;
}

bool WorkspaceProxy::deleteReportLayout(const QString &layoutId)
{
    return runCommand(QStringLiteral("deleteReportLayout"), {{"layoutId", layoutId}},
                      [this, layoutId]() { return m_workspace->deleteReportLayout(layoutId); }, true);
}

bool WorkspaceProxy::addPoint(const QString &jobId, const QString &name,
                                 const QString &sourceId, const QVariantMap &chain)
{
    return runCommand(QStringLiteral("addPoint"),
                      {{"jobId", jobId}, {"name", name}, {"sourceId", sourceId}, {"chain", chain}},
                      [this, jobId, name, sourceId, chain]() {
                          return m_workspace->addPoint(jobId, name, sourceId, chain);
                      });
}

bool WorkspaceProxy::updatePoint(const QString &jobId, const QString &jobPointId, const QString &name,
                                 const QString &sourceId, const QVariantMap &chain)
{
    return runCommand(QStringLiteral("updatePoint"),
                      {{"jobId", jobId}, {"jobPointId", jobPointId}, {"name", name},
                       {"sourceId", sourceId}, {"chain", chain}},
                      [this, jobId, jobPointId, name, sourceId, chain]() {
                          return m_workspace->updatePoint(jobId, jobPointId, name, sourceId, chain);
                      }, true);
}

bool WorkspaceProxy::deletePoint(const QString &jobId, const QString &jobPointId)
{
    return runCommand(QStringLiteral("deletePoint"),
                      {{"jobId", jobId}, {"jobPointId", jobPointId}},
                      [this, jobId, jobPointId]() {
                          return m_workspace->deletePoint(jobId, jobPointId);
                      }, true);
}

bool WorkspaceProxy::updateAudienceLocation(const QString &jobId, const QString &jobPointId,
                                               const QVariantMap &location)
{
    return runCommand(QStringLiteral("updateAudienceLocation"),
                      {{"jobId", jobId}, {"jobPointId", jobPointId}, {"location", location}},
                      [this, jobId, jobPointId, location]() {
                          return m_workspace->updateAudienceLocation(jobId, jobPointId, location);
                      });
}

bool WorkspaceProxy::archiveDraft(const QString &jobId)
{
    return runCommand(QStringLiteral("archiveDraft"), {{"jobId", jobId}},
                      [this, jobId]() { return m_workspace->archiveDraft(jobId); });
}

bool WorkspaceProxy::prepareMeasurement(const QString &jobId, const QString &name, const QString &operatorName)
{
    return runCommand(QStringLiteral("prepareMeasurement"),
                      {{"jobId", jobId}, {"name", name}, {"operatorName", operatorName}},
                      [this, jobId, name, operatorName]() {
                          return m_workspace->prepareMeasurement(jobId, name, operatorName);
                      });
}

bool WorkspaceProxy::renameMeasurement(const QString &measurementId, const QString &displayName)
{
    return runCommand(QStringLiteral("renameMeasurement"),
                      {{"measurementId", measurementId}, {"displayName", displayName}},
                      [this, measurementId, displayName]() {
                          return m_workspace->renameMeasurement(measurementId, displayName);
                      });
}

bool WorkspaceProxy::cancelPreparation(const QString &measurementId, const QString &reason)
{
    return runCommand(QStringLiteral("cancelPreparation"),
                      {{"measurementId", measurementId}, {"reason", reason}},
                      [this, measurementId, reason]() {
                          return m_workspace->cancelPreparation(measurementId, reason);
                      });
}

QVariant WorkspaceProxy::prepareRecording(const QString &measurementId, bool confirmedUnvalidated,
                                             bool eventAudioEnabled, qint64 eventAudioBudgetBytes)
{
    return runPayload(QStringLiteral("prepareRecording"),
                      {{"measurementId", measurementId},
                       {"confirmedUnvalidated", confirmedUnvalidated},
                       {"eventAudioEnabled", eventAudioEnabled},
                       {"eventAudioBudgetBytes", eventAudioBudgetBytes}},
                      [this, measurementId, confirmedUnvalidated,
                       eventAudioEnabled, eventAudioBudgetBytes]() {
                          return m_workspace->prepareRecording(measurementId, confirmedUnvalidated,
                                                               eventAudioEnabled,
                                                               eventAudioBudgetBytes);
                      });
}

bool WorkspaceProxy::importRecordedMeasurement(const QString &measurementId, const QString &directory)
{
    return runCommand(QStringLiteral("importRecordedMeasurement"),
                      {{"measurementId", measurementId}, {"directory", directory}},
                      [this, measurementId, directory]() {
                          return m_workspace->importRecordedMeasurement(measurementId, directory);
                      });
}

QVariant WorkspaceProxy::recordingScaleSuggestion(const QString &measurementPointId)
{
    return runPayload(
                      QStringLiteral("recordingScaleSuggestion"), {{"measurementPointId", measurementPointId}},
                      [this, measurementPointId]() {
                          return m_workspace->recordingScaleSuggestion(measurementPointId);
                      }, true);
}

QVariant WorkspaceProxy::recordingRequest(const QString &measurementId)
{
    return runPayload(
                      QStringLiteral("recordingRequest"), {{"measurementId", measurementId}},
                      [this, measurementId]() {
                          return m_workspace->recordingRequest(measurementId);
                      }, true);
}

QString WorkspaceProxy::recordingTimeline(const QString &measurementId, const QString &measurementPointId,
                                          double fromSeconds, double toSeconds, int maxBuckets)
{
    const auto requestId = nextRequestId();
    m_lastRequestId = requestId;
    emit lastRequestIdChanged();
    if (!m_remoteHost) {
        if (!m_workspace) {
            QMetaObject::invokeMethod(this, [this, requestId, measurementId, measurementPointId]() {
                emit recordingTimelineFinished(requestId, measurementId, measurementPointId,
                                               QVariantMap{{"error", tr("The measurement workspace is unavailable.")}});
            }, Qt::QueuedConnection);
            return requestId;
        }
        // Resolve the archive location here; only the archive read runs on the thread pool.
        const auto read = m_workspace->prepareRecordingTimeline(measurementId, measurementPointId, fromSeconds,
                                                                toSeconds, maxBuckets);
        auto *watcher = new QFutureWatcher<QVariantMap>(this);
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, workspace = QPointer<Workspace>(m_workspace),
                                                              requestId, measurementId, measurementPointId]() {
            const auto result = workspace ? workspace->completeRecordingTimeline(watcher->result())
                                            : QVariantMap{{"error", tr("The measurement workspace is unavailable.")}};
            watcher->deleteLater();
            emit recordingTimelineFinished(requestId, measurementId, measurementPointId, result);
        });
        watcher->setFuture(QtConcurrent::run([read]() { return Workspace::readRecordingTimeline(read); }));
        return requestId;
    }
    const auto remoteRequestId = m_remoteHost->recordingTimeline(measurementId, measurementPointId, fromSeconds, toSeconds);
    if (remoteRequestId.isEmpty()) {
        const auto error = tr("Remote timeline is unavailable.");
        QMetaObject::invokeMethod(this, [this, requestId, measurementId, measurementPointId, error]() {
            emit recordingTimelineFinished(requestId, measurementId, measurementPointId, {{"error", error}});
        }, Qt::QueuedConnection);
        return requestId;
    }
    m_pendingTimelines.insert(remoteRequestId, {requestId, measurementId, measurementPointId});
    return requestId;
}

bool WorkspaceProxy::updateTimelineSource(const QVariantMap &point, const QVariantList &intervals,
                                          bool historical, const QVariantMap &location,
                                          const QVariantMap &assessment)
{
    auto values = point;
    values.insert("assessment", assessment);
    return m_timelineSource && m_timelineSource->update(values, intervals, historical, location);
}

bool WorkspaceProxy::updateRecordingTimelineSource(const QString &measurementId, const QString &measurementPointId,
                                                   const QVariantMap &assessment,
                                                   const QVariantMap &location)
{
    if (!m_timelineSource || !m_worker || m_remoteHost)
        return false;
    const auto points = m_worker->recordings().value(measurementId).toMap().value("points").toList();
    for (const auto &value : points) {
        auto point = value.toMap();
        if (point.value("id").toString() != measurementPointId)
            continue;
        const auto intervals = point.take("timeline").toList();
        point.insert("assessment", assessment);
        return m_timelineSource->update(point, intervals, false, location);
    }
    return false;
}

double WorkspaceProxy::recordingTimelineEnd(const QString &measurementId, const QString &measurementPointId) const
{
    const auto points = recordings().value(measurementId).toMap().value("points").toList();
    for (const auto &value : points) {
        const auto point = value.toMap();
        if (point.value("id").toString() != measurementPointId)
            continue;
        const auto timeline = point.value("timeline").toList();
        return timeline.isEmpty() ? 0 : timeline.last().toMap().value("endSeconds").toDouble();
    }
    return 0;
}

void WorkspaceProxy::setObservedTimelineSource(const Shared::Source &source, bool recording)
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
