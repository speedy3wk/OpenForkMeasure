#ifndef WORKSPACE_WORKSPACE_H
#define WORKSPACE_WORKSPACE_H

#include <QObject>
#include <QQmlListProperty>
#include <QJsonArray>
#include <QJsonObject>
#include <QHash>
#include <QSqlDatabase>
#include <QVariantList>
#include <QUrl>
#include <QStringList>
#include <QThreadPool>
#include <QDateTime>
#include <QTimeZone>
#include <functional>
#include <memory>
#include <optional>

#include "report/reportlayout.h"
#include "storage/timeseriesarchive.h"
#include "workspace/workspacevalues.h"

namespace audio
{
class EventAudioPlayer;
}
namespace storage
{
struct EventAudioInventory;
struct EventAudioEvidence;
}

class QDir;
class QFileInfo;

namespace workspace
{

struct ReportExportJob;

// A report bundle, or a bundle of verified event clips only; both use one export pipeline.
enum class ExportKind { Report, EventAudio };

class Workspace : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool ready READ ready NOTIFY readyChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged FINAL)
    Q_PROPERTY(QList<workspace::Job> jobs READ jobEntries NOTIFY jobsChanged)
    Q_PROPERTY(QList<workspace::Profile> profiles READ profileEntries NOTIFY profilesChanged)
    Q_PROPERTY(QList<workspace::ReportLayoutEntry> reportLayouts READ reportLayouts NOTIFY reportLayoutsChanged)
    Q_PROPERTY(QList<workspace::MetricCatalogEntry> metricCatalog READ metricCatalogEntries CONSTANT)
    Q_PROPERTY(QQmlListProperty<workspace::Measurement> measurements READ measurementEntries NOTIFY measurementsChanged)

public:
    explicit Workspace(const QString& databasePath, QObject* parent = nullptr);
    ~Workspace() override;

    bool ready() const;
    QString lastError() const;
    // [{id, name, builtIn}]: the built-in "default" layout first, then the saved custom layouts.
    QList<ReportLayoutEntry> reportLayouts() const;
    // reportLayout() of every layout, in the order of reportLayouts().
    QJsonArray reportLayoutDetails() const;
    const QList<Measurement*>& measurements() const { return m_measurements; }
    const Measurement* measurement(const QString& id) const;
    QQmlListProperty<Measurement> measurementEntries();
    QList<Job> jobEntries() const;
    QList<Profile> profileEntries() const;
    QList<MetricCatalogEntry> metricCatalogEntries() const;

    Q_INVOKABLE bool initialize();
    Q_INVOKABLE bool reload();
    Q_INVOKABLE bool ensureDefaultJob();
    // Chart types a measurement view may offer for a profile id, or for the
    // current job when the id is empty.
    Q_INVOKABLE QStringList availableChartTypes(const QString& profileId) const;
    bool createJob(const QString& name, const QString& profileId, const QJsonArray& assessmentRules = {},
                               const QString& rationale = {});
    Q_INVOKABLE bool renameJob(const QString& jobId, const QString& name);
    // The optional venue and client of a draft job; both are printed in its reports when given.
    Q_INVOKABLE bool updateJobDetails(const QString& jobId, const QString& venue, const QString& client);
    bool updateJobProfile(const QString& jobId, const QString& profileId,
                          const QJsonArray& assessmentRules = {}, const QString& rationale = {});
    bool saveProfile(const QString& name, const QJsonArray& assessmentRules, const QString& rationale,
                                 const QString& profileId = {});
    Q_INVOKABLE bool deleteProfile(const QString& profileId);
    // One report layout: {id, name, builtIn, sha256, layout} with the canonical layout JSON as a map; an
    // empty map and lastError for an unknown id. An empty id selects the built-in layout.
    QJsonObject reportLayout(const QString& layoutId);
    // Creates a custom layout (no id) or updates one (its id); the layout is validated by report::ReportLayout.
    // Returns the id, or an empty string after setting lastError. The built-in layout cannot be saved over.
    QString saveReportLayout(QJsonObject layout);
    // Deletes a custom layout; the built-in layout cannot be deleted. Local only: the remote host refuses it.
    Q_INVOKABLE bool deleteReportLayout(const QString& layoutId);
    bool addPoint(const QString& jobId, const QString& name, const QString& sourceId, const QJsonObject& chain);
    bool updatePoint(const QString& jobId, const QString& jobPointId, const QString& name,
                     const QString& sourceId, const QJsonObject& chain);
    Q_INVOKABLE bool deletePoint(const QString& jobId, const QString& jobPointId);
    bool updateAudienceLocation(const QString& jobId, const QString& jobPointId, const QJsonObject& location);
    Q_INVOKABLE bool archiveDraft(const QString& jobId);
    Q_INVOKABLE bool prepareMeasurement(const QString& jobId, const QString& name, const QString& operatorName);
    Q_INVOKABLE bool renameMeasurement(const QString& measurementId, const QString& displayName);
    using MeasurementDeletionGuard = std::function<bool(const QStringList&, QString&)>;
    void setMeasurementDeletionGuard(const MeasurementDeletionGuard& guard);
    Q_INVOKABLE bool deleteMeasurement(const QString& measurementId);
    Q_INVOKABLE bool deleteJob(const QString& jobId);
    QJsonObject recordingScaleSuggestion(const QString& measurementPointId);
    Q_INVOKABLE bool cancelPreparation(const QString& measurementId, const QString& reason);
    QJsonObject inspectCapturedPreCheck(const QString& measurementPointId, const QString& directory);
    QJsonObject inspectCapturedPostCheck(const QString& measurementPointId, const QString& directory);
    Q_INVOKABLE bool recordCapturedPreCheck(const QString& measurementPointId, const QString& directory,
                                            const QString& expectedDigest, const QJsonObject& documentation);
    Q_INVOKABLE bool recordCapturedPostCheck(const QString& measurementPointId, const QString& directory,
                                             const QString& expectedDigest, const QJsonObject& documentation);
    QJsonObject prepareAcousticCheck(const QString& measurementPointId, const QString& phase, double referenceDb,
                                     double frequencyHz, int durationSeconds);
    QJsonObject prepareSourceAcousticCheck(const QString& sourceId, double referenceDb, double frequencyHz,
                                           int durationSeconds);
    QJsonObject inspectSourceAcousticCheck(const QString& sourceId, const QString& captureId);
    Q_INVOKABLE bool applySourceAcousticGain(const QString& sourceId, const QString& captureId,
                                             const QString& expectedDigest, bool confirmed);
    // Sets the source gain. Without `restoreCalibration` the new gain is recorded as an alignment
    // (see Measurement::recordCalibration); with it, that earlier calibration record is restored.
    using AcousticGainAdjuster =
        std::function<bool(const QString&, const QJsonObject&, double,
                           const std::optional<QJsonObject>& restoreCalibration, QJsonObject&, QString&)>;
    void setAcousticGainAdjuster(const AcousticGainAdjuster& adjuster);
    QJsonObject applyCapturedGain(const QString& measurementPointId, const QString& checkId, bool confirmed);
    using LocationAdjuster =
        std::function<bool(const QString&, const QJsonObject&, const QJsonObject&, QJsonObject&, QString&)>;
    void setLocationAdjuster(const LocationAdjuster& adjuster);
    QJsonObject prepareLocationCheck(const QString& measurementPointId, const QString& position,
                                     const QString& locationName, int durationSeconds,
                                     const QJsonObject& signalSettings, const QString& baselineId = {});
    QJsonObject inspectLocationCheck(const QString& measurementPointId, const QString& captureId);
    QJsonObject applyCapturedLocation(const QString& measurementPointId, const QString& baselineId,
                                      const QString& targetId, bool confirmed);
    QJsonObject setLocationEnabled(const QString& measurementPointId, bool enabled);
    QJsonObject inspectGuidedCheck(const QString& measurementPointId, const QString& directory, bool post);
    Q_INVOKABLE bool recordGuidedCheck(const QString& measurementPointId, const QString& directory,
                                       const QString& expectedDigest, bool post);
    // Records a source calibration that needed no gain change as the source's last calibration.
    Q_INVOKABLE bool confirmSourceCalibration(const QString& sourceId, const QString& captureId,
                                              const QString& expectedDigest);
    // Exports the prepared (`recorded` false) or recorded report without blocking the UI thread and
    // answers through reportExportFinished. Non-empty `clips` add verified event audio (recorded only).
    // `layoutId` selects the report layout; empty means the built-in "default" layout.
    // Returns an empty request ID after setting lastError when the export cannot start.
    QString exportReportAsync(const QString& measurementId, const QUrl& directory, const QString& language,
                              bool recorded, const QList<EventClipSelection>& clips = {}, const QString& layoutId = {});
    // Exports only the selected verified event clips of a recorded measurement (no report), through the
    // same pipeline and the same reportExportFinished reply. `clips` hold 1-4096 measurementPointId/clipId
    // entries.
    QString exportEventAudioAsync(const QString& measurementId, const QUrl& directory,
                                  const QList<EventClipSelection>& clips);
    // The clips of a recorded measurement that an export can select: {clips: [{measurementPointId, clipId}],
    // count, error}. More than 4096 clips yield an empty list and an error.
    ExportableEventClips exportableEventClips(const QString& measurementId);
    // True while an export started by exportReportAsync or exportEventAudioAsync has not answered yet; a
    // second export is refused meanwhile.
    bool reportExportRunning() const;
    // Test seam: `hook` runs on the staging thread before an asynchronous export stages its files.
    void setExportStagingHook(std::function<void()> hook);
    // Blocking variants of the same pipeline (the staging phase runs inline); an empty map means failure.
    ReportExportResult exportMeasurementReport(const QString& measurementId, const QUrl& directory, const QString& language,
                                        const QString& layoutId = {});
    ReportExportResult exportRecordedReport(const QString& measurementId, const QUrl& directory, const QString& language,
                                     const QString& layoutId = {});
    using RecordingSourceResolver = std::function<bool(const QString&, const QJsonObject&, QJsonObject&, QString&)>;
    void setRecordingSourceResolver(const RecordingSourceResolver& resolver);
    // Switches an input source on before a recording uses it; false with a message if it cannot run.
    using SourceActivator = std::function<bool(const QString&, QString&)>;
    void setSourceActivator(const SourceActivator& activator);
    void setCalibrationSourceResolver(const RecordingSourceResolver& resolver);
    using RecordingPositionReader = std::function<bool(const QString&, const QString&, quint64&, quint32&, QString&)>;
    void setRecordingPositionReader(const RecordingPositionReader& reader);
    using SourceSnapshotReader = std::function<bool(const QString&, QJsonObject&, QString&)>;
    void setSourceSnapshotReader(const SourceSnapshotReader& reader);
    using SourceActivityGuard = std::function<bool(const QString&, QString&)>;
    void setSourceActivityGuard(const SourceActivityGuard& guard);
    using TestSignalReader = std::function<QJsonObject()>;
    void setTestSignalReader(const TestSignalReader& reader);
    QJsonObject testSignalSettings() const;
    using InputChannelNamer = std::function<QString(const QString& deviceName, int channel)>;
    void setInputChannelNamer(const InputChannelNamer& namer);
    // {"chain": live calibration chain, "lastCalibration": record} of an input source; empty if unavailable.
    using CalibrationStateReader = std::function<QJsonObject(const QString& sourceId)>;
    void setCalibrationStateReader(const CalibrationStateReader& reader);
    // Stores the current chain of a source as calibrated by the given capture.
    using CalibrationRecorder = std::function<bool(const QString& sourceId, const QString& captureId, QString&)>;
    void setCalibrationRecorder(const CalibrationRecorder& recorder);
    // Unrecorded preparations follow their sources; their calibration status follows the live chain.
    void refreshCalibrationStates();
    // Pa/full scale of a prepared chain: its captured calibration, else its source gain; 0 if unavailable.
    static double preparedPressureScale(const QJsonObject& chain);
    static QString formatInputChannelName(const SourceSnapshot& sourceSnapshot, const InputChannelNamer& namer = {});
    // Human channel label of a source snapshot, e.g. "Mic 1 · USB Interface".
    QString inputChannelName(const SourceSnapshot& sourceSnapshot) const;
    // Freezes each point's pressure factor from its prepared source gain or captured calibration.
    QJsonObject prepareRecording(const QString& measurementId, bool confirmedUnvalidated,
                                 bool eventAudioEnabled = false, qint64 eventAudioBudgetBytes = 1073741824LL);
    QJsonObject recordingRequest(const QString& measurementId);
    bool validateRecordingRequest(const QString& measurementId, QJsonObject& request);
    Q_INVOKABLE bool importRecordedMeasurement(const QString& measurementId, const QString& directory);
    //! Verifies the archive of a stopped recording off the workspace thread; the result arrives through
    //! recordingImportFinished. False when the import cannot start, with lastError set.
    Q_INVOKABLE bool importRecordedMeasurementAsync(const QString& measurementId, const QString& directory);
    Q_PROPERTY(QStringList recordingImports READ recordingImports NOTIFY recordingImportsChanged FINAL)
    QStringList recordingImports() const { return m_recordingImports; }
    //! What a recording import reads from workspace state; the archive read needs nothing else.
    struct RecordingImport {
        QString measurementId;
        QString root;
        QJsonObject request;
        QByteArray manifestBytes;
        QJsonObject manifest;
        QDateTime started;
        QDateTime ended;
        QTimeZone zone;
        bool timeZoneCaptured = false;
    };
    bool prepareRecordingImport(const QString& measurementId, const QString& directory, RecordingImport& input);
    //! Touches no workspace state; safe on any thread.
    static bool collectRecordingEvidence(const RecordingImport& input, QJsonObject& evidence, QString& failure);
    bool commitRecordingImport(const RecordingImport& input, const QJsonObject& evidence);
    QJsonObject recordingTimeline(const QString& measurementId, const QString& measurementPointId, double fromSeconds,
                                  double toSeconds, int maxBuckets);
    //! Everything an archive read needs, resolved from workspace state so the read itself can run on a worker thread.
    struct TimelineRead {
        QString directory;
        QByteArray digest;
        QTimeZone zone;
        bool zoneCaptured = false;
        double fromSeconds = 0;
        double toSeconds = 0;
        int maxBuckets = 0;
        QString error;
    };
    TimelineRead prepareRecordingTimeline(const QString& measurementId, const QString& measurementPointId,
                                          double fromSeconds, double toSeconds, int maxBuckets);
    //! Touches no workspace state; safe on any thread.
    static QJsonObject readRecordingTimeline(const TimelineRead& read);
    //! Back on the workspace thread: turns a read failure into the workspace error.
    QJsonObject completeRecordingTimeline(const QJsonObject& result);
    Q_INVOKABLE void clearError();
    QJsonObject clippingEvents(const QString& measurementId, const QString& measurementPointId);
    // Off-thread clipping scan for live polling; replies through
    // clippingEventsFinished. Live measurements reuse an incremental cursor, so a
    // repeated poll reads only chunks committed since the previous reply.
    Q_INVOKABLE QString clippingEventsAsync(const QString& measurementId, const QString& measurementPointId);
    Q_INVOKABLE QString inspectEventAudioAsync(const QString& measurementId, const QString& measurementPointId,
                                               const QString& clipId = {}, int offset = 0, int limit = 50);
    Q_INVOKABLE bool recordOperatorAnnotation(const QString& measurementId, const QString& measurementPointId,
                                              const QString& sampleFrame, const QString& author,
                                              const QString& category, const QString& text);
    QJsonObject operatorAnnotations(const QString& measurementId, int offset = 0, int limit = 50);
    RecordingAssessment assessRecording(const QString& measurementId, const QList<RecordingPoint>& points, bool live);
    QJsonObject previewProfile(const Profile& profile, const QJsonObject& point, bool current);

signals:
    void readyChanged();
    void lastErrorChanged();
    void jobsChanged();
    void measurementsChanged();
    void profilesChanged();
    void reportLayoutsChanged();
    void eventAudioInspectionFinished(const QString& requestId, const QJsonObject& result);
    void clippingEventsFinished(const QString& requestId, const QJsonObject& result);
    void recordingImportsChanged();
    void recordingImportFinished(const QString& measurementId, bool ok, const QString& error);
    // One reply per exportReportAsync or exportEventAudioAsync: `kind` ("report" or "event-audio"),
    // `directory` and `clipCount`; a report adds reportId, pdf, snapshot, snapshotSha256, pages and
    // eventAudioIncluded. A failure carries a non-empty error.
    void reportExportFinished(const QString& requestId, const workspace::ReportExportResult& result);
    void operatorAnnotationsChanged(const QString& measurementId);

private:
    friend class audio::EventAudioPlayer;
    static QJsonObject locationSnapshot(QJsonObject location, const QString& pointName);
    // Takes over the current source settings; a changed gain drops the retained acoustic calibration.
    static void followSource(QJsonObject& chain, const QJsonObject& source, const QString& pointName);
    QJsonObject updateLocationCorrection(const QString& measurementPointId, const QJsonObject& location,
                                         const QJsonObject& expectedSource);
    bool selectProfile(const QString& profileId, const QJsonArray& rules, const QString& rationale,
                       Profile& profile);
    bool fail(const QString& message);
    bool resetSchema();
    bool transact(const std::function<bool()>& write);
    bool appendEvent(const QString& jobId, const QString& kind, const QJsonObject& payload);
    bool requireDraft(const QString& jobId);
    bool validateMeasurementInputRate(const QJsonValue& sampleRate);
    bool insertPreparation(const QString& jobId, const QString& name, const QString& operatorName, const QString& id);
    bool loadMeasurements(QList<MeasurementData>& measurements, const QString& measurementId = {});
    bool readExportSource(const QString& measurementId, bool recorded, MeasurementData& measurement, QString& jobName);
    bool measurementReportBase(const QString& measurementId, const QString& language, bool recorded,
                               QJsonObject& snapshot, MeasurementData& measurement);
    QString startExport(const std::shared_ptr<ReportExportJob>& job);
    ReportExportResult exportReportBlocking(const QString& measurementId, const QUrl& directory, const QString& language,
                                     bool recorded, const QString& layoutId);
    std::shared_ptr<ReportExportJob> prepareReportExport(ExportKind kind, const QString& measurementId,
                                                         const QUrl& directory, const QString& language, bool recorded,
                                                         const QList<EventClipSelection>& clips,
                                                         const QString& layoutId = {});
    bool resolveReportLayout(const QString& layoutId, report::ReportLayout& layout);
    bool loadSavedReportLayouts(QVector<report::ReportLayout>& layouts);
    bool prepareExportSource(ReportExportJob& job);
    bool appendExportableClips(const QString& measurementId, const RecordingPoint& point, QList<EventClipSelection>& clips);
    bool journalExport(const ReportExportJob& job);
    bool prepareReportEventAudio(const QString& measurementId, const QList<EventClipSelection>& clips, ReportExportJob& job);
    ReportExportResult publishReport(ReportExportJob& job, const QString& stagingError);
    bool reportSourceUnchanged(const ReportExportJob& job);
    bool eventAudioInventory(const QString& measurementId, const QString& measurementPointId,
                             storage::EventAudioInventory& inventory, QString& state);
    bool recordingPointPosition(const MeasurementData& measurement, const QString& measurementPointId, quint64& lastFrame,
                                quint32& sampleRate);
    QJsonObject inspectCapturedCheck(const QString& measurementPointId, const QString& directory, bool post);
    QJsonObject inspectAcousticArchive(const QString& directory, const QString& measurementId,
                                       const QString& measurementPointId, const QString& sourceId,
                                       const QJsonObject& source, bool post, double requiredScale = 0,
                                       const QJsonObject& profile = {}, const QJsonObject& location = {});
    QJsonObject inspectGuidedCapture(const QString& measurementPointId, const QString& directory, bool post,
                                     QJsonObject& documentation);
    QJsonObject inspectSourceCalibration(const QString& measurementPointId, const QString& captureId,
                                         QJsonObject& documentation);
    bool describeCalibrationState(MeasurementData& measurement) const;
    bool syncPreparedSources(const QString& measurementId = {}, bool outdateChangedChecks = false);
    bool movePreparationsToSource(const QString& jobId, const QString& jobPointId, const QString& sourceId,
                                  const QJsonObject& pointChain);
    bool adoptSourceCalibrations(const QString& measurementId);
    enum class CheckOrigin { Declared, Guided, SourceCalibration };
    // For a guided check `capture` is the archive directory, for a source calibration its capture id.
    bool recordCapturedCheck(const QString& measurementPointId, const QString& capture, const QString& expectedDigest,
                             const QJsonObject& documentation, bool post, CheckOrigin origin = CheckOrigin::Declared);
    bool resolveClippingDirectory(const QString& measurementId, const QString& measurementPointId, QString& state,
                                  QString& directory);
    bool readRecordingRequest(const QString& measurementId, QJsonObject& request);
    bool readMeasurementEvent(const QString& measurementId, const QString& kind, QJsonObject& payload);
    bool requireUnrecordedPreparation(const QString& measurementId);
    bool deleteMeasurements(const QList<MeasurementData>& measurements, const QString& deletedJobId = {});
    struct DeletionPlan;
    struct StagedDeletion;
    bool collectCaptureRequests(const MeasurementData& measurement, const DeletionPlan& plan, QStringList& operations,
                                QStringList& roots);
    bool collectDeletionTargets(const QList<MeasurementData>& measurements, DeletionPlan& plan);
    bool verifyFrozenEventAudio(const MeasurementData& measurement, const QString& measurementPointId,
                                const QVector<storage::EventAudioEvidence>& eventAudio);
    bool collectPointArchiveFiles(const QDir& pointDirectory, QStringList& files);
    bool inspectDeletionPoint(const MeasurementData& measurement, const MeasurementPoint& preparedPoint, const QFileInfo& root,
                              bool managed, DeletionPlan& plan);
    bool inspectDeletionManifest(const QDir& directory, const QString& measurementId, DeletionPlan& plan);
    bool inspectDeletionRoots(DeletionPlan& plan);
    void restoreStagedDeletion(const StagedDeletion& staged);
    bool stageDeletion(const DeletionPlan& plan, StagedDeletion& staged);
    bool verifyJobMeasurements(const QString& jobId, QStringList expected);
    bool deleteJobRows(const QString& jobId, qsizetype measurementCount);
    bool deleteMeasurementRows(const QList<MeasurementData>& measurements, const QString& deletedJobId, DeletionPlan& plan);
    struct LocationCapture;
    bool readLocationRequest(const QString& measurementPointId, const QString& captureId, LocationCapture& capture);
    bool readLocationManifest(const QString& measurementPointId, const QString& captureId, LocationCapture& capture);
    bool verifyLocationArchive(const QString& measurementPointId, storage::TimeSeriesArchive& archive,
                               LocationCapture& capture);
    bool verifyLocationStationarity(const storage::TimeSeriesArchive& archive);
    bool verifyLocationStability(const QString& measurementPointId, const storage::TimeSeriesArchive& archive,
                                 const LocationCapture& capture, double& variationA, double& variationC);
    void replaceMeasurements(QList<MeasurementData> measurements);

    QString m_databasePath;
    QSqlDatabase m_database;
    bool m_schemaAccepted = false;
    bool m_ready = false;
    QString m_lastError;
    QList<Job> m_jobs;
    QList<Measurement*> m_measurements;
    QList<Profile> m_savedProfiles;
    QVector<report::ReportLayout> m_savedReportLayouts;
    mutable QList<ReportLayoutEntry> m_cachedReportLayoutEntries;
    mutable bool m_reportLayoutEntriesDirty = true;
    mutable QList<MetricCatalogEntry> m_cachedMetricCatalogEntries;
    RecordingSourceResolver m_recordingSourceResolver;
    SourceActivator m_sourceActivator;
    bool activatePreparedSources(const QString& measurementId);
    RecordingSourceResolver m_calibrationSourceResolver;
    QHash<QString, QJsonObject> m_sourceAcousticRequests;
    RecordingPositionReader m_recordingPositionReader;
    SourceSnapshotReader m_sourceSnapshotReader;
    SourceActivityGuard m_sourceActivityGuard;
    TestSignalReader m_testSignalReader;
    InputChannelNamer m_inputChannelNamer;
    CalibrationStateReader m_calibrationStateReader;
    CalibrationRecorder m_calibrationRecorder;
    AcousticGainAdjuster m_acousticGainAdjuster;
    LocationAdjuster m_locationAdjuster;
    MeasurementDeletionGuard m_measurementDeletionGuard;
    int m_eventAudioInspections = 0;
    int m_reportExports = 0;
    // The staging phase of every export runs here: one low-priority thread, so rendering and hashing never
    // compete with capture and recording for the processor.
    QThreadPool m_exportPool;
    std::function<void()> m_exportStagingHook;
    int m_clippingScansRunning = 0;
    QStringList m_recordingImports;
    QHash<QString, storage::TimeSeriesArchive::ClippingScan> m_clippingScans;
};

} // namespace workspace

#endif
