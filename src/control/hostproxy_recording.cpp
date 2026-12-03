#include "hostproxy.h"

#include "remote/remoteclient.h"
#include "worker/workerclient.h"

namespace control
{

void HostProxy::observeRecording(const QString& measurementId, const QString& observerId)
{
    if (!m_remoteHost && m_worker && m_worker->observeRecording(measurementId, observerId))
        m_localObservations[measurementId].insert(observerId);
}

void HostProxy::releaseRecording(const QString& measurementId, const QString& observerId)
{
    auto observations = m_localObservations.find(measurementId);
    if (observations == m_localObservations.end() || !observations->remove(observerId))
        return;
    if (observations->isEmpty())
        m_localObservations.erase(observations);
    if (m_worker)
        m_worker->releaseRecording(measurementId, observerId);
}

void HostProxy::clearLocalObservations()
{
    const auto observations = std::exchange(m_localObservations, {});
    if (!m_worker)
        return;
    for (auto it = observations.cbegin(); it != observations.cend(); ++it)
        for (const auto& observerId : it.value())
            m_worker->releaseRecording(it.key(), observerId);
}

void HostProxy::connectWorker()
{
    if (m_remoteHost) {
        setError(tr("Connect to the worker on the measurement host."));
        return;
    }
    if (!m_worker) {
        setError(tr("The measurement worker is unavailable."));
        return;
    }
    clearError();
    m_worker->connectToWorker(true);
}

workspace::Recording HostProxy::recordingFor(const QString& measurementId) const
{
    if (m_remoteHost)
        return recordingSnapshots().forMeasurement(measurementId);
    return m_worker ? m_worker->recordingFor(measurementId) : workspace::Recording();
}

qint64 HostProxy::recordingAgeMs(const QString& measurementId) const
{
    if (m_remoteHost)
        return m_remoteHost->recordingStatusAgeMs(measurementId);
    return m_worker ? m_worker->recordingAgeMs(measurementId) : -1;
}

bool HostProxy::acknowledgeUnknownRecordingCommand(const QString& measurementId)
{
    return m_remoteHost && m_remoteHost->acknowledgeUnknownRecordingCommand(measurementId);
}

bool HostProxy::sourceMayBeRecording(const QString& sourceId) const
{
    if (m_remoteHost) {
        const auto* snapshot = m_remoteHost->workspaceSnapshotView();
        if (snapshot->workerState() != QLatin1String("ready"))
            return true;
        const auto& status = snapshot->workerStatus();
        if (status.activeMeasurements <= 0)
            return false;
        return status.activeSourceIds.isEmpty() || status.activeSourceIds.contains(sourceId);
    }
    return m_worker && m_worker->sourceMayBeRecording(sourceId);
}

} // namespace control
