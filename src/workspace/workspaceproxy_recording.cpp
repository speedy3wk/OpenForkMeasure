#include "workspaceproxy.h"

#include "workspace.h"
#include "worker/workerclient.h"
#include "remote/remoteclient.h"

namespace workspace
{

bool WorkspaceProxy::startRecording(const QString& measurementId)
{
    // The local request is built from the workspace; the remote host builds its
    // own from the same measurement id, so only the id crosses the wire.
    return runCommand(QStringLiteral("startRecording"), QJsonObject::fromVariantMap({{"measurementId", measurementId}, {"confirmed", true}}));
}

bool WorkspaceProxy::startRecordingRequest(const QVariantMap& request)
{
    const auto measurementId = request.value("measurementId").toString();
    const auto requestId = nextRequestId();
    m_lastRequestId = requestId;
    emit lastRequestIdChanged();
    if (m_remoteHost) {
        const auto id =
            m_remoteHost->command("startRecording", {{"measurementId", measurementId}, {"confirmed", true}});
        if (id.isEmpty()) {
            const auto error = tr("Remote control is unavailable.");
            setError(error);
            queueFinished(requestId, "startRecording", "unavailable", error, {});
            return false;
        }
        m_pendingOperations.insert(id, requestId + QLatin1Char('\n') + "startRecording");
        return true;
    }
    clearError();
    const bool ok = m_worker && m_worker->startRecording(request);
    const auto error =
        ok ? QString() : m_worker ? m_worker->lastError() : tr("The measurement worker is unavailable.");
    if (!error.isEmpty())
        setError(error);
    queueFinished(requestId, "startRecording", ok ? "completed" : "failed", error, {});
    return ok;
}

bool WorkspaceProxy::stopRecording(const QString& measurementId)
{
    return runCommand(QStringLiteral("stopRecording"), QJsonObject::fromVariantMap({{"measurementId", measurementId}, {"confirmed", true}}));
}

void WorkspaceProxy::observeRecording(const QString& measurementId, const QString& observerId)
{
    if (!m_remoteHost && m_worker && m_worker->observeRecording(measurementId, observerId))
        m_localObservations[measurementId].insert(observerId);
}

void WorkspaceProxy::releaseRecording(const QString& measurementId, const QString& observerId)
{
    auto observations = m_localObservations.find(measurementId);
    if (observations == m_localObservations.end() || !observations->remove(observerId))
        return;
    if (observations->isEmpty())
        m_localObservations.erase(observations);
    if (m_worker)
        m_worker->releaseRecording(measurementId, observerId);
}

void WorkspaceProxy::clearLocalObservations()
{
    const auto observations = std::exchange(m_localObservations, {});
    if (!m_worker)
        return;
    for (auto it = observations.cbegin(); it != observations.cend(); ++it)
        for (const auto& observerId : it.value())
            m_worker->releaseRecording(it.key(), observerId);
}

void WorkspaceProxy::connectWorker()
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

workspace::Recording WorkspaceProxy::recordingFor(const QString& measurementId) const
{
    if (m_remoteHost)
        return recordingSnapshots().forMeasurement(measurementId);
    return m_worker ? m_worker->recordingFor(measurementId) : workspace::Recording();
}

qint64 WorkspaceProxy::recordingAgeMs(const QString& measurementId) const
{
    if (m_remoteHost)
        return m_remoteHost->recordingStatusAgeMs(measurementId);
    return m_worker ? m_worker->recordingAgeMs(measurementId) : -1;
}

bool WorkspaceProxy::acknowledgeUnknownRecordingCommand(const QString& measurementId)
{
    return m_remoteHost && m_remoteHost->acknowledgeUnknownRecordingCommand(measurementId);
}

bool WorkspaceProxy::sourceMayBeRecording(const QString& sourceId) const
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

bool WorkspaceProxy::deleteJob(const QString& jobId)
{
    return runCommand(QStringLiteral("deleteJob"), QJsonObject::fromVariantMap({{"jobId", jobId}}));
}

bool WorkspaceProxy::deleteMeasurement(const QString& measurementId)
{
    return runCommand(QStringLiteral("deleteMeasurement"), QJsonObject::fromVariantMap({{"measurementId", measurementId}}));
}

} // namespace workspace
