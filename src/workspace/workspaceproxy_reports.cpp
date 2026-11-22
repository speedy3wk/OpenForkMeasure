#include "workspaceproxy.h"

#include "workspace.h"
#include "remote/remoteclient.h"
#include "worker/workerclient.h"

namespace soundlevel {

QVariantMap WorkspaceProxy::clippingEvents(const QString &measurementId, const QString &measurementPointId)
{
    return runPayload(QStringLiteral("clippingEvents"),
                      {{"measurementId", measurementId}, {"measurementPointId", measurementPointId}},
                      [this, measurementId, measurementPointId]() {
                          return m_workspace->clippingEvents(measurementId, measurementPointId);
                      }, true);
}

QString WorkspaceProxy::clippingEventsAsync(const QString &measurementId, const QString &measurementPointId)
{
    // Local only, and the workspace's own request id is what its reply carries,
    // so it is returned unchanged rather than remapped.
    if (m_remoteHost) {
        runCommand(QStringLiteral("clippingEvents"), {}, {}, true);
        return {};
    }
    return m_workspace ? m_workspace->clippingEventsAsync(measurementId, measurementPointId) : QString();
}

QString WorkspaceProxy::inspectEventAudioAsync(const QString &measurementId, const QString &measurementPointId,
                                               const QString &clipId, int offset, int limit)
{
    // Local only, and the workspace's own request id is what its reply carries,
    // so it is returned unchanged rather than remapped.
    if (m_remoteHost) {
        runCommand(QStringLiteral("inspectEventAudio"), {}, {}, true);
        return {};
    }
    return m_workspace ? m_workspace->inspectEventAudioAsync(measurementId, measurementPointId, clipId, offset, limit)
                       : QString();
}

bool WorkspaceProxy::recordOperatorAnnotation(const QString &measurementId, const QString &measurementPointId,
                                                 const QString &sampleFrame, const QString &author,
                                                 const QString &category, const QString &text)
{
    return runCommand(QStringLiteral("recordOperatorAnnotation"),
                      {{"measurementId", measurementId}, {"measurementPointId", measurementPointId}, {"sampleFrame", sampleFrame},
                       {"author", author}, {"category", category}, {"text", text}},
                      [this, measurementId, measurementPointId, sampleFrame, author, category, text]() {
                          return m_workspace->recordOperatorAnnotation(measurementId, measurementPointId, sampleFrame, author,
                                                                category, text);
                      }, true);
}

QVariantMap WorkspaceProxy::operatorAnnotations(const QString &measurementId, int offset, int limit)
{
    return runPayload(QStringLiteral("operatorAnnotations"),
                      {{"measurementId", measurementId}, {"offset", offset}, {"limit", limit}},
                      [this, measurementId, offset, limit]() {
                          return m_workspace->operatorAnnotations(measurementId, offset, limit);
                      }, true);
}

QVariantMap WorkspaceProxy::assessRecording(const QString &measurementId, const QVariantList &points, bool live)
{
    return runPayload(QStringLiteral("assessRecording"),
                      {{"measurementId", measurementId}, {"points", points}, {"live", live}},
                      [this, measurementId, points, live]() {
                          return m_workspace->assessRecording(measurementId, points, live);
                      }, true);
}

QVariantMap WorkspaceProxy::assessLiveRecording(const QString &measurementId, bool live)
{
    if (!m_workspace || !m_worker || m_remoteHost)
        return {};
    auto points = m_worker->recordings().value(measurementId).toMap().value("points").toList();
    for (auto &point : points) {
        auto values = point.toMap();
        values.remove("timeline");
        point = values;
    }
    return assessRecording(measurementId, points, live);
}

QVariantMap WorkspaceProxy::previewProfile(const QVariantMap &profile, const QVariantMap &point, bool current)
{
    if (!m_workspace) {
        const auto error = tr("The measurement workspace is unavailable.");
        setError(error);
        return {{"rules", QVariantList{}}, {"error", error}};
    }
    return m_workspace->previewProfile(profile, point, current);
}

QString WorkspaceProxy::exportReport(const QString &measurementId, const QUrl &directory,
                                     const QString &language, bool recorded)
{
    const auto requestId = nextRequestId();
    m_lastRequestId = requestId;
    emit lastRequestIdChanged();
    if (!m_remoteHost) {
        const auto result = !m_workspace ? QVariantMap() :
            recorded ? m_workspace->exportRecordedReport(measurementId, directory, language)
                     : m_workspace->exportMeasurementReport(measurementId, directory, language);
        const auto error = result.value("reportId").toString().isEmpty()
            ? (!m_workspace ? tr("The measurement workspace is unavailable.") :
               m_workspace->lastError().isEmpty() ? tr("The report could not be exported.")
                                                  : m_workspace->lastError())
            : QString();
        QMetaObject::invokeMethod(this, [this, requestId, directory, error]() {
            emit reportExportFinished(requestId, directory, error);
        }, Qt::QueuedConnection);
        return requestId;
    }
    const auto remoteRequestId = m_remoteHost->exportReport(measurementId, directory, language, recorded);
    if (remoteRequestId.isEmpty()) {
        const auto error = tr("The remote report request could not be started.");
        QMetaObject::invokeMethod(this, [this, requestId, directory, error]() {
            emit reportExportFinished(requestId, directory, error);
        }, Qt::QueuedConnection);
        return requestId;
    }
    m_pendingReports.insert(remoteRequestId, requestId);
    return requestId;
}

QVariantMap WorkspaceProxy::exportMeasurementReport(const QString &measurementId, const QUrl &directory,
                                                    const QString &language)
{
    return runPayload(QStringLiteral("exportMeasurementReport"),
                      {{"measurementId", measurementId}, {"directory", directory}, {"language", language}},
                      [this, measurementId, directory, language]() {
                          return m_workspace->exportMeasurementReport(measurementId, directory, language);
                      }, true);
}

QVariantMap WorkspaceProxy::exportRecordedReport(const QString &measurementId, const QUrl &directory,
                                                 const QString &language)
{
    return runPayload(QStringLiteral("exportRecordedReport"),
                      {{"measurementId", measurementId}, {"directory", directory}, {"language", language}},
                      [this, measurementId, directory, language]() {
                          return m_workspace->exportRecordedReport(measurementId, directory, language);
                      }, true);
}

QString WorkspaceProxy::exportRecordedReportWithEventAudioAsync(const QString &measurementId, const QUrl &directory,
                                                                const QString &language,
                                                                const QVariantList &clips)
{
    // Local only; the workspace's request id is what its reply carries.
    if (m_remoteHost) {
        runCommand(QStringLiteral("exportRecordedReportWithEventAudio"), {}, []() { return false; }, true);
        return {};
    }
    if (!m_workspace) {
        setError(tr("The measurement workspace is unavailable."));
        return {};
    }
    return m_workspace->exportRecordedReportWithEventAudioAsync(measurementId, directory, language, clips);
}

QString WorkspaceProxy::inputChannelName(const QVariantMap &sourceSnapshot) const
{
    if (m_remoteHost || !m_workspace)
        return Workspace::formatInputChannelName(sourceSnapshot);
    return m_workspace->inputChannelName(sourceSnapshot);
}

} // namespace soundlevel
