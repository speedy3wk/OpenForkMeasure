#include "workspaceproxy.h"

#include "workspace.h"
#include "remote/remoteclient.h"
#include "worker/workerclient.h"

namespace soundlevel {

QVariantMap WorkspaceProxy::clippingEvents(const QString &sessionId, const QString &pointId)
{
    return runPayload(QStringLiteral("clippingEvents"),
                      {{"sessionId", sessionId}, {"pointId", pointId}},
                      [this, sessionId, pointId]() {
                          return m_workspace->clippingEvents(sessionId, pointId);
                      }, true);
}

QString WorkspaceProxy::clippingEventsAsync(const QString &sessionId, const QString &pointId)
{
    // Local only, and the workspace's own request id is what its reply carries,
    // so it is returned unchanged rather than remapped.
    if (m_remoteHost) {
        runCommand(QStringLiteral("clippingEvents"), {}, {}, true);
        return {};
    }
    return m_workspace ? m_workspace->clippingEventsAsync(sessionId, pointId) : QString();
}

QString WorkspaceProxy::inspectEventAudioAsync(const QString &sessionId, const QString &pointId,
                                               const QString &clipId, int offset, int limit)
{
    // Local only, and the workspace's own request id is what its reply carries,
    // so it is returned unchanged rather than remapped.
    if (m_remoteHost) {
        runCommand(QStringLiteral("inspectEventAudio"), {}, {}, true);
        return {};
    }
    return m_workspace ? m_workspace->inspectEventAudioAsync(sessionId, pointId, clipId, offset, limit)
                       : QString();
}

bool WorkspaceProxy::recordOperatorAnnotation(const QString &sessionId, const QString &pointId,
                                                 const QString &sampleFrame, const QString &author,
                                                 const QString &category, const QString &text)
{
    return runCommand(QStringLiteral("recordOperatorAnnotation"),
                      {{"sessionId", sessionId}, {"pointId", pointId}, {"sampleFrame", sampleFrame},
                       {"author", author}, {"category", category}, {"text", text}},
                      [this, sessionId, pointId, sampleFrame, author, category, text]() {
                          return m_workspace->recordOperatorAnnotation(sessionId, pointId, sampleFrame, author,
                                                                category, text);
                      }, true);
}

QVariantMap WorkspaceProxy::operatorAnnotations(const QString &sessionId, int offset, int limit)
{
    return runPayload(QStringLiteral("operatorAnnotations"),
                      {{"sessionId", sessionId}, {"offset", offset}, {"limit", limit}},
                      [this, sessionId, offset, limit]() {
                          return m_workspace->operatorAnnotations(sessionId, offset, limit);
                      }, true);
}

QVariantMap WorkspaceProxy::assessRecording(const QString &sessionId, const QVariantList &points, bool live)
{
    return runPayload(QStringLiteral("assessRecording"),
                      {{"sessionId", sessionId}, {"points", points}, {"live", live}},
                      [this, sessionId, points, live]() {
                          return m_workspace->assessRecording(sessionId, points, live);
                      }, true);
}

QVariantMap WorkspaceProxy::assessLiveRecording(const QString &sessionId, bool live)
{
    if (!m_workspace || !m_worker || m_remoteHost)
        return {};
    auto points = m_worker->recordings().value(sessionId).toMap().value("points").toList();
    for (auto &point : points) {
        auto values = point.toMap();
        values.remove("timeline");
        point = values;
    }
    return assessRecording(sessionId, points, live);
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

QString WorkspaceProxy::exportReport(const QString &sessionId, const QUrl &directory,
                                     const QString &language, bool recorded)
{
    const auto requestId = nextRequestId();
    m_lastRequestId = requestId;
    emit lastRequestIdChanged();
    if (!m_remoteHost) {
        const auto result = !m_workspace ? QVariantMap() :
            recorded ? m_workspace->exportRecordedReport(sessionId, directory, language)
                     : m_workspace->exportMeasurementReport(sessionId, directory, language);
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
    const auto remoteRequestId = m_remoteHost->exportReport(sessionId, directory, language, recorded);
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

QVariantMap WorkspaceProxy::exportMeasurementReport(const QString &sessionId, const QUrl &directory,
                                                    const QString &language)
{
    return runPayload(QStringLiteral("exportMeasurementReport"),
                      {{"sessionId", sessionId}, {"directory", directory}, {"language", language}},
                      [this, sessionId, directory, language]() {
                          return m_workspace->exportMeasurementReport(sessionId, directory, language);
                      }, true);
}

QVariantMap WorkspaceProxy::exportRecordedReport(const QString &sessionId, const QUrl &directory,
                                                 const QString &language)
{
    return runPayload(QStringLiteral("exportRecordedReport"),
                      {{"sessionId", sessionId}, {"directory", directory}, {"language", language}},
                      [this, sessionId, directory, language]() {
                          return m_workspace->exportRecordedReport(sessionId, directory, language);
                      }, true);
}

QString WorkspaceProxy::exportRecordedReportWithEventAudioAsync(const QString &sessionId, const QUrl &directory,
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
    return m_workspace->exportRecordedReportWithEventAudioAsync(sessionId, directory, language, clips);
}

QString WorkspaceProxy::inputChannelName(const QVariantMap &sourceSnapshot) const
{
    if (m_remoteHost || !m_workspace)
        return Workspace::formatInputChannelName(sourceSnapshot);
    return m_workspace->inputChannelName(sourceSnapshot);
}

} // namespace soundlevel
