#ifndef WORKSPACE_WORKSPACEPROXY_H
#define WORKSPACE_WORKSPACEPROXY_H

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

struct LocationCheckCapture {
    Q_GADGET
    QML_VALUE_TYPE(locationCheckCapture)
    QML_UNCREATABLE("Location captures are provided by WorkspaceProxy")
    Q_PROPERTY(QString captureId MEMBER captureId FINAL)
    Q_PROPERTY(bool monitoring MEMBER monitoring FINAL)
    Q_PROPERTY(QString locationName MEMBER locationName FINAL)
    Q_PROPERTY(double leqADb MEMBER leqADb FINAL)
    Q_PROPERTY(double leqCDb MEMBER leqCDb FINAL)

public:
    static LocationCheckCapture fromVariantMap(const QVariantMap& capture);

    QString captureId;
    bool monitoring = false;
    QString locationName;
    double leqADb = 0;
    double leqCDb = 0;
    QJsonArray spectrum;
};

//! What a measured location transfer would correct, shown before it is applied. Corrections are
//! in dB; the random error is the largest per-band error of the transfer.
struct LocationTransferPreview {
    Q_GADGET
    QML_VALUE_TYPE(locationTransferPreview)
    QML_UNCREATABLE("Location transfer previews are created by WorkspaceProxy")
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

// Single entry point for the measurement workspace in QML.
//
// The workspace exists twice: a local Workspace backed by SQLite, and a remote
// one reached through remote::Client. QML used to choose between them at every
// call site, which duplicated the same decision across the UI. This proxy makes
// that decision once.
//
// Local commands return their result synchronously, but their completion signal
// is queued so callers can save the request id first. Remote commands emit the
// completion when the reply arrives.
class WorkspaceProxy : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    // One proxy per measurement window: two windows can show different backends
    // at the same time, so the selection cannot live in a singleton.
    Q_PROPERTY(workspace::Workspace* localWorkspace READ localWorkspace WRITE setLocalWorkspace NOTIFY
                   localWorkspaceChanged FINAL)
    Q_PROPERTY(worker::WorkerClient* localWorker READ localWorker WRITE setLocalWorker NOTIFY localWorkerChanged FINAL)
    // Null selects the local workspace; a host selects the remote one.
    Q_PROPERTY(remote::Client* remoteHost READ remoteHost WRITE setRemoteHost NOTIFY remoteHostChanged FINAL)
    Q_PROPERTY(bool remote READ isRemote NOTIFY remoteHostChanged FINAL)
    // Request id of the most recent command. Commands that return a payload use
    // it to correlate the reply when the backend is remote.
    Q_PROPERTY(QString lastRequestId READ lastRequestId NOTIFY lastRequestIdChanged FINAL)

    Q_PROPERTY(bool ready READ ready NOTIFY readyChanged FINAL)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged FINAL)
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
    explicit WorkspaceProxy(QObject* parent = nullptr);
    ~WorkspaceProxy() override;

    Workspace* localWorkspace() const;
    void setLocalWorkspace(Workspace* workspace);

    worker::WorkerClient* localWorker() const;
    void setLocalWorker(worker::WorkerClient* worker);

    remote::Client* remoteHost() const;
    void setRemoteHost(remote::Client* host);
    bool isRemote() const;
    QString lastRequestId() const;

    bool ready() const;
    QString lastError() const;
    QList<workspace::Job> jobs() const;
    QQmlListProperty<workspace::Measurement> measurements();
    QList<workspace::Profile> profiles() const;
    QList<workspace::ReportLayoutEntry> reportLayouts() const;
    QList<workspace::MetricCatalogEntry> metricCatalog() const;
    QList<workspace::ReportLanguage> reportLanguages() const;
    QList<workspace::InputSourceEntry> inputSources() const;
    SourceList* timelineSourceList() const;
    QUuid timelineSourceId() const;

    QString workerState() const;
    ConnectionState::State workerStateValue() const;
    workspace::WorkerStatus workerStatus() const;
    QVariantMap recordings() const;
    workspace::Recordings recordingSnapshots() const;
    workspace::RecordingCommands recordingCommands() const;
    bool recordingMayBeActive() const;
    QString lastUpdateUtc() const;

    bool controlEnabled() const;
    bool guidedCaptureWorkflows() const;
    bool profileTemplatesAvailable() const;
    bool eventAudioRecordingAvailable() const;

    // Dispatches by operation name to the typed methods below. QML uses this for
    // the few places that already carry an operation name and an argument map;
    // everything else calls the typed method directly.
    Q_INVOKABLE QString call(const QString& operation, const QVariantMap& arguments);

    // Lifecycle and error state.
    Q_INVOKABLE bool initialize();
    Q_INVOKABLE bool reload();
    Q_INVOKABLE void clearError();

    // Jobs and profiles.
    Q_INVOKABLE bool ensureDefaultJob();
    Q_INVOKABLE QStringList availableChartTypes(const QString& profileId) const;
    //! Numeric tile settings showing a profile rule's value; empty when no tile can.
    Q_INVOKABLE QVariant meterConfiguration(const QString& metric, int windowMinutes) const;
    Q_INVOKABLE bool createJob(const QString& name, const QString& profileId, const QVariantList& assessmentRules = {},
                               const QString& rationale = {});
    Q_INVOKABLE bool renameJob(const QString& jobId, const QString& name);
    Q_INVOKABLE bool updateJobDetails(const QString& jobId, const QString& venue, const QString& client);
    Q_INVOKABLE bool updateJobProfile(const QString& jobId, const QString& profileId,
                                      const QVariantList& assessmentRules = {}, const QString& rationale = {});
    Q_INVOKABLE bool saveProfile(const QString& name, const QVariantList& assessmentRules, const QString& rationale,
                                 const QString& profileId = {});
    Q_INVOKABLE bool deleteProfile(const QString& profileId);
    // {id, name, builtIn, sha256, layout}; empty for an unknown id. A remote host answers from its snapshot.
    Q_INVOKABLE QVariant reportLayout(const QString& layoutId);
    // Saving and deleting custom layouts stays on the measurement host: a remote host is refused.
    // saveReportLayout returns the layout id, or an empty string on failure.
    Q_INVOKABLE QString saveReportLayout(const QVariantMap& layout);
    Q_INVOKABLE bool deleteReportLayout(const QString& layoutId);
    Q_INVOKABLE bool addPoint(const QString& jobId, const QString& name, const QString& sourceId,
                              const QVariantMap& chain);
    Q_INVOKABLE bool updatePoint(const QString& jobId, const QString& jobPointId, const QString& name,
                                 const QString& sourceId, const QVariantMap& chain);
    Q_INVOKABLE bool deletePoint(const QString& jobId, const QString& jobPointId);
    Q_INVOKABLE bool updateAudienceLocation(const QString& jobId, const QString& jobPointId,
                                            const QVariantMap& location);
    Q_INVOKABLE bool archiveDraft(const QString& jobId);

    // Measurements and recording.
    Q_INVOKABLE bool prepareMeasurement(const QString& jobId, const QString& name, const QString& operatorName);
    Q_INVOKABLE bool renameMeasurement(const QString& measurementId, const QString& displayName);
    Q_INVOKABLE bool cancelPreparation(const QString& measurementId, const QString& reason);
    Q_INVOKABLE QVariant prepareRecording(const QString& measurementId, bool confirmedUnvalidated,
                                          bool eventAudioEnabled = false, qint64 eventAudioBudgetBytes = 1073741824LL);
    Q_INVOKABLE bool importRecordedMeasurement(const QString& measurementId, const QString& directory);
    Q_INVOKABLE QVariant recordingScaleSuggestion(const QString& measurementPointId);
    Q_INVOKABLE QVariant recordingRequest(const QString& measurementId);
    Q_INVOKABLE QString recordingTimeline(const QString& measurementId, const QString& measurementPointId,
                                          double fromSeconds, double toSeconds, int maxBuckets);
    Q_INVOKABLE bool updateTimelineSource(const QVariantMap& point, const QVariantList& intervals, bool historical,
                                          const QVariantMap& location, const QVariantMap& assessment);
    //! The live local recording's point and timeline come straight from the worker
    //! snapshot; the timeline never passes through QML.
    Q_INVOKABLE bool updateRecordingTimelineSource(const QString& measurementId, const QString& measurementPointId,
                                                   const QVariantMap& assessment = {},
                                                   const QVariantMap& location = {});
    //! End of the newest live timeline interval, 0 without one.
    Q_INVOKABLE double recordingTimelineEnd(const QString& measurementId, const QString& measurementPointId) const;
    Q_INVOKABLE void clearTimelineSource();
    //! History cursor in recording seconds; NaN (or a non-finite value) selects the whole recording.
    Q_INVOKABLE void setTimelineCursor(double seconds);
    //! Live Observation: current levels and live Leq of the timeline source
    //! come from this measurement. History and recordings clear it.
    Q_INVOKABLE void setObservedTimelineSource(const Shared::Source& source, bool recording = false);
    Q_INVOKABLE void clearObservedTimelineSource();

    // Captured checks.
    // A local backend reads the guided capture from `directory`; a remote host owns the
    // capture and resolves it from `captureId`, so both are passed and each
    // backend uses the one it has.
    Q_INVOKABLE QVariant inspectCapturedCheck(const QString& measurementPointId, const QString& captureId,
                                              const QString& directory, bool post);
    Q_INVOKABLE bool recordCapturedCheck(const QString& measurementPointId, const QString& captureId,
                                         const QString& directory, const QString& expectedDigest, bool post);
    Q_INVOKABLE QVariant inspectGuidedCheck(const QString& measurementPointId, const QString& directory, bool post);
    Q_INVOKABLE bool recordGuidedCheck(const QString& measurementPointId, const QString& directory,
                                       const QString& expectedDigest, bool post);

    // Acoustic and location checks.
    Q_INVOKABLE QVariant prepareAcousticCheck(const QString& measurementPointId, const QString& phase,
                                              double referenceDb, double frequencyHz, int durationSeconds);
    // Prepares and starts an acoustic check in one step. A remote host runs both
    // on its own worker and reports the check id with the pending reply.
    Q_INVOKABLE QString captureCheck(const QString& measurementPointId, const QString& phase, double referenceDb,
                                     double frequencyHz, int durationSeconds);
    Q_INVOKABLE QVariant prepareSourceAcousticCheck(const QString& sourceId, double referenceDb, double frequencyHz,
                                                    int durationSeconds);
    Q_INVOKABLE QVariant inspectSourceAcousticCheck(const QString& sourceId, const QString& captureId);
    Q_INVOKABLE bool applySourceAcousticGain(const QString& sourceId, const QString& captureId,
                                             const QString& expectedDigest, bool confirmed);
    Q_INVOKABLE bool confirmSourceCalibration(const QString& sourceId, const QString& captureId,
                                              const QString& expectedDigest);
    Q_INVOKABLE QVariant applyCapturedGain(const QString& measurementPointId, const QString& checkId, bool confirmed);
    // Prepares and starts a location capture in one step, like captureCheck.
    Q_INVOKABLE QString captureLocation(const QString& measurementPointId, const QString& position,
                                        const QString& locationName, int durationSeconds,
                                        const QVariantMap& signalSettings, const QString& baselineId);
    Q_INVOKABLE QVariant prepareLocationCheck(const QString& measurementPointId, const QString& position,
                                              const QString& locationName, int durationSeconds,
                                              const QVariantMap& signalSettings, const QString& baselineId = {});
    Q_INVOKABLE workspace::LocationCheckCapture inspectLocationCheck(const QString& measurementPointId,
                                                                     const QString& captureId);
    Q_INVOKABLE workspace::LocationCheckCapture locationCaptureFromReply(const QVariant& reply) const;
    Q_INVOKABLE bool applyCapturedLocation(const QString& measurementPointId, const QString& baselineId,
                                           const QString& targetId, bool confirmed);
    //! Correction each weighting curve would receive from two inspected captures, without applying it.
    Q_INVOKABLE workspace::LocationTransferPreview
    locationTransferPreview(const workspace::LocationCheckCapture& baseline,
                            const workspace::LocationCheckCapture& target) const;
    Q_INVOKABLE bool setLocationEnabled(const QString& measurementPointId, bool enabled);

    // Events and reports.
    Q_INVOKABLE QVariant clippingEvents(const QString& measurementId, const QString& measurementPointId);
    // Local only; replies through clippingEventsFinished without blocking the UI.
    Q_INVOKABLE QString clippingEventsAsync(const QString& measurementId, const QString& measurementPointId);
    Q_INVOKABLE QString inspectEventAudioAsync(const QString& measurementId, const QString& measurementPointId,
                                               const QString& clipId = {}, int offset = 0, int limit = 50);
    Q_INVOKABLE bool recordOperatorAnnotation(const QString& measurementId, const QString& measurementPointId,
                                              const QString& sampleFrame, const QString& author,
                                              const QString& category, const QString& text);
    Q_INVOKABLE QVariant operatorAnnotations(const QString& measurementId, int offset = 0, int limit = 50);
    Q_INVOKABLE QVariant assessRecording(const QString& measurementId, const QVariantList& points, bool live);
    //! Assesses a local measurement's worker snapshot without handing its timelines through QML.
    Q_INVOKABLE QVariant assessLiveRecording(const QString& measurementId, bool live);
    Q_INVOKABLE QVariant previewProfile(const QVariant& profile, const QVariantMap& point, bool current);
    Q_INVOKABLE QVariant previewProfileAtLocation(const QVariant& profile, const QVariantMap& point,
                                                  const QVariantMap& location, bool current);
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
    Q_INVOKABLE QString inputChannelName(const QVariant& sourceSnapshot) const;

    // Worker commands. A remote host runs them on its own worker.
    Q_INVOKABLE bool startRecording(const QString& measurementId);
    // Field and location checks carry their own frozen request, so they start
    // from the request the workspace just prepared instead of a measurement id.
    Q_INVOKABLE bool startRecordingRequest(const QVariantMap& request);
    Q_INVOKABLE bool stopRecording(const QString& measurementId);
    Q_INVOKABLE void observeRecording(const QString& measurementId, const QString& observerId);
    Q_INVOKABLE void releaseRecording(const QString& measurementId, const QString& observerId);
    Q_INVOKABLE void connectWorker();
    Q_INVOKABLE QVariant recordingFor(const QString& measurementId) const;
    Q_INVOKABLE qint64 recordingAgeMs(const QString& measurementId) const;
    Q_INVOKABLE bool sourceMayBeRecording(const QString& sourceId) const;
    // Clears an unconfirmed remote recording command after the operator reviewed
    // the host status. Only a remote host tracks command state.
    Q_INVOKABLE bool acknowledgeUnknownRecordingCommand(const QString& measurementId);

    // Deletion stays local: the server refuses it, and so does this proxy.
    Q_INVOKABLE bool deleteJob(const QString& jobId);
    Q_INVOKABLE bool deleteMeasurement(const QString& measurementId);

signals:
    void localWorkspaceChanged();
    void localWorkerChanged();
    void remoteHostChanged();
    void lastRequestIdChanged();
    void readyChanged();
    void lastErrorChanged();
    void jobsChanged();
    void measurementsChanged();
    void profilesChanged();
    void reportLayoutsChanged();
    void metricCatalogChanged();
    void inputSourcesChanged();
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
                                   const QString& measurementPointId, const QVariantMap& result);

private:
    void connectWorkspace();
    void connectWorkerSignals();
    void connectRemoteHost();
    void emitAllChanged();
    void syncMeasurements();
    void clearLocalObservations();

    // Which local object a command needs. QML evaluates the localWorkspace and
    // localWorker bindings in any order, so a command must not run before the
    // object it dereferences exists.
    enum class LocalBackend { Workspace, Worker };

    // Runs a command against the active backend. `local` performs the local call
    // and returns its payload; `remoteOperation` names the server operation.
    // `localOnly` commands are refused when a remote host is selected.
    // Returns whether the command was accepted; the request id is lastRequestId.
    bool runCommand(const QString& operation, const QVariantMap& arguments, const std::function<bool()>& local,
                    bool localOnly = false, LocalBackend backend = LocalBackend::Workspace);
    // Same routing, but returns the payload directly for a local backend. A
    // remote payload arrives with the reply, correlated through lastRequestId.
    QVariantMap runPayload(const QString& operation, const QVariantMap& arguments,
                           const std::function<QVariantMap()>& local, bool localOnly = false,
                           LocalBackend backend = LocalBackend::Workspace);

    void setError(const QString& message);
    void emitFinished(const QString& requestId, const QString& operation, const QString& state, const QString& error,
                      const QVariantMap& result);
    void queueFinished(const QString& requestId, const QString& operation, const QString& state, const QString& error,
                       const QVariantMap& result);
    bool hasLocalBackend(LocalBackend backend) const;
    QString nextRequestId();
    QString registerExport(const QString& backendRequestId, const QString& error);

    Workspace* m_workspace = nullptr;
    QPointer<worker::WorkerClient> m_worker;
    QList<workspace::Measurement*> m_measurements;
    mutable QList<workspace::Job> m_cachedJobs;
    mutable bool m_jobsDirty = true;
    mutable QList<workspace::Profile> m_cachedProfiles;
    mutable bool m_profilesDirty = true;
    mutable QList<workspace::ReportLayoutEntry> m_cachedReportLayouts;
    mutable bool m_reportLayoutsDirty = true;
    mutable QList<workspace::MetricCatalogEntry> m_cachedMetricCatalog;
    mutable bool m_metricCatalogDirty = true;
    mutable QList<workspace::InputSourceEntry> m_cachedInputSources;
    mutable bool m_inputSourcesDirty = true;
    mutable workspace::WorkerStatus m_cachedWorkerStatus;
    mutable bool m_workerStatusDirty = true;
    mutable workspace::Recordings m_cachedRecordingSnapshots;
    mutable bool m_recordingSnapshotsDirty = true;
    mutable workspace::RecordingCommands m_cachedRecordingCommands;
    mutable bool m_recordingCommandsDirty = true;
    SourceList* m_timelineSourceList = nullptr;
    std::shared_ptr<source::MeasurementTimelineSource> m_timelineSource;
    remote::Client* m_remoteHost = nullptr;
    QString m_localError;
    QString m_remoteError;
    QHash<QString, QSet<QString>> m_localObservations;
    QHash<QString, QString> m_pendingOperations;
    quint64 m_requestCounter = 0;
    QString m_lastRequestId;
    struct PendingTimeline {
        QString requestId;
        QString measurementId;
        QString measurementPointId;
    };
    QHash<QString, PendingTimeline> m_pendingTimelines;
    // Remote report request id -> proxy request id.
    QHash<QString, QString> m_pendingReports;
};

} // namespace workspace

#endif // WORKSPACE_WORKSPACEPROXY_H
