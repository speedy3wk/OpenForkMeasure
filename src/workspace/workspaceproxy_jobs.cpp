#include "workspaceproxy.h"

#include "workspace.h"
#include "remote/remoteclient.h"
#include "worker/workerclient.h"

namespace soundlevel {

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

bool WorkspaceProxy::addPoint(const QString &jobId, const QString &name,
                                 const QString &sourceId, const QVariantMap &chain)
{
    return runCommand(QStringLiteral("addPoint"),
                      {{"jobId", jobId}, {"name", name}, {"sourceId", sourceId}, {"chain", chain}},
                      [this, jobId, name, sourceId, chain]() {
                          return m_workspace->addPoint(jobId, name, sourceId, chain);
                      });
}

bool WorkspaceProxy::updatePoint(const QString &jobId, const QString &pointId, const QString &name,
                                 const QString &sourceId, const QVariantMap &chain)
{
    return runCommand(QStringLiteral("updatePoint"),
                      {{"jobId", jobId}, {"pointId", pointId}, {"name", name},
                       {"sourceId", sourceId}, {"chain", chain}},
                      [this, jobId, pointId, name, sourceId, chain]() {
                          return m_workspace->updatePoint(jobId, pointId, name, sourceId, chain);
                      }, true);
}

bool WorkspaceProxy::deletePoint(const QString &jobId, const QString &pointId)
{
    return runCommand(QStringLiteral("deletePoint"),
                      {{"jobId", jobId}, {"pointId", pointId}},
                      [this, jobId, pointId]() {
                          return m_workspace->deletePoint(jobId, pointId);
                      }, true);
}

bool WorkspaceProxy::updateAudienceLocation(const QString &jobId, const QString &pointId,
                                               const QVariantMap &location)
{
    return runCommand(QStringLiteral("updateAudienceLocation"),
                      {{"jobId", jobId}, {"pointId", pointId}, {"location", location}},
                      [this, jobId, pointId, location]() {
                          return m_workspace->updateAudienceLocation(jobId, pointId, location);
                      });
}

bool WorkspaceProxy::archiveDraft(const QString &jobId)
{
    return runCommand(QStringLiteral("archiveDraft"), {{"jobId", jobId}},
                      [this, jobId]() { return m_workspace->archiveDraft(jobId); });
}

bool WorkspaceProxy::prepareSession(const QString &jobId, const QString &name, const QString &operatorName)
{
    return runCommand(QStringLiteral("prepareSession"),
                      {{"jobId", jobId}, {"name", name}, {"operatorName", operatorName}},
                      [this, jobId, name, operatorName]() {
                          return m_workspace->prepareSession(jobId, name, operatorName);
                      });
}

bool WorkspaceProxy::renameSession(const QString &sessionId, const QString &displayName)
{
    return runCommand(QStringLiteral("renameSession"),
                      {{"sessionId", sessionId}, {"displayName", displayName}},
                      [this, sessionId, displayName]() {
                          return m_workspace->renameSession(sessionId, displayName);
                      });
}

bool WorkspaceProxy::cancelPreparation(const QString &sessionId, const QString &reason)
{
    return runCommand(QStringLiteral("cancelPreparation"),
                      {{"sessionId", sessionId}, {"reason", reason}},
                      [this, sessionId, reason]() {
                          return m_workspace->cancelPreparation(sessionId, reason);
                      });
}

QVariantMap WorkspaceProxy::prepareRecording(const QString &sessionId, bool confirmedUnvalidated,
                                             bool eventAudioEnabled, qint64 eventAudioBudgetBytes)
{
    return runPayload(QStringLiteral("prepareRecording"),
                      {{"sessionId", sessionId},
                       {"confirmedUnvalidated", confirmedUnvalidated},
                       {"eventAudioEnabled", eventAudioEnabled},
                       {"eventAudioBudgetBytes", eventAudioBudgetBytes}},
                      [this, sessionId, confirmedUnvalidated,
                       eventAudioEnabled, eventAudioBudgetBytes]() {
                          return m_workspace->prepareRecording(sessionId, confirmedUnvalidated,
                                                               eventAudioEnabled,
                                                               eventAudioBudgetBytes);
                      });
}

bool WorkspaceProxy::importRecordedSession(const QString &sessionId, const QString &directory)
{
    return runCommand(QStringLiteral("importRecordedSession"),
                      {{"sessionId", sessionId}, {"directory", directory}},
                      [this, sessionId, directory]() {
                          return m_workspace->importRecordedSession(sessionId, directory);
                      });
}

QVariantMap WorkspaceProxy::recordingScaleSuggestion(const QString &sessionPointId)
{
    return runPayload(QStringLiteral("recordingScaleSuggestion"), {{"pointId", sessionPointId}},
                      [this, sessionPointId]() {
                          return m_workspace->recordingScaleSuggestion(sessionPointId);
                      }, true);
}

QVariantMap WorkspaceProxy::recordingRequest(const QString &sessionId)
{
    return runPayload(QStringLiteral("recordingRequest"), {{"sessionId", sessionId}},
                      [this, sessionId]() { return m_workspace->recordingRequest(sessionId); }, true);
}

QString WorkspaceProxy::recordingTimeline(const QString &sessionId, const QString &pointId,
                                          double fromSeconds, double toSeconds, int maxBuckets)
{
    const auto requestId = nextRequestId();
    m_lastRequestId = requestId;
    emit lastRequestIdChanged();
    if (!m_remoteHost) {
        const auto result = m_workspace ? m_workspace->recordingTimeline(sessionId, pointId, fromSeconds,
                                                                        toSeconds, maxBuckets)
                                        : QVariantMap{{"error", tr("The measurement workspace is unavailable.")}};
        QMetaObject::invokeMethod(this, [this, requestId, sessionId, pointId, result]() {
            emit recordingTimelineFinished(requestId, sessionId, pointId, result);
        }, Qt::QueuedConnection);
        return requestId;
    }
    const auto remoteRequestId = m_remoteHost->recordingTimeline(sessionId, pointId, fromSeconds, toSeconds);
    if (remoteRequestId.isEmpty()) {
        const auto error = tr("Remote timeline is unavailable.");
        QMetaObject::invokeMethod(this, [this, requestId, sessionId, pointId, error]() {
            emit recordingTimelineFinished(requestId, sessionId, pointId, {{"error", error}});
        }, Qt::QueuedConnection);
        return requestId;
    }
    m_pendingTimelines.insert(remoteRequestId, {requestId, sessionId, pointId});
    return requestId;
}

bool WorkspaceProxy::updateTimelineSource(const QVariantMap &point, const QVariantList &intervals,
                                          bool historical, double correctionADb, double correctionCDb)
{
    return m_timelineSource && m_timelineSource->update(point, intervals, historical, correctionADb, correctionCDb);
}

bool WorkspaceProxy::updateRecordingTimelineSource(const QString &sessionId, const QString &pointId,
                                                   const QVariantMap &assessment,
                                                   double correctionADb, double correctionCDb)
{
    if (!m_timelineSource || !m_worker || m_remoteHost)
        return false;
    const auto points = m_worker->recordings().value(sessionId).toMap().value("points").toList();
    for (const auto &value : points) {
        auto point = value.toMap();
        if (point.value("id").toString() != pointId)
            continue;
        const auto intervals = point.take("timeline").toList();
        point.insert("assessment", assessment);
        return m_timelineSource->update(point, intervals, false, correctionADb, correctionCDb);
    }
    return false;
}

double WorkspaceProxy::recordingTimelineEnd(const QString &sessionId, const QString &pointId) const
{
    const auto points = recordings().value(sessionId).toMap().value("points").toList();
    for (const auto &value : points) {
        const auto point = value.toMap();
        if (point.value("id").toString() != pointId)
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

void WorkspaceProxy::clearTimelineSource()
{
    if (!m_timelineSource)
        return;
    m_timelineSource->setActive(false);
    emit m_timelineSource->readyRead();
}

} // namespace soundlevel
