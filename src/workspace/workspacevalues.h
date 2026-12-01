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
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

// Small flat workspace records handed to QML. They are value types: QML copies
// them on assignment, and they carry only fields the UI reads.

namespace workspace {

//! One entry of the metric catalog: a measurable quantity and what it supports.
struct MetricCatalogEntry
{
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
struct ReportLanguage
{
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
struct ReportLayoutEntry
{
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
struct WorkerStatus
{
    Q_GADGET
    QML_VALUE_TYPE(workerStatus)
    QML_UNCREATABLE("Worker status is provided by WorkspaceProxy")
    //! "idle", "observing" or "recording".
    Q_PROPERTY(QString state MEMBER state FINAL)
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
    static WorkerStatus fromVariantMap(const QVariantMap &status);

    QString state;
    QString instanceId;
    QString startedUtc;
    int activeMeasurements = 0;
    int activeDevices = 0;
    bool measurementRecordingAvailable = false;
    bool captureAvailable = false;
    bool inputBridgeAvailable = false;
    bool exclusiveCheckPlayback = false;
    QStringList measurementIds;
    QStringList activeSourceIds;
    QStringList activeCheckIds;
};

//! One recording command sent to a remote host, as the UI shows its progress.
struct RecordingCommand
{
    Q_GADGET
    QML_VALUE_TYPE(recordingCommand)
    QML_STRUCTURED_VALUE
    QML_STRUCTURED_VALUE
    Q_PROPERTY(QString measurementId MEMBER measurementId FINAL)
    Q_PROPERTY(QString id MEMBER id FINAL)
    Q_PROPERTY(QString operation MEMBER operation FINAL)
    //! "sending", "pending", "acknowledged", "confirmed", "failed", "unknown", ...
    Q_PROPERTY(QString state MEMBER state FINAL)
    //! True while the host has not answered yet; the UI blocks a second request.
    Q_PROPERTY(bool busy MEMBER busy FINAL)
    //! True when the recording can be reviewed although the command was not confirmed.
    Q_PROPERTY(bool reviewable MEMBER reviewable FINAL)
    Q_PROPERTY(QString message MEMBER message FINAL)

public:
    static RecordingCommand fromVariantMap(const QString &measurementId, const QVariantMap &command);

    QString measurementId;
    QString id;
    QString operation;
    QString state;
    bool busy = false;
    bool reviewable = false;
    QString message;
};

//! The recording commands a remote host is currently processing, keyed by measurement.
struct RecordingCommands
{
    Q_GADGET
    QML_VALUE_TYPE(recordingCommands)
    QML_UNCREATABLE("Recording commands are provided by WorkspaceProxy")
    Q_PROPERTY(int count MEMBER count FINAL)

public:
    static RecordingCommands fromVariantMap(const QVariantMap &commands);

    //! The command for one measurement, or an empty one when none is pending.
    Q_INVOKABLE workspace::RecordingCommand forMeasurement(const QString &measurementId) const;

    int count = 0;
    QList<RecordingCommand> entries;
};

//! One rule inside a measurement or assessment profile.
struct ProfileRule
{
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

public:
    static ProfileRule fromVariantMap(const QVariantMap &rule);
    bool operator==(const ProfileRule &other) const;
    bool operator!=(const ProfileRule &other) const { return !(*this == other); }

    QString id;
    QString metric;
    QString label;
    QString unit;
    QString comparison;
    double limitDb = 0.0;
    double warningDb = 0.0;
    QString correction;
    int windowMinutes = 0;
};

//! One built-in or saved custom assessment profile.
struct Profile
{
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
    static Profile fromVariantMap(const QVariantMap &profile);
    QVariantMap toVariantMap() const { return rawMap; }
    bool operator==(const Profile &other) const;
    bool operator!=(const Profile &other) const { return !(*this == other); }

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
struct SourceSnapshot
{
    Q_GADGET
    QML_VALUE_TYPE(sourceSnapshot)
    QML_STRUCTURED_VALUE
    Q_PROPERTY(QString name MEMBER name FINAL)

public:
    bool operator==(const SourceSnapshot &other) const { return name == other.name; }
    bool operator!=(const SourceSnapshot &other) const { return !(*this == other); }

    QString name;
};

//! Documented measurement chain of a job point.
struct MeasurementChain
{
    Q_GADGET
    QML_VALUE_TYPE(measurementChain)
    QML_STRUCTURED_VALUE
    Q_PROPERTY(QString microphone MEMBER microphone FINAL)
    Q_PROPERTY(QString interface MEMBER interfaceName FINAL)
    Q_PROPERTY(QString calibrator MEMBER calibrator FINAL)
    Q_PROPERTY(workspace::SourceSnapshot sourceSnapshot MEMBER sourceSnapshot FINAL)

public:
    static MeasurementChain fromVariantMap(const QVariantMap &chain);
    bool operator==(const MeasurementChain &other) const;
    bool operator!=(const MeasurementChain &other) const { return !(*this == other); }

    QString microphone;
    QString interfaceName;
    QString calibrator;
    SourceSnapshot sourceSnapshot;
};

//! One measurement point configured on a job.
struct JobPoint
{
    Q_GADGET
    QML_VALUE_TYPE(jobPoint)
    QML_STRUCTURED_VALUE
    Q_PROPERTY(QString id MEMBER id FINAL)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString sourceId MEMBER sourceId FINAL)
    Q_PROPERTY(workspace::MeasurementChain chain MEMBER chain FINAL)

public:
    static JobPoint fromVariantMap(const QVariantMap &point);
    bool operator==(const JobPoint &other) const;
    bool operator!=(const JobPoint &other) const { return !(*this == other); }

    QString id;
    QString name;
    QString sourceId;
    MeasurementChain chain;
};

//! One measurement job with its profile and configured points.
struct Job
{
    Q_GADGET
    QML_VALUE_TYPE(job)
    QML_STRUCTURED_VALUE
    Q_PROPERTY(QString id MEMBER id FINAL)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(workspace::Profile profile MEMBER profile FINAL)
    Q_PROPERTY(QString createdUtc MEMBER createdUtc FINAL)
    Q_PROPERTY(QString state MEMBER state FINAL)
    Q_PROPERTY(QString venue MEMBER venue FINAL)
    Q_PROPERTY(QString client MEMBER client FINAL)
    Q_PROPERTY(QList<workspace::JobPoint> points MEMBER points FINAL)

public:
    static Job fromVariantMap(const QVariantMap &job);
    bool operator==(const Job &other) const;
    bool operator!=(const Job &other) const { return !(*this == other); }

    QString id;
    QString name;
    Profile profile;
    QString createdUtc;
    QString state;
    QString venue;
    QString client;
    QList<JobPoint> points;
};

//! One input source of a remote host as its list shows it.
struct InputSourceEntry
{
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
