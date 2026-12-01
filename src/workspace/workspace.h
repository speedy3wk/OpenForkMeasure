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

namespace audio { class EventAudioPlayer; }
namespace storage { struct EventAudioInventory; struct EventAudioEvidence; }

class QDir;
class QFileInfo;

namespace workspace {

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
    Q_PROPERTY(QList<workspace::ReportLayoutEntry> reportLayouts READ reportLayoutEntries
               NOTIFY reportLayoutsChanged)
    Q_PROPERTY(QList<workspace::MetricCatalogEntry> metricCatalog READ metricCatalogEntries CONSTANT)
    Q_PROPERTY(QQmlListProperty<workspace::Measurement> measurements READ measurementEntries
               NOTIFY measurementsChanged)

public:
    explicit Workspace(const QString &databasePath, QObject *parent = nullptr);
    ~Workspace() override;

    bool ready() const;
    QString lastError() const;
    QVariantList jobs() const;
    QVariantList profiles() const;
    // [{id, name, builtIn}]: the built-in "default" layout first, then the saved custom layouts.
    QVariantList reportLayouts() const;
    // reportLayout() of every layout, in the order of reportLayouts().
    QVariantList reportLayoutDetails() const;
    QVariantList metricCatalog() const;
    QVariantList measurements() const;
    QQmlListProperty<Measurement> measurementEntries();
    QList<Job> jobEntries() const;
    QList<Profile> profileEntries() const;
    QList<ReportLayoutEntry> reportLayoutEntries() const;
    QList<MetricCatalogEntry> metricCatalogEntries() const;

    Q_INVOKABLE bool initialize();
    Q_INVOKABLE bool reload();
    Q_INVOKABLE bool ensureDefaultJob();
    // Chart types a measurement view may offer for a profile id, or for the
    // current job when the id is empty.
    Q_INVOKABLE QStringList availableChartTypes(const QString &profileId) const;
    Q_INVOKABLE bool createJob(const QString &name, const QString &profileId,
                               const QVariantList &assessmentRules = {}, const QString &rationale = {});
    Q_INVOKABLE bool renameJob(const QString &jobId, const QString &name);
    // The optional venue and client of a draft job; both are printed in its reports when given.
    Q_INVOKABLE bool updateJobDetails(const QString &jobId, const QString &venue, const QString &client);
    Q_INVOKABLE bool updateJobProfile(const QString &jobId, const QString &profileId,
                                     const QVariantList &assessmentRules = {}, const QString &rationale = {});
    Q_INVOKABLE bool saveProfile(const QString &name, const QVariantList &assessmentRules,
                                const QString &rationale, const QString &profileId = {});
    Q_INVOKABLE bool deleteProfile(const QString &profileId);
    // One report layout: {id, name, builtIn, sha256, layout} with the canonical layout JSON as a map; an
    // empty map and lastError for an unknown id. An empty id selects the built-in layout.
    Q_INVOKABLE QVariantMap reportLayout(const QString &layoutId);
    // Creates a custom layout (no id) or updates one (its id); the layout is validated by report::ReportLayout.
    // Returns the id, or an empty string after setting lastError. The built-in layout cannot be saved over.
    Q_INVOKABLE QString saveReportLayout(const QVariantMap &layout);
    // Deletes a custom layout; the built-in layout cannot be deleted. Local only: the remote host refuses it.
    Q_INVOKABLE bool deleteReportLayout(const QString &layoutId);
    Q_INVOKABLE bool addPoint(const QString &jobId, const QString &name,
                              const QString &sourceId, const QVariantMap &chain);
    Q_INVOKABLE bool updatePoint(const QString &jobId, const QString &jobPointId, const QString &name,
                                 const QString &sourceId, const QVariantMap &chain);
    Q_INVOKABLE bool deletePoint(const QString &jobId, const QString &jobPointId);
    Q_INVOKABLE bool updateAudienceLocation(const QString &jobId, const QString &jobPointId,
                                            const QVariantMap &location);
    Q_INVOKABLE bool archiveDraft(const QString &jobId);
    Q_INVOKABLE bool prepareMeasurement(const QString &jobId, const QString &name,
                                    const QString &operatorName);
    Q_INVOKABLE bool renameMeasurement(const QString &measurementId, const QString &displayName);
    using MeasurementDeletionGuard = std::function<bool(const QStringList &, QString &)>;
    void setMeasurementDeletionGuard(const MeasurementDeletionGuard &guard);
    Q_INVOKABLE bool deleteMeasurement(const QString &measurementId);
    Q_INVOKABLE bool deleteJob(const QString &jobId);
    Q_INVOKABLE QVariantMap recordingScaleSuggestion(const QString &measurementPointId);
    Q_INVOKABLE bool cancelPreparation(const QString &measurementId, const QString &reason);
    Q_INVOKABLE QVariantMap inspectCapturedPreCheck(const QString &measurementPointId, const QString &directory);
    Q_INVOKABLE QVariantMap inspectCapturedPostCheck(const QString &measurementPointId, const QString &directory);
    Q_INVOKABLE bool recordCapturedPreCheck(const QString &measurementPointId, const QString &directory,
                                           const QString &expectedDigest, const QVariantMap &documentation);
    Q_INVOKABLE bool recordCapturedPostCheck(const QString &measurementPointId, const QString &directory,
                                            const QString &expectedDigest, const QVariantMap &documentation);
    Q_INVOKABLE QVariantMap prepareAcousticCheck(const QString &measurementPointId, const QString &phase,
                                                double referenceDb, double frequencyHz, int durationSeconds);
    Q_INVOKABLE QVariantMap prepareSourceAcousticCheck(const QString &sourceId, double referenceDb,
                                                      double frequencyHz, int durationSeconds);
    Q_INVOKABLE QVariantMap inspectSourceAcousticCheck(const QString &sourceId, const QString &captureId);
    Q_INVOKABLE bool applySourceAcousticGain(const QString &sourceId, const QString &captureId,
                                             const QString &expectedDigest, bool confirmed);
    // Sets the source gain. Without `restoreCalibration` the new gain is recorded as an alignment
    // (see Measurement::recordCalibration); with it, that earlier calibration record is restored.
    using AcousticGainAdjuster = std::function<bool(const QString &, const QJsonObject &, double,
                                                    const std::optional<QJsonObject> &restoreCalibration,
                                                    QJsonObject &, QString &)>;
    void setAcousticGainAdjuster(const AcousticGainAdjuster &adjuster);
    Q_INVOKABLE QVariantMap applyCapturedGain(const QString &measurementPointId, const QString &checkId,
                                             bool confirmed);
    using LocationAdjuster = std::function<bool(const QString &, const QJsonObject &, const QJsonObject &,
                                                QJsonObject &, QString &)>;
    void setLocationAdjuster(const LocationAdjuster &adjuster);
    Q_INVOKABLE QVariantMap prepareLocationCheck(const QString &measurementPointId, const QString &position,
                                                 const QString &locationName, int durationSeconds,
                                                 const QVariantMap &signalSettings, const QString &baselineId = {});
    Q_INVOKABLE QVariantMap inspectLocationCheck(const QString &measurementPointId, const QString &captureId);
    Q_INVOKABLE QVariantMap applyCapturedLocation(const QString &measurementPointId, const QString &baselineId,
                                                 const QString &targetId, bool confirmed);
    Q_INVOKABLE QVariantMap setLocationEnabled(const QString &measurementPointId, bool enabled);
    Q_INVOKABLE QVariantMap inspectGuidedCheck(const QString &measurementPointId, const QString &directory, bool post);
    Q_INVOKABLE bool recordGuidedCheck(const QString &measurementPointId, const QString &directory,
                                      const QString &expectedDigest, bool post);
    // Records a source calibration that needed no gain change as the source's last calibration.
    Q_INVOKABLE bool confirmSourceCalibration(const QString &sourceId, const QString &captureId,
                                              const QString &expectedDigest);
    // Exports the prepared (`recorded` false) or recorded report without blocking the UI thread and
    // answers through reportExportFinished. Non-empty `clips` add verified event audio (recorded only).
    // `layoutId` selects the report layout; empty means the built-in "default" layout.
    // Returns an empty request ID after setting lastError when the export cannot start.
    Q_INVOKABLE QString exportReportAsync(const QString &measurementId, const QUrl &directory,
                                          const QString &language, bool recorded, const QVariantList &clips = {},
                                          const QString &layoutId = {});
    // Exports only the selected verified event clips of a recorded measurement (no report), through the
    // same pipeline and the same reportExportFinished reply. `clips` hold 1-4096 measurementPointId/clipId
    // entries.
    Q_INVOKABLE QString exportEventAudioAsync(const QString &measurementId, const QUrl &directory,
                                              const QVariantList &clips);
    // The clips of a recorded measurement that an export can select: {clips: [{measurementPointId, clipId}],
    // count, error}. More than 4096 clips yield an empty list and an error.
    Q_INVOKABLE QVariantMap exportableEventClips(const QString &measurementId);
    // True while an export started by exportReportAsync or exportEventAudioAsync has not answered yet; a
    // second export is refused meanwhile.
    bool reportExportRunning() const;
    // Test seam: `hook` runs on the staging thread before an asynchronous export stages its files.
    void setExportStagingHook(std::function<void()> hook);
    // Blocking variants of the same pipeline (the staging phase runs inline); an empty map means failure.
    QVariantMap exportMeasurementReport(const QString &measurementId, const QUrl &directory,
                                        const QString &language, const QString &layoutId = {});
    QVariantMap exportRecordedReport(const QString &measurementId, const QUrl &directory, const QString &language,
                                     const QString &layoutId = {});
    using RecordingSourceResolver = std::function<bool(const QString &, const QJsonObject &,
                                                        QJsonObject &, QString &)>;
    void setRecordingSourceResolver(const RecordingSourceResolver &resolver);
    // Switches an input source on before a recording uses it; false with a message if it cannot run.
    using SourceActivator = std::function<bool(const QString &, QString &)>;
    void setSourceActivator(const SourceActivator &activator);
    void setCalibrationSourceResolver(const RecordingSourceResolver &resolver);
    using RecordingPositionReader = std::function<bool(const QString &, const QString &, quint64 &,
                                                        quint32 &, QString &)>;
    void setRecordingPositionReader(const RecordingPositionReader &reader);
    using SourceSnapshotReader = std::function<bool(const QString &, QJsonObject &, QString &)>;
    void setSourceSnapshotReader(const SourceSnapshotReader &reader);
    using SourceActivityGuard = std::function<bool(const QString &, QString &)>;
    void setSourceActivityGuard(const SourceActivityGuard &guard);
    using TestSignalReader = std::function<QVariantMap()>;
    void setTestSignalReader(const TestSignalReader &reader);
    QVariantMap testSignalSettings() const;
    using InputChannelNamer = std::function<QString(const QString &deviceName, int channel)>;
    void setInputChannelNamer(const InputChannelNamer &namer);
    // {"chain": live calibration chain, "lastCalibration": record} of an input source; empty if unavailable.
    using CalibrationStateReader = std::function<QJsonObject(const QString &sourceId)>;
    void setCalibrationStateReader(const CalibrationStateReader &reader);
    // Stores the current chain of a source as calibrated by the given capture.
    using CalibrationRecorder = std::function<bool(const QString &sourceId, const QString &captureId, QString &)>;
    void setCalibrationRecorder(const CalibrationRecorder &recorder);
    // Unrecorded preparations follow their sources; their calibration status follows the live chain.
    void refreshCalibrationStates();
    // Pa/full scale of a prepared chain: its captured calibration, else its source gain; 0 if unavailable.
    static double preparedPressureScale(const QJsonObject &chain);
    static QString formatInputChannelName(const QVariantMap &sourceSnapshot,
                                          const InputChannelNamer &namer = {});
    // Human channel label of a source snapshot, e.g. "Mic 1 · USB Interface".
    Q_INVOKABLE QString inputChannelName(const QVariantMap &sourceSnapshot) const;
    // Freezes each point's pressure factor from its prepared source gain or captured calibration.
    Q_INVOKABLE QVariantMap prepareRecording(const QString &measurementId, bool confirmedUnvalidated,
                                             bool eventAudioEnabled = false, qint64 eventAudioBudgetBytes = 1073741824LL);
    Q_INVOKABLE QVariantMap recordingRequest(const QString &measurementId);
    bool validateRecordingRequest(const QString &measurementId, QVariantMap &request);
    Q_INVOKABLE bool importRecordedMeasurement(const QString &measurementId, const QString &directory);
    //! Verifies the archive of a stopped recording off the workspace thread; the result arrives through
    //! recordingImportFinished. False when the import cannot start, with lastError set.
    Q_INVOKABLE bool importRecordedMeasurementAsync(const QString &measurementId, const QString &directory);
    Q_PROPERTY(QStringList recordingImports READ recordingImports NOTIFY recordingImportsChanged FINAL)
    QStringList recordingImports() const { return m_recordingImports; }
    //! What a recording import reads from workspace state; the archive read needs nothing else.
    struct RecordingImport
    {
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
    bool prepareRecordingImport(const QString &measurementId, const QString &directory, RecordingImport &input);
    //! Touches no workspace state; safe on any thread.
    static bool collectRecordingEvidence(const RecordingImport &input, QJsonObject &evidence, QString &failure);
    bool commitRecordingImport(const RecordingImport &input, const QJsonObject &evidence);
    Q_INVOKABLE QVariantMap recordingTimeline(const QString &measurementId, const QString &measurementPointId,
                                               double fromSeconds, double toSeconds, int maxBuckets);
    //! Everything an archive read needs, resolved from workspace state so the read itself can run on a worker thread.
    struct TimelineRead
    {
        QString directory;
        QByteArray digest;
        QTimeZone zone;
        bool zoneCaptured = false;
        double fromSeconds = 0;
        double toSeconds = 0;
        int maxBuckets = 0;
        QString error;
    };
    TimelineRead prepareRecordingTimeline(const QString &measurementId, const QString &measurementPointId,
                                          double fromSeconds, double toSeconds, int maxBuckets);
    //! Touches no workspace state; safe on any thread.
    static QVariantMap readRecordingTimeline(const TimelineRead &read);
    //! Back on the workspace thread: turns a read failure into the workspace error.
    QVariantMap completeRecordingTimeline(const QVariantMap &result);
    Q_INVOKABLE void clearError();
    Q_INVOKABLE QVariantMap clippingEvents(const QString &measurementId, const QString &measurementPointId);
    // Off-thread clipping scan for live polling; replies through
    // clippingEventsFinished. Live measurements reuse an incremental cursor, so a
    // repeated poll reads only chunks committed since the previous reply.
    Q_INVOKABLE QString clippingEventsAsync(const QString &measurementId, const QString &measurementPointId);
    Q_INVOKABLE QString inspectEventAudioAsync(const QString &measurementId, const QString &measurementPointId,
                                               const QString &clipId = {}, int offset = 0, int limit = 50);
    Q_INVOKABLE bool recordOperatorAnnotation(const QString &measurementId, const QString &measurementPointId,
                                               const QString &sampleFrame, const QString &author,
                                               const QString &category, const QString &text);
    Q_INVOKABLE QVariantMap operatorAnnotations(const QString &measurementId, int offset = 0, int limit = 50);
    Q_INVOKABLE QVariantMap assessRecording(const QString &measurementId, const QVariantList &points, bool live);
    Q_INVOKABLE QVariantMap previewProfile(const QVariantMap &profile, const QVariantMap &point, bool current);

signals:
    void readyChanged();
    void lastErrorChanged();
    void jobsChanged();
    void measurementsChanged();
    void profilesChanged();
    void reportLayoutsChanged();
    void eventAudioInspectionFinished(const QString &requestId, const QVariantMap &result);
    void clippingEventsFinished(const QString &requestId, const QVariantMap &result);
    void recordingImportsChanged();
    void recordingImportFinished(const QString &measurementId, bool ok, const QString &error);
    // One reply per exportReportAsync or exportEventAudioAsync: `kind` ("report" or "event-audio"),
    // `directory` and `clipCount`; a report adds reportId, pdf, snapshot, snapshotSha256, pages and
    // eventAudioIncluded. A failure carries a non-empty error.
    void reportExportFinished(const QString &requestId, const QVariantMap &result);
    void operatorAnnotationsChanged(const QString &measurementId);

private:
    friend class audio::EventAudioPlayer;
    static QJsonObject locationSnapshot(QJsonObject location, const QString &pointName);
    // Takes over the current source settings; a changed gain drops the retained acoustic calibration.
    static void followSource(QJsonObject &chain, const QJsonObject &source, const QString &pointName);
    QVariantMap updateLocationCorrection(const QString &measurementPointId, const QJsonObject &location,
                                           const QJsonObject &expectedSource);
    bool selectProfile(const QString &profileId, const QVariantList &rules,
                       const QString &rationale, QVariantMap &profile);
    bool fail(const QString &message);
    bool resetSchema();
    bool transact(const std::function<bool()> &write);
    bool appendEvent(const QString &jobId, const QString &kind, const QJsonObject &payload);
    bool requireDraft(const QString &jobId);
    bool validateMeasurementInputRate(const QJsonValue &sampleRate);
    bool insertPreparation(const QString &jobId, const QString &name, const QString &operatorName,
                           const QString &id);
    bool loadMeasurements(QVariantList &measurements, const QString &measurementId = {});
    bool readExportSource(const QString &measurementId, bool recorded, QVariantMap &measurement, QString &jobName);
    bool measurementReportBase(const QString &measurementId, const QString &language, bool recorded,
                               QJsonObject &snapshot, QVariantMap &measurement);
    QString startExport(const std::shared_ptr<ReportExportJob> &job);
    QVariantMap exportReportBlocking(const QString &measurementId, const QUrl &directory,
                                     const QString &language, bool recorded, const QString &layoutId);
    std::shared_ptr<ReportExportJob> prepareReportExport(ExportKind kind, const QString &measurementId,
                                                         const QUrl &directory, const QString &language,
                                                         bool recorded, const QVariantList &clips,
                                                         const QString &layoutId = {});
    bool resolveReportLayout(const QString &layoutId, report::ReportLayout &layout);
    bool loadSavedReportLayouts(QVector<report::ReportLayout> &layouts);
    bool prepareExportSource(ReportExportJob &job);
    bool appendExportableClips(const QString &measurementId, const QVariantMap &point, QVariantList &clips);
    bool journalExport(const ReportExportJob &job);
    bool prepareReportEventAudio(const QString &measurementId, const QVariantList &clips, ReportExportJob &job);
    QVariantMap publishReport(ReportExportJob &job, const QString &stagingError);
    bool reportSourceUnchanged(const ReportExportJob &job);
    bool eventAudioInventory(const QString &measurementId, const QString &measurementPointId,
                             storage::EventAudioInventory &inventory, QString &state);
    bool recordingPointPosition(const QVariantMap &measurement, const QString &measurementPointId,
                                quint64 &lastFrame, quint32 &sampleRate);
    QVariantMap inspectCapturedCheck(const QString &measurementPointId, const QString &directory, bool post);
    QVariantMap inspectAcousticArchive(const QString &directory, const QString &measurementId,
                                       const QString &measurementPointId, const QString &sourceId,
                                       const QJsonObject &source, bool post, double requiredScale = 0,
                                       const QJsonObject &profile = {}, const QJsonObject &location = {});
    QVariantMap inspectGuidedCapture(const QString &measurementPointId, const QString &directory, bool post,
                                     QVariantMap &documentation);
    QVariantMap inspectSourceCalibration(const QString &measurementPointId, const QString &captureId,
                                         QVariantMap &documentation);
    bool describeCalibrationStates(QVariantList &measurements) const;
    bool syncPreparedSources(const QString &measurementId = {}, bool outdateChangedChecks = false);
    bool movePreparationsToSource(const QString &jobId, const QString &jobPointId, const QString &sourceId,
                                  const QJsonObject &pointChain);
    bool adoptSourceCalibrations(const QString &measurementId);
    enum class CheckOrigin { Declared, Guided, SourceCalibration };
    // For a guided check `capture` is the archive directory, for a source calibration its capture id.
    bool recordCapturedCheck(const QString &measurementPointId, const QString &capture,
                             const QString &expectedDigest, const QVariantMap &documentation, bool post,
                             CheckOrigin origin = CheckOrigin::Declared);
    bool resolveClippingDirectory(const QString &measurementId, const QString &measurementPointId,
                                  QString &state, QString &directory);
    bool readRecordingRequest(const QString &measurementId, QJsonObject &request);
    bool readMeasurementEvent(const QString &measurementId, const QString &kind, QJsonObject &payload);
    bool requireUnrecordedPreparation(const QString &measurementId);
    bool deleteMeasurements(const QVariantList &measurements, const QString &deletedJobId = {});
    struct DeletionPlan;
    struct StagedDeletion;
    bool collectCaptureRequests(const QVariantMap &measurement, const DeletionPlan &plan,
                                QStringList &operations, QStringList &roots);
    bool collectDeletionTargets(const QVariantList &measurements, DeletionPlan &plan);
    bool verifyFrozenEventAudio(const QVariantMap &measurement, const QString &measurementPointId,
                                const QVector<storage::EventAudioEvidence> &eventAudio);
    bool collectPointArchiveFiles(const QDir &pointDirectory, QStringList &files);
    bool inspectDeletionPoint(const QVariantMap &measurement, const QVariantMap &preparedPoint,
                              const QFileInfo &root, bool managed, DeletionPlan &plan);
    bool inspectDeletionManifest(const QDir &directory, const QString &measurementId, DeletionPlan &plan);
    bool inspectDeletionRoots(DeletionPlan &plan);
    void restoreStagedDeletion(const StagedDeletion &staged);
    bool stageDeletion(const DeletionPlan &plan, StagedDeletion &staged);
    bool verifyJobMeasurements(const QString &jobId, QStringList expected);
    bool deleteJobRows(const QString &jobId, qsizetype measurementCount);
    bool deleteMeasurementRows(const QVariantList &measurements, const QString &deletedJobId, DeletionPlan &plan);
    struct LocationCapture;
    bool readLocationRequest(const QString &measurementPointId, const QString &captureId, LocationCapture &capture);
    bool readLocationManifest(const QString &measurementPointId, const QString &captureId, LocationCapture &capture);
    bool verifyLocationArchive(const QString &measurementPointId, storage::TimeSeriesArchive &archive,
                               LocationCapture &capture);
    bool verifyLocationStationarity(const storage::TimeSeriesArchive &archive);
    bool verifyLocationStability(const QString &measurementPointId, const storage::TimeSeriesArchive &archive,
                                 const LocationCapture &capture, double &variationA, double &variationC);
    void syncMeasurementEntries();

    QString m_databasePath;
    QSqlDatabase m_database;
    bool m_schemaAccepted = false;
    bool m_ready = false;
    QString m_lastError;
    QVariantList m_jobs;
    QVariantList m_measurements;
    QList<Measurement *> m_measurementEntries;
    QVariantList m_savedProfiles;
    QVector<report::ReportLayout> m_savedReportLayouts;
    RecordingSourceResolver m_recordingSourceResolver;
    SourceActivator m_sourceActivator;
    bool activatePreparedSources(const QString &measurementId);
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
