#ifndef CONTROL_HOST_H
#define CONTROL_HOST_H

#include <QObject>
#include <QtQml/qqmlregistration.h>
#include <QHash>
#include <QQmlListProperty>
#include <QPointer>
#include <QSet>
#include <QStringList>
#include <QUuid>
#include <QVariantList>
#include <QVariantMap>
#include <QUrl>
#include <functional>
#include <memory>

#include <QFuture>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrent>
#include <QJsonArray>
#include <QJsonObject>

#include "workspace/workspacevalues.h"
#include "control/commands.h"
#include "source/measurementtimelinesource.h"
#include "source/sourcelist.h"

namespace remote
{
class Client;
}

namespace worker
{
class WorkerClient;
}

namespace workspace
{
class Workspace;
}

namespace control
{

struct LocationCheckCapture {
    Q_GADGET
    QML_VALUE_TYPE(locationCheckCapture)
    QML_UNCREATABLE("Location captures are provided by Host")
    Q_PROPERTY(QString captureId MEMBER captureId FINAL)
    Q_PROPERTY(bool monitoring MEMBER monitoring FINAL)
    Q_PROPERTY(QString locationName MEMBER locationName FINAL)
    Q_PROPERTY(double leqADb MEMBER leqADb FINAL)
    Q_PROPERTY(double leqCDb MEMBER leqCDb FINAL)

public:
    static LocationCheckCapture fromJson(const QJsonObject& capture);

    QString captureId;
    bool monitoring = false;
    QString locationName;
    double leqADb = 0;
    double leqCDb = 0;
    QVector<math::LocationBand> spectrum;
};

//! What a measured location transfer would correct, shown before it is applied. Corrections are
//! in dB; the random error is the largest per-band error of the transfer.
struct LocationTransferPreview {
    Q_GADGET
    QML_VALUE_TYPE(locationTransferPreview)
    QML_UNCREATABLE("Location transfer previews are created by Host")
    Q_PROPERTY(bool available MEMBER available FINAL)
    Q_PROPERTY(double correctionA MEMBER correctionA FINAL)
    Q_PROPERTY(double correctionB MEMBER correctionB FINAL)
    Q_PROPERTY(double correctionC MEMBER correctionC FINAL)
    Q_PROPERTY(double correctionZ MEMBER correctionZ FINAL)
    Q_PROPERTY(double randomErrorDb MEMBER randomErrorDb FINAL)
    Q_PROPERTY(int bandCount MEMBER bandCount FINAL)

public:
    bool available = false;
    double correctionA = 0;
    double correctionB = 0;
    double correctionC = 0;
    double correctionZ = 0;
    double randomErrorDb = 0;
    int bandCount = 0;
};

// Stable typed state and command interface for one local or remote host.
class Host : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Hosts are owned by the application or a remote connection")

    Q_PROPERTY(remote::Client* remoteHost READ remoteHost CONSTANT FINAL)
    Q_PROPERTY(bool remote READ isRemote CONSTANT FINAL)
    Q_PROPERTY(bool ready READ ready NOTIFY readyChanged FINAL)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged FINAL)
    Q_PROPERTY(bool busy READ busy NOTIFY pendingCountChanged FINAL)
    Q_PROPERTY(int pendingCount READ pendingCount NOTIFY pendingCountChanged FINAL)
    Q_PROPERTY(QList<workspace::Job> jobs READ jobs NOTIFY jobsChanged FINAL)
    Q_PROPERTY(QQmlListProperty<workspace::Measurement> measurements READ measurements NOTIFY measurementsChanged FINAL)
    Q_PROPERTY(QList<workspace::Profile> profiles READ profiles NOTIFY profilesChanged FINAL)
    // [{id, name, builtIn}] of the report layouts: the built-in "default" first, then the custom ones.
    // A remote host lists its own layouts.
    Q_PROPERTY(QList<workspace::ReportLayoutEntry> reportLayouts READ reportLayouts NOTIFY reportLayoutsChanged FINAL)
    Q_PROPERTY(QList<workspace::MetricCatalogEntry> metricCatalog READ metricCatalog NOTIFY metricCatalogChanged FINAL)
    // [{code, name}] of the languages a report can be exported in. Always the languages of this
    // application, also for a remote host, which rejects a language it lacks.
    Q_PROPERTY(QList<workspace::ReportLanguage> reportLanguages READ reportLanguages CONSTANT FINAL)
    Q_PROPERTY(QList<workspace::InputSourceEntry> inputSources READ inputSources NOTIFY inputSourcesChanged FINAL)
    Q_PROPERTY(workspace::RecordingImports recordingImports READ recordingImports NOTIFY recordingImportsChanged FINAL)
    Q_PROPERTY(SourceList* timelineSourceList READ timelineSourceList CONSTANT FINAL)
    Q_PROPERTY(QUuid timelineSourceId READ timelineSourceId CONSTANT FINAL)

    // Worker state. A remote host reports its worker through the snapshot.
    Q_PROPERTY(ConnectionState::State workerState READ workerStateValue NOTIFY workerStateChanged FINAL)
    Q_PROPERTY(workspace::WorkerStatus workerStatus READ workerStatus NOTIFY workerStatusChanged FINAL)
    Q_PROPERTY(workspace::Recordings recordings READ recordingSnapshots NOTIFY recordingsChanged FINAL)
    Q_PROPERTY(
        workspace::RecordingCommands recordingCommands READ recordingCommands NOTIFY recordingCommandsChanged FINAL)
    Q_PROPERTY(bool recordingMayBeActive READ recordingMayBeActive NOTIFY recordingMayBeActiveChanged FINAL)
    Q_PROPERTY(QString lastUpdateUtc READ lastUpdateUtc NOTIFY lastUpdateUtcChanged FINAL)

    // Capabilities. A local backend supports everything, so these are true
    // locally and mirror the remote host's advertised features otherwise.
    Q_PROPERTY(bool controlEnabled READ controlEnabled NOTIFY controlEnabledChanged FINAL)
    Q_PROPERTY(bool guidedCaptureWorkflows READ guidedCaptureWorkflows NOTIFY guidedCaptureWorkflowsChanged FINAL)
    Q_PROPERTY(
        bool profileTemplatesAvailable READ profileTemplatesAvailable NOTIFY profileTemplatesAvailableChanged FINAL)
    Q_PROPERTY(bool eventAudioRecordingAvailable READ eventAudioRecordingAvailable NOTIFY
                   eventAudioRecordingAvailableChanged FINAL)

public:
    explicit Host(QObject* parent = nullptr);
    Host(workspace::Workspace* workspace, worker::WorkerClient* worker, control::Commands* commands,
         SourceList* sources, QObject* parent = nullptr);
    explicit Host(remote::Client* host, QObject* parent = nullptr);
    ~Host() override;

    remote::Client* remoteHost() const;
    bool isRemote() const;
    bool ready() const;
    QString lastError() const;
    bool busy() const;
    int pendingCount() const;
    Q_INVOKABLE bool isPending(const QString& requestId) const;
    QList<workspace::Job> jobs() const;
    QQmlListProperty<workspace::Measurement> measurements();
    QList<workspace::Profile> profiles() const;
    QList<workspace::ReportLayoutEntry> reportLayouts() const;
    QList<workspace::MetricCatalogEntry> metricCatalog() const;
    QList<workspace::ReportLanguage> reportLanguages() const;
    QList<workspace::InputSourceEntry> inputSources() const;
    workspace::RecordingImports recordingImports() const;
    SourceList* timelineSourceList() const;
    QUuid timelineSourceId() const;

    QString workerState() const;
    ConnectionState::State workerStateValue() const;
    workspace::WorkerStatus workerStatus() const;
    workspace::Recordings recordingSnapshots() const;
    workspace::RecordingCommands recordingCommands() const;
    bool recordingMayBeActive() const;
    QString lastUpdateUtc() const;

    bool controlEnabled() const;
    bool guidedCaptureWorkflows() const;
    bool profileTemplatesAvailable() const;
    bool eventAudioRecordingAvailable() const;

    // The only command entry point exposed to QML.
    Q_INVOKABLE QString call(const QString& operation, const QVariantMap& arguments);

    // Lifecycle and error state.
    Q_INVOKABLE bool initialize();
    Q_INVOKABLE bool reload();
    Q_INVOKABLE void clearError();

    // State and proxy-specific operations.
    Q_INVOKABLE QStringList availableChartTypes(const QString& profileId) const;
    //! Numeric tile settings showing a profile rule's value; empty when no tile can.
    Q_INVOKABLE QVariant meterConfiguration(const QString& metric, int windowMinutes) const;
    // {id, name, builtIn, sha256, layout}; empty for an unknown id. A remote host answers from its snapshot.
    Q_INVOKABLE QJsonObject reportLayout(const QString& layoutId);
    Q_INVOKABLE QString recordingTimeline(const QString& measurementId, const QString& measurementPointId,
                                          double fromSeconds, double toSeconds, int maxBuckets);
    Q_INVOKABLE workspace::RecordingPoint observationPoint(const QJsonObject& point) const;
    Q_INVOKABLE workspace::LocationCorrection observationLocation(const QJsonObject& location) const;
    Q_INVOKABLE QList<workspace::ProfileRule> chartRules(const QJsonArray& rules) const;
    Q_INVOKABLE bool updateTimelineSource(const workspace::RecordingPoint& point, const QJsonArray& intervals,
                                          bool historical, const workspace::LocationCorrection& location,
                                          const QString& contextId = {});
    Q_INVOKABLE SourceList* timelineSourceListFor(const QString& contextId);
    Q_INVOKABLE Shared::Source timelineSourceFor(const QString& contextId);
    Q_INVOKABLE void releaseTimelineContext(const QString& contextId);
    //! The live local recording's point and timeline come straight from the worker
    //! snapshot; the timeline never passes through QML.
    Q_INVOKABLE bool updateRecordingTimelineSource(const QString& measurementId, const QString& measurementPointId,
                                                   const workspace::LocationCorrection& location,
                                                   const QString& contextId = {});
    //! End of the newest live timeline interval, 0 without one.
    Q_INVOKABLE double recordingTimelineEnd(const QString& measurementId, const QString& measurementPointId) const;
    Q_INVOKABLE void clearTimelineSource(const QString& contextId = {});
    //! History cursor in recording seconds; NaN (or a non-finite value) selects the whole recording.
    Q_INVOKABLE void setTimelineCursor(double seconds, const QString& contextId = {});
    //! Live Observation: current levels and live Leq of the timeline source
    //! come from this measurement. History and recordings clear it.
    Q_INVOKABLE void setObservedTimelineSource(const Shared::Source& source, bool recording = false,
                                               const QString& contextId = {});
    Q_INVOKABLE void clearObservedTimelineSource(const QString& contextId = {});

    Q_INVOKABLE control::LocationCheckCapture locationCaptureFromReply(const QJsonObject& reply) const;
    //! Correction each weighting curve would receive from two inspected captures, without applying it.
    Q_INVOKABLE control::LocationTransferPreview
    locationTransferPreview(const control::LocationCheckCapture& baseline,
                            const control::LocationCheckCapture& target) const;

    // Events and reports.
    Q_INVOKABLE QString clippingEventsAsync(const QString& measurementId, const QString& measurementPointId);
    Q_INVOKABLE QString inspectEventAudioAsync(const QString& measurementId, const QString& measurementPointId,
                                               const QString& clipId = {}, int offset = 0, int limit = 50);
    Q_INVOKABLE QJsonObject previewProfileAtLocation(const workspace::Profile& profile, QJsonObject point,
                                                     const workspace::LocationCorrection& location, bool current);
    // One report entry point for both backends; the reply arrives through reportExportFinished so the
    // caller does not branch on the backend. Always returns a request ID. `clips` add verified event
    // audio on a local workspace; a remote host rejects them. `layoutId` selects a report layout of the
    // backend that renders the report.
    Q_INVOKABLE QString exportReport(const QString& measurementId, const QUrl& directory, const QString& language,
                                     bool recorded, const QVariantList& clips = {},
                                     const QString& layoutId = QStringLiteral("default"));
    // Ends the pending report export `requestId` of a remote host; reportExportFinished answers it with an
    // error. False for a local export, which cannot be cancelled, and for an unknown or finished request.
    Q_INVOKABLE bool cancelExport(const QString& requestId);
    // Local only, like the audio itself: exports the selected verified event clips without a report and
    // replies through reportExportFinished. A remote host is refused.
    Q_INVOKABLE QString exportEventAudio(const QString& measurementId, const QUrl& directory,
                                         const QVariantList& clips);
    // The clips an event-audio export can select ({clips, count, error}); always empty on a remote host.
    Q_INVOKABLE QVariant exportableEventClips(const QString& measurementId);
    Q_INVOKABLE QString inputChannelName(const workspace::SourceSnapshot& sourceSnapshot) const;

    // Field and location checks carry their own frozen request, so they start
    // from the request the workspace just prepared instead of a measurement id.
    Q_INVOKABLE void observeRecording(const QString& measurementId, const QString& observerId);
    Q_INVOKABLE void releaseRecording(const QString& measurementId, const QString& observerId);
    Q_INVOKABLE void connectWorker();
    Q_INVOKABLE workspace::Recording recordingFor(const QString& measurementId) const;
    Q_INVOKABLE qint64 recordingAgeMs(const QString& measurementId) const;
    Q_INVOKABLE bool sourceMayBeRecording(const QString& sourceId) const;
    // Clears an unconfirmed remote recording command after the operator reviewed
    // the host status. Only a remote host tracks command state.
    Q_INVOKABLE bool acknowledgeUnknownRecordingCommand(const QString& measurementId);

signals:
    void readyChanged();
    void lastErrorChanged();
    void pendingCountChanged();
    void jobsChanged();
    void measurementsChanged();
    void profilesChanged();
    void reportLayoutsChanged();
    void metricCatalogChanged();
    void inputSourcesChanged();
    void recordingImportsChanged();
    void workerStateChanged();
    void workerStatusChanged();
    void recordingsChanged();
    void recordingCommandsChanged();
    void recordingMayBeActiveChanged();
    void lastUpdateUtcChanged();
    void controlEnabledChanged();
    void guidedCaptureWorkflowsChanged();
    void profileTemplatesAvailableChanged();
    void eventAudioRecordingAvailableChanged();

    // Emitted once per command, keyed by the id the call returned. `state` is
    // "completed", "pending", "failed", "rejected", "denied", "unavailable"
    // or "unknown"; `result` carries the payload for commands that return one.
    // Callers compare the id, so panes never react to each other's reply.
    void commandFinished(const QString& requestId, const QString& operation, const QString& state, const QString& error,
                         const QVariantMap& result);

    // Emitted when the operator-annotation journal changes (local only).
    void operatorAnnotationsChanged(const QString& measurementId);

    // Emitted once per event-audio inspection (local only).
    void eventAudioInspectionFinished(const QString& requestId, const QVariantMap& result);

    // Emitted once per asynchronous clipping scan (local only).
    void clippingEventsFinished(const QString& requestId, const QVariantMap& result);

    // Emitted once per report export, for both backends. `result` carries error, or directory and pdf
    // (plus reportId, pages, snapshotSha256 and eventAudioIncluded for a local export).
    void reportExportFinished(const QString& requestId, const QVariantMap& result);

    // Emitted once per timeline request, for both backends.
    void recordingTimelineFinished(const QString& requestId, const QString& measurementId,
                                   const QString& measurementPointId, const QJsonObject& result);

private:
    void connectWorkspace();
    void connectWorkerSignals();
    void connectRemoteHost();
    void emitAllChanged();
    void clearLocalObservations();

    struct PendingCommand {
        QString requestId;
        QString operation;
        QString backendRequestId;
        QString measurementId;
        QString state;
        bool busy = true;
        bool reviewable = false;
        QString message;
    };

    QString routeCommand(const QString& operation, const QJsonObject& arguments);
    QString beginPending(const QString& operation, const QString& backendRequestId = {});
    void finishPending(const QString& requestId, const QString& operation, const QString& state, const QString& error,
                       const QVariantMap& result);
    void setError(const QString& message);
    void emitFinished(const QString& requestId, const QString& operation, const QString& state, const QString& error,
                      const QVariantMap& result);
    void queueFinished(const QString& requestId, const QString& operation, const QString& state, const QString& error,
                       const QVariantMap& result);
    QString nextRequestId();
    QString registerExport(const QString& backendRequestId, const QString& error);
    void reconcileRecordingCommands();
    void cacheTimeline(const QString& key, const QJsonObject& result);
    struct TimelineContext {
        SourceList* sourceList = nullptr;
        std::shared_ptr<source::MeasurementTimelineSource> source;
    };
    TimelineContext& timelineContext(const QString& id);

    workspace::Workspace* m_workspace = nullptr;
    control::Commands* m_localCommands = nullptr;
    QPointer<worker::WorkerClient> m_worker;
    SourceList* m_sources = nullptr;
    SourceList* m_timelineSourceList = nullptr;
    std::shared_ptr<source::MeasurementTimelineSource> m_timelineSource;
    QHash<QString, TimelineContext> m_timelineContexts;
    QPointer<remote::Client> m_remoteHost;
    QString m_remoteServerId;
    QString m_localError;
    QString m_remoteError;
    QHash<QString, QSet<QString>> m_localObservations;
    QHash<QString, PendingCommand> m_pendingOperations;
    const QString m_requestPrefix = QUuid::createUuid().toString(QUuid::WithoutBraces);
    quint64 m_requestCounter = 0;
    struct PendingTimeline {
        QString requestId;
        QString measurementId;
        QString measurementPointId;
        QString cacheKey;
    };
    QHash<QString, PendingTimeline> m_pendingTimelines;
    QHash<QString, QJsonObject> m_timelineCache;
    QStringList m_timelineCacheOrder;
    // Remote report request id -> proxy request id.
    QHash<QString, QString> m_pendingReports;
};

} // namespace control

#endif // CONTROL_HOST_H
