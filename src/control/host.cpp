#include "host.h"

#include "workspace.h"
#include "assessment/assessment.h"
#include "worker/workerclient.h"
#include "remote/remoteclient.h"
#include "common/qmlservices.h"
#include "source/group.h"

#include <utility>
#include <algorithm>
#include <QMetaProperty>

namespace control
{
namespace
{
QJsonValue commandArgument(const QVariant& value)
{
    if (value.metaType() == QMetaType::fromType<QVariantMap>()) {
        QJsonObject result;
        const auto values = value.toMap();
        for (auto it = values.cbegin(); it != values.cend(); ++it)
            result.insert(it.key(), commandArgument(it.value()));
        return result;
    }
    if (value.metaType() != QMetaType::fromType<QString>() && value.canConvert<QVariantList>()) {
        QJsonArray result;
        const auto values = value.toList();
        for (const auto& entry : values)
            result.append(commandArgument(entry));
        return result;
    }
    if (value.metaType() == QMetaType::fromType<workspace::Profile>())
        return value.value<workspace::Profile>().toJson();
    if (value.metaType() == QMetaType::fromType<workspace::ProfileRule>())
        return value.value<workspace::ProfileRule>().toJson();
    if (value.metaType() == QMetaType::fromType<workspace::LocationCorrection>())
        return value.value<workspace::LocationCorrection>().toJson();
    if (value.metaType() == QMetaType::fromType<workspace::RecordingPoint>())
        return value.value<workspace::RecordingPoint>().toJson();
    const auto* metaObject = value.metaType().metaObject();
    if (!metaObject || !(value.metaType().flags() & QMetaType::IsGadget))
        return QJsonValue::fromVariant(value);
    QJsonObject result;
    for (int index = metaObject->propertyOffset(); index < metaObject->propertyCount(); ++index) {
        const auto property = metaObject->property(index);
        result.insert(QString::fromLatin1(property.name()), commandArgument(property.readOnGadget(value.constData())));
    }
    return result;
}
} // namespace

Host::Host(QObject* parent)
    : Host(qmlservices::Instance<workspace::Workspace>::get(), qmlservices::Instance<worker::WorkerClient>::get(),
           qmlservices::Instance<control::Commands>::get(), qmlservices::Instance<SourceList>::get(), parent)
{
}

Host::Host(workspace::Workspace* workspace, worker::WorkerClient* worker, control::Commands* commands,
           SourceList* sources, QObject* parent)
    : QObject(parent), m_workspace(workspace), m_localCommands(commands), m_worker(worker), m_sources(sources)
{
    m_timelineSourceList = new SourceList(this, false);
    m_timelineSource = std::make_shared<source::MeasurementTimelineSource>();
    m_timelineSourceList->appendItem(Shared::Source(m_timelineSource), true);
    connectWorkspace();
    connectWorkerSignals();
    const auto refreshInputs = [this]() { emit inputSourcesChanged(); };
    if (m_sources) {
        connect(m_sources, &SourceList::postItemAppended, this, refreshInputs);
        connect(m_sources, &SourceList::postItemRemoved, this, refreshInputs);
        connect(m_sources, &SourceList::itemNameChanged, this, refreshInputs);
    }
}

Host::Host(remote::Client* host, QObject* parent)
    : QObject(parent), m_sources(qmlservices::Instance<SourceList>::get()), m_remoteHost(host)
{
    m_timelineSourceList = new SourceList(this, false);
    m_timelineSource = std::make_shared<source::MeasurementTimelineSource>();
    m_timelineSourceList->appendItem(Shared::Source(m_timelineSource), true);
    connectRemoteHost();
}

Host::~Host()
{
    for (auto* watcher : findChildren<QFutureWatcherBase*>())
        watcher->waitForFinished();
    clearLocalObservations();
}

void Host::connectWorkspace()
{
    if (!m_workspace)
        return;
    connect(m_workspace, &workspace::Workspace::readyChanged, this, &Host::readyChanged);
    connect(m_workspace, &workspace::Workspace::lastErrorChanged, this, [this]() {
        if (m_workspace && !m_workspace->lastError().isEmpty())
            m_localError.clear();
        emit lastErrorChanged();
    });
    connect(m_workspace, &workspace::Workspace::jobsChanged, this, &Host::jobsChanged);
    connect(m_workspace, &workspace::Workspace::measurementsChanged, this, &Host::measurementsChanged);
    connect(m_workspace, &workspace::Workspace::profilesChanged, this, &Host::profilesChanged);
    connect(m_workspace, &workspace::Workspace::reportLayoutsChanged, this, &Host::reportLayoutsChanged);
    connect(m_workspace, &workspace::Workspace::recordingImportsChanged, this, &Host::recordingImportsChanged);
    connect(m_workspace, &workspace::Workspace::operatorAnnotationsChanged, this, &Host::operatorAnnotationsChanged);
    connect(m_workspace, &workspace::Workspace::eventAudioInspectionFinished, this,
            [this](const QString& id, const QJsonObject& result) {
                emit eventAudioInspectionFinished(id, result.toVariantMap());
            });
    connect(m_workspace, &workspace::Workspace::clippingEventsFinished, this,
            [this](const QString& id, const QJsonObject& result) { emit clippingEventsFinished(id, result.toVariantMap()); });
    connect(m_workspace, &workspace::Workspace::reportExportFinished, this,
            [this](const QString& workspaceRequestId, const workspace::ReportExportResult& result) {
                const auto requestId = m_pendingReports.take(workspaceRequestId);
                if (requestId.isEmpty())
                    return;
                if (!result.error.isEmpty()) {
                    emit reportExportFinished(requestId, {{"error", result.error}});
                    return;
                }
                QVariantMap reply{{"kind", result.kind}, {"directory", result.directory}, {"clipCount", result.clipCount}};
                if (result.kind == QLatin1String("report")) {
                    reply.insert("reportId", result.reportId);
                    reply.insert("pdf", result.pdf);
                    reply.insert("snapshot", result.snapshot);
                    reply.insert("snapshotSha256", QString::fromLatin1(result.snapshotSha256));
                    reply.insert("pages", result.pages);
                    reply.insert("eventAudioIncluded", result.eventAudioIncluded);
                }
                emit reportExportFinished(requestId, reply);
            });
}

void Host::connectWorkerSignals()
{
    if (!m_worker)
        return;
    connect(m_worker, &QObject::destroyed, this, [this]() {
        m_localObservations.clear();
        m_localError.clear();
        emitAllChanged();
    });
    connect(m_worker, &worker::WorkerClient::connectionStateChanged, this, &Host::workerStateChanged);
    connect(m_worker, &worker::WorkerClient::statusChanged, this, &Host::workerStatusChanged);
    connect(m_worker, &worker::WorkerClient::statusChanged, this, &Host::lastUpdateUtcChanged);
    connect(m_worker, &worker::WorkerClient::statusChanged, this, &Host::recordingMayBeActiveChanged);
    connect(m_worker, &worker::WorkerClient::recordingsChanged, this, &Host::recordingsChanged);
    connect(m_worker, &worker::WorkerClient::lastErrorChanged, this, [this]() {
        if (m_worker && !m_worker->lastError().isEmpty()) {
            m_localError = m_worker->lastError();
            if (!m_remoteHost)
                emit lastErrorChanged();
        }
    });
}

void Host::connectRemoteHost()
{
    if (!m_remoteHost)
        return;
    connect(m_remoteHost, &QObject::destroyed, this, [this]() {
        const auto message = tr("The original host is no longer available. Check its status before retrying.");
        const auto commands = std::exchange(m_pendingOperations, {});
        const auto timelines = std::exchange(m_pendingTimelines, {});
        const auto reports = std::exchange(m_pendingReports, {});
        if (!commands.isEmpty())
            emit pendingCountChanged();
        for (const auto& pending : commands)
            if (pending.busy)
                emitFinished(pending.requestId, pending.operation, QStringLiteral("unknown"), message, {});
        for (const auto& pending : timelines)
            emit recordingTimelineFinished(pending.requestId, pending.measurementId, pending.measurementPointId,
                                           {{"error", message}});
        for (const auto& requestId : reports)
            emit reportExportFinished(requestId, {{"error", message}});
        emitAllChanged();
    });
    connect(m_remoteHost, &remote::Client::workspaceSnapshotChanged, this, &Host::emitAllChanged);
    connect(m_remoteHost, &remote::Client::workspaceSnapshotChanged, this, &Host::reconcileRecordingCommands);
    connect(m_remoteHost, &remote::Client::connectionStateChanged, this, [this]() {
        const auto serverId = m_remoteHost->serverId();
        if (!serverId.isEmpty() && serverId != m_remoteServerId) {
            if (!m_remoteServerId.isEmpty()) {
                for (auto it = m_pendingOperations.begin(); it != m_pendingOperations.end();) {
                    if (it->measurementId.isEmpty()) {
                        ++it;
                    } else {
                        const auto pending = it.value();
                        it = m_pendingOperations.erase(it);
                        if (pending.busy)
                            emitFinished(pending.requestId, pending.operation, QStringLiteral("unknown"),
                                         tr("Host changed before confirmation."), {});
                    }
                }
                m_timelineCache.clear();
                m_timelineCacheOrder.clear();
                emit pendingCountChanged();
                emit recordingCommandsChanged();
            }
            m_remoteServerId = serverId;
        }
        if (m_remoteHost && m_remoteHost->connectionState() != QLatin1String("connected")) {
            bool changed = false;
            for (auto& pending : m_pendingOperations) {
                if (pending.measurementId.isEmpty() || !pending.busy ||
                    (pending.state == QLatin1String("unknown") && !pending.reviewable))
                    continue;
                pending.state = QStringLiteral("unknown");
                pending.reviewable = false;
                pending.message =
                    tr("Connection lost before confirmation; check the recording status before retrying.");
                changed = true;
            }
            if (changed)
                emit recordingCommandsChanged();
        }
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
            [this](const QString& remoteRequestId, const QJsonObject& result) {
                const auto pending = m_pendingTimelines.take(remoteRequestId);
                if (pending.requestId.isEmpty())
                    return;
                cacheTimeline(pending.cacheKey, result);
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
                if (!pending.measurementId.isEmpty() && pending.state != QLatin1String("sending") &&
                    pending.state != QLatin1String("unknown") && pending.state != QLatin1String("acknowledged"))
                    return;
                const auto state = response.value("state").toString();
                const auto error = response.value("error").toString();
                if (state != QLatin1String("completed") && !error.isEmpty())
                    setError(error);
                const auto resolvedState = state.isEmpty() ? QStringLiteral("rejected") : state;
                if (!pending.measurementId.isEmpty()) {
                    auto& tracked = m_pendingOperations[pending.requestId];
                    tracked.state = resolvedState;
                    if (resolvedState == QLatin1String("pending"))
                        tracked.message = tr("Request queued; awaiting worker confirmation.");
                    else if (resolvedState == QLatin1String("unknown") && error.isEmpty())
                        tracked.message = tr("Remote result unknown; check the recording status before retrying.");
                    else
                        tracked.message = error.isEmpty() ? resolvedState : error;
                    tracked.busy = resolvedState == QLatin1String("pending") || resolvedState == QLatin1String("unknown");
                    tracked.reviewable = false;
                    if (pending.busy != tracked.busy)
                        emit pendingCountChanged();
                    emit recordingCommandsChanged();
                    emitFinished(pending.requestId, pending.operation, resolvedState, error,
                                 response.value("result").toMap());
                } else {
                    finishPending(pending.requestId, pending.operation, resolvedState, error,
                                  response.value("result").toMap());
                }
            });
}

void Host::emitAllChanged()
{
    emit readyChanged();
    emit lastErrorChanged();
    emit jobsChanged();
    emit measurementsChanged();
    emit profilesChanged();
    emit reportLayoutsChanged();
    emit metricCatalogChanged();
    emit inputSourcesChanged();
    emit recordingImportsChanged();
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

remote::Client* Host::remoteHost() const
{
    return m_remoteHost;
}

bool Host::isRemote() const
{
    return m_remoteHost != nullptr;
}

bool Host::ready() const
{
    if (m_remoteHost) {
        return m_remoteHost->connectionState() == QLatin1String("connected") &&
               m_remoteHost->workspaceSnapshotView()->controlEnabled();
    }
    return m_workspace && m_workspace->ready();
}

QString Host::lastError() const
{
    if (m_remoteHost)
        return m_remoteError;
    if (!m_localError.isEmpty())
        return m_localError;
    return m_workspace ? m_workspace->lastError() : QString();
}

bool Host::busy() const
{
    return std::any_of(m_pendingOperations.cbegin(), m_pendingOperations.cend(),
                       [](const PendingCommand& pending) { return pending.busy; });
}

int Host::pendingCount() const
{
    return static_cast<int>(std::count_if(m_pendingOperations.cbegin(), m_pendingOperations.cend(),
                                          [](const PendingCommand& pending) { return pending.busy; }));
}

bool Host::isPending(const QString& requestId) const
{
    const auto entry = m_pendingOperations.constFind(requestId);
    return entry != m_pendingOperations.cend() && entry->busy;
}

QList<workspace::Job> Host::jobs() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->jobs();
    return m_workspace ? m_workspace->jobEntries() : QList<workspace::Job>();
}

QQmlListProperty<workspace::Measurement> Host::measurements()
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->measurements();
    if (m_workspace)
        return m_workspace->measurementEntries();
    return {this, nullptr, [](QQmlListProperty<workspace::Measurement>*) -> qsizetype { return 0; },
            [](QQmlListProperty<workspace::Measurement>*, qsizetype) -> workspace::Measurement* { return nullptr; }};
}

QList<workspace::Profile> Host::profiles() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->profiles();
    return m_workspace ? m_workspace->profileEntries() : QList<workspace::Profile>();
}

QList<workspace::ReportLayoutEntry> Host::reportLayouts() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->reportLayouts();
    return m_workspace ? m_workspace->reportLayouts() : QList<workspace::ReportLayoutEntry>();
}

QList<workspace::MetricCatalogEntry> Host::metricCatalog() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->metricCatalog();
    return m_workspace ? m_workspace->metricCatalogEntries() : QList<workspace::MetricCatalogEntry>();
}

QList<workspace::InputSourceEntry> Host::inputSources() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->inputSources();
    QList<workspace::InputSourceEntry> result;
    const auto append = [&result](const auto& self, SourceList* list) -> void {
        if (!list)
            return;
        for (const auto& source : *list) {
            if (auto group = std::dynamic_pointer_cast<Source::Group>(source)) {
                self(self, group->sourceList());
            } else if (source && (source->objectName() == QLatin1String("Input") ||
                                  source->objectName() == QLatin1String("RemoteInput"))) {
                const auto snapshot = source->toJSON();
                result.append(
                    {source->uuid().toString(QUuid::WithoutBraces), source->name(),
                     snapshot.value("deviceName").toString(), QStringLiteral("input"),
                     workspace::LocationCorrection::fromJson(snapshot.value("locationCorrection").toObject()),
                     true});
            }
        }
    };
    append(append, m_sources);
    return result;
}

workspace::RecordingImports Host::recordingImports() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->recordingImports();
    return m_workspace ? m_workspace->recordingImports() : workspace::RecordingImports();
}

SourceList* Host::timelineSourceList() const
{
    return m_timelineSourceList;
}

QUuid Host::timelineSourceId() const
{
    return m_timelineSource ? m_timelineSource->uuid() : QUuid{};
}

Host::TimelineContext& Host::timelineContext(const QString& id)
{
    const auto key = id.isEmpty() ? QStringLiteral("default") : id;
    auto entry = m_timelineContexts.find(key);
    if (entry != m_timelineContexts.end())
        return entry.value();
    TimelineContext context;
    context.sourceList = new SourceList(this, false);
    context.source = std::make_shared<source::MeasurementTimelineSource>();
    context.sourceList->appendItem(Shared::Source(context.source), true);
    return m_timelineContexts.insert(key, std::move(context)).value();
}

SourceList* Host::timelineSourceListFor(const QString& contextId)
{
    return timelineContext(contextId).sourceList;
}

QUuid Host::timelineSourceIdFor(const QString& contextId)
{
    return timelineContext(contextId).source->uuid();
}

void Host::releaseTimelineContext(const QString& contextId)
{
    if (const auto context = m_timelineContexts.take(contextId); context.sourceList)
        context.sourceList->deleteLater();
}

QString Host::workerState() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->workerState();
    return m_worker ? m_worker->connectionState() : QString();
}

ConnectionState::State Host::workerStateValue() const
{
    return ConnectionState::fromString(workerState());
}

workspace::WorkerStatus Host::workerStatus() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->workerStatus();
    return m_worker ? m_worker->statusSnapshot() : workspace::WorkerStatus();
}

workspace::Recordings Host::recordingSnapshots() const
{
    if (!m_remoteHost && m_worker)
        return m_worker->recordingSnapshots();
    return m_remoteHost && m_remoteHost->workspaceSnapshotView() ? m_remoteHost->workspaceSnapshotView()->recordings()
                                                                 : workspace::Recordings();
}

workspace::RecordingCommands Host::recordingCommands() const
{
    workspace::RecordingCommands result;
    QHash<QString, workspace::RecordingCommand> latest;
    for (const auto& pending : m_pendingOperations) {
        if (pending.measurementId.isEmpty())
            continue;
        workspace::RecordingCommand command;
        command.measurementId = pending.measurementId;
        command.id = pending.requestId;
        command.operation = pending.operation;
        command.state = pending.state;
        command.busy = pending.busy;
        command.reviewable = pending.reviewable;
        command.message = pending.message;
        const auto previous = latest.constFind(command.measurementId);
        const auto sequence = command.id.section('-', -1).toULongLong();
        const auto previousSequence = previous == latest.cend() ? 0 : previous->id.section('-', -1).toULongLong();
        if (previous == latest.cend() || sequence > previousSequence)
            latest.insert(command.measurementId, command);
    }
    result.entries = latest.values();
    result.count = static_cast<int>(result.entries.size());
    return result;
}

bool Host::recordingMayBeActive() const
{
    if (m_remoteHost)
        return workerStatus().activeMeasurements > 0;
    return m_worker && m_worker->recordingMayBeActive();
}

QString Host::lastUpdateUtc() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->lastUpdateUtc();
    return m_worker ? m_worker->lastUpdateUtc() : QString();
}

bool Host::controlEnabled() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->controlEnabled();
    return true;
}

bool Host::guidedCaptureWorkflows() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->guidedCaptureWorkflows();
    return true;
}

bool Host::profileTemplatesAvailable() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->profileTemplatesAvailable();
    return true;
}

bool Host::eventAudioRecordingAvailable() const
{
    if (m_remoteHost)
        return m_remoteHost->workspaceSnapshotView()->eventAudioRecordingAvailable();
    return true;
}

void Host::setError(const QString& message)
{
    auto& error = m_remoteHost ? m_remoteError : m_localError;
    if (error == message)
        return;
    error = message;
    emit lastErrorChanged();
}

void Host::emitFinished(const QString& requestId, const QString& operation, const QString& state, const QString& error,
                        const QVariantMap& result)
{
    emit commandFinished(requestId, operation, state, error, result);
}

void Host::queueFinished(const QString& requestId, const QString& operation, const QString& state, const QString& error,
                         const QVariantMap& result)
{
    QMetaObject::invokeMethod(
        this,
        [this, requestId, operation, state, error, result]() {
            finishPending(requestId, operation, state, error, result);
        },
        Qt::QueuedConnection);
}

QString Host::nextRequestId()
{
    return QStringLiteral("%1-%2").arg(m_requestPrefix).arg(++m_requestCounter);
}

QString Host::beginPending(const QString& operation, const QString& backendRequestId)
{
    const auto requestId = nextRequestId();
    m_pendingOperations.insert(
        requestId, {requestId, operation, backendRequestId, {}, QStringLiteral("sending"), true, false, {}});
    emit pendingCountChanged();
    return requestId;
}

void Host::cacheTimeline(const QString& key, const QJsonObject& result)
{
    if (key.isEmpty() || result.contains("error"))
        return;
    if (!m_timelineCache.contains(key)) {
        constexpr int TimelineCacheLimit = 16;
        while (m_timelineCacheOrder.size() >= TimelineCacheLimit)
            m_timelineCache.remove(m_timelineCacheOrder.takeFirst());
        m_timelineCacheOrder.append(key);
    }
    m_timelineCache.insert(key, result);
}

void Host::finishPending(const QString& requestId, const QString& operation, const QString& state, const QString& error,
                         const QVariantMap& result)
{
    const auto removed = m_pendingOperations.remove(requestId);
    if (!removed)
        return;
    if (!requestId.isEmpty() &&
        (operation == QLatin1String("startRecording") || operation == QLatin1String("stopRecording")))
        emit recordingCommandsChanged();
    emit pendingCountChanged();
    emitFinished(requestId, operation, state, error, result);
}

QString Host::routeCommand(const QString& operation, const QJsonObject& arguments)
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
        if (operation == QLatin1String("inspectCapturedCheck") || operation == QLatin1String("recordCapturedCheck")) {
            if (!commandArguments.contains("directory") || commandArguments.value("directory").toString().isEmpty()) {
                const auto captureId = commandArguments.value("captureId").toString();
                const auto pointId = commandArguments.value("measurementPointId").toString();
                const auto directory = m_worker ? m_worker->recordingFor(captureId).directory : QString();
                if (!directory.isEmpty() && !pointId.isEmpty())
                    commandArguments.insert("directory", directory + "/" + pointId);
            }
        }
        const auto result = m_localCommands->execute(operation, commandArguments, control::Origin::Local);
        const auto state = result.state == CommandState::Pending       ? QStringLiteral("pending")
                           : result.state == CommandState::Completed   ? QStringLiteral("completed")
                           : result.state == CommandState::Denied      ? QStringLiteral("denied")
                           : result.state == CommandState::Unavailable ? QStringLiteral("unavailable")
                                                                       : QStringLiteral("failed");
        if (state != QStringLiteral("completed"))
            setError(result.error);
        queueFinished(requestId, operation, state, result.error, result.result.toVariantMap());
        return requestId;
    }
    m_remoteError.clear();
    emit lastErrorChanged();
    const auto measurementId = arguments.value("measurementId").toString();
    if ((operation == QLatin1String("startRecording") || operation == QLatin1String("stopRecording")) &&
        std::any_of(m_pendingOperations.cbegin(), m_pendingOperations.cend(),
                    [&measurementId](const PendingCommand& pending) {
                        return pending.measurementId == measurementId && pending.busy;
                    })) {
        const auto message = tr("A recording command is already awaiting confirmation.");
        setError(message);
        queueFinished(requestId, operation, QStringLiteral("unavailable"), message, {});
        return requestId;
    }
    if (const auto denial = control::Commands::remoteDenial(operation)) {
        setError(denial->error);
        queueFinished(requestId, operation, QStringLiteral("denied"), denial->error, {});
        return requestId;
    }
    const auto commandId = m_remoteHost->command(operation, arguments);
    if (commandId.isEmpty()) {
        const auto message = tr("Remote control is unavailable.");
        setError(message);
        queueFinished(requestId, operation, QStringLiteral("unavailable"), message, {});
        return requestId;
    }
    m_pendingOperations[requestId].backendRequestId = commandId;
    if (operation == QLatin1String("startRecording") || operation == QLatin1String("stopRecording")) {
        auto& pending = m_pendingOperations[requestId];
        pending.measurementId = arguments.value("measurementId").toString();
        pending.state = QStringLiteral("sending");
        pending.message = tr("Sending request…");
        for (auto it = m_pendingOperations.begin(); it != m_pendingOperations.end();) {
            if (it->requestId != requestId && it->measurementId == measurementId && !it->busy)
                it = m_pendingOperations.erase(it);
            else
                ++it;
        }
        emit recordingCommandsChanged();
    }
    return requestId;
}

QString Host::call(const QString& operation, const QVariantMap& arguments)
{
    return routeCommand(operation, commandArgument(arguments).toObject());
}

bool Host::initialize()
{
    if (!m_remoteHost)
        clearError();
    const auto ok = m_remoteHost || (m_workspace && m_workspace->initialize());
    if (!ok && lastError().isEmpty())
        setError(tr("The measurement workspace is unavailable."));
    return ok;
}

bool Host::reload()
{
    if (!m_remoteHost)
        clearError();
    const auto ok = m_remoteHost || (m_workspace && m_workspace->reload());
    if (!ok && lastError().isEmpty())
        setError(tr("The measurement workspace is unavailable."));
    return ok;
}

void Host::clearError()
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

void Host::reconcileRecordingCommands()
{
    const auto& recordings = recordingSnapshots();
    const bool workerReady = workerState() == QLatin1String("ready");
    const auto* snapshot = m_remoteHost->workspaceSnapshotView();
    QSet<QString> measurements;
    for (const auto* measurement : snapshot->measurementObjects())
        measurements.insert(measurement->id());
    const auto previousPending = pendingCount();
    bool changed = false;
    for (auto it = m_pendingOperations.begin(); it != m_pendingOperations.end();) {
        if (it->measurementId.isEmpty()) {
            ++it;
            continue;
        }
        if (!it->busy && !measurements.contains(it->measurementId)) {
            it = m_pendingOperations.erase(it);
            changed = true;
            continue;
        }
        const auto recording = recordings.forMeasurement(it->measurementId);
        const auto age = recordingAgeMs(it->measurementId);
        if (it->state == QLatin1String("pending") && !workerReady) {
            it->state = QStringLiteral("unknown");
            it->reviewable = false;
            it->message = tr("Worker connection lost before confirmation; check the recording status before retrying.");
            changed = true;
        } else if ((it->state == QLatin1String("pending") || it->state == QLatin1String("unknown") ||
                    it->state == QLatin1String("acknowledged")) && workerReady &&
                   recording.fresh && !recording.state.isEmpty() && recording.state != QLatin1String("starting") &&
                   age >= 0 && age < 5000 &&
                   (it->operation != QLatin1String("stopRecording") || recording.state != QLatin1String("recording"))) {
            it->state = QStringLiteral("confirmed");
            it->busy = false;
            it->reviewable = false;
            it->message = tr("Worker status: %1").arg(recording.state);
            changed = true;
        } else if (it->state == QLatin1String("pending") && workerReady && recording.pendingCommand.isEmpty() &&
                   !recording.lastError.isEmpty()) {
            it->state = QStringLiteral("failed");
            it->busy = false;
            it->message = recording.lastError;
            changed = true;
        } else if (it->state == QLatin1String("unknown")) {
            const bool reviewable = m_remoteHost->hasFreshWorkspaceSnapshot() && workerReady &&
                                    recording.pendingCommand != QLatin1String("measurement-start") &&
                                    recording.pendingCommand != QLatin1String("measurement-stop");
            if (it->reviewable != reviewable) {
                it->reviewable = reviewable;
                changed = true;
            }
        }
        ++it;
    }
    if (changed)
        emit recordingCommandsChanged();
    if (pendingCount() != previousPending)
        emit pendingCountChanged();
}

} // namespace control
