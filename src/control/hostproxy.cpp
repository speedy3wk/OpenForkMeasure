#include "hostproxy.h"

#include "workspace.h"
#include "assessment/assessment.h"
#include "worker/workerclient.h"
#include "remote/remoteclient.h"
#include "common/qmlservices.h"

#include <utility>
#include <QMetaProperty>

namespace control
{
namespace
{
QVariant jsonCompatible(const QVariant& value)
{
    if (value.metaType() == QMetaType::fromType<QVariantMap>()) {
        QVariantMap result;
        const auto values = value.toMap();
        for (auto it = values.cbegin(); it != values.cend(); ++it)
            result.insert(it.key(), jsonCompatible(it.value()));
        return result;
    }
    if (value.metaType() != QMetaType::fromType<QString>() && value.canConvert<QVariantList>()) {
        QVariantList result;
        const auto values = value.toList();
        result.reserve(values.size());
        for (const auto& entry : values)
            result.append(jsonCompatible(entry));
        return result;
    }
    const auto* metaObject = value.metaType().metaObject();
    if (!metaObject || !(value.metaType().flags() & QMetaType::IsGadget))
        return value;
    QVariantMap result;
    for (int index = metaObject->propertyOffset(); index < metaObject->propertyCount(); ++index) {
        const auto property = metaObject->property(index);
        result.insert(QString::fromLatin1(property.name()),
                      jsonCompatible(property.readOnGadget(value.constData())));
    }
    return result;
}
} // namespace

HostProxy::HostProxy(QObject* parent) : QObject(parent)
{
    m_workspace = qmlservices::Instance<workspace::Workspace>::get();
    m_worker = qmlservices::Instance<worker::WorkerClient>::get();
    m_localCommands = qmlservices::Instance<control::Commands>::get();
    m_timelineSourceList = new SourceList(this, false);
    m_timelineSource = std::make_shared<source::MeasurementTimelineSource>();
    m_timelineSourceList->appendItem(Shared::Source(m_timelineSource), true);
    connectWorkspace();
    connectWorkerSignals();
}

HostProxy::~HostProxy()
{
    // Running timeline reads must not outlive the proxy.
    for (auto* watcher : findChildren<QFutureWatcherBase*>())
        watcher->waitForFinished();
    clearLocalObservations();
}

workspace::Workspace* HostProxy::localWorkspace() const
{
    return m_workspace;
}

void HostProxy::setLocalWorkspace(workspace::Workspace* workspace)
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

worker::WorkerClient* HostProxy::localWorker() const
{
    return m_worker;
}

void HostProxy::setLocalWorker(worker::WorkerClient* worker)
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

control::Commands* HostProxy::localCommands() const
{
    return m_localCommands;
}

void HostProxy::setLocalCommands(control::Commands* commands)
{
    if (m_localCommands == commands)
        return;
    m_localCommands = commands;
    emit localCommandsChanged();
}

void HostProxy::connectWorkspace()
{
    if (!m_workspace)
        return;
    connect(m_workspace, &workspace::Workspace::readyChanged, this, &HostProxy::readyChanged);
    connect(m_workspace, &workspace::Workspace::lastErrorChanged, this, [this]() {
        if (m_workspace && !m_workspace->lastError().isEmpty())
            m_localError.clear();
        emit lastErrorChanged();
    });
    connect(m_workspace, &workspace::Workspace::jobsChanged, this, &HostProxy::jobsChanged);
    connect(m_workspace, &workspace::Workspace::measurementsChanged, this, &HostProxy::measurementsChanged);
    connect(m_workspace, &workspace::Workspace::profilesChanged, this, &HostProxy::profilesChanged);
    connect(m_workspace, &workspace::Workspace::reportLayoutsChanged, this, &HostProxy::reportLayoutsChanged);
    connect(m_workspace, &workspace::Workspace::recordingImportsChanged, this, &HostProxy::recordingImportsChanged);
    connect(m_workspace, &workspace::Workspace::recordingImportFinished, this, &HostProxy::recordingImportFinished);
    connect(m_workspace, &workspace::Workspace::operatorAnnotationsChanged, this, &HostProxy::operatorAnnotationsChanged);
    connect(m_workspace, &workspace::Workspace::eventAudioInspectionFinished, this,
            &HostProxy::eventAudioInspectionFinished);
    connect(m_workspace, &workspace::Workspace::clippingEventsFinished, this, &HostProxy::clippingEventsFinished);
    connect(m_workspace, &workspace::Workspace::reportExportFinished, this,
            [this](const QString& workspaceRequestId, const QVariantMap& result) {
                const auto requestId = m_pendingReports.take(workspaceRequestId);
                if (!requestId.isEmpty())
                    emit reportExportFinished(requestId, result);
            });
}

void HostProxy::connectWorkerSignals()
{
    if (!m_worker)
        return;
    connect(m_worker, &QObject::destroyed, this, [this]() {
        m_localObservations.clear();
        m_localError.clear();
        emit localWorkerChanged();
        emitAllChanged();
    });
    connect(m_worker, &worker::WorkerClient::connectionStateChanged, this, &HostProxy::workerStateChanged);
    connect(m_worker, &worker::WorkerClient::statusChanged, this, &HostProxy::workerStatusChanged);
    connect(m_worker, &worker::WorkerClient::statusChanged, this, &HostProxy::lastUpdateUtcChanged);
    connect(m_worker, &worker::WorkerClient::statusChanged, this, &HostProxy::recordingMayBeActiveChanged);
    connect(m_worker, &worker::WorkerClient::recordingsChanged, this, &HostProxy::recordingsChanged);
    connect(m_worker, &worker::WorkerClient::lastErrorChanged, this, [this]() {
        if (m_worker && !m_worker->lastError().isEmpty()) {
            m_localError = m_worker->lastError();
            if (!m_remoteHost)
                emit lastErrorChanged();
        }
    });
}

void HostProxy::connectRemoteHost()
{
    if (!m_remoteHost)
        return;
    connect(m_remoteHost, &QObject::destroyed, this, [this]() { setRemoteHost(nullptr); });
    connect(m_remoteHost, &remote::Client::workspaceSnapshotChanged, this, &HostProxy::emitAllChanged);
    connect(m_remoteHost, &remote::Client::recordingCommandsChanged, this, &HostProxy::recordingCommandsChanged);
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
    connect(m_remoteHost, &remote::Client::commandFinished, this,
            [this](const QString& commandId, const QVariantMap& response) {
                QString requestId;
                for (auto it = m_pendingOperations.cbegin(); it != m_pendingOperations.cend(); ++it) {
                    if (it.value().backendRequestId == commandId) {
                        requestId = it.key();
                        break;
                    }
                }
                if (requestId.isEmpty())
                    return;
                const auto pending = m_pendingOperations.value(requestId);
                const auto state = response.value("state").toString();
                const auto error = response.value("error").toString();
                if (state != QLatin1String("completed") && !error.isEmpty())
                    setError(error);
                finishPending(pending.requestId, pending.operation,
                              state.isEmpty() ? QStringLiteral("rejected") : state, error,
                              response.value("result").toMap());
            });
}

void HostProxy::emitAllChanged()
{
    emit readyChanged();
    emit lastErrorChanged();
    emit jobsChanged();
    emit measurementsChanged();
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

remote::Client* HostProxy::remoteHost() const
{
    return m_remoteHost;
}

void HostProxy::setRemoteHost(remote::Client* host)
{
    if (m_remoteHost == host)
        return;
    if (!m_remoteHost)
        clearLocalObservations();
    const auto pendingOperations = std::exchange(m_pendingOperations, {});
    const bool pendingCommandsChanged = !pendingOperations.isEmpty();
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
    if (pendingCommandsChanged)
        emit pendingCountChanged();
    const auto message = tr("The host changed before confirmation. Check the original host before retrying.");
    for (const auto& pending : pendingOperations)
        emitFinished(pending.requestId, pending.operation, QStringLiteral("unknown"), message, {});
    for (const auto& pending : pendingTimelines)
        emit recordingTimelineFinished(pending.requestId, pending.measurementId, pending.measurementPointId,
                                       {{"error", message}});
    for (const auto& requestId : pendingReports)
        emit reportExportFinished(requestId, {{"error", message}});
}

bool HostProxy::isRemote() const
{
    return m_remoteHost != nullptr;
}

bool HostProxy::ready() const
{
    if (m_remoteHost) {
        return m_remoteHost->connectionState() == QLatin1String("connected") &&
               m_remoteHost->workspaceSnapshotView()->controlEnabled();
    }
    return m_workspace && m_workspace->ready();
}

QString HostProxy::lastError() const
{
    if (m_remoteHost)
        return m_remoteError;
    if (!m_localError.isEmpty())
        return m_localError;
    return m_workspace ? m_workspace->lastError() : QString();
}

bool HostProxy::busy() const
{
    return !m_pendingOperations.isEmpty();
}

int HostProxy::pendingCount() const
{
    return static_cast<int>(m_pendingOperations.size());
}

bool HostProxy::isPending(const QString& requestId) const
{
    return m_pendingOperations.contains(requestId);
}

QList<workspace::Job> HostProxy::jobs() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->jobs();
    return m_workspace ? m_workspace->jobEntries() : QList<workspace::Job>();
}

QQmlListProperty<workspace::Measurement> HostProxy::measurements()
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->measurements();
    if (m_workspace)
        return m_workspace->measurementEntries();
    return {this, nullptr, [](QQmlListProperty<workspace::Measurement>*) -> qsizetype { return 0; },
            [](QQmlListProperty<workspace::Measurement>*, qsizetype) -> workspace::Measurement* { return nullptr; }};
}

QList<workspace::Profile> HostProxy::profiles() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->profiles();
    return m_workspace ? m_workspace->profileEntries() : QList<workspace::Profile>();
}

QList<workspace::ReportLayoutEntry> HostProxy::reportLayouts() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->reportLayouts();
    return m_workspace ? m_workspace->reportLayoutEntries() : QList<workspace::ReportLayoutEntry>();
}

QList<workspace::MetricCatalogEntry> HostProxy::metricCatalog() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->metricCatalog();
    return m_workspace ? m_workspace->metricCatalogEntries() : QList<workspace::MetricCatalogEntry>();
}

QList<workspace::InputSourceEntry> HostProxy::inputSources() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->inputSources();
    return {}; // The local source list is owned by the QML source model.
}

QStringList HostProxy::recordingImports() const
{
    return m_workspace ? m_workspace->recordingImports() : QStringList{};
}

SourceList* HostProxy::timelineSourceList() const
{
    return m_timelineSourceList;
}

QUuid HostProxy::timelineSourceId() const
{
    return m_timelineSource ? m_timelineSource->uuid() : QUuid{};
}

QString HostProxy::workerState() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->workerState();
    return m_worker ? m_worker->connectionState() : QString();
}

ConnectionState::State HostProxy::workerStateValue() const
{
    return ConnectionState::fromString(workerState());
}

workspace::WorkerStatus HostProxy::workerStatus() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->workerStatus();
    return m_worker ? m_worker->statusSnapshot() : workspace::WorkerStatus();
}

workspace::Recordings HostProxy::recordingSnapshots() const
{
    if (!m_remoteHost && m_worker)
        return m_worker->recordingSnapshots();
    return m_remoteHost && m_remoteHost->workspaceSnapshotView()
               ? m_remoteHost->workspaceSnapshotView()->recordings()
               : workspace::Recordings();
}

workspace::RecordingCommands HostProxy::recordingCommands() const
{
    return m_remoteHost ? m_remoteHost->recordingCommands() : workspace::RecordingCommands();
}

bool HostProxy::recordingMayBeActive() const
{
    if (m_remoteHost)
        return workerStatus().activeMeasurements > 0;
    return m_worker && m_worker->recordingMayBeActive();
}

QString HostProxy::lastUpdateUtc() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->lastUpdateUtc();
    return m_worker ? m_worker->lastUpdateUtc() : QString();
}

bool HostProxy::controlEnabled() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->controlEnabled();
    return true;
}

bool HostProxy::guidedCaptureWorkflows() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->guidedCaptureWorkflows();
    return true;
}

bool HostProxy::profileTemplatesAvailable() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->profileTemplatesAvailable();
    return true;
}

bool HostProxy::eventAudioRecordingAvailable() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->eventAudioRecordingAvailable();
    return true;
}

void HostProxy::setError(const QString& message)
{
    auto& error = m_remoteHost ? m_remoteError : m_localError;
    if (error == message)
        return;
    error = message;
    emit lastErrorChanged();
}

void HostProxy::emitFinished(const QString& requestId, const QString& operation, const QString& state,
                             const QString& error, const QVariantMap& result)
{
    emit commandFinished(requestId, operation, state, error, result);
}

void HostProxy::queueFinished(const QString& requestId, const QString& operation, const QString& state,
                              const QString& error, const QVariantMap& result)
{
    QMetaObject::invokeMethod(
        this, [this, requestId, operation, state, error, result]() {
            finishPending(requestId, operation, state, error, result);
        },
        Qt::QueuedConnection);
}

QString HostProxy::nextRequestId()
{
    return QStringLiteral("request-%1").arg(++m_requestCounter);
}

QString HostProxy::beginPending(const QString& operation, const QString& backendRequestId)
{
    const auto requestId = nextRequestId();
    m_pendingOperations.insert(requestId, {requestId, operation, backendRequestId});
    emit pendingCountChanged();
    return requestId;
}

void HostProxy::finishPending(const QString& requestId, const QString& operation, const QString& state,
                              const QString& error, const QVariantMap& result)
{
    const auto removed = m_pendingOperations.remove(requestId);
    if (!removed)
        return;
    emit pendingCountChanged();
    emitFinished(requestId, operation, state, error, result);
}

QString HostProxy::routeCommand(const QString& operation, const QJsonObject& arguments)
{
    const auto requestId = beginPending(operation);
    if (!m_remoteHost) {
        clearError();
        if (!m_localCommands) {
            const auto error = tr("The host command service is unavailable.");
            setError(error);
            queueFinished(requestId, operation, QStringLiteral("unavailable"), error, {});
            return requestId;
        }
        auto commandArguments = arguments;
        if (operation == QLatin1String("inspectCapturedCheck") ||
            operation == QLatin1String("recordCapturedCheck")) {
            if (!commandArguments.contains("directory") ||
                commandArguments.value("directory").toString().isEmpty()) {
                const auto captureId = commandArguments.value("captureId").toString();
                const auto pointId = commandArguments.value("measurementPointId").toString();
                const auto directory = m_worker ? m_worker->recordingFor(captureId).directory : QString();
                if (!directory.isEmpty() && !pointId.isEmpty())
                    commandArguments.insert("directory", directory + "/" + pointId);
            }
        }
        if (operation == QLatin1String("assessRecording") && !commandArguments.contains("points") && m_worker) {
            QJsonArray points;
            const auto recording =
                m_worker->recordingFor(arguments.value("measurementId").toString());
            for (const auto& point : recording.points) {
                auto values = point.toJson();
                values.remove("timeline");
                points.append(values);
            }
            commandArguments.insert("points", points);
        }
        const auto result = m_localCommands->execute(operation, commandArguments, control::Origin::Local);
        const auto state = result.state == CommandState::Pending     ? QStringLiteral("pending")
                           : result.state == CommandState::Completed ? QStringLiteral("completed")
                           : result.state == CommandState::Denied    ? QStringLiteral("denied")
                           : result.state == CommandState::Unavailable
                               ? QStringLiteral("unavailable")
                               : QStringLiteral("failed");
        if (state != QStringLiteral("completed"))
            setError(result.error);
        queueFinished(requestId, operation, state, result.error, result.result.toVariantMap());
        return requestId;
    }
    m_remoteError.clear();
    emit lastErrorChanged();
    if (m_localCommands) {
        const auto denial = m_localCommands->remoteDenial(operation);
        if (denial) {
            setError(denial->error);
            queueFinished(requestId, operation, QStringLiteral("denied"), denial->error, {});
        return requestId;
        }
    }
    const auto commandId = m_remoteHost->command(operation, arguments.toVariantMap());
    if (commandId.isEmpty()) {
        const auto message = tr("Remote control is unavailable.");
        setError(message);
        queueFinished(requestId, operation, QStringLiteral("unavailable"), message, {});
        return requestId;
    }
    m_pendingOperations[requestId].backendRequestId = commandId;
    return requestId;
}

QString HostProxy::call(const QString& operation, const QVariantMap& arguments)
{
    return routeCommand(operation, QJsonObject::fromVariantMap(jsonCompatible(arguments).toMap()));
}

bool HostProxy::initialize()
{
    if (!m_remoteHost)
        clearError();
    const auto ok = m_remoteHost || (m_workspace && m_workspace->initialize());
    if (!ok && lastError().isEmpty())
        setError(tr("The measurement workspace is unavailable."));
    return ok;
}

bool HostProxy::reload()
{
    if (!m_remoteHost)
        clearError();
    const auto ok = m_remoteHost || (m_workspace && m_workspace->reload());
    if (!ok && lastError().isEmpty())
        setError(tr("The measurement workspace is unavailable."));
    return ok;
}

void HostProxy::clearError()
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

} // namespace control
