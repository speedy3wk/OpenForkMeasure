/**
 *  OFM
 *  Copyright (C) 2026  OpenForkMeasure

 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.

 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.

 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
#ifndef WORKSPACE_WORKSPACEVALUES_H
#define WORKSPACE_WORKSPACEVALUES_H

#include <QList>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

// Small flat workspace records handed to QML. They are value types: QML copies
// them on assignment, and they carry only fields the UI reads.

namespace MeasurementState
{
Q_NAMESPACE
QML_NAMED_ELEMENT(MeasurementState)
enum State { Unknown, Preparing, RecordingRequested, Recorded, Cancelled };
Q_ENUM_NS(State)
Q_INVOKABLE State fromString(const QString& state);
}

namespace ConnectionState
{
Q_NAMESPACE
QML_NAMED_ELEMENT(ConnectionState)
enum State { Unknown, Disconnected, Connecting, Authenticating, Connected, Reconnecting, Ready, Error, Stale, Offline };
Q_ENUM_NS(State)
State fromString(const QString& state);
}

namespace CommandState
{
Q_NAMESPACE
QML_NAMED_ELEMENT(CommandState)
enum State { Unknown, Pending, Completed, Failed, Denied, Unavailable };
Q_ENUM_NS(State)
State fromString(const QString& state);
}

namespace JobState
{
Q_NAMESPACE
QML_NAMED_ELEMENT(JobState)
enum State { Unknown, Draft, Archived };
Q_ENUM_NS(State)
}

namespace RecordingState
{
Q_NAMESPACE
QML_NAMED_ELEMENT(RecordingState)
enum State { Unknown, Starting, Recording, Stopping, Stopped, Incomplete, Failed, Interrupted, PersistenceError };
Q_ENUM_NS(State)
State fromValue(const QVariant& state);
}

namespace RecordingCommandState
{
Q_NAMESPACE
QML_NAMED_ELEMENT(RecordingCommandState)
enum State { Unknown, Sending, Pending, Acknowledged, Confirmed, Failed, Completed };
Q_ENUM_NS(State)
}

namespace WorkerStatusState
{
Q_NAMESPACE
QML_NAMED_ELEMENT(WorkerStatusState)
enum State { Unknown, Idle, Observing, Recording };
Q_ENUM_NS(State)
}

namespace workspace
{

class StateHelpers : public QObject
{
    Q_OBJECT
    QML_SINGLETON
    QML_NAMED_ELEMENT(StateHelpers)

public:
    Q_INVOKABLE static int measurement(const QVariant& state);
    Q_INVOKABLE static int command(const QString& state);
    Q_INVOKABLE static bool recordingEnded(const QVariant& state);
    Q_INVOKABLE static bool recordingReviewable(const QVariant& state);
    Q_INVOKABLE static bool recordingConfirmed(const QVariant& state);
    Q_INVOKABLE static bool recordingConfirmedText(const QVariant& state);
};

class VerificationTracker : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(int revision READ revision NOTIFY changed FINAL)

public:
    explicit VerificationTracker(QObject* parent = nullptr);

    int revision() const { return m_revision; }
    Q_INVOKABLE QString attemptFor(const QString& measurementId) const;
    Q_INVOKABLE void setAttempt(const QString& measurementId, const QString& directory);
    Q_INVOKABLE void clearAttempt(const QString& measurementId);
    Q_INVOKABLE QString errorFor(const QString& measurementId) const;
    Q_INVOKABLE void setError(const QString& measurementId, const QString& error);
    Q_INVOKABLE void clearError(const QString& measurementId);
    Q_INVOKABLE bool containsError(const QString& error) const;

signals:
    void changed();

private:
    void touch();

    int m_revision = 0;
    QHash<QString, QString> m_attempts;
    QHash<QString, QString> m_errors;
};

//! Location-transfer definition exposed to QML; raw JSON remains the storage format.
struct LocationCorrection {
    Q_GADGET
    QML_VALUE_TYPE(locationCorrection)
    QML_STRUCTURED_VALUE
    Q_PROPERTY(bool available READ available FINAL)
    Q_PROPERTY(bool enabled MEMBER enabled FINAL)
    Q_PROPERTY(QString method MEMBER method FINAL)
    Q_PROPERTY(QString measurementLocation MEMBER measurementLocation FINAL)
    Q_PROPERTY(QString referenceLocation MEMBER referenceLocation FINAL)
    Q_PROPERTY(QString evidence MEMBER evidence FINAL)
    Q_PROPERTY(QJsonArray bands MEMBER bands FINAL)
    Q_PROPERTY(QJsonObject curveDb MEMBER curveDb FINAL)

public:
    static LocationCorrection fromVariantMap(const QVariantMap& correction);
    QVariantMap toVariantMap() const;
    bool available() const { return method == QStringLiteral("transfer") && !bands.isEmpty(); }
    bool operator==(const LocationCorrection& other) const;
    bool operator!=(const LocationCorrection& other) const { return !(*this == other); }

    bool enabled = false;
    QString method;
    QString measurementLocation;
    QString referenceLocation;
    QString evidence;
    QJsonArray bands;
    QJsonObject curveDb;
    QVariantMap rawMap;
};

struct AcousticCalibration {
    Q_GADGET
    QML_VALUE_TYPE(acousticCalibration)
    QML_STRUCTURED_VALUE
    Q_PROPERTY(bool available READ available FINAL)
    Q_PROPERTY(double referenceDb MEMBER referenceDb FINAL)
    Q_PROPERTY(double frequencyHz MEMBER frequencyHz FINAL)
    Q_PROPERTY(double pascalsPerFullScale MEMBER pascalsPerFullScale FINAL)

public:
    static AcousticCalibration fromVariantMap(const QVariantMap& calibration);
    QVariantMap toVariantMap() const;
    bool available() const { return !rawMap.isEmpty(); }
    bool operator==(const AcousticCalibration& other) const;
    bool operator!=(const AcousticCalibration& other) const { return !(*this == other); }

    double referenceDb = 0.0;
    double frequencyHz = 0.0;
    double pascalsPerFullScale = 0.0;
    QVariantMap rawMap;
};

struct RangeShortfall {
    Q_GADGET
    QML_VALUE_TYPE(rangeShortfall)
    QML_STRUCTURED_VALUE
    Q_PROPERTY(QString label MEMBER label FINAL)
    Q_PROPERTY(double requiredDb MEMBER requiredDb FINAL)

public:
    static RangeShortfall fromVariantMap(const QVariantMap& shortfall);
    bool operator==(const RangeShortfall& other) const;
    bool operator!=(const RangeShortfall& other) const { return !(*this == other); }

    QString label;
    double requiredDb = 0.0;
};

struct MeasurementRange {
    Q_GADGET
    QML_VALUE_TYPE(measurementRange)
    QML_STRUCTURED_VALUE
    Q_PROPERTY(bool sufficient MEMBER sufficient FINAL)
    Q_PROPERTY(double clipLevelDb MEMBER clipLevelDb FINAL)
    Q_PROPERTY(QList<RangeShortfall> shortfalls MEMBER shortfalls FINAL)

public:
    static MeasurementRange fromVariantMap(const QVariantMap& range);
    QVariantMap toVariantMap() const;
    bool operator==(const MeasurementRange& other) const;
    bool operator!=(const MeasurementRange& other) const { return !(*this == other); }

    bool sufficient = true;
    double clipLevelDb = 0.0;
    QList<RangeShortfall> shortfalls;
    QVariantMap rawMap;
};

//! One entry of the metric catalog: a measurable quantity and what it supports.
struct MetricCatalogEntry {
    Q_GADGET
    QML_VALUE_TYPE(metricCatalogEntry)
    QML_UNCREATABLE("Metric catalog entries are provided by WorkspaceProxy")
    Q_PROPERTY(QString id MEMBER id FINAL)
    Q_PROPERTY(QString label MEMBER label FINAL)
    Q_PROPERTY(QString unit MEMBER unit FINAL)
    Q_PROPERTY(QString correction MEMBER correction FINAL)
    Q_PROPERTY(QString basis MEMBER basis FINAL)
    Q_PROPERTY(bool customRule MEMBER customRule FINAL)
    Q_PROPERTY(bool audienceRule MEMBER audienceRule FINAL)
    Q_PROPERTY(bool recordingAvailable MEMBER recordingAvailable FINAL)
    Q_PROPERTY(bool observationAvailable MEMBER observationAvailable FINAL)
    Q_PROPERTY(bool eventTriggerAvailable MEMBER eventTriggerAvailable FINAL)
    Q_PROPERTY(QString eventTriggerBasis MEMBER eventTriggerBasis FINAL)
    Q_PROPERTY(QString observationBasis MEMBER observationBasis FINAL)
    //! "windowMinutes" for a rolling quantity, empty otherwise.
    Q_PROPERTY(QString windowConfiguration MEMBER windowConfiguration FINAL)
    Q_PROPERTY(QString assessmentBasis MEMBER assessmentBasis FINAL)
    //! Selectable window lengths in minutes; empty unless `windowConfiguration` is set.
    Q_PROPERTY(QList<int> windowOptionsMinutes MEMBER windowOptionsMinutes FINAL)

public:
    QString id;
    QString label;
    QString unit;
    QString correction;
    QString basis;
    bool customRule = false;
    bool audienceRule = false;
    bool recordingAvailable = false;
    bool observationAvailable = false;
    bool eventTriggerAvailable = false;
    QString eventTriggerBasis;
    QString observationBasis;
    QString windowConfiguration;
    QString assessmentBasis;
    QList<int> windowOptionsMinutes;
};

//! One selectable report language.
struct ReportLanguage {
    Q_GADGET
    QML_VALUE_TYPE(reportLanguage)
    QML_UNCREATABLE("Report languages are provided by WorkspaceProxy")
    Q_PROPERTY(QString code MEMBER code FINAL)
    Q_PROPERTY(QString name MEMBER name FINAL)

public:
    QString code;
    QString name;
};

//! One report layout as a picker shows it.
struct ReportLayoutEntry {
    Q_GADGET
    QML_VALUE_TYPE(reportLayoutEntry)
    QML_UNCREATABLE("Report layouts are provided by WorkspaceProxy")
    Q_PROPERTY(QString id MEMBER id FINAL)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(bool builtIn MEMBER builtIn FINAL)

public:
    QString id;
    QString name;
    bool builtIn = false;
};

//! What the measurement worker reports about its current acquisition.
struct WorkerStatus {
    Q_GADGET
    QML_VALUE_TYPE(workerStatus)
    QML_UNCREATABLE("Worker status is provided by WorkspaceProxy")
public:
    Q_PROPERTY(WorkerStatusState::State state READ stateValue FINAL)
    Q_PROPERTY(QString instanceId MEMBER instanceId FINAL)
    Q_PROPERTY(QString startedUtc MEMBER startedUtc FINAL)
    Q_PROPERTY(int activeMeasurements MEMBER activeMeasurements FINAL)
    Q_PROPERTY(int activeDevices MEMBER activeDevices FINAL)
    //! True while the worker can start another measurement recording.
    Q_PROPERTY(bool measurementRecordingAvailable MEMBER measurementRecordingAvailable FINAL)
    Q_PROPERTY(bool captureAvailable MEMBER captureAvailable FINAL)
    Q_PROPERTY(bool inputBridgeAvailable MEMBER inputBridgeAvailable FINAL)
    Q_PROPERTY(bool exclusiveCheckPlayback MEMBER exclusiveCheckPlayback FINAL)
    Q_PROPERTY(QStringList measurementIds MEMBER measurementIds FINAL)
    Q_PROPERTY(QStringList activeSourceIds MEMBER activeSourceIds FINAL)
    Q_PROPERTY(QStringList activeCheckIds MEMBER activeCheckIds FINAL)

public:
    static WorkerStatus fromVariantMap(const QVariantMap& status);
    static WorkerStatus fromJson(const QJsonObject& status);
    QJsonObject toJson() const;
    WorkerStatusState::State stateValue() const;

    QString state;
    QString instanceId;
    QString startedUtc;
    int activeMeasurements = 0;
    int activeDevices = 0;
    bool measurementRecordingAvailable = false;
    bool captureAvailable = false;
    bool inputBridgeAvailable = false;
    bool exclusiveCheckPlayback = false;
    bool hasActiveMeasurements = false;
    bool hasActiveSourceIds = false;
    bool hasActiveCheckIds = false;
    QStringList measurementIds;
    QStringList activeSourceIds;
    QStringList activeCheckIds;
};

//! One recording command sent to a remote host, as the UI shows its progress.
struct RecordingCommand {
    Q_GADGET
    QML_VALUE_TYPE(recordingCommand)
    QML_STRUCTURED_VALUE
public:
    Q_PROPERTY(QString measurementId MEMBER measurementId FINAL)
    Q_PROPERTY(QString id MEMBER id FINAL)
    Q_PROPERTY(QString operation MEMBER operation FINAL)
    Q_PROPERTY(RecordingCommandState::State state READ stateValue FINAL)
    //! True while the host has not answered yet; the UI blocks a second request.
    Q_PROPERTY(bool busy MEMBER busy FINAL)
    //! True when the recording can be reviewed although the command was not confirmed.
    Q_PROPERTY(bool reviewable MEMBER reviewable FINAL)
    Q_PROPERTY(QString message MEMBER message FINAL)

public:
    static RecordingCommand fromVariantMap(const QString& measurementId, const QVariantMap& command);
    RecordingCommandState::State stateValue() const;

    QString measurementId;
    QString id;
    QString operation;
    QString state;
    bool busy = false;
    bool reviewable = false;
    QString message;
};

//! The recording commands a remote host is currently processing, keyed by measurement.
struct RecordingCommands {
    Q_GADGET
    QML_VALUE_TYPE(recordingCommands)
    QML_UNCREATABLE("Recording commands are provided by WorkspaceProxy")
    Q_PROPERTY(int count MEMBER count FINAL)

public:
    static RecordingCommands fromVariantMap(const QVariantMap& commands);

    //! The command for one measurement, or an empty one when none is pending.
    Q_INVOKABLE workspace::RecordingCommand forMeasurement(const QString& measurementId) const;

    int count = 0;
    QList<RecordingCommand> entries;
};

struct RecordingPoint {
    Q_GADGET
    QML_VALUE_TYPE(recordingPoint)
    QML_STRUCTURED_VALUE
    Q_PROPERTY(QString id MEMBER id FINAL)
    Q_PROPERTY(double committedFrames MEMBER committedFrames FINAL)
    Q_PROPERTY(double droppedFrames MEMBER droppedFrames FINAL)
    Q_PROPERTY(double missingSamples MEMBER missingSamples FINAL)
    Q_PROPERTY(double uncertainIntervals MEMBER uncertainIntervals FINAL)
    Q_PROPERTY(double durationSeconds MEMBER durationSeconds FINAL)
    Q_PROPERTY(bool inputComplete MEMBER inputComplete FINAL)
    Q_PROPERTY(double sampleRate MEMBER sampleRate FINAL)
    Q_PROPERTY(QString measurementTimeZone MEMBER measurementTimeZone FINAL)
    Q_PROPERTY(double pascalsPerFullScale MEMBER pascalsPerFullScale FINAL)
    Q_PROPERTY(double invalidSamples MEMBER invalidSamples FINAL)
    Q_PROPERTY(double clippedSamples MEMBER clippedSamples FINAL)
    Q_PROPERTY(double slowADb MEMBER slowADb FINAL)
    Q_PROPERTY(double slowCDb MEMBER slowCDb FINAL)
    Q_PROPERTY(double leqZDb MEMBER leqZDb FINAL)
    Q_PROPERTY(double sampledPeakZDb MEMBER sampledPeakZDb FINAL)
    Q_PROPERTY(double fastZDb MEMBER fastZDb FINAL)
    Q_PROPERTY(double slowZDb MEMBER slowZDb FINAL)
    Q_PROPERTY(double fastMaximumZDb MEMBER fastMaximumZDb FINAL)
    Q_PROPERTY(double slowMaximumZDb MEMBER slowMaximumZDb FINAL)
    Q_PROPERTY(double lcpeakSampledEstimateDb MEMBER lcpeakSampledEstimateDb FINAL)
    Q_PROPERTY(double lcpeakInterpolatedEstimateDb MEMBER lcpeakInterpolatedEstimateDb FINAL)
    Q_PROPERTY(QJsonArray halfHourLeqA MEMBER halfHourLeqA FINAL)
    Q_PROPERTY(QJsonObject fieldCheck MEMBER fieldCheck FINAL)
    Q_PROPERTY(QJsonObject profileLevels MEMBER profileLevels FINAL)
    Q_PROPERTY(QJsonArray timeline MEMBER timeline FINAL)

public:
    static RecordingPoint fromVariantMap(const QVariantMap& point);
    static RecordingPoint fromJsonObject(const QJsonObject& point);
    QJsonObject toJson() const;
    Q_INVOKABLE double level(const QString& key) const;
    bool operator==(const RecordingPoint& other) const;
    bool operator!=(const RecordingPoint& other) const { return !(*this == other); }

    QString id;
    QString sourceId;
    double committedFrames = 0.0;
    double droppedFrames = 0.0;
    double missingSamples = 0.0;
    double uncertainIntervals = 0.0;
    double durationSeconds = 0.0;
    bool inputComplete = false;
    double sampleRate = 0.0;
    QString measurementTimeZone;
    double pascalsPerFullScale = 0.0;
    double invalidSamples = 0.0;
    double clippedSamples = 0.0;
    double slowADb = 0.0;
    double slowCDb = 0.0;
    double leqZDb = 0.0;
    double sampledPeakZDb = 0.0;
    double fastZDb = 0.0;
    double slowZDb = 0.0;
    double fastMaximumZDb = 0.0;
    double slowMaximumZDb = 0.0;
    double lcpeakSampledEstimateDb = 0.0;
    double lcpeakInterpolatedEstimateDb = 0.0;
    QJsonArray halfHourLeqA;
    QJsonObject fieldCheck;
    QJsonObject profileLevels;
    QJsonArray timeline;
    QVariantMap rawMap;
    QJsonObject rawJson;
};

struct RecordingAssessment {
    Q_GADGET
    QML_VALUE_TYPE(recordingAssessment)
    QML_STRUCTURED_VALUE
    Q_PROPERTY(QString status MEMBER status FINAL)
    Q_PROPERTY(QString reason MEMBER reason FINAL)
    Q_PROPERTY(QJsonArray points MEMBER points FINAL)

public:
    static RecordingAssessment fromVariantMap(const QVariantMap& assessment);
    static RecordingAssessment fromJsonObject(const QJsonObject& assessment);
    bool operator==(const RecordingAssessment& other) const;
    bool operator!=(const RecordingAssessment& other) const { return !(*this == other); }

    QString status;
    QString reason;
    QJsonArray points;
    QVariantMap rawMap;
    QJsonObject rawJson;
};

struct RecordingEvidence {
    Q_GADGET
    QML_VALUE_TYPE(recordingEvidence)
    QML_STRUCTURED_VALUE
    Q_PROPERTY(bool available READ available FINAL)
    Q_PROPERTY(QString startedUtc MEMBER startedUtc FINAL)
    Q_PROPERTY(QString endedUtc MEMBER endedUtc FINAL)
    Q_PROPERTY(QList<workspace::RecordingPoint> points MEMBER points FINAL)

public:
    static RecordingEvidence fromVariantMap(const QVariantMap& evidence);
    bool available() const { return !rawMap.isEmpty(); }
    bool operator==(const RecordingEvidence& other) const;
    bool operator!=(const RecordingEvidence& other) const { return !(*this == other); }

    QString startedUtc;
    QString endedUtc;
    QList<RecordingPoint> points;
    QVariantMap rawMap;
};

//! The current state of one measurement recording or guided check.
struct Recording {
    Q_GADGET
    QML_VALUE_TYPE(recording)
    QML_STRUCTURED_VALUE
public:
    Q_PROPERTY(QString measurementId MEMBER measurementId FINAL)
    Q_PROPERTY(bool valid READ isValid FINAL)
    Q_PROPERTY(RecordingState::State state READ stateValue FINAL)
    Q_PROPERTY(bool fresh MEMBER fresh FINAL)
    Q_PROPERTY(QString lastUpdateUtc MEMBER lastUpdateUtc FINAL)
    Q_PROPERTY(QString lastError MEMBER lastError FINAL)
    Q_PROPERTY(QString error MEMBER error FINAL)
    Q_PROPERTY(QString pendingCommand MEMBER pendingCommand FINAL)
    Q_PROPERTY(QString directory MEMBER directory FINAL)
    Q_PROPERTY(QString startedUtc MEMBER startedUtc FINAL)
    Q_PROPERTY(bool observing MEMBER observing FINAL)
    Q_PROPERTY(int observerCount MEMBER observerCount FINAL)
    Q_PROPERTY(QList<workspace::RecordingPoint> points MEMBER points FINAL)
    Q_PROPERTY(workspace::RecordingAssessment assessment MEMBER assessment FINAL)

public:
    static Recording fromVariantMap(const QString& measurementId, const QVariantMap& recording);
    static Recording fromJsonObject(const QString& measurementId, const QJsonObject& recording);
    QJsonObject toJson() const;
    RecordingState::State stateValue() const;
    Q_INVOKABLE static bool isEnded(const QVariant& state);
    Q_INVOKABLE static bool isReviewable(const QVariant& state);
    Q_INVOKABLE static bool isConfirmed(const QVariant& state);
    Q_INVOKABLE QString stateText(bool current = true) const;
    bool isValid() const { return !measurementId.isEmpty(); }
    bool operator==(const Recording& other) const;
    bool operator!=(const Recording& other) const { return !(*this == other); }

    QString measurementId;
    QString state;
    bool fresh = false;
    QString lastUpdateUtc;
    QString lastError;
    QString error;
    QString pendingCommand;
    QString directory;
    QString startedUtc;
    bool observing = false;
    int observerCount = 0;
    qint64 statusAgeMs = -1;
    bool hasStatusAgeMs = false;
    QList<RecordingPoint> points;
    RecordingAssessment assessment;
    QJsonObject request;
    QJsonObject rawJson;
};

//! Recording snapshots keyed by measurement id.
struct Recordings {
    Q_GADGET
    QML_VALUE_TYPE(recordings)
    QML_UNCREATABLE("Recording snapshots are provided by the worker")
    Q_PROPERTY(int count MEMBER count FINAL)

public:
    static Recordings fromVariantMap(const QVariantMap& recordings);
    static Recordings fromJsonObject(const QJsonObject& recordings);
    QJsonObject toJson() const;

    Q_INVOKABLE workspace::Recording forMeasurement(const QString& measurementId) const;

    int count = 0;
    QList<Recording> entries;
};

//! One rule inside a measurement or assessment profile.
struct ProfileRule {
    Q_GADGET
    QML_VALUE_TYPE(profileRule)
    QML_STRUCTURED_VALUE
    Q_PROPERTY(QString id MEMBER id FINAL)
    Q_PROPERTY(QString metric MEMBER metric FINAL)
    Q_PROPERTY(QString label MEMBER label FINAL)
    Q_PROPERTY(QString unit MEMBER unit FINAL)
    Q_PROPERTY(QString comparison MEMBER comparison FINAL)
    Q_PROPERTY(double limitDb MEMBER limitDb FINAL)
    Q_PROPERTY(double warningDb MEMBER warningDb FINAL)
    Q_PROPERTY(QString correction MEMBER correction FINAL)
    Q_PROPERTY(int windowMinutes MEMBER windowMinutes FINAL)
    Q_PROPERTY(QString profileName MEMBER profileName FINAL)
    Q_PROPERTY(bool action MEMBER action FINAL)
    Q_PROPERTY(bool provisional MEMBER provisional FINAL)

public:
    static ProfileRule fromVariantMap(const QVariantMap& rule);
    QVariantMap toVariantMap() const;
    bool operator==(const ProfileRule& other) const;
    bool operator!=(const ProfileRule& other) const { return !(*this == other); }

    QString id;
    QString metric;
    QString label;
    QString unit;
    QString comparison;
    double limitDb = 0.0;
    double warningDb = 0.0;
    QString correction;
    int windowMinutes = 0;
    QString profileName;
    bool action = false;
    bool provisional = false;
    QVariantMap rawMap;
};

//! One built-in or saved custom assessment profile.
struct Profile {
    Q_GADGET
    QML_VALUE_TYPE(profile)
    QML_STRUCTURED_VALUE
    Q_PROPERTY(QString id MEMBER id FINAL)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString kind MEMBER kind FINAL)
    Q_PROPERTY(QString scope MEMBER scope FINAL)
    Q_PROPERTY(QString source MEMBER source FINAL)
    Q_PROPERTY(int revision MEMBER revision FINAL)
    Q_PROPERTY(bool saved MEMBER saved FINAL)
    Q_PROPERTY(QString templateId MEMBER templateId FINAL)
    Q_PROPERTY(int templateRevision MEMBER templateRevision FINAL)
    Q_PROPERTY(QStringList instructions MEMBER instructions FINAL)
    Q_PROPERTY(QList<workspace::ProfileRule> assessmentRules MEMBER assessmentRules FINAL)

public:
    static Profile fromVariantMap(const QVariantMap& profile);
    QVariantMap toVariantMap() const { return rawMap; }
    bool operator==(const Profile& other) const;
    bool operator!=(const Profile& other) const { return !(*this == other); }

    QString id;
    QString name;
    QString kind;
    QString scope;
    QString source;
    int revision = 0;
    bool saved = false;
    QString templateId;
    int templateRevision = 0;
    QStringList instructions;
    QList<ProfileRule> assessmentRules;
    QVariantMap rawMap;
};

//! Snapshot of the input source stored inside a job point's measurement chain.
struct SourceSnapshot {
    Q_GADGET
    QML_VALUE_TYPE(sourceSnapshot)
    QML_STRUCTURED_VALUE
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(int dataChanel MEMBER dataChanel FINAL)
    Q_PROPERTY(QString deviceName MEMBER deviceName FINAL)
    Q_PROPERTY(double gain MEMBER gain FINAL)
    Q_PROPERTY(bool hasDataChanel MEMBER hasDataChanel FINAL)
    Q_PROPERTY(bool hasGain MEMBER hasGain FINAL)

public:
    static SourceSnapshot fromVariantMap(const QVariantMap& snapshot);
    bool operator==(const SourceSnapshot& other) const;
    bool operator!=(const SourceSnapshot& other) const { return !(*this == other); }

    QString name;
    int dataChanel = -1;
    QString deviceName;
    double gain = 0.0;
    bool hasDataChanel = false;
    bool hasGain = false;
};

//! Documented measurement chain of a job point.
struct MeasurementChain {
    Q_GADGET
    QML_VALUE_TYPE(measurementChain)
    QML_STRUCTURED_VALUE
    Q_PROPERTY(QString microphone MEMBER microphone FINAL)
    Q_PROPERTY(QString interface MEMBER interfaceName FINAL)
    Q_PROPERTY(QString calibrator MEMBER calibrator FINAL)
    Q_PROPERTY(workspace::SourceSnapshot sourceSnapshot MEMBER sourceSnapshot FINAL)
    Q_PROPERTY(workspace::AcousticCalibration acousticCalibration MEMBER acousticCalibration FINAL)
    Q_PROPERTY(workspace::LocationCorrection audienceLocation MEMBER audienceLocation FINAL)

public:
    static MeasurementChain fromVariantMap(const QVariantMap& chain);
    bool operator==(const MeasurementChain& other) const;
    bool operator!=(const MeasurementChain& other) const { return !(*this == other); }

    QString microphone;
    QString interfaceName;
    QString calibrator;
    SourceSnapshot sourceSnapshot;
    AcousticCalibration acousticCalibration;
    LocationCorrection audienceLocation;
};

//! One measurement point configured on a job.
struct JobPoint {
    Q_GADGET
    QML_VALUE_TYPE(jobPoint)
    QML_STRUCTURED_VALUE
    Q_PROPERTY(QString id MEMBER id FINAL)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString sourceId MEMBER sourceId FINAL)
    Q_PROPERTY(workspace::MeasurementChain chain MEMBER chain FINAL)

public:
    static JobPoint fromVariantMap(const QVariantMap& point);
    bool operator==(const JobPoint& other) const;
    bool operator!=(const JobPoint& other) const { return !(*this == other); }

    QString id;
    QString name;
    QString sourceId;
    MeasurementChain chain;
};

//! One measurement job with its profile and configured points.
struct Job {
    Q_GADGET
    QML_VALUE_TYPE(job)
    QML_STRUCTURED_VALUE
public:
    Q_PROPERTY(QString id MEMBER id FINAL)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(workspace::Profile profile MEMBER profile FINAL)
    Q_PROPERTY(QString createdUtc MEMBER createdUtc FINAL)
    Q_PROPERTY(JobState::State state READ stateValue FINAL)
    Q_PROPERTY(QString venue MEMBER venue FINAL)
    Q_PROPERTY(QString client MEMBER client FINAL)
    Q_PROPERTY(QList<workspace::JobPoint> points MEMBER points FINAL)

public:
    static Job fromVariantMap(const QVariantMap& job);
    JobState::State stateValue() const;
    bool operator==(const Job& other) const;
    bool operator!=(const Job& other) const { return !(*this == other); }

    QString id;
    QString name;
    Profile profile;
    QString createdUtc;
    QString state;
    QString venue;
    QString client;
    QList<JobPoint> points;
};

//! Frozen point configuration captured when a measurement is prepared.
struct PointSnapshot {
    Q_GADGET
    QML_VALUE_TYPE(pointSnapshot)
    QML_STRUCTURED_VALUE
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString sourceId MEMBER sourceId FINAL)
    Q_PROPERTY(workspace::MeasurementChain chain MEMBER chain FINAL)

public:
    static PointSnapshot fromVariantMap(const QVariantMap& snapshot);
    bool operator==(const PointSnapshot& other) const;
    bool operator!=(const PointSnapshot& other) const { return !(*this == other); }

    QString name;
    QString sourceId;
    MeasurementChain chain;
};

//! One captured pre- or post-check attached to a measurement point.
struct FieldCheckEvidence {
    Q_GADGET
    QML_VALUE_TYPE(fieldCheckEvidence)
    QML_STRUCTURED_VALUE
    Q_PROPERTY(double referenceDb MEMBER referenceDb FINAL)
    Q_PROPERTY(double leqDb MEMBER leqDb FINAL)
    Q_PROPERTY(double deviationDb MEMBER deviationDb FINAL)
    Q_PROPERTY(double stabilityRangeDb MEMBER stabilityRangeDb FINAL)
    Q_PROPERTY(double sampleCount MEMBER sampleCount FINAL)
    Q_PROPERTY(double clippedSampleCount MEMBER clippedSampleCount FINAL)
    Q_PROPERTY(double invalidSampleCount MEMBER invalidSampleCount FINAL)

public:
    static FieldCheckEvidence fromVariantMap(const QVariantMap& evidence);
    bool operator==(const FieldCheckEvidence& other) const;
    bool operator!=(const FieldCheckEvidence& other) const { return !(*this == other); }

    double referenceDb = 0.0;
    double leqDb = 0.0;
    double deviationDb = 0.0;
    double stabilityRangeDb = 0.0;
    double sampleCount = 0.0;
    double clippedSampleCount = 0.0;
    double invalidSampleCount = 0.0;
};

struct FieldCheckObservation {
    Q_GADGET
    QML_VALUE_TYPE(fieldCheckObservation)
    QML_STRUCTURED_VALUE
    Q_PROPERTY(QString phase MEMBER phase FINAL)
    Q_PROPERTY(QString observedUtc MEMBER observedUtc FINAL)
    Q_PROPERTY(bool levelsAvailable MEMBER levelsAvailable FINAL)
    Q_PROPERTY(bool stabilityAvailable MEMBER stabilityAvailable FINAL)
    Q_PROPERTY(double durationSeconds MEMBER durationSeconds FINAL)
    Q_PROPERTY(bool inputComplete MEMBER inputComplete FINAL)
    Q_PROPERTY(QString operatorName MEMBER operatorName FINAL)
    Q_PROPERTY(QString evidenceReference MEMBER evidenceReference FINAL)
    Q_PROPERTY(QString capturedDigest MEMBER capturedDigest FINAL)
    Q_PROPERTY(bool hasSuggestedGain MEMBER hasSuggestedGain FINAL)
    Q_PROPERTY(double suggestedGainDb MEMBER suggestedGainDb FINAL)
    Q_PROPERTY(workspace::FieldCheckEvidence evidence MEMBER evidence FINAL)

public:
    static FieldCheckObservation fromVariantMap(const QVariantMap& observation);
    bool operator==(const FieldCheckObservation& other) const;
    bool operator!=(const FieldCheckObservation& other) const { return !(*this == other); }

    QString phase;
    QString observedUtc;
    bool levelsAvailable = false;
    bool stabilityAvailable = false;
    double durationSeconds = 0.0;
    bool inputComplete = false;
    QString operatorName;
    QString evidenceReference;
    QString capturedDigest;
    bool hasSuggestedGain = false;
    double suggestedGainDb = 0.0;
    FieldCheckEvidence evidence;
};

struct FieldCheck {
    Q_GADGET
    QML_VALUE_TYPE(fieldCheck)
    QML_STRUCTURED_VALUE
    Q_PROPERTY(QString id MEMBER id FINAL)
    Q_PROPERTY(QString recordedUtc MEMBER recordedUtc FINAL)
    Q_PROPERTY(bool outdated MEMBER outdated FINAL)
    Q_PROPERTY(workspace::FieldCheckObservation observation MEMBER observation FINAL)

public:
    static FieldCheck fromVariantMap(const QVariantMap& check);
    bool operator==(const FieldCheck& other) const;
    bool operator!=(const FieldCheck& other) const { return !(*this == other); }

    QString id;
    QString recordedUtc;
    bool outdated = false;
    FieldCheckObservation observation;
};

//! One point inside a measurement, carrying its frozen snapshot, checks and status.
struct MeasurementPoint {
    Q_GADGET
    QML_VALUE_TYPE(measurementPoint)
    QML_STRUCTURED_VALUE
    Q_PROPERTY(QString id MEMBER id FINAL)
    Q_PROPERTY(QString jobPointId MEMBER jobPointId FINAL)
    Q_PROPERTY(workspace::PointSnapshot snapshot MEMBER snapshot FINAL)
    Q_PROPERTY(QList<workspace::FieldCheck> checks MEMBER checks FINAL)
    Q_PROPERTY(QString preCheckStatus MEMBER preCheckStatus FINAL)
    Q_PROPERTY(QString postCheckStatus MEMBER postCheckStatus FINAL)
    Q_PROPERTY(QString calibrationState MEMBER calibrationState FINAL)
    Q_PROPERTY(QString calibrationChanges MEMBER calibrationChanges FINAL)
    Q_PROPERTY(QString calibrationUtc MEMBER calibrationUtc FINAL)
    Q_PROPERTY(bool quickAlignment MEMBER quickAlignment FINAL)
    Q_PROPERTY(workspace::MeasurementRange measurementRange MEMBER measurementRange FINAL)

public:
    static MeasurementPoint fromVariantMap(const QVariantMap& point);
    bool operator==(const MeasurementPoint& other) const;
    bool operator!=(const MeasurementPoint& other) const { return !(*this == other); }

    QString id;
    QString jobPointId;
    PointSnapshot snapshot;
    QList<FieldCheck> checks;
    QString preCheckStatus;
    QString postCheckStatus;
    QString calibrationState;
    QString calibrationChanges;
    QString calibrationUtc;
    bool quickAlignment = false;
    MeasurementRange measurementRange;
};

//! One prepared, active, or recorded measurement exposed to QML as a non-copyable object.
class Measurement : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Measurements are provided by WorkspaceProxy")

public:
    Q_PROPERTY(QString id READ id CONSTANT FINAL)
    Q_PROPERTY(QString jobId READ jobId CONSTANT FINAL)
    Q_PROPERTY(QString name READ name NOTIFY changed FINAL)
    Q_PROPERTY(QString operatorName READ operatorName NOTIFY changed FINAL)
    Q_PROPERTY(QString displayName READ displayName NOTIFY changed FINAL)
    Q_PROPERTY(QString createdUtc READ createdUtc CONSTANT FINAL)
    Q_PROPERTY(workspace::Profile profile READ profile NOTIFY changed FINAL)
    Q_PROPERTY(MeasurementState::State state READ stateValue NOTIFY changed FINAL)
    Q_PROPERTY(QList<workspace::MeasurementPoint> points READ points NOTIFY changed FINAL)
    Q_PROPERTY(workspace::RecordingEvidence recordingEvidence READ recordingEvidence NOTIFY changed FINAL)
    Q_PROPERTY(workspace::RecordingAssessment profileAssessment READ profileAssessment NOTIFY changed FINAL)
    Q_PROPERTY(QString evidenceStatus READ evidenceStatus NOTIFY changed FINAL)
    Q_PROPERTY(bool recording READ recording NOTIFY changed FINAL)

public:
    explicit Measurement(QObject* parent = nullptr);
    void updateFromVariantMap(const QVariantMap& measurement);

    QString id() const { return m_id; }
    QString jobId() const { return m_jobId; }
    QString name() const { return m_name; }
    QString operatorName() const { return m_operatorName; }
    QString displayName() const { return m_displayName; }
    QString createdUtc() const { return m_createdUtc; }
    Profile profile() const { return m_profile; }
    QString state() const { return m_state; }
    MeasurementState::State stateValue() const;
    QList<MeasurementPoint> points() const { return m_points; }
    Q_INVOKABLE QString pointName(const QString& measurementPointId) const;
    RecordingEvidence recordingEvidence() const { return m_recordingEvidence; }
    RecordingAssessment profileAssessment() const { return m_profileAssessment; }
    QString evidenceStatus() const { return m_evidenceStatus; }
    bool recording() const { return m_recording; }

signals:
    void changed();

private:
    QString m_id;
    QString m_jobId;
    QString m_name;
    QString m_operatorName;
    QString m_displayName;
    QString m_createdUtc;
    Profile m_profile;
    QString m_state;
    QList<MeasurementPoint> m_points;
    RecordingEvidence m_recordingEvidence;
    RecordingAssessment m_profileAssessment;
    QString m_evidenceStatus;
    bool m_recording = false;
};

//! One input source of a remote host as its list shows it.
struct InputSourceEntry {
    Q_GADGET
    QML_VALUE_TYPE(inputSourceEntry)
    QML_UNCREATABLE("Input sources are provided by WorkspaceProxy")
    Q_PROPERTY(QString uuid MEMBER uuid FINAL)
    Q_PROPERTY(QString name MEMBER name FINAL)
    //! False for a group entry, which cannot be recorded on its own.
    Q_PROPERTY(bool selectableInput MEMBER selectableInput FINAL)

public:
    QString uuid;
    QString name;
    bool selectableInput = true;
};

} // namespace workspace

#endif // WORKSPACE_WORKSPACEVALUES_H
