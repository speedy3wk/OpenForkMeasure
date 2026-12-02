#include "workspaceproxy.h"

#include "workspace.h"
#include "remote/remoteclient.h"
#include "report/reporttranslator.h"
#include "worker/workerclient.h"

namespace workspace {

QVariant WorkspaceProxy::clippingEvents(const QString &measurementId, const QString &measurementPointId)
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

QVariant WorkspaceProxy::operatorAnnotations(const QString &measurementId, int offset, int limit)
{
    return runPayload(QStringLiteral("operatorAnnotations"),
                      {{"measurementId", measurementId}, {"offset", offset}, {"limit", limit}},
                      [this, measurementId, offset, limit]() {
                          return m_workspace->operatorAnnotations(measurementId, offset, limit);
                      }, true);
}

QVariant WorkspaceProxy::assessRecording(const QString &measurementId, const QVariantList &points, bool live)
{
    return runPayload(QStringLiteral("assessRecording"),
                      {{"measurementId", measurementId}, {"points", points}, {"live", live}},
                      [this, measurementId, points, live]() {
                          return m_workspace->assessRecording(measurementId, points, live);
                      }, true);
}

QVariant WorkspaceProxy::assessLiveRecording(const QString &measurementId, bool live)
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

QVariant WorkspaceProxy::previewProfile(const QVariant &profile, const QVariantMap &point, bool current)
{
    if (!m_workspace) {
        const auto error = tr("The measurement workspace is unavailable.");
        setError(error);
        return QVariantMap{{"rules", QVariantList{}}, {"error", error}};
    }
    const auto map = profile.canConvert<workspace::Profile>() ?
        profile.value<workspace::Profile>().toVariantMap() : profile.toMap();
    return m_workspace->previewProfile(map, point, current);
}

QVariant WorkspaceProxy::previewProfileAtLocation(const QVariant &profile, const QVariantMap &point,
                                                      const QVariantMap &location, bool current)
{
    auto values = point;
    values.insert("audienceLocation", location);
    return previewProfile(profile, values, current);
}

// Both export kinds answer through reportExportFinished under one proxy request ID.
QString WorkspaceProxy::registerExport(const QString &backendRequestId, const QString &error)
{
    const auto requestId = nextRequestId();
    m_lastRequestId = requestId;
    emit lastRequestIdChanged();
    if (error.isEmpty()) {
        m_pendingReports.insert(backendRequestId, requestId);
        return requestId;
    }
    QMetaObject::invokeMethod(this, [this, requestId, error]() {
        emit reportExportFinished(requestId, {{"error", error}});
    }, Qt::QueuedConnection);
    return requestId;
}

QList<workspace::ReportLanguage> WorkspaceProxy::reportLanguages() const
{
    QList<workspace::ReportLanguage> languages;
    for (const auto &choice : report::languageChoices()) {
        const auto map = choice.toMap();
        languages.append({map.value("code").toString(), map.value("name").toString()});
    }
    return languages;
}

QString WorkspaceProxy::exportReport(const QString &measurementId, const QUrl &directory,
                                     const QString &language, bool recorded, const QVariantList &clips,
                                     const QString &layoutId)
{
    QString backendRequestId;
    QString error;
    if (m_remoteHost) {
        // The measurement host exports no event audio; the clips never leave this computer.
        if (!clips.isEmpty())
            error = tr("Event-audio export is available only on the measurement host.");
        else if ((backendRequestId = m_remoteHost->exportReport(measurementId, directory, language, recorded, layoutId)).isEmpty())
            error = tr("The remote report request could not be started.");
    } else if (!m_workspace) {
        error = tr("The measurement workspace is unavailable.");
    } else if ((backendRequestId = m_workspace->exportReportAsync(measurementId, directory, language, recorded, clips, layoutId))
                   .isEmpty()) {
        error = m_workspace->lastError().isEmpty() ? tr("The report could not be exported.") : m_workspace->lastError();
    }
    return registerExport(backendRequestId, error);
}

bool WorkspaceProxy::cancelExport(const QString &requestId)
{
    if (!m_remoteHost)
        return false;
    for (auto it = m_pendingReports.cbegin(); it != m_pendingReports.cend(); ++it) {
        if (it.value() == requestId)
            return m_remoteHost->cancelReportExport(it.key());
    }
    return false;
}

QString WorkspaceProxy::exportEventAudio(const QString &measurementId, const QUrl &directory,
                                         const QVariantList &clips)
{
    QString backendRequestId;
    QString error;
    if (m_remoteHost) {
        error = tr("Event-audio export is available only on the measurement host.");
    } else if (!m_workspace) {
        error = tr("The measurement workspace is unavailable.");
    } else if ((backendRequestId = m_workspace->exportEventAudioAsync(measurementId, directory, clips)).isEmpty()) {
        error = m_workspace->lastError().isEmpty() ? tr("The event audio could not be exported.") :
                                                     m_workspace->lastError();
    }
    return registerExport(backendRequestId, error);
}

QVariant WorkspaceProxy::exportableEventClips(const QString &measurementId)
{
    if (m_remoteHost || !m_workspace)
        return QVariantMap{{"clips", QVariantList()}, {"count", 0}, {"error", QString()}};
    return m_workspace->exportableEventClips(measurementId);
}

QString WorkspaceProxy::inputChannelName(const QVariant &sourceSnapshot) const
{
    QVariantMap map;
    if (sourceSnapshot.canConvert<workspace::SourceSnapshot>()) {
        const auto s = sourceSnapshot.value<workspace::SourceSnapshot>();
        if (s.hasDataChanel)
            map.insert("dataChanel", s.dataChanel);
        if (!s.deviceName.isEmpty())
            map.insert("deviceName", s.deviceName);
    } else {
        map = sourceSnapshot.toMap();
    }
    if (m_remoteHost || !m_workspace)
        return Workspace::formatInputChannelName(map);
    return m_workspace->inputChannelName(map);
}

} // namespace workspace
