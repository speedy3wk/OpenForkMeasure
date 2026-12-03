#include "hostproxy.h"

#include "remote/remoteclient.h"
#include "report/reporttranslator.h"
#include "worker/workerclient.h"
#include "workspace/workspace.h"

namespace control
{

QString HostProxy::inspectEventAudioAsync(const QString& measurementId, const QString& measurementPointId,
                                          const QString& clipId, int offset, int limit)
{
    if (m_remoteHost) {
        setError(tr("Event audio is available only on the measurement host."));
        return {};
    }
    return m_workspace ? m_workspace->inspectEventAudioAsync(measurementId, measurementPointId, clipId, offset, limit)
                       : QString();
}

QVariant HostProxy::previewProfile(const QVariant& profile, const QVariantMap& point, bool current)
{
    if (!m_workspace) {
        const auto error = tr("The measurement workspace is unavailable.");
        setError(error);
        return QVariantMap{{"rules", QVariantList{}}, {"error", error}};
    }
    const auto map =
        profile.canConvert<workspace::Profile>() ? profile.value<workspace::Profile>().toVariantMap() : profile.toMap();
    return m_workspace->previewProfile(map, point, current);
}

QVariant HostProxy::previewProfileAtLocation(const QVariant& profile, const QVariantMap& point,
                                             const QVariantMap& location, bool current)
{
    auto values = point;
    values.insert("audienceLocation", location);
    return previewProfile(profile, values, current);
}

QString HostProxy::registerExport(const QString& backendRequestId, const QString& error)
{
    const auto requestId = nextRequestId();
    if (error.isEmpty()) {
        m_pendingReports.insert(backendRequestId, requestId);
        return requestId;
    }
    QMetaObject::invokeMethod(
        this, [this, requestId, error]() { emit reportExportFinished(requestId, {{"error", error}}); },
        Qt::QueuedConnection);
    return requestId;
}

QList<workspace::ReportLanguage> HostProxy::reportLanguages() const
{
    QList<workspace::ReportLanguage> languages;
    for (const auto& choice : report::languageChoices()) {
        const auto map = choice.toMap();
        languages.append({map.value("code").toString(), map.value("name").toString()});
    }
    return languages;
}

QString HostProxy::exportReport(const QString& measurementId, const QUrl& directory, const QString& language,
                                bool recorded, const QVariantList& clips, const QString& layoutId)
{
    QString backendRequestId;
    QString error;
    if (m_remoteHost) {
        if (!clips.isEmpty())
            error = tr("Event-audio export is available only on the measurement host.");
        else if ((backendRequestId = m_remoteHost->exportReport(measurementId, directory, language, recorded, layoutId))
                     .isEmpty())
            error = tr("The remote report request could not be started.");
    } else if (!m_workspace) {
        error = tr("The measurement workspace is unavailable.");
    } else if ((backendRequestId =
                    m_workspace->exportReportAsync(measurementId, directory, language, recorded, clips, layoutId))
                   .isEmpty()) {
        error = m_workspace->lastError().isEmpty() ? tr("The report could not be exported.") : m_workspace->lastError();
    }
    return registerExport(backendRequestId, error);
}

bool HostProxy::cancelExport(const QString& requestId)
{
    if (!m_remoteHost)
        return false;
    for (auto it = m_pendingReports.cbegin(); it != m_pendingReports.cend(); ++it) {
        if (it.value() == requestId)
            return m_remoteHost->cancelReportExport(it.key());
    }
    return false;
}

QString HostProxy::exportEventAudio(const QString& measurementId, const QUrl& directory, const QVariantList& clips)
{
    QString backendRequestId;
    QString error;
    if (m_remoteHost) {
        error = tr("Event-audio export is available only on the measurement host.");
    } else if (!m_workspace) {
        error = tr("The measurement workspace is unavailable.");
    } else if ((backendRequestId = m_workspace->exportEventAudioAsync(measurementId, directory, clips)).isEmpty()) {
        error = m_workspace->lastError().isEmpty() ? tr("The event audio could not be exported.")
                                                  : m_workspace->lastError();
    }
    return registerExport(backendRequestId, error);
}

QVariant HostProxy::exportableEventClips(const QString& measurementId)
{
    if (m_remoteHost || !m_workspace)
        return QVariantMap{{"clips", QVariantList()}, {"count", 0}, {"error", QString()}};
    return m_workspace->exportableEventClips(measurementId);
}

QString HostProxy::inputChannelName(const QVariant& sourceSnapshot) const
{
    QVariantMap map;
    if (sourceSnapshot.canConvert<workspace::SourceSnapshot>()) {
        const auto source = sourceSnapshot.value<workspace::SourceSnapshot>();
        if (source.hasDataChanel)
            map.insert("dataChanel", source.dataChanel);
        if (!source.deviceName.isEmpty())
            map.insert("deviceName", source.deviceName);
    } else {
        map = sourceSnapshot.toMap();
    }
    if (m_remoteHost || !m_workspace)
        return workspace::Workspace::formatInputChannelName(map);
    return m_workspace->inputChannelName(map);
}

} // namespace control
