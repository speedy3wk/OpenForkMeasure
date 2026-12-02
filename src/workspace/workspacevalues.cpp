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
#include "workspace/workspacevalues.h"

#include <QVariantList>
#include <QVariantMap>
#include <QCoreApplication>

MeasurementState::State MeasurementState::fromString(const QString& state)
{
    if (state == QStringLiteral("preparing"))
        return Preparing;
    if (state == QStringLiteral("recording-requested"))
        return RecordingRequested;
    if (state == QStringLiteral("recorded"))
        return Recorded;
    if (state == QStringLiteral("cancelled"))
        return Cancelled;
    return Unknown;
}

RecordingState::State RecordingState::fromValue(const QVariant& state)
{
    if (state.metaType() == QMetaType::fromType<RecordingState::State>())
        return state.value<RecordingState::State>();
    if (state.metaType().id() == QMetaType::Int || state.metaType().id() == QMetaType::UInt ||
        state.metaType().id() == QMetaType::LongLong || state.metaType().id() == QMetaType::ULongLong) {
        const auto value = state.toInt();
        if (value >= Unknown && value <= PersistenceError)
            return static_cast<RecordingState::State>(value);
    }
    const auto text = state.toString().toLower();
    if (text == QStringLiteral("starting"))
        return Starting;
    if (text == QStringLiteral("recording"))
        return Recording;
    if (text == QStringLiteral("stopping"))
        return Stopping;
    if (text == QStringLiteral("stopped"))
        return Stopped;
    if (text == QStringLiteral("incomplete"))
        return Incomplete;
    if (text == QStringLiteral("failed"))
        return Failed;
    if (text == QStringLiteral("interrupted"))
        return Interrupted;
    if (text == QStringLiteral("persistence-error"))
        return PersistenceError;
    return Unknown;
}

ConnectionState::State ConnectionState::fromString(const QString& state)
{
    if (state == QStringLiteral("disconnected"))
        return Disconnected;
    if (state == QStringLiteral("connecting"))
        return Connecting;
    if (state == QStringLiteral("authenticating"))
        return Authenticating;
    if (state == QStringLiteral("connected"))
        return Connected;
    if (state == QStringLiteral("reconnecting"))
        return Reconnecting;
    if (state == QStringLiteral("ready"))
        return Ready;
    if (state == QStringLiteral("error"))
        return Error;
    if (state == QStringLiteral("stale"))
        return Stale;
    if (state == QStringLiteral("offline"))
        return Offline;
    return Unknown;
}

CommandState::State CommandState::fromString(const QString& state)
{
    if (state == QStringLiteral("pending"))
        return Pending;
    if (state == QStringLiteral("completed"))
        return Completed;
    if (state == QStringLiteral("failed"))
        return Failed;
    if (state == QStringLiteral("denied"))
        return Denied;
    if (state == QStringLiteral("unavailable"))
        return Unavailable;
    return Unknown;
}

namespace workspace
{

int StateHelpers::measurement(const QVariant& state)
{
    if (state.metaType() == QMetaType::fromType<MeasurementState::State>())
        return static_cast<int>(state.value<MeasurementState::State>());
    if (state.metaType().id() == QMetaType::Int) {
        const auto value = state.toInt();
        if (value >= MeasurementState::Unknown && value <= MeasurementState::Cancelled)
            return value;
    }
    return static_cast<int>(MeasurementState::fromString(state.toString()));
}

int StateHelpers::command(const QString& state)
{
    return static_cast<int>(CommandState::fromString(state));
}

bool StateHelpers::recordingEnded(const QVariant& state)
{
    return Recording::isEnded(state);
}

bool StateHelpers::recordingReviewable(const QVariant& state)
{
    return Recording::isReviewable(state);
}

bool StateHelpers::recordingConfirmed(const QVariant& state)
{
    return Recording::isConfirmed(state);
}

bool StateHelpers::recordingConfirmedText(const QVariant& state)
{
    return Recording::isConfirmed(state);
}

namespace
{

QStringList stringListFrom(const QVariant& value)
{
    QStringList list;
    for (const auto& entry : value.toList())
        list.append(entry.toString());
    return list;
}

} // namespace

VerificationTracker::VerificationTracker(QObject* parent) : QObject(parent) {}

QString VerificationTracker::attemptFor(const QString& measurementId) const
{
    return m_attempts.value(measurementId);
}

void VerificationTracker::setAttempt(const QString& measurementId, const QString& directory)
{
    if (m_attempts.value(measurementId) == directory)
        return;
    m_attempts.insert(measurementId, directory);
    touch();
}

void VerificationTracker::clearAttempt(const QString& measurementId)
{
    if (m_attempts.remove(measurementId) > 0)
        touch();
}

QString VerificationTracker::errorFor(const QString& measurementId) const
{
    return m_errors.value(measurementId);
}

void VerificationTracker::setError(const QString& measurementId, const QString& error)
{
    if (error.isEmpty()) {
        clearError(measurementId);
        return;
    }
    if (m_errors.value(measurementId) == error)
        return;
    m_errors.insert(measurementId, error);
    touch();
}

void VerificationTracker::clearError(const QString& measurementId)
{
    if (m_errors.remove(measurementId) > 0)
        touch();
}

bool VerificationTracker::containsError(const QString& error) const
{
    return m_errors.values().contains(error);
}

void VerificationTracker::touch()
{
    ++m_revision;
    emit changed();
}

LocationCorrection LocationCorrection::fromVariantMap(const QVariantMap& correction)
{
    LocationCorrection result;
    result.rawMap = correction;
    result.enabled = correction.value("enabled").toBool();
    result.method = correction.value("method").toString();
    result.measurementLocation = correction.value("measurementLocation").toString();
    result.referenceLocation = correction.value("referenceLocation").toString();
    result.evidence = correction.value("evidence").toString();
    result.bands = QJsonArray::fromVariantList(correction.value("bands").toList());
    result.curveDb = QJsonObject::fromVariantMap(correction.value("curveDb").toMap());
    return result;
}

QVariantMap LocationCorrection::toVariantMap() const
{
    if (!rawMap.isEmpty())
        return rawMap;
    if (method.isEmpty() && measurementLocation.isEmpty() && referenceLocation.isEmpty() && evidence.isEmpty() &&
        bands.isEmpty() && curveDb.isEmpty())
        return {};
    return {{"enabled", enabled},
            {"method", method},
            {"measurementLocation", measurementLocation},
            {"referenceLocation", referenceLocation},
            {"evidence", evidence},
            {"bands", bands.toVariantList()},
            {"curveDb", curveDb.toVariantMap()}};
}

bool LocationCorrection::operator==(const LocationCorrection& other) const
{
    return rawMap == other.rawMap && enabled == other.enabled && method == other.method &&
           measurementLocation == other.measurementLocation && referenceLocation == other.referenceLocation &&
           evidence == other.evidence && bands == other.bands && curveDb == other.curveDb;
}

AcousticCalibration AcousticCalibration::fromVariantMap(const QVariantMap& calibration)
{
    AcousticCalibration result;
    result.rawMap = calibration;
    result.referenceDb = calibration.value("referenceDb").toDouble();
    result.frequencyHz = calibration.value("frequencyHz").toDouble();
    result.pascalsPerFullScale = calibration.value("pascalsPerFullScale").toDouble();
    return result;
}

QVariantMap AcousticCalibration::toVariantMap() const
{
    return rawMap.isEmpty() ? QVariantMap() : rawMap;
}

bool AcousticCalibration::operator==(const AcousticCalibration& other) const
{
    return rawMap == other.rawMap && referenceDb == other.referenceDb && frequencyHz == other.frequencyHz &&
           pascalsPerFullScale == other.pascalsPerFullScale;
}

RangeShortfall RangeShortfall::fromVariantMap(const QVariantMap& shortfall)
{
    RangeShortfall result;
    result.label = shortfall.value("label").toString();
    result.requiredDb = shortfall.value("requiredDb").toDouble();
    return result;
}

bool RangeShortfall::operator==(const RangeShortfall& other) const
{
    return label == other.label && requiredDb == other.requiredDb;
}

MeasurementRange MeasurementRange::fromVariantMap(const QVariantMap& range)
{
    MeasurementRange result;
    result.rawMap = range;
    result.sufficient = range.value("sufficient", true).toBool();
    result.clipLevelDb = range.value("clipLevelDb").toDouble();
    for (const auto& entry : range.value("shortfalls").toList())
        result.shortfalls.append(RangeShortfall::fromVariantMap(entry.toMap()));
    return result;
}

QVariantMap MeasurementRange::toVariantMap() const
{
    return rawMap;
}

bool MeasurementRange::operator==(const MeasurementRange& other) const
{
    return sufficient == other.sufficient && clipLevelDb == other.clipLevelDb && shortfalls == other.shortfalls &&
           rawMap == other.rawMap;
}

WorkerStatus WorkerStatus::fromVariantMap(const QVariantMap& status)
{
    WorkerStatus result;
    result.state = status.value("state").toString();
    result.instanceId = status.value("instanceId").toString();
    result.startedUtc = status.value("startedUtc").toString();
    result.activeMeasurements = status.value("activeMeasurements").toInt();
    result.activeDevices = status.value("activeDevices").toInt();
    result.measurementRecordingAvailable = status.value("measurementRecordingAvailable").toBool();
    result.captureAvailable = status.value("captureAvailable").toBool();
    result.inputBridgeAvailable = status.value("inputBridgeAvailable").toBool();
    result.exclusiveCheckPlayback = status.value("exclusiveCheckPlayback").toBool();
    result.hasActiveMeasurements = status.contains("activeMeasurements");
    result.hasActiveSourceIds = status.contains("activeSourceIds");
    result.hasActiveCheckIds = status.contains("activeCheckIds");
    result.measurementIds = stringListFrom(status.value("measurementIds"));
    result.activeSourceIds = stringListFrom(status.value("activeSourceIds"));
    result.activeCheckIds = stringListFrom(status.value("activeCheckIds"));
    return result;
}

WorkerStatus WorkerStatus::fromJson(const QJsonObject& status)
{
    WorkerStatus result;
    result.state = status.value("state").toString();
    result.instanceId = status.value("instanceId").toString();
    result.startedUtc = status.value("startedUtc").toString();
    result.activeMeasurements = status.value("activeMeasurements").toInt();
    result.activeDevices = status.value("activeDevices").toInt();
    result.measurementRecordingAvailable = status.value("measurementRecordingAvailable").toBool();
    result.captureAvailable = status.value("captureAvailable").toBool();
    result.inputBridgeAvailable = status.value("inputBridgeAvailable").toBool();
    result.exclusiveCheckPlayback = status.value("exclusiveCheckPlayback").toBool();
    result.hasActiveMeasurements = status.contains("activeMeasurements");
    result.hasActiveSourceIds = status.contains("activeSourceIds");
    result.hasActiveCheckIds = status.contains("activeCheckIds");
    for (const auto& entry : status.value("measurementIds").toArray())
        result.measurementIds.append(entry.toString());
    for (const auto& entry : status.value("activeSourceIds").toArray())
        result.activeSourceIds.append(entry.toString());
    for (const auto& entry : status.value("activeCheckIds").toArray())
        result.activeCheckIds.append(entry.toString());
    return result;
}

QJsonObject WorkerStatus::toJson() const
{
    QJsonObject object{{"state", state},
                       {"instanceId", instanceId},
                       {"startedUtc", startedUtc},
                       {"activeDevices", activeDevices},
                       {"measurementRecordingAvailable", measurementRecordingAvailable},
                       {"captureAvailable", captureAvailable},
                       {"inputBridgeAvailable", inputBridgeAvailable},
                       {"exclusiveCheckPlayback", exclusiveCheckPlayback},
                       {"measurementIds", QJsonArray::fromStringList(measurementIds)}};
    if (hasActiveMeasurements)
        object.insert("activeMeasurements", activeMeasurements);
    if (hasActiveSourceIds)
        object.insert("activeSourceIds", QJsonArray::fromStringList(activeSourceIds));
    if (hasActiveCheckIds)
        object.insert("activeCheckIds", QJsonArray::fromStringList(activeCheckIds));
    return object;
}

WorkerStatusState::State WorkerStatus::stateValue() const
{
    if (state == QStringLiteral("idle"))
        return WorkerStatusState::Idle;
    if (state == QStringLiteral("observing"))
        return WorkerStatusState::Observing;
    if (state == QStringLiteral("recording"))
        return WorkerStatusState::Recording;
    return WorkerStatusState::Unknown;
}

RecordingCommand RecordingCommand::fromVariantMap(const QString& measurementId, const QVariantMap& command)
{
    RecordingCommand result;
    result.measurementId = measurementId;
    result.id = command.value("id").toString();
    result.operation = command.value("operation").toString();
    result.state = command.value("state").toString();
    result.busy = command.value("busy").toBool();
    result.reviewable = command.value("reviewable").toBool();
    result.message = command.value("message").toString();
    return result;
}

RecordingCommandState::State RecordingCommand::stateValue() const
{
    if (state == QStringLiteral("sending"))
        return RecordingCommandState::Sending;
    if (state == QStringLiteral("pending"))
        return RecordingCommandState::Pending;
    if (state == QStringLiteral("acknowledged"))
        return RecordingCommandState::Acknowledged;
    if (state == QStringLiteral("confirmed"))
        return RecordingCommandState::Confirmed;
    if (state == QStringLiteral("failed"))
        return RecordingCommandState::Failed;
    if (state == QStringLiteral("completed"))
        return RecordingCommandState::Completed;
    return RecordingCommandState::Unknown;
}

RecordingCommands RecordingCommands::fromVariantMap(const QVariantMap& commands)
{
    RecordingCommands result;
    result.count = static_cast<int>(commands.size());
    result.entries.reserve(commands.size());
    for (auto it = commands.cbegin(); it != commands.cend(); ++it)
        result.entries.append(RecordingCommand::fromVariantMap(it.key(), it.value().toMap()));
    return result;
}

RecordingCommand RecordingCommands::forMeasurement(const QString& measurementId) const
{
    for (const auto& command : entries)
        if (command.measurementId == measurementId)
            return command;
    return {};
}

RecordingPoint RecordingPoint::fromVariantMap(const QVariantMap& point)
{
    RecordingPoint result;
    result.rawMap = point;
    result.id = point.value("id").toString();
    result.sourceId = point.value("sourceId").toString();
    result.committedFrames = point.value("committedFrames").toDouble();
    result.droppedFrames = point.value("droppedFrames").toDouble();
    result.missingSamples = point.value("missingSamples").toDouble();
    result.uncertainIntervals = point.value("uncertainIntervals").toDouble();
    result.durationSeconds = point.value("durationSeconds").toDouble();
    result.inputComplete = point.value("inputComplete").toBool();
    result.sampleRate = point.value("sampleRate").toDouble();
    result.measurementTimeZone = point.value("measurementTimeZone").toString();
    result.pascalsPerFullScale = point.value("pascalsPerFullScale").toDouble();
    result.invalidSamples = point.value("invalidSamples").toDouble();
    result.clippedSamples = point.value("clippedSamples").toDouble();
    result.slowADb = point.value("slowADb").toDouble();
    result.slowCDb = point.value("slowCDb").toDouble();
    result.leqZDb = point.value("leqZDb").toDouble();
    result.sampledPeakZDb = point.value("sampledPeakZDb").toDouble();
    result.fastZDb = point.value("fastZDb").toDouble();
    result.slowZDb = point.value("slowZDb").toDouble();
    result.fastMaximumZDb = point.value("fastMaximumZDb").toDouble();
    result.slowMaximumZDb = point.value("slowMaximumZDb").toDouble();
    result.lcpeakSampledEstimateDb = point.value("lcpeakSampledEstimateDb").toDouble();
    result.lcpeakInterpolatedEstimateDb = point.value("lcpeakInterpolatedEstimateDb").toDouble();
    result.halfHourLeqA = QJsonArray::fromVariantList(point.value("halfHourLeqA").toList());
    result.fieldCheck = QJsonObject::fromVariantMap(point.value("fieldCheck").toMap());
    result.profileLevels = QJsonObject::fromVariantMap(point.value("profileLevels").toMap());
    result.timeline = QJsonArray::fromVariantList(point.value("timeline").toList());
    return result;
}

namespace
{

double jsonDouble(const QJsonValue& value)
{
    if (value.isDouble())
        return value.toDouble();
    if (value.isString()) {
        bool ok = false;
        const auto parsed = value.toString().toDouble(&ok);
        return ok ? parsed : 0.0;
    }
    return 0.0;
}

} // namespace

RecordingPoint RecordingPoint::fromJsonObject(const QJsonObject& point)
{
    RecordingPoint result;
    result.rawJson = point;
    result.id = point.value("id").toString();
    result.sourceId = point.value("sourceId").toString();
    result.committedFrames = jsonDouble(point.value("committedFrames"));
    result.droppedFrames = jsonDouble(point.value("droppedFrames"));
    result.missingSamples = jsonDouble(point.value("missingSamples"));
    result.uncertainIntervals = jsonDouble(point.value("uncertainIntervals"));
    result.durationSeconds = jsonDouble(point.value("durationSeconds"));
    result.inputComplete = point.value("inputComplete").toBool();
    result.sampleRate = jsonDouble(point.value("sampleRate"));
    result.measurementTimeZone = point.value("measurementTimeZone").toString();
    result.pascalsPerFullScale = jsonDouble(point.value("pascalsPerFullScale"));
    result.invalidSamples = jsonDouble(point.value("invalidSamples"));
    result.clippedSamples = jsonDouble(point.value("clippedSamples"));
    result.slowADb = jsonDouble(point.value("slowADb"));
    result.slowCDb = jsonDouble(point.value("slowCDb"));
    result.leqZDb = jsonDouble(point.value("leqZDb"));
    result.sampledPeakZDb = jsonDouble(point.value("sampledPeakZDb"));
    result.fastZDb = jsonDouble(point.value("fastZDb"));
    result.slowZDb = jsonDouble(point.value("slowZDb"));
    result.fastMaximumZDb = jsonDouble(point.value("fastMaximumZDb"));
    result.slowMaximumZDb = jsonDouble(point.value("slowMaximumZDb"));
    result.lcpeakSampledEstimateDb = jsonDouble(point.value("lcpeakSampledEstimateDb"));
    result.lcpeakInterpolatedEstimateDb = jsonDouble(point.value("lcpeakInterpolatedEstimateDb"));
    result.halfHourLeqA = point.value("halfHourLeqA").toArray();
    result.fieldCheck = point.value("fieldCheck").toObject();
    result.profileLevels = point.value("profileLevels").toObject();
    result.timeline = point.value("timeline").toArray();
    return result;
}

QJsonObject RecordingPoint::toJson() const
{
    if (!rawJson.isEmpty())
        return rawJson;
    if (!rawMap.isEmpty())
        return QJsonObject::fromVariantMap(rawMap);
    return QJsonObject{{"id", id},
                       {"sourceId", sourceId},
                       {"committedFrames", committedFrames},
                       {"droppedFrames", droppedFrames},
                       {"missingSamples", missingSamples},
                       {"uncertainIntervals", uncertainIntervals},
                       {"durationSeconds", durationSeconds},
                       {"inputComplete", inputComplete},
                       {"sampleRate", sampleRate},
                       {"measurementTimeZone", measurementTimeZone},
                       {"pascalsPerFullScale", pascalsPerFullScale},
                       {"invalidSamples", invalidSamples},
                       {"clippedSamples", clippedSamples},
                       {"slowADb", slowADb},
                       {"slowCDb", slowCDb},
                       {"leqZDb", leqZDb},
                       {"sampledPeakZDb", sampledPeakZDb},
                       {"fastZDb", fastZDb},
                       {"slowZDb", slowZDb},
                       {"fastMaximumZDb", fastMaximumZDb},
                       {"slowMaximumZDb", slowMaximumZDb},
                       {"lcpeakSampledEstimateDb", lcpeakSampledEstimateDb},
                       {"lcpeakInterpolatedEstimateDb", lcpeakInterpolatedEstimateDb},
                       {"halfHourLeqA", halfHourLeqA},
                       {"fieldCheck", fieldCheck},
                       {"profileLevels", profileLevels},
                       {"timeline", timeline}};
}

double RecordingPoint::level(const QString& key) const
{
    return !rawJson.isEmpty() ? jsonDouble(rawJson.value(key)) : rawMap.value(key).toDouble();
}

bool RecordingPoint::operator==(const RecordingPoint& other) const
{
    return rawJson == other.rawJson && rawMap == other.rawMap && id == other.id;
}

RecordingAssessment RecordingAssessment::fromVariantMap(const QVariantMap& assessment)
{
    RecordingAssessment result;
    result.rawMap = assessment;
    result.status = assessment.value("status").toString();
    result.reason = assessment.value("reason").toString();
    result.points = QJsonArray::fromVariantList(assessment.value("points").toList());
    return result;
}

RecordingAssessment RecordingAssessment::fromJsonObject(const QJsonObject& assessment)
{
    RecordingAssessment result;
    result.rawJson = assessment;
    result.status = assessment.value("status").toString();
    result.reason = assessment.value("reason").toString();
    result.points = assessment.value("points").toArray();
    return result;
}

bool RecordingAssessment::operator==(const RecordingAssessment& other) const
{
    return rawJson == other.rawJson && rawMap == other.rawMap;
}

RecordingEvidence RecordingEvidence::fromVariantMap(const QVariantMap& evidence)
{
    RecordingEvidence result;
    result.rawMap = evidence;
    result.startedUtc = evidence.value("startedUtc").toString();
    result.endedUtc = evidence.value("endedUtc").toString();
    const auto points = evidence.value("points").toList();
    result.points.reserve(points.size());
    for (const auto& point : points)
        result.points.append(RecordingPoint::fromVariantMap(point.toMap()));
    return result;
}

bool RecordingEvidence::operator==(const RecordingEvidence& other) const
{
    return rawMap == other.rawMap;
}

Recording Recording::fromVariantMap(const QString& measurementId, const QVariantMap& recording)
{
    Recording result;
    result.measurementId = measurementId;
    result.state = recording.value("state").toString();
    result.fresh = recording.value("fresh").toBool();
    result.lastUpdateUtc = recording.value("lastUpdateUtc").toString();
    result.lastError = recording.value("lastError").toString();
    result.error = recording.value("error").toString();
    result.pendingCommand = recording.value("pendingCommand").toString();
    result.directory = recording.value("directory").toString();
    result.startedUtc = recording.value("startedUtc").toString();
    result.observing = recording.value("observing").toBool();
    result.observerCount = recording.value("observerCount").toInt();
    result.hasStatusAgeMs = recording.contains("statusAgeMs");
    if (result.hasStatusAgeMs) {
        bool ok = false;
        const auto age = recording.value("statusAgeMs").toLongLong(&ok);
        result.statusAgeMs = ok ? age : -1;
    }
    const auto points = recording.value("points").toList();
    result.points.reserve(points.size());
    for (const auto& point : points)
        result.points.append(RecordingPoint::fromVariantMap(point.toMap()));
    result.assessment = RecordingAssessment::fromVariantMap(recording.value("assessment").toMap());
    result.request = QJsonObject::fromVariantMap(recording.value("request").toMap());
    return result;
}

Recording Recording::fromJsonObject(const QString& measurementId, const QJsonObject& recording)
{
    Recording result;
    result.rawJson = recording;
    result.measurementId = measurementId;
    result.state = recording.value("state").toString();
    result.fresh = recording.value("fresh").toBool();
    result.lastUpdateUtc = recording.value("lastUpdateUtc").toString();
    result.lastError = recording.value("lastError").toString();
    result.error = recording.value("error").toString();
    result.pendingCommand = recording.value("pendingCommand").toString();
    result.directory = recording.value("directory").toString();
    result.startedUtc = recording.value("startedUtc").toString();
    result.observing = recording.value("observing").toBool();
    result.observerCount = recording.value("observerCount").toInt();
    result.hasStatusAgeMs = recording.contains("statusAgeMs");
    if (result.hasStatusAgeMs) {
        const auto age = recording.value("statusAgeMs");
        result.statusAgeMs = age.isDouble() ? static_cast<qint64>(age.toDouble()) : -1;
    }
    const auto points = recording.value("points").toArray();
    result.points.reserve(points.size());
    for (const auto& point : points)
        result.points.append(RecordingPoint::fromJsonObject(point.toObject()));
    result.assessment = RecordingAssessment::fromJsonObject(recording.value("assessment").toObject());
    result.request = recording.value("request").toObject();
    return result;
}

QJsonObject Recording::toJson() const
{
    QJsonObject object = rawJson;
    object.insert("measurementId", measurementId);
    object.insert("state", state);
    object.insert("fresh", fresh);
    object.insert("lastUpdateUtc", lastUpdateUtc);
    object.insert("lastError", lastError);
    if (!error.isEmpty())
        object.insert("error", error);
    object.insert("pendingCommand", pendingCommand);
    if (!directory.isEmpty())
        object.insert("directory", directory);
    if (!startedUtc.isEmpty())
        object.insert("startedUtc", startedUtc);
    object.insert("observing", observing);
    object.insert("observerCount", observerCount);
    if (hasStatusAgeMs)
        object.insert("statusAgeMs", statusAgeMs);
    if (!points.isEmpty()) {
        QJsonArray pointsArray;
        for (const auto& point : points)
            pointsArray.append(point.toJson());
        object.insert("points", pointsArray);
    }
    if (!assessment.rawJson.isEmpty())
        object.insert("assessment", assessment.rawJson);
    else if (!assessment.rawMap.isEmpty())
        object.insert("assessment", QJsonObject::fromVariantMap(assessment.rawMap));
    if (!request.isEmpty())
        object.insert("request", request);
    return object;
}

RecordingState::State Recording::stateValue() const
{
    if (state == QStringLiteral("starting"))
        return RecordingState::Starting;
    if (state == QStringLiteral("recording"))
        return RecordingState::Recording;
    if (state == QStringLiteral("stopping"))
        return RecordingState::Stopping;
    if (state == QStringLiteral("stopped"))
        return RecordingState::Stopped;
    if (state == QStringLiteral("incomplete"))
        return RecordingState::Incomplete;
    if (state == QStringLiteral("failed"))
        return RecordingState::Failed;
    if (state == QStringLiteral("interrupted"))
        return RecordingState::Interrupted;
    if (state == QStringLiteral("persistence-error"))
        return RecordingState::PersistenceError;
    return RecordingState::Unknown;
}

bool Recording::isEnded(const QVariant& state)
{
    const auto value = RecordingState::fromValue(state);
    return value == RecordingState::Stopped || value == RecordingState::Incomplete || value == RecordingState::Failed ||
           value == RecordingState::Interrupted;
}

bool Recording::isReviewable(const QVariant& state)
{
    const auto value = RecordingState::fromValue(state);
    return value == RecordingState::Stopped || value == RecordingState::Incomplete ||
           value == RecordingState::Interrupted;
}

bool Recording::isConfirmed(const QVariant& state)
{
    const auto value = RecordingState::fromValue(state);
    return value == RecordingState::Recording || value == RecordingState::Stopped ||
           value == RecordingState::Incomplete;
}

QString Recording::stateText(bool current) const
{
    switch (stateValue()) {
    case RecordingState::Starting:
        return QCoreApplication::translate("recording", "Starting recording");
    case RecordingState::Recording:
        return current ? QCoreApplication::translate("recording", "Recording")
                       : QCoreApplication::translate("recording", "Recording · values outdated");
    case RecordingState::Stopping:
        return QCoreApplication::translate("recording", "Stopping recording");
    case RecordingState::Stopped:
        return QCoreApplication::translate("recording", "Recording stopped · verifying archive");
    case RecordingState::Incomplete:
        return QCoreApplication::translate("recording", "Recording incomplete · verifying archive");
    case RecordingState::Failed:
        return QCoreApplication::translate("recording", "Recording failed");
    case RecordingState::Interrupted:
        return QCoreApplication::translate("recording", "Recording interrupted · verifying archive");
    case RecordingState::PersistenceError:
        return QCoreApplication::translate("recording", "Recording archive error · stop and review required");
    default:
        return QCoreApplication::translate("recording", "Waiting for capture confirmation");
    }
}

bool Recording::operator==(const Recording& other) const
{
    return measurementId == other.measurementId && state == other.state && fresh == other.fresh &&
           lastUpdateUtc == other.lastUpdateUtc && lastError == other.lastError && error == other.error &&
           pendingCommand == other.pendingCommand && directory == other.directory && startedUtc == other.startedUtc &&
           observing == other.observing && observerCount == other.observerCount && points == other.points &&
           assessment == other.assessment;
}

Recordings Recordings::fromVariantMap(const QVariantMap& recordings)
{
    Recordings result;
    result.count = static_cast<int>(recordings.size());
    result.entries.reserve(recordings.size());
    for (auto it = recordings.cbegin(); it != recordings.cend(); ++it)
        result.entries.append(Recording::fromVariantMap(it.key(), it.value().toMap()));
    return result;
}

Recordings Recordings::fromJsonObject(const QJsonObject& recordings)
{
    Recordings result;
    result.count = static_cast<int>(recordings.size());
    result.entries.reserve(recordings.size());
    for (auto it = recordings.constBegin(); it != recordings.constEnd(); ++it)
        result.entries.append(Recording::fromJsonObject(it.key(), it.value().toObject()));
    return result;
}

QJsonObject Recordings::toJson() const
{
    QJsonObject object;
    for (const auto& entry : entries)
        object.insert(entry.measurementId, entry.toJson());
    return object;
}

Recording Recordings::forMeasurement(const QString& measurementId) const
{
    for (const auto& recording : entries)
        if (recording.measurementId == measurementId)
            return recording;
    return {};
}

ProfileRule ProfileRule::fromVariantMap(const QVariantMap& rule)
{
    ProfileRule result;
    result.rawMap = rule;
    result.id = rule.value("id").toString();
    result.metric = rule.value("metric").toString();
    result.label = rule.value("label").toString();
    result.unit = rule.value("unit").toString();
    result.comparison = rule.value("comparison").toString();
    result.limitDb = rule.value("limitDb").toDouble();
    result.warningDb = rule.value("warningDb").toDouble();
    result.correction = rule.value("correction").toString();
    result.windowMinutes = rule.value("windowMinutes").toInt();
    result.profileName = rule.value("profileName").toString();
    result.action = rule.value("action").toBool();
    result.provisional = rule.value("provisional").toBool();
    return result;
}

QVariantMap ProfileRule::toVariantMap() const
{
    if (!rawMap.isEmpty())
        return rawMap;
    QVariantMap result{
        {"id", id},
        {"metric", metric},
        {"label", label},
        {"unit", unit},
        {"comparison", comparison},
        {"limitDb", limitDb},
        {"correction", correction},
        {"windowMinutes", windowMinutes},
        {"profileName", profileName},
    };
    if (warningDb > 0.0)
        result.insert("warningDb", warningDb);
    if (action)
        result.insert("action", true);
    if (provisional)
        result.insert("provisional", true);
    return result;
}

bool ProfileRule::operator==(const ProfileRule& other) const
{
    return id == other.id && metric == other.metric && label == other.label && unit == other.unit &&
           comparison == other.comparison && limitDb == other.limitDb && warningDb == other.warningDb &&
           correction == other.correction && windowMinutes == other.windowMinutes && profileName == other.profileName &&
           action == other.action && provisional == other.provisional;
}

Profile Profile::fromVariantMap(const QVariantMap& profile)
{
    Profile result;
    result.rawMap = profile;
    result.id = profile.value("id").toString();
    result.name = profile.value("name").toString();
    result.kind = profile.value("kind").toString();
    result.scope = profile.value("scope").toString();
    result.source = profile.value("source").toString();
    result.revision = profile.value("revision").toInt();
    result.saved = profile.value("saved").toBool();
    result.templateId = profile.value("templateId").toString();
    result.templateRevision = profile.value("templateRevision").toInt();
    result.instructions = stringListFrom(profile.value("instructions"));
    const auto rules = profile.value("assessmentRules").toList();
    result.assessmentRules.reserve(rules.size());
    for (const auto& entry : rules)
        result.assessmentRules.append(ProfileRule::fromVariantMap(entry.toMap()));
    return result;
}

bool Profile::operator==(const Profile& other) const
{
    return id == other.id && name == other.name && kind == other.kind && scope == other.scope &&
           source == other.source && revision == other.revision && saved == other.saved &&
           templateId == other.templateId && templateRevision == other.templateRevision &&
           instructions == other.instructions && assessmentRules == other.assessmentRules;
}

SourceSnapshot SourceSnapshot::fromVariantMap(const QVariantMap& snapshot)
{
    SourceSnapshot result;
    result.name = snapshot.value("name").toString();
    result.deviceName = snapshot.value("deviceName").toString();
    if (snapshot.contains("dataChanel")) {
        bool ok = false;
        const int channel = snapshot.value("dataChanel").toInt(&ok);
        if (ok) {
            result.dataChanel = channel;
            result.hasDataChanel = true;
        }
    }
    if (snapshot.contains("gain")) {
        bool ok = false;
        const double g = snapshot.value("gain").toDouble(&ok);
        if (ok) {
            result.gain = g;
            result.hasGain = true;
        }
    }
    return result;
}

bool SourceSnapshot::operator==(const SourceSnapshot& other) const
{
    return name == other.name && dataChanel == other.dataChanel && deviceName == other.deviceName &&
           gain == other.gain && hasDataChanel == other.hasDataChanel && hasGain == other.hasGain;
}

MeasurementChain MeasurementChain::fromVariantMap(const QVariantMap& chain)
{
    MeasurementChain result;
    result.microphone = chain.value("microphone").toString();
    result.interfaceName = chain.value("interface").toString();
    result.calibrator = chain.value("calibrator").toString();
    result.sourceSnapshot = SourceSnapshot::fromVariantMap(chain.value("sourceSnapshot").toMap());
    result.acousticCalibration = AcousticCalibration::fromVariantMap(chain.value("acousticCalibration").toMap());
    result.audienceLocation = LocationCorrection::fromVariantMap(chain.value("audienceLocation").toMap());
    return result;
}

bool MeasurementChain::operator==(const MeasurementChain& other) const
{
    return microphone == other.microphone && interfaceName == other.interfaceName && calibrator == other.calibrator &&
           sourceSnapshot == other.sourceSnapshot && acousticCalibration == other.acousticCalibration &&
           audienceLocation == other.audienceLocation;
}

JobPoint JobPoint::fromVariantMap(const QVariantMap& point)
{
    JobPoint result;
    result.id = point.value("id").toString();
    result.name = point.value("name").toString();
    result.sourceId = point.value("sourceId").toString();
    result.chain = MeasurementChain::fromVariantMap(point.value("chain").toMap());
    return result;
}

bool JobPoint::operator==(const JobPoint& other) const
{
    return id == other.id && name == other.name && sourceId == other.sourceId && chain == other.chain;
}

Job Job::fromVariantMap(const QVariantMap& job)
{
    Job result;
    result.id = job.value("id").toString();
    result.name = job.value("name").toString();
    result.profile = Profile::fromVariantMap(job.value("profile").toMap());
    result.createdUtc = job.value("createdUtc").toString();
    result.state = job.value("state").toString();
    result.venue = job.value("venue").toString();
    result.client = job.value("client").toString();
    const auto pointsList = job.value("points").toList();
    result.points.reserve(pointsList.size());
    for (const auto& entry : pointsList)
        result.points.append(JobPoint::fromVariantMap(entry.toMap()));
    return result;
}

JobState::State Job::stateValue() const
{
    if (state == QStringLiteral("draft"))
        return JobState::Draft;
    if (state == QStringLiteral("archived"))
        return JobState::Archived;
    return JobState::Unknown;
}

bool Job::operator==(const Job& other) const
{
    return id == other.id && name == other.name && profile == other.profile && createdUtc == other.createdUtc &&
           state == other.state && venue == other.venue && client == other.client && points == other.points;
}

PointSnapshot PointSnapshot::fromVariantMap(const QVariantMap& snapshot)
{
    PointSnapshot result;
    result.name = snapshot.value("name").toString();
    result.sourceId = snapshot.value("sourceId").toString();
    result.chain = MeasurementChain::fromVariantMap(snapshot.value("chain").toMap());
    return result;
}

bool PointSnapshot::operator==(const PointSnapshot& other) const
{
    return name == other.name && sourceId == other.sourceId && chain == other.chain;
}

FieldCheckEvidence FieldCheckEvidence::fromVariantMap(const QVariantMap& evidence)
{
    FieldCheckEvidence result;
    result.referenceDb = evidence.value("referenceDb").toDouble();
    result.leqDb = evidence.value("leqDb").toDouble();
    result.deviationDb = evidence.value("deviationDb").toDouble();
    result.stabilityRangeDb = evidence.value("stabilityRangeDb").toDouble();
    result.sampleCount = evidence.value("sampleCount").toDouble();
    result.clippedSampleCount = evidence.value("clippedSampleCount").toDouble();
    result.invalidSampleCount = evidence.value("invalidSampleCount").toDouble();
    return result;
}

bool FieldCheckEvidence::operator==(const FieldCheckEvidence& other) const
{
    return referenceDb == other.referenceDb && leqDb == other.leqDb && deviationDb == other.deviationDb &&
           stabilityRangeDb == other.stabilityRangeDb && sampleCount == other.sampleCount &&
           clippedSampleCount == other.clippedSampleCount && invalidSampleCount == other.invalidSampleCount;
}

FieldCheckObservation FieldCheckObservation::fromVariantMap(const QVariantMap& observation)
{
    FieldCheckObservation result;
    result.phase = observation.value("phase").toString();
    result.observedUtc = observation.value("observedUtc").toString();
    result.levelsAvailable = observation.value("levelsAvailable").toBool();
    result.stabilityAvailable = observation.value("stabilityAvailable").toBool();
    result.durationSeconds = observation.value("durationSeconds").toDouble();
    result.inputComplete = observation.value("inputComplete").toBool();
    result.operatorName = observation.value("operatorName").toString();
    result.evidenceReference = observation.value("evidenceReference").toString();
    result.capturedDigest = observation.value("capturedDigest").toString();
    result.hasSuggestedGain = observation.contains("suggestedGainDb");
    result.suggestedGainDb = observation.value("suggestedGainDb").toDouble();
    result.evidence = FieldCheckEvidence::fromVariantMap(observation.value("evidence").toMap());
    return result;
}

bool FieldCheckObservation::operator==(const FieldCheckObservation& other) const
{
    return phase == other.phase && observedUtc == other.observedUtc && levelsAvailable == other.levelsAvailable &&
           stabilityAvailable == other.stabilityAvailable && durationSeconds == other.durationSeconds &&
           inputComplete == other.inputComplete && operatorName == other.operatorName &&
           evidenceReference == other.evidenceReference && capturedDigest == other.capturedDigest &&
           hasSuggestedGain == other.hasSuggestedGain && suggestedGainDb == other.suggestedGainDb &&
           evidence == other.evidence;
}

FieldCheck FieldCheck::fromVariantMap(const QVariantMap& check)
{
    FieldCheck result;
    result.id = check.value("id").toString();
    result.recordedUtc = check.value("recordedUtc").toString();
    result.outdated = check.value("outdated").toBool();
    result.observation = FieldCheckObservation::fromVariantMap(check.value("observation").toMap());
    return result;
}

bool FieldCheck::operator==(const FieldCheck& other) const
{
    return id == other.id && recordedUtc == other.recordedUtc && outdated == other.outdated &&
           observation == other.observation;
}

MeasurementPoint MeasurementPoint::fromVariantMap(const QVariantMap& point)
{
    MeasurementPoint result;
    result.id = point.value("id").toString();
    result.jobPointId = point.value("jobPointId").toString();
    result.snapshot = PointSnapshot::fromVariantMap(point.value("snapshot").toMap());
    const auto checksList = point.value("checks").toList();
    result.checks.reserve(checksList.size());
    for (const auto& entry : checksList)
        result.checks.append(FieldCheck::fromVariantMap(entry.toMap()));
    result.preCheckStatus = point.value("preCheckStatus").toString();
    result.postCheckStatus = point.value("postCheckStatus").toString();
    result.calibrationState = point.value("calibrationState").toString();
    result.calibrationChanges = point.value("calibrationChanges").toString();
    result.calibrationUtc = point.value("calibrationUtc").toString();
    result.quickAlignment = point.value("quickAlignment").toBool();
    result.measurementRange = MeasurementRange::fromVariantMap(point.value("measurementRange").toMap());
    return result;
}

bool MeasurementPoint::operator==(const MeasurementPoint& other) const
{
    return id == other.id && jobPointId == other.jobPointId && snapshot == other.snapshot && checks == other.checks &&
           preCheckStatus == other.preCheckStatus && postCheckStatus == other.postCheckStatus &&
           calibrationState == other.calibrationState && calibrationChanges == other.calibrationChanges &&
           calibrationUtc == other.calibrationUtc && quickAlignment == other.quickAlignment &&
           measurementRange == other.measurementRange;
}

Measurement::Measurement(QObject* parent) : QObject(parent) {}

QString Measurement::pointName(const QString& measurementPointId) const
{
    for (const auto& point : m_points)
        if (point.id == measurementPointId)
            return point.snapshot.name;
    return measurementPointId;
}

void Measurement::updateFromVariantMap(const QVariantMap& measurement)
{
    const auto nextId = measurement.value("id").toString();
    const auto nextJobId = measurement.value("jobId").toString();
    const auto nextName = measurement.value("name").toString();
    const auto nextOperatorName = measurement.value("operatorName").toString();
    const auto nextDisplayName = measurement.value("displayName").toString();
    const auto nextCreatedUtc = measurement.value("createdUtc").toString();
    const auto nextProfile = Profile::fromVariantMap(measurement.value("profile").toMap());
    const auto nextState = measurement.value("state").toString();
    const auto pointsList = measurement.value("points").toList();
    QList<MeasurementPoint> nextPoints;
    nextPoints.reserve(pointsList.size());
    for (const auto& entry : pointsList)
        nextPoints.append(MeasurementPoint::fromVariantMap(entry.toMap()));
    const auto nextRecordingEvidence =
        RecordingEvidence::fromVariantMap(measurement.value("recordingEvidence").toMap());
    const auto nextProfileAssessment =
        RecordingAssessment::fromVariantMap(measurement.value("profileAssessment").toMap());
    const auto nextEvidenceStatus = measurement.value("evidenceStatus").toString();
    const bool nextRecording = measurement.value("recording").toBool();

    if (m_id == nextId && m_jobId == nextJobId && m_name == nextName && m_operatorName == nextOperatorName &&
        m_displayName == nextDisplayName && m_createdUtc == nextCreatedUtc && m_profile == nextProfile &&
        m_state == nextState && m_points == nextPoints && m_recordingEvidence == nextRecordingEvidence &&
        m_profileAssessment == nextProfileAssessment && m_evidenceStatus == nextEvidenceStatus &&
        m_recording == nextRecording) {
        return;
    }

    m_id = nextId;
    m_jobId = nextJobId;
    m_name = nextName;
    m_operatorName = nextOperatorName;
    m_displayName = nextDisplayName;
    m_createdUtc = nextCreatedUtc;
    m_profile = nextProfile;
    m_state = nextState;
    m_points = nextPoints;
    m_recordingEvidence = nextRecordingEvidence;
    m_profileAssessment = nextProfileAssessment;
    m_evidenceStatus = nextEvidenceStatus;
    m_recording = nextRecording;
    emit changed();
}

MeasurementState::State Measurement::stateValue() const
{
    if (m_state == QStringLiteral("preparing"))
        return MeasurementState::Preparing;
    if (m_state == QStringLiteral("recording-requested"))
        return MeasurementState::RecordingRequested;
    if (m_state == QStringLiteral("recorded"))
        return MeasurementState::Recorded;
    if (m_state == QStringLiteral("cancelled"))
        return MeasurementState::Cancelled;
    return MeasurementState::Unknown;
}

} // namespace workspace
