#include "host.h"

#include "assessment/assessment.h"
#include "remote/remoteclient.h"
#include "worker/workerclient.h"
#include "workspace/workspace.h"

namespace control
{

QStringList Host::availableChartTypes(const QString& profileId) const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->availableChartTypes();
    return m_workspace ? m_workspace->availableChartTypes(profileId) : QStringList();
}

QVariant Host::meterConfiguration(const QString& metric, int windowMinutes) const
{
    return assessment::meterConfiguration(metric, windowMinutes).toVariantMap();
}

QJsonObject Host::reportLayout(const QString& layoutId)
{
    if (m_remoteHost) {
        const auto id = layoutId.isEmpty() ? QStringLiteral("default") : layoutId;
        return m_remoteHost->workspaceSnapshotView()->reportLayoutJson(id);
    }
    return m_workspace ? m_workspace->reportLayout(layoutId) : QJsonObject();
}

QString Host::recordingTimeline(const QString& measurementId, const QString& measurementPointId, double fromSeconds,
                                double toSeconds, int maxBuckets)
{
    const auto requestId = nextRequestId();
    const auto cacheKey = QStringLiteral("%1|%2|%3|%4|%5")
                              .arg(measurementId, measurementPointId)
                              .arg(fromSeconds, 0, 'g', 17)
                              .arg(toSeconds, 0, 'g', 17)
                              .arg(maxBuckets);
    const auto cached = m_timelineCache.constFind(cacheKey);
    if (cached != m_timelineCache.cend()) {
        QMetaObject::invokeMethod(
            this,
            [this, requestId, measurementId, measurementPointId, result = cached.value()]() {
                emit recordingTimelineFinished(requestId, measurementId, measurementPointId, result);
            },
            Qt::QueuedConnection);
        return requestId;
    }
    if (!m_remoteHost) {
        if (!m_workspace) {
            QMetaObject::invokeMethod(
                this,
                [this, requestId, measurementId, measurementPointId]() {
                    emit recordingTimelineFinished(
                        requestId, measurementId, measurementPointId,
                        QJsonObject{{"error", tr("The measurement workspace is unavailable.")}});
                },
                Qt::QueuedConnection);
            return requestId;
        }
        const auto read = m_workspace->prepareRecordingTimeline(measurementId, measurementPointId, fromSeconds,
                                                                toSeconds, maxBuckets);
        auto* watcher = new QFutureWatcher<QJsonObject>(this);
        connect(watcher, &QFutureWatcherBase::finished, this,
                [this, watcher, workspace = QPointer<workspace::Workspace>(m_workspace), requestId, measurementId,
                 measurementPointId, cacheKey]() {
                    const auto result = workspace
                                            ? workspace->completeRecordingTimeline(watcher->result())
                                            : QJsonObject{{"error", tr("The measurement workspace is unavailable.")}};
                    watcher->deleteLater();
                    cacheTimeline(cacheKey, result);
                    emit recordingTimelineFinished(requestId, measurementId, measurementPointId, result);
                });
        watcher->setFuture(QtConcurrent::run([read]() { return workspace::Workspace::readRecordingTimeline(read); }));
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
    m_pendingTimelines.insert(remoteRequestId, {requestId, measurementId, measurementPointId, cacheKey});
    return requestId;
}

workspace::RecordingPoint Host::observationPoint(const QJsonObject& point) const
{
    return workspace::RecordingPoint::fromJson(point);
}

workspace::LocationCorrection Host::observationLocation(const QJsonObject& location) const
{
    return workspace::LocationCorrection::fromJson(location);
}

QList<workspace::ProfileRule> Host::chartRules(const QJsonArray& rules) const
{
    QList<workspace::ProfileRule> result;
    result.reserve(rules.size());
    for (const auto& rule : rules)
        result.append(workspace::ProfileRule::fromJson(rule.toObject()));
    return result;
}

bool Host::updateTimelineSource(const workspace::RecordingPoint& point, const QJsonArray& intervals, bool historical,
                                const workspace::LocationCorrection& location, const QString& contextId)
{
    const auto& source = contextId.isEmpty() ? m_timelineSource : timelineContext(contextId).source;
    return source && source->update(point, intervals, historical, location);
}

bool Host::updateRecordingTimelineSource(const QString& measurementId, const QString& measurementPointId,
                                         const workspace::LocationCorrection& location,
                                         const QString& contextId)
{
    if (!m_worker || m_remoteHost)
        return false;
    const auto recording = m_worker->recordingFor(measurementId);
    for (const auto& point : recording.points) {
        if (point.id != measurementPointId)
            continue;
        const auto& source = contextId.isEmpty() ? m_timelineSource : timelineContext(contextId).source;
        return source && source->update(point, point.timeline, false, location);
    }
    return false;
}

double Host::recordingTimelineEnd(const QString& measurementId, const QString& measurementPointId) const
{
    const auto recording = recordingSnapshots().forMeasurement(measurementId);
    for (const auto& point : recording.points) {
        if (point.id != measurementPointId)
            continue;
        return point.timeline.isEmpty() ? 0 : point.timeline.last().toObject().value("endSeconds").toDouble();
    }
    return 0;
}

void Host::setObservedTimelineSource(const Shared::Source& source, bool recording, const QString& contextId)
{
    const auto& timeline = contextId.isEmpty() ? m_timelineSource : timelineContext(contextId).source;
    if (timeline)
        timeline->setLiveSource(source, recording);
}

void Host::clearObservedTimelineSource(const QString& contextId)
{
    const auto& timeline = contextId.isEmpty() ? m_timelineSource : timelineContext(contextId).source;
    if (timeline)
        timeline->setLiveSource({});
}

void Host::setTimelineCursor(double seconds, const QString& contextId)
{
    const auto& timeline = contextId.isEmpty() ? m_timelineSource : timelineContext(contextId).source;
    if (timeline)
        timeline->setCursorSeconds(seconds);
}

void Host::clearTimelineSource(const QString& contextId)
{
    const auto& timeline = contextId.isEmpty() ? m_timelineSource : timelineContext(contextId).source;
    if (timeline)
        timeline->setActive(false);
}

} // namespace control
