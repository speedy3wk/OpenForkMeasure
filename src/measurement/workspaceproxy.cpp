#include "measurement/workspaceproxy.h"

#include "measurement/workspace.h"
#include "remote/remoteclient.h"

namespace soundlevel {

namespace {

// The remote snapshot carries the same keys the local Workspace exposes, so the
// read-only properties can share one accessor.
QVariantList listFrom(const QVariantMap &snapshot, const char *key)
{
    return snapshot.value(QLatin1String(key)).toList();
}

} // namespace

WorkspaceProxy::WorkspaceProxy(Workspace *workspace, QObject *parent) :
    QObject(parent),
    m_workspace(workspace)
{
    connectWorkspace();
}

WorkspaceProxy::~WorkspaceProxy() = default;

void WorkspaceProxy::connectWorkspace()
{
    if (!m_workspace)
        return;
    connect(m_workspace, &Workspace::readyChanged, this, &WorkspaceProxy::readyChanged);
    connect(m_workspace, &Workspace::lastErrorChanged, this, &WorkspaceProxy::lastErrorChanged);
    connect(m_workspace, &Workspace::jobsChanged, this, &WorkspaceProxy::jobsChanged);
    connect(m_workspace, &Workspace::sessionsChanged, this, &WorkspaceProxy::sessionsChanged);
    connect(m_workspace, &Workspace::profilesChanged, this, &WorkspaceProxy::profilesChanged);
}

void WorkspaceProxy::connectRemoteHost()
{
    if (!m_remoteHost)
        return;
    connect(m_remoteHost, &remote::Client::workspaceSnapshotChanged, this, [this]() {
        refreshFromRemote();
        emit readyChanged();
        emit jobsChanged();
        emit sessionsChanged();
        emit profilesChanged();
        emit metricCatalogChanged();
    });
    connect(m_remoteHost, &remote::Client::connectionStateChanged, this, [this]() {
        refreshFromRemote();
        emit readyChanged();
    });
    connect(m_remoteHost, &remote::Client::workspaceCommandFinished, this,
            [this](const QString &commandId, const QVariantMap &response) {
                const auto operation = m_pendingOperations.take(commandId);
                if (operation.isEmpty())
                    return;
                const auto state = response.value("state").toString();
                const auto error = response.value("error").toString();
                if (state != QLatin1String("completed") && !error.isEmpty())
                    setError(error);
                emitFinished(operation, state.isEmpty() ? QStringLiteral("rejected") : state,
                             error, response.value("result").toMap());
            });
}

void WorkspaceProxy::refreshFromRemote()
{
    // The snapshot is the only source of remote state; nothing is cached here.
}

remote::Client *WorkspaceProxy::remoteHost() const
{
    return m_remoteHost;
}

void WorkspaceProxy::setRemoteHost(remote::Client *host)
{
    if (m_remoteHost == host)
        return;
    if (m_remoteHost)
        disconnect(m_remoteHost, nullptr, this, nullptr);
    m_remoteHost = host;
    m_pendingOperations.clear();
    m_remoteError.clear();
    connectRemoteHost();
    emit remoteHostChanged();
    emit readyChanged();
    emit lastErrorChanged();
    emit jobsChanged();
    emit sessionsChanged();
    emit profilesChanged();
    emit metricCatalogChanged();
}

bool WorkspaceProxy::isRemote() const
{
    return m_remoteHost != nullptr;
}

bool WorkspaceProxy::ready() const
{
    if (m_remoteHost) {
        return m_remoteHost->connectionState() == QLatin1String("connected") &&
            m_remoteHost->workspaceSnapshot().value("controlEnabled").toBool();
    }
    return m_workspace && m_workspace->ready();
}

QString WorkspaceProxy::lastError() const
{
    if (m_remoteHost)
        return m_remoteError;
    return m_workspace ? m_workspace->lastError() : QString();
}

QVariantList WorkspaceProxy::jobs() const
{
    if (m_remoteHost)
        return listFrom(m_remoteHost->workspaceSnapshot(), "jobs");
    return m_workspace ? m_workspace->jobs() : QVariantList();
}

QVariantList WorkspaceProxy::sessions() const
{
    if (m_remoteHost)
        return listFrom(m_remoteHost->workspaceSnapshot(), "sessions");
    return m_workspace ? m_workspace->sessions() : QVariantList();
}

QVariantList WorkspaceProxy::profiles() const
{
    if (m_remoteHost)
        return listFrom(m_remoteHost->workspaceSnapshot(), "profiles");
    return m_workspace ? m_workspace->profiles() : QVariantList();
}

QVariantList WorkspaceProxy::metricCatalog() const
{
    if (m_remoteHost)
        return listFrom(m_remoteHost->workspaceSnapshot(), "metricCatalog");
    return m_workspace ? m_workspace->metricCatalog() : QVariantList();
}

void WorkspaceProxy::setError(const QString &message)
{
    if (m_remoteHost) {
        if (m_remoteError == message)
            return;
        m_remoteError = message;
        emit lastErrorChanged();
        return;
    }
    // The local workspace owns its error text; fail() already emitted.
}

void WorkspaceProxy::emitFinished(const QString &operation, const QString &state,
                                  const QString &error, const QVariantMap &result)
{
    emit commandFinished(operation, state, error, result);
}

void WorkspaceProxy::runCommand(const QString &operation, const QVariantMap &arguments,
                                const std::function<QVariantMap()> &local, bool localOnly)
{
    if (!m_remoteHost) {
        const auto result = local();
        const auto error = m_workspace ? m_workspace->lastError() : QString();
        emitFinished(operation, error.isEmpty() ? QStringLiteral("completed") : QStringLiteral("rejected"),
                     error, result);
        return;
    }
    if (localOnly) {
        const auto message = tr("This action is only available on the measurement host.");
        setError(message);
        emitFinished(operation, QStringLiteral("denied"), message, {});
        return;
    }
    m_remoteError.clear();
    emit lastErrorChanged();
    const auto commandId = m_remoteHost->workspaceCommand(operation, arguments);
    if (commandId.isEmpty()) {
        const auto message = tr("Remote control is unavailable.");
        setError(message);
        emitFinished(operation, QStringLiteral("unavailable"), message, {});
        return;
    }
    m_pendingOperations.insert(commandId, operation);
}

void WorkspaceProxy::initialize()
{
    if (m_remoteHost) {
        emitFinished(QStringLiteral("initialize"), QStringLiteral("completed"), {}, {});
        return;
    }
    if (m_workspace)
        m_workspace->initialize();
    emitFinished(QStringLiteral("initialize"), QStringLiteral("completed"), {}, {});
}

void WorkspaceProxy::reload()
{
    if (m_remoteHost) {
        emitFinished(QStringLiteral("reload"), QStringLiteral("completed"), {}, {});
        return;
    }
    if (m_workspace)
        m_workspace->reload();
    emitFinished(QStringLiteral("reload"), QStringLiteral("completed"), {}, {});
}

void WorkspaceProxy::clearError()
{
    if (m_remoteHost) {
        if (m_remoteError.isEmpty())
            return;
        m_remoteError.clear();
        emit lastErrorChanged();
        return;
    }
    if (m_workspace)
        m_workspace->clearError();
}

void WorkspaceProxy::ensureDefaultJob()
{
    runCommand(QStringLiteral("ensureDefaultJob"), {},
               [this]() { m_workspace->ensureDefaultJob(); return QVariantMap(); });
}

void WorkspaceProxy::createJob(const QString &name, const QString &profileId,
                               const QVariantList &assessmentRules, const QString &rationale)
{
    runCommand(QStringLiteral("createJob"),
               {{"name", name}, {"profileId", profileId},
                {"assessmentRules", assessmentRules}, {"rationale", rationale}},
               [this, name, profileId, assessmentRules, rationale]() {
                   m_workspace->createJob(name, profileId, assessmentRules, rationale);
                   return QVariantMap();
               });
}

void WorkspaceProxy::renameJob(const QString &jobId, const QString &name)
{
    runCommand(QStringLiteral("renameJob"), {{"jobId", jobId}, {"name", name}},
               [this, jobId, name]() { m_workspace->renameJob(jobId, name); return QVariantMap(); });
}

void WorkspaceProxy::updateJobProfile(const QString &jobId, const QString &profileId,
                                      const QVariantList &assessmentRules, const QString &rationale)
{
    runCommand(QStringLiteral("updateJobProfile"),
               {{"jobId", jobId}, {"profileId", profileId},
                {"assessmentRules", assessmentRules}, {"rationale", rationale}},
               [this, jobId, profileId, assessmentRules, rationale]() {
                   m_workspace->updateJobProfile(jobId, profileId, assessmentRules, rationale);
                   return QVariantMap();
               });
}

void WorkspaceProxy::saveProfile(const QString &name, const QVariantList &assessmentRules,
                                 const QString &rationale, const QString &profileId)
{
    runCommand(QStringLiteral("saveProfile"),
               {{"name", name}, {"assessmentRules", assessmentRules},
                {"rationale", rationale}, {"profileId", profileId}},
               [this, name, assessmentRules, rationale, profileId]() {
                   m_workspace->saveProfile(name, assessmentRules, rationale, profileId);
                   return QVariantMap();
               });
}

void WorkspaceProxy::deleteProfile(const QString &profileId)
{
    runCommand(QStringLiteral("deleteProfile"), {{"profileId", profileId}},
               [this, profileId]() { m_workspace->deleteProfile(profileId); return QVariantMap(); });
}

void WorkspaceProxy::addPoint(const QString &jobId, const QString &name,
                              const QString &sourceId, const QVariantMap &chain)
{
    runCommand(QStringLiteral("addPoint"),
               {{"jobId", jobId}, {"name", name}, {"sourceId", sourceId}, {"chain", chain}},
               [this, jobId, name, sourceId, chain]() {
                   m_workspace->addPoint(jobId, name, sourceId, chain);
                   return QVariantMap();
               });
}

void WorkspaceProxy::updateAudienceLocation(const QString &jobId, const QString &pointId,
                                            const QVariantMap &location)
{
    runCommand(QStringLiteral("updateAudienceLocation"),
               {{"jobId", jobId}, {"pointId", pointId}, {"location", location}},
               [this, jobId, pointId, location]() {
                   m_workspace->updateAudienceLocation(jobId, pointId, location);
                   return QVariantMap();
               });
}

void WorkspaceProxy::archiveDraft(const QString &jobId)
{
    runCommand(QStringLiteral("archiveDraft"), {{"jobId", jobId}},
               [this, jobId]() { m_workspace->archiveDraft(jobId); return QVariantMap(); });
}

void WorkspaceProxy::prepareSession(const QString &jobId, const QString &name, const QString &operatorName)
{
    runCommand(QStringLiteral("prepareSession"),
               {{"jobId", jobId}, {"name", name}, {"operatorName", operatorName}},
               [this, jobId, name, operatorName]() {
                   m_workspace->prepareSession(jobId, name, operatorName);
                   return QVariantMap();
               });
}

void WorkspaceProxy::renameSession(const QString &sessionId, const QString &displayName)
{
    runCommand(QStringLiteral("renameSession"),
               {{"sessionId", sessionId}, {"displayName", displayName}},
               [this, sessionId, displayName]() {
                   m_workspace->renameSession(sessionId, displayName);
                   return QVariantMap();
               });
}

void WorkspaceProxy::cancelPreparation(const QString &sessionId, const QString &reason)
{
    runCommand(QStringLiteral("cancelPreparation"),
               {{"sessionId", sessionId}, {"reason", reason}},
               [this, sessionId, reason]() {
                   m_workspace->cancelPreparation(sessionId, reason);
                   return QVariantMap();
               });
}

void WorkspaceProxy::prepareRecording(const QString &sessionId, const QVariantMap &pressureScales,
                                      bool confirmedUnvalidated, int shortLeqWindowMinutes,
                                      bool eventAudioEnabled, qint64 eventAudioBudgetBytes)
{
    runCommand(QStringLiteral("prepareRecording"),
               {{"sessionId", sessionId}, {"pressureScales", pressureScales},
                {"confirmedUnvalidated", confirmedUnvalidated},
                {"shortLeqWindowMinutes", shortLeqWindowMinutes},
                {"eventAudioEnabled", eventAudioEnabled},
                {"eventAudioBudgetBytes", eventAudioBudgetBytes}},
               [this, sessionId, pressureScales, confirmedUnvalidated, shortLeqWindowMinutes,
                eventAudioEnabled, eventAudioBudgetBytes]() {
                   return m_workspace->prepareRecording(sessionId, pressureScales, confirmedUnvalidated,
                                                        shortLeqWindowMinutes, eventAudioEnabled,
                                                        eventAudioBudgetBytes);
               });
}

void WorkspaceProxy::importRecordedSession(const QString &sessionId, const QString &directory)
{
    runCommand(QStringLiteral("importRecordedSession"),
               {{"sessionId", sessionId}, {"directory", directory}},
               [this, sessionId, directory]() {
                   m_workspace->importRecordedSession(sessionId, directory);
                   return QVariantMap();
               });
}

void WorkspaceProxy::recordingScaleSuggestion(const QString &sessionPointId)
{
    runCommand(QStringLiteral("recordingScaleSuggestion"), {{"sessionPointId", sessionPointId}},
               [this, sessionPointId]() {
                   return m_workspace->recordingScaleSuggestion(sessionPointId);
               }, true);
}

void WorkspaceProxy::recordingRequest(const QString &sessionId)
{
    runCommand(QStringLiteral("recordingRequest"), {{"sessionId", sessionId}},
               [this, sessionId]() { return m_workspace->recordingRequest(sessionId); }, true);
}

void WorkspaceProxy::recordingTimeline(const QString &sessionId, const QString &pointId,
                                       double fromSeconds, double toSeconds, int maxBuckets)
{
    runCommand(QStringLiteral("recordingTimeline"),
               {{"sessionId", sessionId}, {"pointId", pointId}, {"fromSeconds", fromSeconds},
                {"toSeconds", toSeconds}, {"maxBuckets", maxBuckets}},
               [this, sessionId, pointId, fromSeconds, toSeconds, maxBuckets]() {
                   return m_workspace->recordingTimeline(sessionId, pointId, fromSeconds, toSeconds, maxBuckets);
               }, true);
}

void WorkspaceProxy::recordExternalPreCheck(const QString &sessionPointId, const QVariantMap &observation)
{
    runCommand(QStringLiteral("externalPreCheck"),
               {{"sessionPointId", sessionPointId}, {"observation", observation}},
               [this, sessionPointId, observation]() {
                   m_workspace->recordExternalPreCheck(sessionPointId, observation);
                   return QVariantMap();
               });
}

void WorkspaceProxy::recordExternalPostCheck(const QString &sessionPointId, const QVariantMap &observation)
{
    runCommand(QStringLiteral("externalPostCheck"),
               {{"sessionPointId", sessionPointId}, {"observation", observation}},
               [this, sessionPointId, observation]() {
                   m_workspace->recordExternalPostCheck(sessionPointId, observation);
                   return QVariantMap();
               });
}

void WorkspaceProxy::inspectCapturedPreCheck(const QString &sessionPointId, const QString &directory)
{
    runCommand(QStringLiteral("inspectCapturedCheck"),
               {{"sessionPointId", sessionPointId}, {"directory", directory}, {"post", false}},
               [this, sessionPointId, directory]() {
                   return m_workspace->inspectCapturedPreCheck(sessionPointId, directory);
               });
}

void WorkspaceProxy::inspectCapturedPostCheck(const QString &sessionPointId, const QString &directory)
{
    runCommand(QStringLiteral("inspectCapturedCheck"),
               {{"sessionPointId", sessionPointId}, {"directory", directory}, {"post", true}},
               [this, sessionPointId, directory]() {
                   return m_workspace->inspectCapturedPostCheck(sessionPointId, directory);
               });
}

void WorkspaceProxy::recordCapturedPreCheck(const QString &sessionPointId, const QString &directory,
                                            const QString &expectedDigest, const QVariantMap &documentation)
{
    runCommand(QStringLiteral("recordCapturedCheck"),
               {{"sessionPointId", sessionPointId}, {"directory", directory},
                {"expectedDigest", expectedDigest}, {"documentation", documentation}, {"post", false}},
               [this, sessionPointId, directory, expectedDigest, documentation]() {
                   m_workspace->recordCapturedPreCheck(sessionPointId, directory, expectedDigest, documentation);
                   return QVariantMap();
               });
}

void WorkspaceProxy::recordCapturedPostCheck(const QString &sessionPointId, const QString &directory,
                                             const QString &expectedDigest, const QVariantMap &documentation)
{
    runCommand(QStringLiteral("recordCapturedCheck"),
               {{"sessionPointId", sessionPointId}, {"directory", directory},
                {"expectedDigest", expectedDigest}, {"documentation", documentation}, {"post", true}},
               [this, sessionPointId, directory, expectedDigest, documentation]() {
                   m_workspace->recordCapturedPostCheck(sessionPointId, directory, expectedDigest, documentation);
                   return QVariantMap();
               });
}

void WorkspaceProxy::inspectGuidedCheck(const QString &sessionPointId, const QString &directory, bool post)
{
    runCommand(QStringLiteral("inspectGuidedCheck"),
               {{"sessionPointId", sessionPointId}, {"directory", directory}, {"post", post}},
               [this, sessionPointId, directory, post]() {
                   return m_workspace->inspectGuidedCheck(sessionPointId, directory, post);
               }, true);
}

void WorkspaceProxy::recordGuidedCheck(const QString &sessionPointId, const QString &directory,
                                       const QString &expectedDigest, bool post)
{
    runCommand(QStringLiteral("recordGuidedCheck"),
               {{"sessionPointId", sessionPointId}, {"directory", directory},
                {"expectedDigest", expectedDigest}, {"post", post}},
               [this, sessionPointId, directory, expectedDigest, post]() {
                   m_workspace->recordGuidedCheck(sessionPointId, directory, expectedDigest, post);
                   return QVariantMap();
               }, true);
}

void WorkspaceProxy::prepareAcousticCheck(const QString &sessionPointId, const QString &phase,
                                          double referenceDb, double frequencyHz, int durationSeconds)
{
    runCommand(QStringLiteral("prepareAcousticCheck"),
               {{"sessionPointId", sessionPointId}, {"phase", phase}, {"referenceDb", referenceDb},
                {"frequencyHz", frequencyHz}, {"durationSeconds", durationSeconds}},
               [this, sessionPointId, phase, referenceDb, frequencyHz, durationSeconds]() {
                   return m_workspace->prepareAcousticCheck(sessionPointId, phase, referenceDb,
                                                            frequencyHz, durationSeconds);
               }, true);
}

void WorkspaceProxy::prepareSourceAcousticCheck(const QString &sourceId, double referenceDb,
                                                double frequencyHz, int durationSeconds)
{
    runCommand(QStringLiteral("prepareSourceAcousticCheck"),
               {{"sourceId", sourceId}, {"referenceDb", referenceDb},
                {"frequencyHz", frequencyHz}, {"durationSeconds", durationSeconds}},
               [this, sourceId, referenceDb, frequencyHz, durationSeconds]() {
                   return m_workspace->prepareSourceAcousticCheck(sourceId, referenceDb,
                                                                  frequencyHz, durationSeconds);
               }, true);
}

void WorkspaceProxy::inspectSourceAcousticCheck(const QString &sourceId, const QString &captureId)
{
    runCommand(QStringLiteral("inspectSourceAcousticCheck"),
               {{"sourceId", sourceId}, {"captureId", captureId}},
               [this, sourceId, captureId]() {
                   return m_workspace->inspectSourceAcousticCheck(sourceId, captureId);
               }, true);
}

void WorkspaceProxy::applySourceAcousticGain(const QString &sourceId, const QString &captureId,
                                             const QString &expectedDigest, bool confirmed)
{
    runCommand(QStringLiteral("applySourceAcousticGain"),
               {{"sourceId", sourceId}, {"captureId", captureId},
                {"expectedDigest", expectedDigest}, {"confirmed", confirmed}},
               [this, sourceId, captureId, expectedDigest, confirmed]() {
                   m_workspace->applySourceAcousticGain(sourceId, captureId, expectedDigest, confirmed);
                   return QVariantMap();
               }, true);
}

void WorkspaceProxy::applyCapturedGain(const QString &sessionPointId, const QString &checkId, bool confirmed)
{
    runCommand(QStringLiteral("applyCapturedGain"),
               {{"sessionPointId", sessionPointId}, {"checkId", checkId}, {"confirmed", confirmed}},
               [this, sessionPointId, checkId, confirmed]() {
                   return m_workspace->applyCapturedGain(sessionPointId, checkId, confirmed);
               });
}

void WorkspaceProxy::prepareLocationCheck(const QString &sessionPointId, const QString &position,
                                          const QString &locationName, int durationSeconds,
                                          const QVariantMap &signalSettings, const QString &baselineId)
{
    runCommand(QStringLiteral("prepareLocationCheck"),
               {{"sessionPointId", sessionPointId}, {"position", position},
                {"locationName", locationName}, {"durationSeconds", durationSeconds},
                {"signalSettings", signalSettings}, {"baselineId", baselineId}},
               [this, sessionPointId, position, locationName, durationSeconds, signalSettings, baselineId]() {
                   return m_workspace->prepareLocationCheck(sessionPointId, position, locationName,
                                                            durationSeconds, signalSettings, baselineId);
               }, true);
}

void WorkspaceProxy::inspectLocationCheck(const QString &sessionPointId, const QString &captureId)
{
    runCommand(QStringLiteral("inspectLocation"),
               {{"sessionPointId", sessionPointId}, {"captureId", captureId}},
               [this, sessionPointId, captureId]() {
                   return m_workspace->inspectLocationCheck(sessionPointId, captureId);
               });
}

void WorkspaceProxy::applyCapturedLocation(const QString &sessionPointId, const QString &baselineId,
                                           const QString &targetId, bool confirmed)
{
    runCommand(QStringLiteral("applyLocation"),
               {{"sessionPointId", sessionPointId}, {"baselineId", baselineId},
                {"targetId", targetId}, {"confirmed", confirmed}},
               [this, sessionPointId, baselineId, targetId, confirmed]() {
                   return m_workspace->applyCapturedLocation(sessionPointId, baselineId, targetId, confirmed);
               });
}

void WorkspaceProxy::setLocationEnabled(const QString &sessionPointId, bool enabled)
{
    runCommand(QStringLiteral("setLocationEnabled"),
               {{"sessionPointId", sessionPointId}, {"enabled", enabled}},
               [this, sessionPointId, enabled]() {
                   return m_workspace->setLocationEnabled(sessionPointId, enabled);
               });
}

void WorkspaceProxy::clippingEvents(const QString &sessionId, const QString &pointId)
{
    runCommand(QStringLiteral("clippingEvents"),
               {{"sessionId", sessionId}, {"pointId", pointId}},
               [this, sessionId, pointId]() {
                   return m_workspace->clippingEvents(sessionId, pointId);
               }, true);
}

void WorkspaceProxy::inspectEventAudioAsync(const QString &sessionId, const QString &pointId,
                                            const QString &clipId, int offset, int limit)
{
    runCommand(QStringLiteral("inspectEventAudio"),
               {{"sessionId", sessionId}, {"pointId", pointId}, {"clipId", clipId},
                {"offset", offset}, {"limit", limit}},
               [this, sessionId, pointId, clipId, offset, limit]() {
                   m_workspace->inspectEventAudioAsync(sessionId, pointId, clipId, offset, limit);
                   return QVariantMap();
               }, true);
}

void WorkspaceProxy::recordOperatorAnnotation(const QString &sessionId, const QString &pointId,
                                              const QString &sampleFrame, const QString &author,
                                              const QString &category, const QString &text)
{
    runCommand(QStringLiteral("recordOperatorAnnotation"),
               {{"sessionId", sessionId}, {"pointId", pointId}, {"sampleFrame", sampleFrame},
                {"author", author}, {"category", category}, {"text", text}},
               [this, sessionId, pointId, sampleFrame, author, category, text]() {
                   m_workspace->recordOperatorAnnotation(sessionId, pointId, sampleFrame, author, category, text);
                   return QVariantMap();
               }, true);
}

void WorkspaceProxy::operatorAnnotations(const QString &sessionId, int offset, int limit)
{
    runCommand(QStringLiteral("operatorAnnotations"),
               {{"sessionId", sessionId}, {"offset", offset}, {"limit", limit}},
               [this, sessionId, offset, limit]() {
                   return m_workspace->operatorAnnotations(sessionId, offset, limit);
               }, true);
}

void WorkspaceProxy::assessRecording(const QString &sessionId, const QVariantList &points, bool live)
{
    runCommand(QStringLiteral("assessRecording"),
               {{"sessionId", sessionId}, {"points", points}, {"live", live}},
               [this, sessionId, points, live]() {
                   return m_workspace->assessRecording(sessionId, points, live);
               }, true);
}

void WorkspaceProxy::previewProfile(const QVariantMap &profile, const QVariantMap &point, bool current)
{
    runCommand(QStringLiteral("previewProfile"),
               {{"profile", profile}, {"point", point}, {"current", current}},
               [this, profile, point, current]() {
                   return m_workspace->previewProfile(profile, point, current);
               }, true);
}

void WorkspaceProxy::exportPreparationReport(const QString &sessionId, const QUrl &directory,
                                             const QString &language)
{
    runCommand(QStringLiteral("exportPreparationReport"),
               {{"sessionId", sessionId}, {"directory", directory}, {"language", language}},
               [this, sessionId, directory, language]() {
                   return m_workspace->exportPreparationReport(sessionId, directory, language);
               }, true);
}

void WorkspaceProxy::exportRecordedReport(const QString &sessionId, const QUrl &directory,
                                          const QString &language)
{
    runCommand(QStringLiteral("exportRecordedReport"),
               {{"sessionId", sessionId}, {"directory", directory}, {"language", language}},
               [this, sessionId, directory, language]() {
                   return m_workspace->exportRecordedReport(sessionId, directory, language);
               }, true);
}

void WorkspaceProxy::exportRecordedReportWithEventAudioAsync(const QString &sessionId, const QUrl &directory,
                                                             const QString &language,
                                                             const QVariantList &clips)
{
    runCommand(QStringLiteral("exportRecordedReportWithEventAudio"),
               {{"sessionId", sessionId}, {"directory", directory},
                {"language", language}, {"clips", clips}},
               [this, sessionId, directory, language, clips]() {
                   m_workspace->exportRecordedReportWithEventAudioAsync(sessionId, directory, language, clips);
                   return QVariantMap();
               }, true);
}

void WorkspaceProxy::inputChannelName(const QVariantMap &sourceSnapshot)
{
    runCommand(QStringLiteral("inputChannelName"), {{"sourceSnapshot", sourceSnapshot}},
               [this, sourceSnapshot]() {
                   return QVariantMap{{"name", m_workspace->inputChannelName(sourceSnapshot)}};
               }, true);
}

void WorkspaceProxy::deleteJob(const QString &jobId)
{
    runCommand(QStringLiteral("deleteJob"), {{"jobId", jobId}},
               [this, jobId]() { m_workspace->deleteJob(jobId); return QVariantMap(); }, true);
}

void WorkspaceProxy::deleteSession(const QString &sessionId)
{
    runCommand(QStringLiteral("deleteSession"), {{"sessionId", sessionId}},
               [this, sessionId]() { m_workspace->deleteSession(sessionId); return QVariantMap(); }, true);
}

} // namespace soundlevel
