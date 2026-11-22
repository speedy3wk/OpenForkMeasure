#include "workspaceproxy.h"

#include "workspace.h"
#include "worker/workerclient.h"
#include "remote/remoteclient.h"

namespace soundlevel {

bool WorkspaceProxy::startRecording(const QString &measurementId)
{
    // The local request is built from the workspace; the remote host builds its
    // own from the same measurement id, so only the id crosses the wire.
    return runCommand(QStringLiteral("startRecording"), {{"measurementId", measurementId}, {"confirmed", true}},
                      [this, measurementId]() {
                          QVariantMap request;
                          if (!m_workspace) {
                              setError(tr("The measurement workspace is unavailable."));
                              return false;
                          }
                          if (!m_workspace->validateRecordingRequest(measurementId, request))
                              return false;
                          return m_worker && m_worker->startRecording(request);
                      }, false, LocalBackend::Worker);
}

bool WorkspaceProxy::startRecordingRequest(const QVariantMap &request)
{
    const auto measurementId = request.value("measurementId").toString();
    return runCommand(QStringLiteral("startRecording"),
                      {{"measurementId", measurementId}, {"confirmed", true}},
                      [this, request]() { return m_worker && m_worker->startRecording(request); },
                      false, LocalBackend::Worker);
}

bool WorkspaceProxy::stopRecording(const QString &measurementId)
{
    return runCommand(QStringLiteral("stopRecording"), {{"measurementId", measurementId}, {"confirmed", true}},
                      [this, measurementId]() {
                          return m_worker && m_worker->stopRecording(measurementId);
                      }, false, LocalBackend::Worker);
}

void WorkspaceProxy::observeRecording(const QString &measurementId, const QString &observerId)
{
    if (!m_remoteHost && m_worker && m_worker->observeRecording(measurementId, observerId))
        m_localObservations[measurementId].insert(observerId);
}

void WorkspaceProxy::releaseRecording(const QString &measurementId, const QString &observerId)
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
        for (const auto &observerId : it.value())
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

QVariantMap WorkspaceProxy::recordingFor(const QString &measurementId) const
{
    if (m_remoteHost)
        return recordings().value(measurementId).toMap();
    return m_worker ? m_worker->recordingFor(measurementId) : QVariantMap();
}

qint64 WorkspaceProxy::recordingAgeMs(const QString &measurementId) const
{
    if (m_remoteHost)
        return m_remoteHost->recordingStatusAgeMs(measurementId);
    return m_worker ? m_worker->recordingAgeMs(measurementId) : -1;
}

bool WorkspaceProxy::acknowledgeUnknownRecordingCommand(const QString &measurementId)
{
    return m_remoteHost && m_remoteHost->acknowledgeUnknownRecordingCommand(measurementId);
}

bool WorkspaceProxy::sourceMayBeRecording(const QString &sourceId) const
{
    if (m_remoteHost) {
        const auto snapshot = m_remoteHost->workspaceSnapshot();
        const auto status = snapshot.value("workerStatus").toMap();
        if (snapshot.value("workerState").toString() != QLatin1String("ready"))
            return true;
        if (status.value("activeMeasurements").toInt() <= 0)
            return false;
        const auto active = status.value("activeSourceIds").toList();
        return active.isEmpty() || active.contains(sourceId);
    }
    return m_worker && m_worker->sourceMayBeRecording(sourceId);
}

bool WorkspaceProxy::deleteJob(const QString &jobId)
{
    return runCommand(QStringLiteral("deleteJob"), {{"jobId", jobId}},
                      [this, jobId]() { return m_workspace->deleteJob(jobId); }, true);
}

bool WorkspaceProxy::deleteMeasurement(const QString &measurementId)
{
    return runCommand(QStringLiteral("deleteMeasurement"), {{"measurementId", measurementId}},
                      [this, measurementId]() { return m_workspace->deleteMeasurement(measurementId); }, true);
}

} // namespace soundlevel
