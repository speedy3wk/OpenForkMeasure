#include "measurement/workspaceproxy.h"

#include "measurement/workspace.h"
#include "measurement/worker/workerclient.h"
#include "remote/remoteclient.h"

#include <utility>

namespace soundlevel {

namespace {

// The remote snapshot carries the same keys the local Workspace exposes, so the
// read-only properties can share one accessor.
QVariantList listFrom(const QVariantMap &snapshot, const char *key)
{
    return snapshot.value(QLatin1String(key)).toList();
}

} // namespace

WorkspaceProxy::WorkspaceProxy(QObject *parent) :
    QObject(parent)
{
    m_timelineSourceList = new SourceList(this, false);
    m_timelineSource = std::make_shared<MeasurementTimelineSource>();
    m_timelineSourceList->appendItem(Shared::Source(m_timelineSource), true);
}

WorkspaceProxy::~WorkspaceProxy()
{
    clearLocalObservations();
}

Workspace *WorkspaceProxy::localWorkspace() const
{
    return m_workspace;
}

void WorkspaceProxy::setLocalWorkspace(Workspace *workspace)
{
    if (m_workspace == workspace)
        return;
    if (m_workspace)
        disconnect(m_workspace, nullptr, this, nullptr);
    m_workspace = workspace;
    connectWorkspace();
    emit localWorkspaceChanged();
    emitAllChanged();
}

WorkerClient *WorkspaceProxy::localWorker() const
{
    return m_worker;
}

void WorkspaceProxy::setLocalWorker(WorkerClient *worker)
{
    if (m_worker == worker)
        return;
    clearLocalObservations();
    if (m_worker)
        disconnect(m_worker, nullptr, this, nullptr);
    m_worker = worker;
    m_localError.clear();
    connectWorkerSignals();
    emit localWorkerChanged();
    emitAllChanged();
}

void WorkspaceProxy::connectWorkspace()
{
    if (!m_workspace)
        return;
    connect(m_workspace, &Workspace::readyChanged, this, &WorkspaceProxy::readyChanged);
    connect(m_workspace, &Workspace::lastErrorChanged, this, [this]() {
        if (m_workspace && !m_workspace->lastError().isEmpty())
            m_localError.clear();
        emit lastErrorChanged();
    });
    connect(m_workspace, &Workspace::jobsChanged, this, &WorkspaceProxy::jobsChanged);
    connect(m_workspace, &Workspace::sessionsChanged, this, &WorkspaceProxy::sessionsChanged);
    connect(m_workspace, &Workspace::profilesChanged, this, &WorkspaceProxy::profilesChanged);
    connect(m_workspace, &Workspace::operatorAnnotationsChanged, this,
            &WorkspaceProxy::operatorAnnotationsChanged);
    connect(m_workspace, &Workspace::eventAudioInspectionFinished, this,
            &WorkspaceProxy::eventAudioInspectionFinished);
    connect(m_workspace, &Workspace::eventAudioExportFinished, this,
            &WorkspaceProxy::eventAudioExportFinished);
}

void WorkspaceProxy::connectWorkerSignals()
{
    if (!m_worker)
        return;
    connect(m_worker, &QObject::destroyed, this, [this]() {
        m_localObservations.clear();
        m_localError.clear();
        emit localWorkerChanged();
        emitAllChanged();
    });
    connect(m_worker, &WorkerClient::connectionStateChanged, this, &WorkspaceProxy::workerStateChanged);
    connect(m_worker, &WorkerClient::statusChanged, this, &WorkspaceProxy::workerStatusChanged);
    connect(m_worker, &WorkerClient::statusChanged, this, &WorkspaceProxy::lastUpdateUtcChanged);
    connect(m_worker, &WorkerClient::statusChanged, this, &WorkspaceProxy::recordingMayBeActiveChanged);
    connect(m_worker, &WorkerClient::recordingsChanged, this, &WorkspaceProxy::recordingsChanged);
    connect(m_worker, &WorkerClient::lastErrorChanged, this, [this]() {
        if (m_worker && !m_worker->lastError().isEmpty()) {
            m_localError = m_worker->lastError();
            if (!m_remoteHost)
                emit lastErrorChanged();
        }
    });
}

void WorkspaceProxy::connectRemoteHost()
{
    if (!m_remoteHost)
        return;
    connect(m_remoteHost, &QObject::destroyed, this, [this]() { setRemoteHost(nullptr); });
    connect(m_remoteHost, &remote::Client::workspaceSnapshotChanged, this, &WorkspaceProxy::emitAllChanged);
    connect(m_remoteHost, &remote::Client::recordingCommandsChanged, this,
            &WorkspaceProxy::recordingCommandsChanged);
    connect(m_remoteHost, &remote::Client::connectionStateChanged, this, [this]() {
        emit readyChanged();
        emit workerStateChanged();
    });
    connect(m_remoteHost, &remote::Client::reportExportFinished, this,
            [this](const QString &remoteRequestId, const QUrl &directory, const QString &error) {
                const auto requestId = m_pendingReports.take(remoteRequestId);
                if (requestId.isEmpty())
                    return;
                emit reportExportFinished(requestId, directory, error);
            });
    connect(m_remoteHost, &remote::Client::recordingTimelineFinished, this,
            [this](const QString &remoteRequestId, const QVariantMap &result) {
                const auto pending = m_pendingTimelines.take(remoteRequestId);
                if (pending.requestId.isEmpty())
                    return;
                emit recordingTimelineFinished(pending.requestId, pending.sessionId, pending.pointId, result);
            });
    connect(m_remoteHost, &remote::Client::workspaceCommandFinished, this,
            [this](const QString &commandId, const QVariantMap &response) {
                const auto pending = m_pendingOperations.take(commandId);
                if (pending.isEmpty())
                    return;
                const auto parts = pending.split(QLatin1Char('\n'));
                const auto state = response.value("state").toString();
                const auto error = response.value("error").toString();
                if (state != QLatin1String("completed") && !error.isEmpty())
                    setError(error);
                emitFinished(parts.value(0), parts.value(1),
                             state.isEmpty() ? QStringLiteral("rejected") : state,
                             error, response.value("result").toMap());
            });
}

void WorkspaceProxy::emitAllChanged()
{
    emit readyChanged();
    emit lastErrorChanged();
    emit jobsChanged();
    emit sessionsChanged();
    emit profilesChanged();
    emit metricCatalogChanged();
    emit measurementSourcesChanged();
    emit workerStateChanged();
    emit workerStatusChanged();
    emit recordingsChanged();
    emit recordingCommandsChanged();
    emit recordingMayBeActiveChanged();
    emit lastUpdateUtcChanged();
    emit controlEnabledChanged();
    emit guidedCaptureWorkflowsChanged();
    emit profileTemplatesAvailableChanged();
    emit eventAudioRecordingAvailableChanged();
}

remote::Client *WorkspaceProxy::remoteHost() const
{
    return m_remoteHost;
}

void WorkspaceProxy::setRemoteHost(remote::Client *host)
{
    if (m_remoteHost == host)
        return;
    if (!m_remoteHost)
        clearLocalObservations();
    const auto pendingOperations = std::exchange(m_pendingOperations, {});
    const auto pendingTimelines = std::exchange(m_pendingTimelines, {});
    const auto pendingReports = std::exchange(m_pendingReports, {});
    if (m_remoteHost)
        disconnect(m_remoteHost, nullptr, this, nullptr);
    m_remoteHost = host;
    m_remoteError.clear();
    connectRemoteHost();
    emit remoteHostChanged();
    emitAllChanged();
    const auto message = tr("The host changed before confirmation. Check the original host before retrying.");
    for (const auto &pending : pendingOperations) {
        const auto parts = pending.split(QLatin1Char('\n'));
        emitFinished(parts.value(0), parts.value(1), QStringLiteral("unknown"), message, {});
    }
    for (const auto &pending : pendingTimelines)
        emit recordingTimelineFinished(pending.requestId, pending.sessionId, pending.pointId, {{"error", message}});
    for (const auto &requestId : pendingReports)
        emit reportExportFinished(requestId, {}, message);
}

QString WorkspaceProxy::lastRequestId() const
{
    return m_lastRequestId;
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
    if (!m_localError.isEmpty())
        return m_localError;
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

QStringList WorkspaceProxy::availableChartTypes(const QString &profileId) const
{
    if (m_remoteHost) {
        QStringList types;
        for (const auto &entry : listFrom(m_remoteHost->workspaceSnapshot(), "availableChartTypes"))
            types.append(entry.toString());
        return types;
    }
    return m_workspace ? m_workspace->availableChartTypes(profileId) : QStringList();
}

QVariantList WorkspaceProxy::metricCatalog() const
{
    if (m_remoteHost)
        return listFrom(m_remoteHost->workspaceSnapshot(), "metricCatalog");
    return m_workspace ? m_workspace->metricCatalog() : QVariantList();
}

QVariantList WorkspaceProxy::measurementSources() const
{
    if (m_remoteHost)
        return listFrom(m_remoteHost->workspaceSnapshot(), "measurementSources");
    // The local source list is owned by the QML source model, not the workspace.
    return {};
}

SourceList *WorkspaceProxy::timelineSourceList() const
{
    return m_timelineSourceList;
}

QUuid WorkspaceProxy::timelineSourceId() const
{
    return m_timelineSource ? m_timelineSource->uuid() : QUuid{};
}

QString WorkspaceProxy::workerState() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshot().value("workerState").toString();
    return m_worker ? m_worker->connectionState() : QString();
}

QVariantMap WorkspaceProxy::workerStatus() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshot().value("workerStatus").toMap();
    return m_worker ? m_worker->status() : QVariantMap();
}

QVariantMap WorkspaceProxy::recordings() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshot().value("recordings").toMap();
    return m_worker ? m_worker->recordings() : QVariantMap();
}

QVariantMap WorkspaceProxy::recordingCommands() const
{
    return m_remoteHost ? m_remoteHost->recordingCommands() : QVariantMap();
}

bool WorkspaceProxy::recordingMayBeActive() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshot().value("workerStatus").toMap()
            .value("activeSessions").toInt() > 0;
    return m_worker && m_worker->recordingMayBeActive();
}

QString WorkspaceProxy::lastUpdateUtc() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshot().value("lastUpdateUtc").toString();
    return m_worker ? m_worker->lastUpdateUtc() : QString();
}

bool WorkspaceProxy::controlEnabled() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshot().value("controlEnabled").toBool();
    return true;
}

bool WorkspaceProxy::guidedCaptureWorkflows() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshot().value("guidedCaptureWorkflows").toBool();
    return true;
}

bool WorkspaceProxy::profileTemplatesAvailable() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshot().value("profileTemplatesAvailable").toBool();
    return true;
}

bool WorkspaceProxy::eventAudioRecordingAvailable() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshot().value("eventAudioRecordingAvailable").toBool();
    return true;
}

void WorkspaceProxy::setError(const QString &message)
{
    auto &error = m_remoteHost ? m_remoteError : m_localError;
    if (error == message)
        return;
    error = message;
    emit lastErrorChanged();
}

void WorkspaceProxy::emitFinished(const QString &requestId, const QString &operation, const QString &state,
                                  const QString &error, const QVariantMap &result)
{
    emit commandFinished(requestId, operation, state, error, result);
}

void WorkspaceProxy::queueFinished(const QString &requestId, const QString &operation, const QString &state,
                                   const QString &error, const QVariantMap &result)
{
    QMetaObject::invokeMethod(this, [this, requestId, operation, state, error, result]() {
        emitFinished(requestId, operation, state, error, result);
    }, Qt::QueuedConnection);
}

bool WorkspaceProxy::hasLocalBackend(LocalBackend backend) const
{
    // QML can call a command before the localWorkspace/localWorker bindings have
    // been evaluated, so a proxy without the object a command needs answers as
    // "not available" instead of dereferencing a null pointer.
    return backend == LocalBackend::Worker ? m_worker != nullptr : m_workspace != nullptr;
}

QString WorkspaceProxy::nextRequestId()
{
    return QStringLiteral("request-%1").arg(++m_requestCounter);
}

bool WorkspaceProxy::runCommand(const QString &operation, const QVariantMap &arguments,
                                const std::function<bool()> &local, bool localOnly,
                                LocalBackend backend)
{
    const auto requestId = nextRequestId();
    m_lastRequestId = requestId;
    emit lastRequestIdChanged();
    if (!m_remoteHost) {
        clearError();
        const bool available = hasLocalBackend(backend);
        if (!available)
            setError(backend == LocalBackend::Worker ? tr("The measurement worker is unavailable.")
                                                      : tr("The measurement workspace is unavailable."));
        const auto ok = available && local();
        if (!ok && lastError().isEmpty())
            setError(tr("The measurement action could not be completed."));
        const auto error = ok ? QString() : lastError();
        queueFinished(requestId, operation, ok ? QStringLiteral("completed") : QStringLiteral("failed"),
                      error, {});
        return ok;
    }
    if (localOnly) {
        const auto message = tr("This action is only available on the measurement host.");
        setError(message);
        queueFinished(requestId, operation, QStringLiteral("denied"), message, {});
        return false;
    }
    m_remoteError.clear();
    emit lastErrorChanged();
    const auto commandId = m_remoteHost->workspaceCommand(operation, arguments);
    if (commandId.isEmpty()) {
        const auto message = tr("Remote control is unavailable.");
        setError(message);
        queueFinished(requestId, operation, QStringLiteral("unavailable"), message, {});
        return false;
    }
    m_pendingOperations.insert(commandId, requestId + QLatin1Char('\n') + operation);
    return true;
}

QVariantMap WorkspaceProxy::runPayload(const QString &operation, const QVariantMap &arguments,
                                       const std::function<QVariantMap()> &local, bool localOnly,
                                       LocalBackend backend)
{
    if (!m_remoteHost) {
        const auto requestId = nextRequestId();
        m_lastRequestId = requestId;
        emit lastRequestIdChanged();
        const bool available = hasLocalBackend(backend);
        const auto result = available ? local() : QVariantMap();
        auto error = available ? result.value("error").toString() :
            backend == LocalBackend::Worker ? tr("The measurement worker is unavailable.") :
                                              tr("The measurement workspace is unavailable.");
        if (available && result.isEmpty() && error.isEmpty())
            error = m_workspace && !m_workspace->lastError().isEmpty() ? m_workspace->lastError() :
                tr("The measurement action could not be completed.");
        if (!error.isEmpty() && lastError() != error)
            setError(error);
        queueFinished(requestId, operation, error.isEmpty() ? QStringLiteral("completed") : QStringLiteral("failed"),
                      error, result);
        return result;
    }
    // A remote payload arrives with the reply; the caller correlates it through
    // lastRequestId and commandFinished.
    runCommand(operation, arguments, []() { return true; }, localOnly);
    return {};
}

QString WorkspaceProxy::call(const QString &operation, const QVariantMap &arguments)
{
    const auto str = [&arguments](const char *key) { return arguments.value(QLatin1String(key)).toString(); };
    const auto map = [&arguments](const char *key) { return arguments.value(QLatin1String(key)).toMap(); };
    const auto list = [&arguments](const char *key) { return arguments.value(QLatin1String(key)).toList(); };
    const auto num = [&arguments](const char *key) { return arguments.value(QLatin1String(key)).toDouble(); };
    const auto integer = [&arguments](const char *key) { return arguments.value(QLatin1String(key)).toInt(); };
    const auto flag = [&arguments](const char *key) { return arguments.value(QLatin1String(key)).toBool(); };

    if (operation == QLatin1String("createJob")) {
        createJob(str("name"), str("profileId"), list("assessmentRules"), str("rationale"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("renameJob")) {
        renameJob(str("jobId"), str("name"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("updateJobProfile")) {
        updateJobProfile(str("jobId"), str("profileId"), list("assessmentRules"), str("rationale"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("saveProfile")) {
        saveProfile(str("name"), list("assessmentRules"), str("rationale"), str("profileId"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("deleteProfile")) {
        deleteProfile(str("profileId"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("addPoint")) {
        addPoint(str("jobId"), str("name"), str("sourceId"), map("chain"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("updatePoint")) {
        updatePoint(str("jobId"), str("pointId"), str("name"), str("sourceId"), map("chain"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("deletePoint")) {
        deletePoint(str("jobId"), str("pointId"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("updateAudienceLocation")) {
        updateAudienceLocation(str("jobId"), str("pointId"), map("location"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("archiveDraft")) {
        archiveDraft(str("jobId"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("prepareSession")) {
        prepareSession(str("jobId"), str("name"), str("operatorName"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("renameSession")) {
        renameSession(str("sessionId"), str("displayName"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("cancelPreparation")) {
        cancelPreparation(str("sessionId"), str("reason"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("prepareRecording")) {
        prepareRecording(str("sessionId"), map("pressureScales"), flag("confirmedUnvalidated"),
                         integer("shortLeqWindowMinutes"), flag("eventAudioEnabled"),
                         qint64(num("eventAudioBudgetBytes")));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("importRecordedSession")) {
        importRecordedSession(str("sessionId"), str("directory"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("startRecording")) {
        startRecording(str("sessionId"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("stopRecording")) {
        stopRecording(str("sessionId"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("externalPreCheck")) {
        recordExternalPreCheck(str("pointId"), map("observation"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("externalPostCheck")) {
        recordExternalPostCheck(str("pointId"), map("observation"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("inspectCapturedCheck")) {
        inspectCapturedCheck(str("pointId"), str("checkSessionId"), str("directory"), flag("post"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("recordCapturedCheck")) {
        recordCapturedCheck(str("pointId"), str("checkSessionId"), str("directory"),
                            str("expectedDigest"), map("documentation"), flag("post"), flag("guided"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("captureCheck")) {
        return captureCheck(str("pointId"), str("phase"), num("referenceDb"),
                            num("frequencyHz"), integer("durationSeconds"));
    }
    if (operation == QLatin1String("captureLocation")) {
        return captureLocation(str("pointId"), str("position"), str("locationName"),
                               integer("durationSeconds"), map("signalSettings"), str("baselineId"));
    }
    if (operation == QLatin1String("inspectLocation")) {
        inspectLocationCheck(str("pointId"), str("captureId"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("applyLocation")) {
        applyCapturedLocation(str("pointId"), str("baselineId"), str("targetId"), flag("confirmed"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("applyCapturedGain")) {
        applyCapturedGain(str("pointId"), str("checkId"), flag("confirmed"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("setLocationEnabled")) {
        setLocationEnabled(str("pointId"), flag("enabled"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("deleteJob")) {
        deleteJob(str("jobId"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("deleteSession")) {
        deleteSession(str("sessionId"));
        return m_lastRequestId;
    }

    // An unknown operation is a programming error, not a user-facing failure.
    Q_ASSERT_X(false, "WorkspaceProxy::call", qPrintable(operation));
    return {};
}

bool WorkspaceProxy::initialize()
{
    const auto requestId = nextRequestId();
    m_lastRequestId = requestId;
    emit lastRequestIdChanged();
    if (!m_remoteHost)
        clearError();
    const auto ok = m_remoteHost || (m_workspace && m_workspace->initialize());
    if (!ok && lastError().isEmpty())
        setError(tr("The measurement workspace is unavailable."));
    queueFinished(requestId, QStringLiteral("initialize"),
                  ok ? QStringLiteral("completed") : QStringLiteral("failed"),
                  ok ? QString() : lastError(), {});
    return ok;
}

bool WorkspaceProxy::reload()
{
    const auto requestId = nextRequestId();
    m_lastRequestId = requestId;
    emit lastRequestIdChanged();
    if (!m_remoteHost)
        clearError();
    const auto ok = m_remoteHost || (m_workspace && m_workspace->reload());
    if (!ok && lastError().isEmpty())
        setError(tr("The measurement workspace is unavailable."));
    queueFinished(requestId, QStringLiteral("reload"),
                  ok ? QStringLiteral("completed") : QStringLiteral("failed"),
                  ok ? QString() : lastError(), {});
    return ok;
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
    const bool hadLocalError = !m_localError.isEmpty();
    m_localError.clear();
    if (m_workspace && !m_workspace->lastError().isEmpty())
        m_workspace->clearError();
    else if (hadLocalError)
        emit lastErrorChanged();
}

bool WorkspaceProxy::ensureDefaultJob()
{
    return runCommand(QStringLiteral("ensureDefaultJob"), {},
                      [this]() { return m_workspace->ensureDefaultJob(); });
}

bool WorkspaceProxy::createJob(const QString &name, const QString &profileId,
                                  const QVariantList &assessmentRules, const QString &rationale)
{
    return runCommand(QStringLiteral("createJob"),
                      {{"name", name}, {"profileId", profileId},
                       {"assessmentRules", assessmentRules}, {"rationale", rationale}},
                      [this, name, profileId, assessmentRules, rationale]() {
                          return m_workspace->createJob(name, profileId, assessmentRules, rationale);
                      });
}

bool WorkspaceProxy::renameJob(const QString &jobId, const QString &name)
{
    return runCommand(QStringLiteral("renameJob"), {{"jobId", jobId}, {"name", name}},
                      [this, jobId, name]() { return m_workspace->renameJob(jobId, name); });
}

bool WorkspaceProxy::updateJobProfile(const QString &jobId, const QString &profileId,
                                         const QVariantList &assessmentRules, const QString &rationale)
{
    return runCommand(QStringLiteral("updateJobProfile"),
                      {{"jobId", jobId}, {"profileId", profileId},
                       {"assessmentRules", assessmentRules}, {"rationale", rationale}},
                      [this, jobId, profileId, assessmentRules, rationale]() {
                          return m_workspace->updateJobProfile(jobId, profileId, assessmentRules, rationale);
                      });
}

bool WorkspaceProxy::saveProfile(const QString &name, const QVariantList &assessmentRules,
                                    const QString &rationale, const QString &profileId)
{
    return runCommand(QStringLiteral("saveProfile"),
                      {{"name", name}, {"assessmentRules", assessmentRules},
                       {"rationale", rationale}, {"profileId", profileId}},
                      [this, name, assessmentRules, rationale, profileId]() {
                          return m_workspace->saveProfile(name, assessmentRules, rationale, profileId);
                      });
}

bool WorkspaceProxy::deleteProfile(const QString &profileId)
{
    return runCommand(QStringLiteral("deleteProfile"), {{"profileId", profileId}},
                      [this, profileId]() { return m_workspace->deleteProfile(profileId); });
}

bool WorkspaceProxy::addPoint(const QString &jobId, const QString &name,
                                 const QString &sourceId, const QVariantMap &chain)
{
    return runCommand(QStringLiteral("addPoint"),
                      {{"jobId", jobId}, {"name", name}, {"sourceId", sourceId}, {"chain", chain}},
                      [this, jobId, name, sourceId, chain]() {
                          return m_workspace->addPoint(jobId, name, sourceId, chain);
                      });
}

bool WorkspaceProxy::updatePoint(const QString &jobId, const QString &pointId, const QString &name,
                                 const QString &sourceId, const QVariantMap &chain)
{
    return runCommand(QStringLiteral("updatePoint"),
                      {{"jobId", jobId}, {"pointId", pointId}, {"name", name},
                       {"sourceId", sourceId}, {"chain", chain}},
                      [this, jobId, pointId, name, sourceId, chain]() {
                          return m_workspace->updatePoint(jobId, pointId, name, sourceId, chain);
                      });
}

bool WorkspaceProxy::deletePoint(const QString &jobId, const QString &pointId)
{
    return runCommand(QStringLiteral("deletePoint"),
                      {{"jobId", jobId}, {"pointId", pointId}},
                      [this, jobId, pointId]() {
                          return m_workspace->deletePoint(jobId, pointId);
                      });
}

bool WorkspaceProxy::updateAudienceLocation(const QString &jobId, const QString &pointId,
                                               const QVariantMap &location)
{
    return runCommand(QStringLiteral("updateAudienceLocation"),
                      {{"jobId", jobId}, {"pointId", pointId}, {"location", location}},
                      [this, jobId, pointId, location]() {
                          return m_workspace->updateAudienceLocation(jobId, pointId, location);
                      });
}

bool WorkspaceProxy::archiveDraft(const QString &jobId)
{
    return runCommand(QStringLiteral("archiveDraft"), {{"jobId", jobId}},
                      [this, jobId]() { return m_workspace->archiveDraft(jobId); });
}

bool WorkspaceProxy::prepareSession(const QString &jobId, const QString &name, const QString &operatorName)
{
    return runCommand(QStringLiteral("prepareSession"),
                      {{"jobId", jobId}, {"name", name}, {"operatorName", operatorName}},
                      [this, jobId, name, operatorName]() {
                          return m_workspace->prepareSession(jobId, name, operatorName);
                      });
}

bool WorkspaceProxy::renameSession(const QString &sessionId, const QString &displayName)
{
    return runCommand(QStringLiteral("renameSession"),
                      {{"sessionId", sessionId}, {"displayName", displayName}},
                      [this, sessionId, displayName]() {
                          return m_workspace->renameSession(sessionId, displayName);
                      });
}

bool WorkspaceProxy::cancelPreparation(const QString &sessionId, const QString &reason)
{
    return runCommand(QStringLiteral("cancelPreparation"),
                      {{"sessionId", sessionId}, {"reason", reason}},
                      [this, sessionId, reason]() {
                          return m_workspace->cancelPreparation(sessionId, reason);
                      });
}

QVariantMap WorkspaceProxy::prepareRecording(const QString &sessionId, const QVariantMap &pressureScales,
                                             bool confirmedUnvalidated, int shortLeqWindowMinutes,
                                             bool eventAudioEnabled, qint64 eventAudioBudgetBytes)
{
    return runPayload(QStringLiteral("prepareRecording"),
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

bool WorkspaceProxy::importRecordedSession(const QString &sessionId, const QString &directory)
{
    return runCommand(QStringLiteral("importRecordedSession"),
                      {{"sessionId", sessionId}, {"directory", directory}},
                      [this, sessionId, directory]() {
                          return m_workspace->importRecordedSession(sessionId, directory);
                      });
}

QVariantMap WorkspaceProxy::recordingScaleSuggestion(const QString &sessionPointId)
{
    return runPayload(QStringLiteral("recordingScaleSuggestion"), {{"pointId", sessionPointId}},
                      [this, sessionPointId]() {
                          return m_workspace->recordingScaleSuggestion(sessionPointId);
                      }, true);
}

QVariantMap WorkspaceProxy::recordingRequest(const QString &sessionId)
{
    return runPayload(QStringLiteral("recordingRequest"), {{"sessionId", sessionId}},
                      [this, sessionId]() { return m_workspace->recordingRequest(sessionId); }, true);
}

QString WorkspaceProxy::recordingTimeline(const QString &sessionId, const QString &pointId,
                                          double fromSeconds, double toSeconds, int maxBuckets)
{
    const auto requestId = nextRequestId();
    m_lastRequestId = requestId;
    emit lastRequestIdChanged();
    if (!m_remoteHost) {
        const auto result = m_workspace ? m_workspace->recordingTimeline(sessionId, pointId, fromSeconds,
                                                                        toSeconds, maxBuckets)
                                        : QVariantMap{{"error", tr("The measurement workspace is unavailable.")}};
        QMetaObject::invokeMethod(this, [this, requestId, sessionId, pointId, result]() {
            emit recordingTimelineFinished(requestId, sessionId, pointId, result);
        }, Qt::QueuedConnection);
        return requestId;
    }
    const auto remoteRequestId = m_remoteHost->recordingTimeline(sessionId, pointId, fromSeconds, toSeconds);
    if (remoteRequestId.isEmpty()) {
        const auto error = tr("Remote timeline is unavailable.");
        QMetaObject::invokeMethod(this, [this, requestId, sessionId, pointId, error]() {
            emit recordingTimelineFinished(requestId, sessionId, pointId, {{"error", error}});
        }, Qt::QueuedConnection);
        return requestId;
    }
    m_pendingTimelines.insert(remoteRequestId, {requestId, sessionId, pointId});
    return requestId;
}

bool WorkspaceProxy::updateTimelineSource(const QVariantMap &point, const QVariantList &intervals,
                                          bool historical, double correctionADb, double correctionCDb)
{
    return m_timelineSource && m_timelineSource->update(point, intervals, historical, correctionADb, correctionCDb);
}

void WorkspaceProxy::clearTimelineSource()
{
    if (!m_timelineSource)
        return;
    m_timelineSource->setActive(false);
    emit m_timelineSource->readyRead();
}

bool WorkspaceProxy::recordExternalPreCheck(const QString &sessionPointId, const QVariantMap &observation)
{
    return runCommand(QStringLiteral("externalPreCheck"),
                      {{"pointId", sessionPointId}, {"observation", observation}},
                      [this, sessionPointId, observation]() {
                          return m_workspace->recordExternalPreCheck(sessionPointId, observation);
                      });
}

bool WorkspaceProxy::recordExternalPostCheck(const QString &sessionPointId, const QVariantMap &observation)
{
    return runCommand(QStringLiteral("externalPostCheck"),
                      {{"pointId", sessionPointId}, {"observation", observation}},
                      [this, sessionPointId, observation]() {
                          return m_workspace->recordExternalPostCheck(sessionPointId, observation);
                      });
}

QVariantMap WorkspaceProxy::inspectCapturedCheck(const QString &sessionPointId, const QString &checkSessionId,
                                                 const QString &directory, bool post)
{
    return runPayload(QStringLiteral("inspectCapturedCheck"),
                      {{"pointId", sessionPointId}, {"checkSessionId", checkSessionId},
                       {"directory", directory}, {"post", post}},
                      [this, sessionPointId, directory, post]() {
                          return post ? m_workspace->inspectCapturedPostCheck(sessionPointId, directory)
                                      : m_workspace->inspectCapturedPreCheck(sessionPointId, directory);
                      });
}

bool WorkspaceProxy::recordCapturedCheck(const QString &sessionPointId, const QString &checkSessionId,
                                         const QString &directory, const QString &expectedDigest,
                                         const QVariantMap &documentation, bool post, bool guided)
{
    return runCommand(QStringLiteral("recordCapturedCheck"),
                      {{"pointId", sessionPointId}, {"checkSessionId", checkSessionId},
                       {"directory", directory}, {"expectedDigest", expectedDigest},
                       {"documentation", documentation}, {"post", post}, {"guided", guided}},
                      [this, sessionPointId, directory, expectedDigest, documentation, post, guided]() {
                          if (guided)
                              return m_workspace->recordGuidedCheck(sessionPointId, directory,
                                                                    expectedDigest, post);
                          return post ? m_workspace->recordCapturedPostCheck(sessionPointId, directory,
                                                                             expectedDigest, documentation)
                                      : m_workspace->recordCapturedPreCheck(sessionPointId, directory,
                                                                            expectedDigest, documentation);
                      });
}

QVariantMap WorkspaceProxy::inspectGuidedCheck(const QString &sessionPointId, const QString &directory, bool post)
{
    return runPayload(QStringLiteral("inspectGuidedCheck"),
                      {{"pointId", sessionPointId}, {"directory", directory}, {"post", post}},
                      [this, sessionPointId, directory, post]() {
                          return m_workspace->inspectGuidedCheck(sessionPointId, directory, post);
                      }, true);
}

bool WorkspaceProxy::recordGuidedCheck(const QString &sessionPointId, const QString &directory,
                                          const QString &expectedDigest, bool post)
{
    return runCommand(QStringLiteral("recordGuidedCheck"),
                      {{"pointId", sessionPointId}, {"directory", directory},
                       {"expectedDigest", expectedDigest}, {"post", post}},
                      [this, sessionPointId, directory, expectedDigest, post]() {
                          return m_workspace->recordGuidedCheck(sessionPointId, directory, expectedDigest, post);
                      }, true);
}

QVariantMap WorkspaceProxy::prepareAcousticCheck(const QString &sessionPointId, const QString &phase,
                                                 double referenceDb, double frequencyHz, int durationSeconds)
{
    return runPayload(QStringLiteral("prepareAcousticCheck"),
                      {{"pointId", sessionPointId}, {"phase", phase}, {"referenceDb", referenceDb},
                       {"frequencyHz", frequencyHz}, {"durationSeconds", durationSeconds}},
                      [this, sessionPointId, phase, referenceDb, frequencyHz, durationSeconds]() {
                          return m_workspace->prepareAcousticCheck(sessionPointId, phase, referenceDb,
                                                                   frequencyHz, durationSeconds);
                      }, true);
}

QString WorkspaceProxy::captureCheck(const QString &sessionPointId, const QString &phase,
                                     double referenceDb, double frequencyHz, int durationSeconds)
{
    runCommand(QStringLiteral("captureCheck"),
               {{"pointId", sessionPointId}, {"phase", phase}, {"referenceDb", referenceDb},
                {"frequencyHz", frequencyHz}, {"durationSeconds", durationSeconds},
                {"confirmed", true}},
               [this, sessionPointId, phase, referenceDb, frequencyHz, durationSeconds]() {
                   if (!m_worker) {
                       setError(tr("The measurement worker is unavailable."));
                       return false;
                   }
                   const auto request = m_workspace->prepareAcousticCheck(
                       sessionPointId, phase, referenceDb, frequencyHz, durationSeconds);
                   return !request.value("sessionId").toString().isEmpty() &&
                       m_worker->startRecording(request);
               });
    return m_lastRequestId;
}

QVariantMap WorkspaceProxy::prepareSourceAcousticCheck(const QString &sourceId, double referenceDb,
                                                       double frequencyHz, int durationSeconds)
{
    return runPayload(QStringLiteral("prepareSourceAcousticCheck"),
                      {{"sourceId", sourceId}, {"referenceDb", referenceDb},
                       {"frequencyHz", frequencyHz}, {"durationSeconds", durationSeconds}},
                      [this, sourceId, referenceDb, frequencyHz, durationSeconds]() {
                          return m_workspace->prepareSourceAcousticCheck(sourceId, referenceDb,
                                                                         frequencyHz, durationSeconds);
                      }, true);
}

QVariantMap WorkspaceProxy::inspectSourceAcousticCheck(const QString &sourceId, const QString &captureId)
{
    return runPayload(QStringLiteral("inspectSourceAcousticCheck"),
                      {{"sourceId", sourceId}, {"captureId", captureId}},
                      [this, sourceId, captureId]() {
                          return m_workspace->inspectSourceAcousticCheck(sourceId, captureId);
                      }, true);
}

bool WorkspaceProxy::applySourceAcousticGain(const QString &sourceId, const QString &captureId,
                                                const QString &expectedDigest, bool confirmed)
{
    return runCommand(QStringLiteral("applySourceAcousticGain"),
                      {{"sourceId", sourceId}, {"captureId", captureId},
                       {"expectedDigest", expectedDigest}, {"confirmed", confirmed}},
                      [this, sourceId, captureId, expectedDigest, confirmed]() {
                          return m_workspace->applySourceAcousticGain(sourceId, captureId, expectedDigest, confirmed);
                      }, true);
}

QVariantMap WorkspaceProxy::applyCapturedGain(const QString &sessionPointId, const QString &checkId,
                                              bool confirmed)
{
    return runPayload(QStringLiteral("applyCapturedGain"),
                      {{"pointId", sessionPointId}, {"checkId", checkId}, {"confirmed", confirmed}},
                      [this, sessionPointId, checkId, confirmed]() {
                          return m_workspace->applyCapturedGain(sessionPointId, checkId, confirmed);
                      });
}

QVariantMap WorkspaceProxy::prepareLocationCheck(const QString &sessionPointId, const QString &position,
                                                 const QString &locationName, int durationSeconds,
                                                 const QVariantMap &signalSettings, const QString &baselineId)
{
    return runPayload(QStringLiteral("prepareLocationCheck"),
                      {{"pointId", sessionPointId}, {"position", position},
                       {"locationName", locationName}, {"durationSeconds", durationSeconds},
                       {"signalSettings", signalSettings}, {"baselineId", baselineId}},
                      [this, sessionPointId, position, locationName, durationSeconds, signalSettings,
                       baselineId]() {
                          return m_workspace->prepareLocationCheck(sessionPointId, position, locationName,
                                                                   durationSeconds, signalSettings, baselineId);
                      }, true);
}

QString WorkspaceProxy::captureLocation(const QString &sessionPointId, const QString &position,
                                        const QString &locationName, int durationSeconds,
                                        const QVariantMap &signalSettings, const QString &baselineId)
{
    runCommand(QStringLiteral("captureLocation"),
               {{"pointId", sessionPointId}, {"position", position}, {"locationName", locationName},
                {"durationSeconds", durationSeconds}, {"signalSettings", signalSettings},
                {"baselineId", baselineId}},
               [this, sessionPointId, position, locationName, durationSeconds, signalSettings, baselineId]() {
                   if (!m_worker) {
                       setError(tr("The measurement worker is unavailable."));
                       return false;
                   }
                   const auto request = m_workspace->prepareLocationCheck(
                       sessionPointId, position, locationName, durationSeconds, signalSettings, baselineId);
                   return !request.value("sessionId").toString().isEmpty() &&
                       m_worker->startRecording(request);
               });
    return m_lastRequestId;
}

QVariantMap WorkspaceProxy::inspectLocationCheck(const QString &sessionPointId, const QString &captureId)
{
    return runPayload(QStringLiteral("inspectLocation"),
                      {{"pointId", sessionPointId}, {"captureId", captureId}},
                      [this, sessionPointId, captureId]() {
                          return m_workspace->inspectLocationCheck(sessionPointId, captureId);
                      });
}

bool WorkspaceProxy::applyCapturedLocation(const QString &sessionPointId, const QString &baselineId,
                                              const QString &targetId, bool confirmed)
{
    return runCommand(QStringLiteral("applyLocation"),
                      {{"pointId", sessionPointId}, {"baselineId", baselineId},
                       {"targetId", targetId}, {"confirmed", confirmed}},
                      [this, sessionPointId, baselineId, targetId, confirmed]() {
                          return !m_workspace->applyCapturedLocation(sessionPointId, baselineId, targetId,
                                                                     confirmed).isEmpty();
                      });
}

bool WorkspaceProxy::setLocationEnabled(const QString &sessionPointId, bool enabled)
{
    return runCommand(QStringLiteral("setLocationEnabled"),
                      {{"pointId", sessionPointId}, {"enabled", enabled}},
                      [this, sessionPointId, enabled]() {
                          return !m_workspace->setLocationEnabled(sessionPointId, enabled).isEmpty();
                      });
}

QVariantMap WorkspaceProxy::clippingEvents(const QString &sessionId, const QString &pointId)
{
    return runPayload(QStringLiteral("clippingEvents"),
                      {{"sessionId", sessionId}, {"pointId", pointId}},
                      [this, sessionId, pointId]() {
                          return m_workspace->clippingEvents(sessionId, pointId);
                      }, true);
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
                     : m_workspace->exportPreparationReport(sessionId, directory, language);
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

QVariantMap WorkspaceProxy::exportPreparationReport(const QString &sessionId, const QUrl &directory,
                                                    const QString &language)
{
    return runPayload(QStringLiteral("exportPreparationReport"),
                      {{"sessionId", sessionId}, {"directory", directory}, {"language", language}},
                      [this, sessionId, directory, language]() {
                          return m_workspace->exportPreparationReport(sessionId, directory, language);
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

bool WorkspaceProxy::startRecording(const QString &sessionId)
{
    // The local request is built from the workspace; the remote host builds its
    // own from the same session id, so only the id crosses the wire.
    return runCommand(QStringLiteral("startRecording"), {{"sessionId", sessionId}, {"confirmed", true}},
                      [this, sessionId]() {
                          QVariantMap request;
                          if (!m_workspace) {
                              setError(tr("The measurement workspace is unavailable."));
                              return false;
                          }
                          if (!m_workspace->validateRecordingRequest(sessionId, request))
                              return false;
                          return m_worker && m_worker->startRecording(request);
                      }, false, LocalBackend::Worker);
}

bool WorkspaceProxy::startRecordingRequest(const QVariantMap &request)
{
    const auto sessionId = request.value("sessionId").toString();
    return runCommand(QStringLiteral("startRecording"),
                      {{"sessionId", sessionId}, {"confirmed", true}},
                      [this, request]() { return m_worker && m_worker->startRecording(request); },
                      false, LocalBackend::Worker);
}

bool WorkspaceProxy::stopRecording(const QString &sessionId)
{
    return runCommand(QStringLiteral("stopRecording"), {{"sessionId", sessionId}, {"confirmed", true}},
                      [this, sessionId]() {
                          return m_worker && m_worker->stopRecording(sessionId);
                      }, false, LocalBackend::Worker);
}

void WorkspaceProxy::observeRecording(const QString &sessionId, const QString &observerId)
{
    if (!m_remoteHost && m_worker && m_worker->observeRecording(sessionId, observerId))
        m_localObservations[sessionId].insert(observerId);
}

void WorkspaceProxy::releaseRecording(const QString &sessionId, const QString &observerId)
{
    auto observations = m_localObservations.find(sessionId);
    if (observations == m_localObservations.end() || !observations->remove(observerId))
        return;
    if (observations->isEmpty())
        m_localObservations.erase(observations);
    if (m_worker)
        m_worker->releaseRecording(sessionId, observerId);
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

QVariantMap WorkspaceProxy::recordingFor(const QString &sessionId) const
{
    if (m_remoteHost)
        return recordings().value(sessionId).toMap();
    return m_worker ? m_worker->recordingFor(sessionId) : QVariantMap();
}

qint64 WorkspaceProxy::recordingAgeMs(const QString &sessionId) const
{
    if (m_remoteHost)
        return m_remoteHost->recordingStatusAgeMs(sessionId);
    return m_worker ? m_worker->recordingAgeMs(sessionId) : -1;
}

bool WorkspaceProxy::acknowledgeUnknownRecordingCommand(const QString &sessionId)
{
    return m_remoteHost && m_remoteHost->acknowledgeUnknownRecordingCommand(sessionId);
}

bool WorkspaceProxy::sourceMayBeRecording(const QString &sourceId) const
{
    if (m_remoteHost) {
        const auto snapshot = m_remoteHost->workspaceSnapshot();
        const auto status = snapshot.value("workerStatus").toMap();
        if (snapshot.value("workerState").toString() != QLatin1String("ready"))
            return true;
        if (status.value("activeSessions").toInt() <= 0)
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

bool WorkspaceProxy::deleteSession(const QString &sessionId)
{
    return runCommand(QStringLiteral("deleteSession"), {{"sessionId", sessionId}},
                      [this, sessionId]() { return m_workspace->deleteSession(sessionId); }, true);
}

} // namespace soundlevel
