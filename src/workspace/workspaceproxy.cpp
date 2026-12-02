#include "workspaceproxy.h"

#include "workspace.h"
#include "assessment/assessment.h"
#include "worker/workerclient.h"
#include "remote/remoteclient.h"

#include <utility>

namespace workspace
{

namespace
{

// The remote snapshot carries the same keys the local Workspace exposes, so the
// read-only properties can share one accessor.
QVariantList listFrom(const QVariantMap& snapshot, const char* key)
{
    return snapshot.value(QLatin1String(key)).toList();
}

} // namespace

WorkspaceProxy::WorkspaceProxy(QObject* parent) : QObject(parent)
{
    m_timelineSourceList = new SourceList(this, false);
    m_timelineSource = std::make_shared<source::MeasurementTimelineSource>();
    m_timelineSourceList->appendItem(Shared::Source(m_timelineSource), true);
}

WorkspaceProxy::~WorkspaceProxy()
{
    // Running timeline reads must not outlive the proxy.
    for (auto* watcher : findChildren<QFutureWatcherBase*>())
        watcher->waitForFinished();
    clearLocalObservations();
}

Workspace* WorkspaceProxy::localWorkspace() const
{
    return m_workspace;
}

void WorkspaceProxy::setLocalWorkspace(Workspace* workspace)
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

worker::WorkerClient* WorkspaceProxy::localWorker() const
{
    return m_worker;
}

void WorkspaceProxy::setLocalWorker(worker::WorkerClient* worker)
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
    connect(m_workspace, &Workspace::jobsChanged, this, [this]() {
        m_jobsDirty = true;
        emit jobsChanged();
    });
    connect(m_workspace, &Workspace::measurementsChanged, this, &WorkspaceProxy::syncMeasurements);
    connect(m_workspace, &Workspace::profilesChanged, this, [this]() {
        m_profilesDirty = true;
        emit profilesChanged();
    });
    connect(m_workspace, &Workspace::reportLayoutsChanged, this, [this]() {
        m_reportLayoutsDirty = true;
        emit reportLayoutsChanged();
    });
    connect(m_workspace, &Workspace::operatorAnnotationsChanged, this, &WorkspaceProxy::operatorAnnotationsChanged);
    connect(m_workspace, &Workspace::eventAudioInspectionFinished, this, &WorkspaceProxy::eventAudioInspectionFinished);
    connect(m_workspace, &Workspace::clippingEventsFinished, this, &WorkspaceProxy::clippingEventsFinished);
    connect(m_workspace, &Workspace::reportExportFinished, this,
            [this](const QString& workspaceRequestId, const QVariantMap& result) {
                const auto requestId = m_pendingReports.take(workspaceRequestId);
                if (!requestId.isEmpty())
                    emit reportExportFinished(requestId, result);
            });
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
    connect(m_worker, &worker::WorkerClient::connectionStateChanged, this, &WorkspaceProxy::workerStateChanged);
    connect(m_worker, &worker::WorkerClient::statusChanged, this, [this]() {
        m_workerStatusDirty = true;
        emit workerStatusChanged();
    });
    connect(m_worker, &worker::WorkerClient::statusChanged, this, &WorkspaceProxy::lastUpdateUtcChanged);
    connect(m_worker, &worker::WorkerClient::statusChanged, this, &WorkspaceProxy::recordingMayBeActiveChanged);
    connect(m_worker, &worker::WorkerClient::recordingsChanged, this, [this]() {
        m_recordingSnapshotsDirty = true;
        emit recordingsChanged();
    });
    connect(m_worker, &worker::WorkerClient::lastErrorChanged, this, [this]() {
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
    connect(m_remoteHost, &remote::Client::recordingCommandsChanged, this, [this]() {
        m_recordingCommandsDirty = true;
        emit recordingCommandsChanged();
    });
    connect(m_remoteHost, &remote::Client::connectionStateChanged, this, [this]() {
        emit readyChanged();
        emit workerStateChanged();
    });
    connect(m_remoteHost, &remote::Client::reportExportFinished, this,
            [this](const QString& remoteRequestId, const QVariantMap& result) {
                const auto requestId = m_pendingReports.take(remoteRequestId);
                if (!requestId.isEmpty())
                    emit reportExportFinished(requestId, result);
            });
    connect(m_remoteHost, &remote::Client::recordingTimelineFinished, this,
            [this](const QString& remoteRequestId, const QVariantMap& result) {
                const auto pending = m_pendingTimelines.take(remoteRequestId);
                if (pending.requestId.isEmpty())
                    return;
                emit recordingTimelineFinished(pending.requestId, pending.measurementId, pending.measurementPointId,
                                               result);
            });
    connect(m_remoteHost, &remote::Client::workspaceCommandFinished, this,
            [this](const QString& commandId, const QVariantMap& response) {
                const auto pending = m_pendingOperations.take(commandId);
                if (pending.isEmpty())
                    return;
                const auto parts = pending.split(QLatin1Char('\n'));
                const auto state = response.value("state").toString();
                const auto error = response.value("error").toString();
                if (state != QLatin1String("completed") && !error.isEmpty())
                    setError(error);
                emitFinished(parts.value(0), parts.value(1), state.isEmpty() ? QStringLiteral("rejected") : state,
                             error, response.value("result").toMap());
            });
}

void WorkspaceProxy::emitAllChanged()
{
    m_jobsDirty = true;
    m_profilesDirty = true;
    m_reportLayoutsDirty = true;
    m_metricCatalogDirty = true;
    m_inputSourcesDirty = true;
    m_workerStatusDirty = true;
    m_recordingSnapshotsDirty = true;
    m_recordingCommandsDirty = true;
    emit readyChanged();
    emit lastErrorChanged();
    emit jobsChanged();
    syncMeasurements();
    emit profilesChanged();
    emit reportLayoutsChanged();
    emit metricCatalogChanged();
    emit inputSourcesChanged();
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

remote::Client* WorkspaceProxy::remoteHost() const
{
    return m_remoteHost;
}

void WorkspaceProxy::setRemoteHost(remote::Client* host)
{
    if (m_remoteHost == host)
        return;
    if (!m_remoteHost)
        clearLocalObservations();
    const auto pendingOperations = std::exchange(m_pendingOperations, {});
    const auto pendingTimelines = std::exchange(m_pendingTimelines, {});
    const auto pendingReports = std::exchange(m_pendingReports, {});
    if (m_remoteHost) {
        // The old host stops waiting for the exports whose answers nobody receives anymore.
        for (auto it = pendingReports.cbegin(); it != pendingReports.cend(); ++it)
            m_remoteHost->cancelReportExport(it.key());
        disconnect(m_remoteHost, nullptr, this, nullptr);
    }
    m_remoteHost = host;
    m_remoteError.clear();
    connectRemoteHost();
    emit remoteHostChanged();
    emitAllChanged();
    const auto message = tr("The host changed before confirmation. Check the original host before retrying.");
    for (const auto& pending : pendingOperations) {
        const auto parts = pending.split(QLatin1Char('\n'));
        emitFinished(parts.value(0), parts.value(1), QStringLiteral("unknown"), message, {});
    }
    for (const auto& pending : pendingTimelines)
        emit recordingTimelineFinished(pending.requestId, pending.measurementId, pending.measurementPointId,
                                       {{"error", message}});
    for (const auto& requestId : pendingReports)
        emit reportExportFinished(requestId, {{"error", message}});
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

QList<workspace::Job> WorkspaceProxy::jobs() const
{
    if (m_jobsDirty) {
        QList<workspace::Job> result;
        const auto raw = m_remoteHost  ? listFrom(m_remoteHost->workspaceSnapshot(), "jobs")
                         : m_workspace ? m_workspace->jobs()
                                       : QVariantList();
        result.reserve(raw.size());
        for (const auto& entry : raw)
            result.append(Job::fromVariantMap(entry.toMap()));
        m_cachedJobs = std::move(result);
        m_jobsDirty = false;
    }
    return m_cachedJobs;
}

QQmlListProperty<workspace::Measurement> WorkspaceProxy::measurements()
{
    return {this, &m_measurements,
            [](QQmlListProperty<Measurement>* list) { return static_cast<QList<Measurement*>*>(list->data)->size(); },
            [](QQmlListProperty<Measurement>* list, qsizetype index) {
                return static_cast<QList<Measurement*>*>(list->data)->at(index);
            }};
}

void WorkspaceProxy::syncMeasurements()
{
    const auto raw = m_remoteHost  ? listFrom(m_remoteHost->workspaceSnapshot(), "measurements")
                     : m_workspace ? m_workspace->measurements()
                                   : QVariantList();
    QHash<QString, Measurement*> existing;
    existing.reserve(m_measurements.size());
    for (auto* entry : m_measurements)
        existing.insert(entry->id(), entry);

    QList<Measurement*> next;
    next.reserve(raw.size());
    for (const auto& value : raw) {
        const auto map = value.toMap();
        const auto id = map.value("id").toString();
        auto* measurement = existing.take(id);
        if (!measurement)
            measurement = new Measurement(this);
        measurement->updateFromVariantMap(map);
        next.append(measurement);
    }
    for (auto* obsolete : existing)
        obsolete->deleteLater();
    m_measurements = std::move(next);
    emit measurementsChanged();
}

QList<workspace::Profile> WorkspaceProxy::profiles() const
{
    if (m_profilesDirty) {
        QList<workspace::Profile> result;
        const auto raw = m_remoteHost  ? listFrom(m_remoteHost->workspaceSnapshot(), "profiles")
                         : m_workspace ? m_workspace->profiles()
                                       : QVariantList();
        result.reserve(raw.size());
        for (const auto& entry : raw)
            result.append(Profile::fromVariantMap(entry.toMap()));
        m_cachedProfiles = std::move(result);
        m_profilesDirty = false;
    }
    return m_cachedProfiles;
}

QList<workspace::ReportLayoutEntry> WorkspaceProxy::reportLayouts() const
{
    if (m_reportLayoutsDirty) {
        QList<workspace::ReportLayoutEntry> layouts;
        if (m_remoteHost) {
            for (const auto& entry : listFrom(m_remoteHost->workspaceSnapshot(), "reportLayouts")) {
                const auto layout = entry.toMap();
                layouts.append(
                    {layout.value("id").toString(), layout.value("name").toString(), layout.value("builtIn").toBool()});
            }
        } else if (m_workspace) {
            for (const auto& entry : m_workspace->reportLayouts()) {
                const auto layout = entry.toMap();
                layouts.append(
                    {layout.value("id").toString(), layout.value("name").toString(), layout.value("builtIn").toBool()});
            }
        }
        m_cachedReportLayouts = std::move(layouts);
        m_reportLayoutsDirty = false;
    }
    return m_cachedReportLayouts;
}

QStringList WorkspaceProxy::availableChartTypes(const QString& profileId) const
{
    if (m_remoteHost) {
        QStringList types;
        for (const auto& entry : listFrom(m_remoteHost->workspaceSnapshot(), "availableChartTypes"))
            types.append(entry.toString());
        return types;
    }
    return m_workspace ? m_workspace->availableChartTypes(profileId) : QStringList();
}

QVariant WorkspaceProxy::meterConfiguration(const QString& metric, int windowMinutes) const
{
    return assessment::meterConfiguration(metric, windowMinutes).toVariantMap();
}

namespace
{

workspace::MetricCatalogEntry metricEntryFrom(const QVariantMap& entry)
{
    workspace::MetricCatalogEntry metric;
    metric.id = entry.value("id").toString();
    metric.label = entry.value("label").toString();
    metric.unit = entry.value("unit").toString();
    metric.correction = entry.value("correction").toString();
    metric.basis = entry.value("basis").toString();
    metric.customRule = entry.value("customRule").toBool();
    metric.audienceRule = entry.value("audienceRule").toBool();
    metric.recordingAvailable = entry.value("recordingAvailable").toBool();
    metric.observationAvailable = entry.value("observationAvailable").toBool();
    metric.eventTriggerAvailable = entry.value("eventTriggerAvailable").toBool();
    metric.eventTriggerBasis = entry.value("eventTriggerBasis").toString();
    metric.observationBasis = entry.value("observationBasis").toString();
    metric.windowConfiguration = entry.value("windowConfiguration").toString();
    metric.assessmentBasis = entry.value("assessmentBasis").toString();
    for (const auto& minutes : entry.value("windowOptionsMinutes").toList())
        metric.windowOptionsMinutes.append(minutes.toInt());
    return metric;
}

} // namespace

QList<workspace::MetricCatalogEntry> WorkspaceProxy::metricCatalog() const
{
    if (m_metricCatalogDirty) {
        QList<workspace::MetricCatalogEntry> metrics;
        const auto source = m_remoteHost  ? listFrom(m_remoteHost->workspaceSnapshot(), "metricCatalog")
                            : m_workspace ? m_workspace->metricCatalog()
                                          : QVariantList();
        metrics.reserve(source.size());
        for (const auto& entry : source)
            metrics.append(metricEntryFrom(entry.toMap()));
        m_cachedMetricCatalog = std::move(metrics);
        m_metricCatalogDirty = false;
    }
    return m_cachedMetricCatalog;
}

QList<workspace::InputSourceEntry> WorkspaceProxy::inputSources() const
{
    if (m_inputSourcesDirty) {
        QList<workspace::InputSourceEntry> sources;
        if (m_remoteHost) {
            for (const auto& entry : listFrom(m_remoteHost->workspaceSnapshot(), "inputSources")) {
                const auto source = entry.toMap();
                sources.append({source.value("uuid").toString(), source.value("name").toString(),
                                source.value("selectableInput").toBool()});
            }
        }
        m_cachedInputSources = std::move(sources);
        m_inputSourcesDirty = false;
    }
    return m_cachedInputSources;
}

SourceList* WorkspaceProxy::timelineSourceList() const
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

ConnectionState::State WorkspaceProxy::workerStateValue() const
{
    return ConnectionState::fromString(workerState());
}

workspace::WorkerStatus WorkspaceProxy::workerStatus() const
{
    if (m_workerStatusDirty) {
        m_cachedWorkerStatus =
            m_remoteHost
                ? workspace::WorkerStatus::fromVariantMap(m_remoteHost->workspaceSnapshot().value("workerStatus").toMap())
            : m_worker ? workspace::WorkerStatus::fromVariantMap(m_worker->status())
                       : workspace::WorkerStatus();
        m_workerStatusDirty = false;
    }
    return m_cachedWorkerStatus;
}

QVariantMap WorkspaceProxy::recordings() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshot().value("recordings").toMap();
    return m_worker ? m_worker->recordings() : QVariantMap();
}

workspace::Recordings WorkspaceProxy::recordingSnapshots() const
{
    if (!m_remoteHost && m_worker)
        return m_worker->recordingSnapshots();
    if (m_recordingSnapshotsDirty) {
        m_cachedRecordingSnapshots = workspace::Recordings::fromVariantMap(recordings());
        m_recordingSnapshotsDirty = false;
    }
    return m_cachedRecordingSnapshots;
}

workspace::RecordingCommands WorkspaceProxy::recordingCommands() const
{
    if (!m_remoteHost)
        return {};
    if (m_recordingCommandsDirty) {
        m_cachedRecordingCommands = m_remoteHost->recordingCommands();
        m_recordingCommandsDirty = false;
    }
    return m_cachedRecordingCommands;
}

bool WorkspaceProxy::recordingMayBeActive() const
{
    if (m_remoteHost)
        return workerStatus().activeMeasurements > 0;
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

void WorkspaceProxy::setError(const QString& message)
{
    auto& error = m_remoteHost ? m_remoteError : m_localError;
    if (error == message)
        return;
    error = message;
    emit lastErrorChanged();
}

void WorkspaceProxy::emitFinished(const QString& requestId, const QString& operation, const QString& state,
                                  const QString& error, const QVariantMap& result)
{
    emit commandFinished(requestId, operation, state, error, result);
}

void WorkspaceProxy::queueFinished(const QString& requestId, const QString& operation, const QString& state,
                                   const QString& error, const QVariantMap& result)
{
    QMetaObject::invokeMethod(
        this,
        [this, requestId, operation, state, error, result]() {
            emitFinished(requestId, operation, state, error, result);
        },
        Qt::QueuedConnection);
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

bool WorkspaceProxy::runCommand(const QString& operation, const QVariantMap& arguments,
                                const std::function<bool()>& local, bool localOnly, LocalBackend backend)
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
        queueFinished(requestId, operation, ok ? QStringLiteral("completed") : QStringLiteral("failed"), error, {});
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

QVariantMap WorkspaceProxy::runPayload(const QString& operation, const QVariantMap& arguments,
                                       const std::function<QVariantMap()>& local, bool localOnly, LocalBackend backend)
{
    if (!m_remoteHost) {
        const auto requestId = nextRequestId();
        m_lastRequestId = requestId;
        emit lastRequestIdChanged();
        const bool available = hasLocalBackend(backend);
        const auto result = available ? local() : QVariantMap();
        auto error = available                         ? result.value("error").toString()
                     : backend == LocalBackend::Worker ? tr("The measurement worker is unavailable.")
                                                       : tr("The measurement workspace is unavailable.");
        if (available && result.isEmpty() && error.isEmpty())
            error = m_workspace && !m_workspace->lastError().isEmpty()
                        ? m_workspace->lastError()
                        : tr("The measurement action could not be completed.");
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

QString WorkspaceProxy::call(const QString& operation, const QVariantMap& arguments)
{
    const auto str = [&arguments](const char* key) { return arguments.value(QLatin1String(key)).toString(); };
    const auto map = [&arguments](const char* key) { return arguments.value(QLatin1String(key)).toMap(); };
    const auto list = [&arguments](const char* key) { return arguments.value(QLatin1String(key)).toList(); };
    const auto num = [&arguments](const char* key) { return arguments.value(QLatin1String(key)).toDouble(); };
    const auto integer = [&arguments](const char* key) { return arguments.value(QLatin1String(key)).toInt(); };
    const auto flag = [&arguments](const char* key) { return arguments.value(QLatin1String(key)).toBool(); };

    if (operation == QLatin1String("createJob")) {
        createJob(str("name"), str("profileId"), list("assessmentRules"), str("rationale"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("renameJob")) {
        renameJob(str("jobId"), str("name"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("updateJobDetails")) {
        updateJobDetails(str("jobId"), str("venue"), str("client"));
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
        updatePoint(str("jobId"), str("jobPointId"), str("name"), str("sourceId"), map("chain"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("deletePoint")) {
        deletePoint(str("jobId"), str("jobPointId"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("updateAudienceLocation")) {
        updateAudienceLocation(str("jobId"), str("jobPointId"), map("location"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("archiveDraft")) {
        archiveDraft(str("jobId"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("prepareMeasurement")) {
        prepareMeasurement(str("jobId"), str("name"), str("operatorName"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("renameMeasurement")) {
        renameMeasurement(str("measurementId"), str("displayName"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("cancelPreparation")) {
        cancelPreparation(str("measurementId"), str("reason"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("prepareRecording")) {
        prepareRecording(str("measurementId"), flag("confirmedUnvalidated"), flag("eventAudioEnabled"),
                         qint64(num("eventAudioBudgetBytes")));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("importRecordedMeasurement")) {
        importRecordedMeasurement(str("measurementId"), str("directory"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("startRecording")) {
        startRecording(str("measurementId"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("stopRecording")) {
        stopRecording(str("measurementId"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("inspectCapturedCheck")) {
        inspectCapturedCheck(str("measurementPointId"), str("captureId"), str("directory"), flag("post"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("recordCapturedCheck")) {
        recordCapturedCheck(str("measurementPointId"), str("captureId"), str("directory"), str("expectedDigest"),
                            flag("post"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("captureCheck")) {
        return captureCheck(str("measurementPointId"), str("phase"), num("referenceDb"), num("frequencyHz"),
                            integer("durationSeconds"));
    }
    if (operation == QLatin1String("captureLocation")) {
        return captureLocation(str("measurementPointId"), str("position"), str("locationName"),
                               integer("durationSeconds"), map("signalSettings"), str("baselineId"));
    }
    if (operation == QLatin1String("inspectLocation")) {
        inspectLocationCheck(str("measurementPointId"), str("captureId"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("applyLocation")) {
        applyCapturedLocation(str("measurementPointId"), str("baselineId"), str("targetId"), flag("confirmed"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("applyCapturedGain")) {
        applyCapturedGain(str("measurementPointId"), str("checkId"), flag("confirmed"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("setLocationEnabled")) {
        setLocationEnabled(str("measurementPointId"), flag("enabled"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("deleteJob")) {
        deleteJob(str("jobId"));
        return m_lastRequestId;
    }
    if (operation == QLatin1String("deleteMeasurement")) {
        deleteMeasurement(str("measurementId"));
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
    queueFinished(requestId, QStringLiteral("initialize"), ok ? QStringLiteral("completed") : QStringLiteral("failed"),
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
    queueFinished(requestId, QStringLiteral("reload"), ok ? QStringLiteral("completed") : QStringLiteral("failed"),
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

} // namespace workspace
