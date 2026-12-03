#include "host.h"

#include "remote/remoteclient.h"
#include "report/reporttranslator.h"
#include "worker/workerclient.h"
#include "workspace/workspace.h"
#include "common/qmlservices.h"

namespace control
{

namespace
{

QList<workspace::EventClipSelection> clipSelection(const QVariantList& clips)
{
    QList<workspace::EventClipSelection> result;
    result.reserve(clips.size());
    for (const auto& clip : clips) {
        const auto fields = clip.toMap();
        result.append({fields.value("measurementPointId").toString(), fields.value("clipId").toString()});
    }
    return result;
}

} // namespace

QString Host::clippingEventsAsync(const QString& measurementId, const QString& measurementPointId)
{
    if (m_remoteHost)
        return {};
    return m_workspace ? m_workspace->clippingEventsAsync(measurementId, measurementPointId) : QString();
}

QString Host::inspectEventAudioAsync(const QString& measurementId, const QString& measurementPointId,
                                     const QString& clipId, int offset, int limit)
{
    if (m_remoteHost) {
        setError(tr("Event audio is available only on the measurement host."));
        return {};
    }
    return m_workspace ? m_workspace->inspectEventAudioAsync(measurementId, measurementPointId, clipId, offset, limit)
                       : QString();
}

QJsonObject Host::previewProfileAtLocation(const workspace::Profile& profile, QJsonObject point,
                                           const workspace::LocationCorrection& location, bool current)
{
    auto* workspace = m_workspace;
    if (!workspace)
        workspace = qmlservices::Instance<workspace::Workspace>::get();
    if (!workspace) {
        const auto error = tr("The measurement workspace is unavailable.");
        setError(error);
        return {{"rules", QJsonArray{}}, {"error", error}};
    }
    point.insert("audienceLocation", location.toJson());
    return workspace->previewProfile(profile, point, current);
}

QString Host::registerExport(const QString& backendRequestId, const QString& error)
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

QList<workspace::ReportLanguage> Host::reportLanguages() const
{
    QList<workspace::ReportLanguage> languages;
    for (const auto& choice : report::languageChoices()) {
        const auto map = choice.toMap();
        languages.append({map.value("code").toString(), map.value("name").toString()});
    }
    return languages;
}

QString Host::exportReport(const QString& measurementId, const QUrl& directory, const QString& language, bool recorded,
                           const QVariantList& clips, const QString& layoutId)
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
    } else if ((backendRequestId = m_workspace->exportReportAsync(measurementId, directory, language, recorded,
                                                                  clipSelection(clips), layoutId))
                   .isEmpty()) {
        error = m_workspace->lastError().isEmpty() ? tr("The report could not be exported.") : m_workspace->lastError();
    }
    return registerExport(backendRequestId, error);
}

bool Host::cancelExport(const QString& requestId)
{
    if (!m_remoteHost)
        return false;
    for (auto it = m_pendingReports.cbegin(); it != m_pendingReports.cend(); ++it) {
        if (it.value() == requestId)
            return m_remoteHost->cancelReportExport(it.key());
    }
    return false;
}

QString Host::exportEventAudio(const QString& measurementId, const QUrl& directory, const QVariantList& clips)
{
    QString backendRequestId;
    QString error;
    if (m_remoteHost) {
        error = tr("Event-audio export is available only on the measurement host.");
    } else if (!m_workspace) {
        error = tr("The measurement workspace is unavailable.");
    } else if ((backendRequestId = m_workspace->exportEventAudioAsync(measurementId, directory, clipSelection(clips)))
                   .isEmpty()) {
        error = m_workspace->lastError().isEmpty() ? tr("The event audio could not be exported.")
                                                   : m_workspace->lastError();
    }
    return registerExport(backendRequestId, error);
}

QVariant Host::exportableEventClips(const QString& measurementId)
{
    const auto inventory = m_remoteHost || !m_workspace ? workspace::ExportableEventClips{}
                                                        : m_workspace->exportableEventClips(measurementId);
    QVariantList clips;
    clips.reserve(inventory.clips.size());
    for (const auto& [measurementPointId, clipId] : inventory.clips)
        clips.append(QVariantMap{{"measurementPointId", measurementPointId}, {"clipId", clipId}});
    return QVariantMap{{"clips", clips}, {"count", inventory.count}, {"error", inventory.error}};
}

QString Host::inputChannelName(const workspace::SourceSnapshot& sourceSnapshot) const
{
    if (m_remoteHost || !m_workspace)
        return workspace::Workspace::formatInputChannelName(sourceSnapshot);
    return m_workspace->inputChannelName(sourceSnapshot);
}

} // namespace control
