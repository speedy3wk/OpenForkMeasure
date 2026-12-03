#include "hostproxy.h"

#include "assessment/assessment.h"
#include "remote/remoteclient.h"
#include "worker/workerclient.h"
#include "workspace/workspace.h"

namespace control
{

QStringList HostProxy::availableChartTypes(const QString& profileId) const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->availableChartTypes();
    return m_workspace ? m_workspace->availableChartTypes(profileId) : QStringList();
}

QVariant HostProxy::meterConfiguration(const QString& metric, int windowMinutes) const
{
    return assessment::meterConfiguration(metric, windowMinutes).toVariantMap();
}

QVariant HostProxy::reportLayout(const QString& layoutId)
{
    if (m_remoteHost) {
        const auto id = layoutId.isEmpty() ? QStringLiteral("default") : layoutId;
        const auto layout = m_remoteHost->workspaceSnapshotView()->reportLayoutJson(id);
        return layout.isEmpty() ? QVariant() : QVariant(layout.toVariantMap());
    }
    return m_workspace ? m_workspace->reportLayout(layoutId) : QVariantMap();
}

QString HostProxy::recordingTimeline(const QString& measurementId, const QString& measurementPointId,
                                     double fromSeconds, double toSeconds, int maxBuckets)
{
    const auto requestId = nextRequestId();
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
        const auto read = m_workspace->prepareRecordingTimeline(measurementId, measurementPointId, fromSeconds,
                                                                 toSeconds, maxBuckets);
        auto* watcher = new QFutureWatcher<QVariantMap>(this);
        connect(watcher, &QFutureWatcherBase::finished, this,
                [this, watcher, workspace = QPointer<workspace::Workspace>(m_workspace), requestId, measurementId,
                 measurementPointId]() {
                    const auto result =
                        workspace ? workspace->completeRecordingTimeline(watcher->result())
                                  : QVariantMap{{"error", tr("The measurement workspace is unavailable.")}};
                    watcher->deleteLater();
                    emit recordingTimelineFinished(requestId, measurementId, measurementPointId, result);
                });
        watcher->setFuture(
            QtConcurrent::run([read]() { return workspace::Workspace::readRecordingTimeline(read); }));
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

bool HostProxy::updateTimelineSource(const QVariantMap& point, const QVariantList& intervals, bool historical,
                                     const QVariantMap& location, const QVariantMap& assessment)
{
    auto values = point;
    values.insert("assessment", assessment);
    return m_timelineSource && m_timelineSource->update(values, intervals, historical, location);
}

bool HostProxy::updateRecordingTimelineSource(const QString& measurementId, const QString& measurementPointId,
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

double HostProxy::recordingTimelineEnd(const QString& measurementId, const QString& measurementPointId) const
{
    const auto recording = recordingSnapshots().forMeasurement(measurementId);
    for (const auto& point : recording.points) {
        if (point.id != measurementPointId)
            continue;
        return point.timeline.isEmpty() ? 0 : point.timeline.last().toObject().value("endSeconds").toDouble();
    }
    return 0;
}

void HostProxy::setObservedTimelineSource(const Shared::Source& source, bool recording)
{
    if (m_timelineSource)
        m_timelineSource->setLiveSource(source, recording);
}

void HostProxy::clearObservedTimelineSource()
{
    if (m_timelineSource)
        m_timelineSource->setLiveSource({});
}

void HostProxy::setTimelineCursor(double seconds)
{
    if (m_timelineSource)
        m_timelineSource->setCursorSeconds(seconds);
}

void HostProxy::clearTimelineSource()
{
    if (m_timelineSource)
        m_timelineSource->setActive(false);
}

} // namespace control
