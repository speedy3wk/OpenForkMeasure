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

RecordingImportState::State RecordingImportState::fromString(const QString& state)
{
    if (state == QStringLiteral("verifying"))
        return Verifying;
    if (state == QStringLiteral("failed"))
        return Failed;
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
    return Recording::isReviewable(RecordingState::fromValue(state));
}

bool StateHelpers::recordingConfirmed(const QVariant& state)
{
    return Recording::isConfirmed(state);
}

bool StateHelpers::recordingConfirmedText(const QVariant& state)
{
    return Recording::isConfirmed(state);
}

LocationCorrection LocationCorrection::fromJson(const QJsonObject& correction)
{
    const auto acoustics = math::LocationCorrection::fromJson(correction);
    LocationCorrection result;
    result.enabled = correction.value("enabled").toBool();
    result.method = acoustics.method;
    result.measurementLocation = acoustics.measurementLocation;
    result.referenceLocation = acoustics.referenceLocation;
    result.evidence = acoustics.evidence;
    result.bands = acoustics.bands;
    result.curveDb = acoustics.curveDb;
    result.captures = correction.value("captures").toArray();
    result.hasEnabled = correction.contains("enabled");
    result.hasBands = correction.contains("bands");
    result.hasCurveDb = correction.contains("curveDb");
    result.hasCaptures = correction.contains("captures");
    return result;
}

QJsonObject LocationCorrection::toJson() const
{
    const auto transfer = acoustics().toJson();
    QJsonObject result;
    if (hasEnabled || enabled)
        result.insert("enabled", enabled);
    if (!method.isNull())
        result.insert("method", method);
    if (!measurementLocation.isNull())
        result.insert("measurementLocation", measurementLocation);
    if (!referenceLocation.isNull())
        result.insert("referenceLocation", referenceLocation);
    if (!evidence.isNull())
        result.insert("evidence", evidence);
    if (hasBands || !bands.isEmpty())
        result.insert("bands", transfer.value("bands"));
    if (hasCurveDb || !curveDb.isEmpty())
        result.insert("curveDb", transfer.value("curveDb"));
    if (hasCaptures || !captures.isEmpty())
        result.insert("captures", captures);
    return result;
}

bool LocationCorrection::isEmpty() const
{
    return !hasEnabled && !enabled && method.isNull() && measurementLocation.isNull() && referenceLocation.isNull() &&
           evidence.isNull() && !hasBands && bands.isEmpty() && !hasCurveDb && curveDb.isEmpty() && !hasCaptures &&
           captures.isEmpty();
}

math::LocationCorrection LocationCorrection::acoustics() const
{
    return {!hasEnabled || enabled, method, measurementLocation, referenceLocation, evidence, bands, curveDb};
}

bool LocationCorrection::operator==(const LocationCorrection& other) const
{
    return enabled == other.enabled && method == other.method && measurementLocation == other.measurementLocation &&
           referenceLocation == other.referenceLocation && evidence == other.evidence && bands == other.bands &&
           curveDb == other.curveDb && captures == other.captures && hasEnabled == other.hasEnabled &&
           hasBands == other.hasBands && hasCurveDb == other.hasCurveDb && hasCaptures == other.hasCaptures;
}

AcousticCalibration AcousticCalibration::fromJson(const QJsonObject& calibration)
{
    AcousticCalibration result;
    result.present = !calibration.isEmpty();
    result.referenceDb = calibration.value("referenceDb").toDouble();
    result.frequencyHz = calibration.value("frequencyHz").toDouble();
    result.pascalsPerFullScale = calibration.value("pascalsPerFullScale").toDouble();
    result.hasPressureScale = calibration.value("pascalsPerFullScale").isDouble();
    result.hasReferenceDb = calibration.value("referenceDb").isDouble();
    result.hasFrequencyHz = calibration.value("frequencyHz").isDouble();
    result.checkId = calibration.value("checkId").toString();
    result.capturedDigest = calibration.value("capturedDigest").toString();
    result.assessment = calibration.value("assessment").toString();
    if (calibration.contains("requiresControlCheck"))
        result.requiresControlCheck = calibration.value("requiresControlCheck").toBool();
    return result;
}

QJsonObject AcousticCalibration::toJson() const
{
    QJsonObject result;
    if (hasReferenceDb)
        result.insert("referenceDb", referenceDb);
    if (hasFrequencyHz)
        result.insert("frequencyHz", frequencyHz);
    if (hasPressureScale)
        result.insert("pascalsPerFullScale", pascalsPerFullScale);
    if (!checkId.isNull())
        result.insert("checkId", checkId);
    if (!capturedDigest.isNull())
        result.insert("capturedDigest", capturedDigest);
    if (!assessment.isNull())
        result.insert("assessment", assessment);
    if (requiresControlCheck)
        result.insert("requiresControlCheck", *requiresControlCheck);
    return result;
}

bool AcousticCalibration::operator==(const AcousticCalibration& other) const
{
    return referenceDb == other.referenceDb && frequencyHz == other.frequencyHz &&
           pascalsPerFullScale == other.pascalsPerFullScale && present == other.present &&
           hasPressureScale == other.hasPressureScale && hasReferenceDb == other.hasReferenceDb &&
           hasFrequencyHz == other.hasFrequencyHz && checkId == other.checkId &&
           capturedDigest == other.capturedDigest && assessment == other.assessment &&
           requiresControlCheck == other.requiresControlCheck;
}

RangeShortfall RangeShortfall::fromJson(const QJsonObject& shortfall)
{
    RangeShortfall result;
    result.label = shortfall.value("label").toString();
    result.requiredDb = shortfall.value("requiredDb").toDouble();
    result.unit = shortfall.value("unit").toString();
    result.limitDb = shortfall.value("limitDb").toDouble();
    result.availableDb = shortfall.value("availableDb").toDouble();
    return result;
}

QJsonObject RangeShortfall::toJson() const
{
    return {{"label", label},
            {"requiredDb", requiredDb},
            {"unit", unit},
            {"limitDb", limitDb},
            {"availableDb", availableDb}};
}

bool RangeShortfall::operator==(const RangeShortfall& other) const
{
    return label == other.label && requiredDb == other.requiredDb && unit == other.unit && limitDb == other.limitDb &&
           availableDb == other.availableDb;
}

MeasurementRange MeasurementRange::fromJson(const QJsonObject& range)
{
    MeasurementRange result;
    result.hasRange = !range.isEmpty();
    result.sufficient = range.contains("sufficient") ? range.value("sufficient").toBool() : true;
    result.clipLevelDb = range.value("clipLevelDb").toDouble();
    for (const auto& entry : range.value("shortfalls").toArray())
        result.shortfalls.append(RangeShortfall::fromJson(entry.toObject()));
    return result;
}

QJsonObject MeasurementRange::toJson() const
{
    if (!hasRange)
        return {};
    QJsonArray serializedShortfalls;
    for (const auto& entry : this->shortfalls)
        serializedShortfalls.append(entry.toJson());
    return {{"sufficient", sufficient}, {"clipLevelDb", clipLevelDb}, {"shortfalls", serializedShortfalls}};
}

bool MeasurementRange::operator==(const MeasurementRange& other) const
{
    return sufficient == other.sufficient && clipLevelDb == other.clipLevelDb && shortfalls == other.shortfalls &&
           hasRange == other.hasRange;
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

RecordingCommand RecordingCommands::forMeasurement(const QString& measurementId) const
{
    for (const auto& command : entries)
        if (command.measurementId == measurementId)
            return command;
    return {};
}

namespace
{

constexpr std::pair<const char*, std::optional<quint64> RecordingPoint::*> PointCounts[]{
    {"committedFrames", &RecordingPoint::committedFrameCount},
    {"droppedFrames", &RecordingPoint::droppedFrameCount},
    {"missingSamples", &RecordingPoint::missingSampleCount},
    {"uncertainIntervals", &RecordingPoint::uncertainIntervalCount},
    {"invalidSamples", &RecordingPoint::invalidSampleCount},
    {"clippedSamples", &RecordingPoint::clippedSampleCount},
    {"sampleCount", &RecordingPoint::sampleCount},
    {"rejectedBlocks", &RecordingPoint::rejectedBlocks},
    {"chunkCount", &RecordingPoint::chunkCount},
    {"weightedASamples", &RecordingPoint::weightedASamples},
    {"weightedCSamples", &RecordingPoint::weightedCSamples},
    {"lcpeakPeakSample", &RecordingPoint::peakSample}};
constexpr std::pair<const char*, std::optional<double> RecordingPoint::*> PointNumbers[]{
    {"durationSeconds", &RecordingPoint::duration},
    {"pascalsPerFullScale", &RecordingPoint::pressureScale},
    {"sumSquaredFullScale", &RecordingPoint::sumSquaredFullScale},
    {"peakFullScale", &RecordingPoint::peakFullScale}};
constexpr std::pair<const char*, std::optional<int> RecordingPoint::*> PointIntegers[]{
    {"sampleRate", &RecordingPoint::rate}, {"closureReason", &RecordingPoint::closureReason}};
constexpr std::pair<const char*, std::optional<bool> RecordingPoint::*> PointFlags[]{
    {"inputComplete", &RecordingPoint::complete},
    {"levelsValid", &RecordingPoint::levelsValid},
    {"finished", &RecordingPoint::finished},
    {"endedIrregularly", &RecordingPoint::endedIrregularly},
    {"weightedAAvailable", &RecordingPoint::weightedAAvailable},
    {"weightedCAvailable", &RecordingPoint::weightedCAvailable}};
constexpr std::pair<const char*, std::optional<QString> RecordingPoint::*> PointTimes[]{
    {"measurementTimeZone", &RecordingPoint::timeZone},    {"lcpeakPeakUtc", &RecordingPoint::peakUtc},
    {"fastMaximumAUtc", &RecordingPoint::fastMaximumAUtc}, {"slowMaximumAUtc", &RecordingPoint::slowMaximumAUtc},
    {"fastMaximumCUtc", &RecordingPoint::fastMaximumCUtc}, {"slowMaximumCUtc", &RecordingPoint::slowMaximumCUtc}};
constexpr std::pair<const char*, QString RecordingPoint::*> PointStrings[]{
    {"id", &RecordingPoint::id},
    {"name", &RecordingPoint::name},
    {"sourceId", &RecordingPoint::sourceId},
    {"device", &RecordingPoint::device},
    {"timeResponse", &RecordingPoint::timeResponse},
    {"lastDigest", &RecordingPoint::lastDigest},
    {"profileLevelsError", &RecordingPoint::profileLevelsError},
    {"halfHourLeqAError", &RecordingPoint::halfHourLeqAError},
    {"lcpeakPeakEstimateMethod", &RecordingPoint::peakEstimateMethod}};
constexpr std::pair<const char*, QJsonArray RecordingPoint::*> PointArrays[]{
    {"halfHourLeqA", &RecordingPoint::halfHourLeqA},
    {"timeline", &RecordingPoint::timeline},
    {"locationSpectrum", &RecordingPoint::locationSpectrum}};
constexpr std::pair<const char*, QJsonObject RecordingPoint::*> PointObjects[]{
    {"fieldCheck", &RecordingPoint::fieldCheck},
    {"profileLevels", &RecordingPoint::profileLevels},
    {"noiseDosePercent", &RecordingPoint::noiseDosePercent},
    {"eventAudio", &RecordingPoint::eventAudio},
    {"inputGain", &RecordingPoint::inputGain},
    {"audienceLocation", &RecordingPoint::audienceLocation}};
constexpr const char* PointLevels[]{"leqADb",
                                    "leqCDb",
                                    "leqZDb",
                                    "sampledPeakADb",
                                    "sampledPeakCDb",
                                    "sampledPeakZDb",
                                    "fastADb",
                                    "fastCDb",
                                    "fastZDb",
                                    "slowADb",
                                    "slowCDb",
                                    "slowZDb",
                                    "fastMaximumADb",
                                    "fastMaximumCDb",
                                    "fastMaximumZDb",
                                    "slowMaximumADb",
                                    "slowMaximumCDb",
                                    "slowMaximumZDb",
                                    "lcpeakSampledEstimateDb",
                                    "lcpeakInterpolatedEstimateDb"};

bool readCount(const QJsonValue& value, quint64& count)
{
    if (value.isDouble()) {
        const auto integral = value.toInteger(-1);
        if (integral < 0)
            return false;
        count = static_cast<quint64>(integral);
        return true;
    }
    bool ok = false;
    const auto text = value.toString();
    count = text.toULongLong(&ok);
    return ok && text == QString::number(count);
}

QJsonValue encodeLevel(const std::optional<double>& level)
{
    if (!level)
        return QJsonValue::Null;
    if (*level == -std::numeric_limits<double>::infinity())
        return QStringLiteral("-inf");
    return *level;
}

} // namespace

RecordingPoint RecordingPoint::fromJson(const QJsonObject& point)
{
    RecordingPoint result;
    result.peakSampleUnavailable = point.value("lcpeakPeakSample").isNull();
    for (const auto& [key, member] : PointCounts) {
        if (quint64 count = 0; readCount(point.value(QLatin1StringView(key)), count))
            result.*member = count;
    }
    for (const auto& [key, member] : PointNumbers)
        if (const auto number = point.value(QLatin1StringView(key)); number.isDouble())
            result.*member = number.toDouble();
    for (const auto& [key, member] : PointIntegers)
        if (const auto number = point.value(QLatin1StringView(key)); number.isDouble())
            result.*member = number.toInt();
    for (const auto& [key, member] : PointFlags)
        if (const auto flag = point.value(QLatin1StringView(key)); flag.isBool())
            result.*member = flag.toBool();
    for (const auto& [key, member] : PointTimes)
        if (const auto time = point.value(QLatin1StringView(key)); !time.isUndefined())
            result.*member = time.toString();
    for (const auto& [key, member] : PointStrings)
        result.*member = point.value(QLatin1StringView(key)).toString();
    for (const auto& [key, member] : PointArrays)
        result.*member = point.value(QLatin1StringView(key)).toArray();
    for (const auto& [key, member] : PointObjects)
        result.*member = point.value(QLatin1StringView(key)).toObject();
    for (const auto* key : PointLevels) {
        const auto value = point.value(QLatin1StringView(key));
        if (value.isDouble())
            result.levels.insert(QString::fromLatin1(key), value.toDouble());
        else if (value.toString() == QStringLiteral("-inf"))
            result.levels.insert(QString::fromLatin1(key), -std::numeric_limits<double>::infinity());
        else if (value.isNull())
            result.levels.insert(QString::fromLatin1(key), std::nullopt);
    }
    return result;
}

QJsonObject RecordingPoint::toJson() const
{
    QJsonObject point;
    for (const auto& [key, member] : PointCounts)
        if (const auto& value = this->*member; value.has_value())
            point.insert(QLatin1StringView(key), QString::number(*value));
    if (!peakSample && peakSampleUnavailable)
        point.insert("lcpeakPeakSample", QJsonValue::Null);
    const auto putScalars = [&](const auto& fields) {
        for (const auto& [key, member] : fields)
            if (const auto& value = this->*member; value.has_value())
                point.insert(QLatin1StringView(key), *value);
    };
    putScalars(PointNumbers);
    putScalars(PointIntegers);
    putScalars(PointFlags);
    for (const auto& [key, member] : PointTimes)
        if (const auto& value = this->*member; value.has_value())
            point.insert(QLatin1StringView(key), value->isNull() ? QJsonValue::Null : QJsonValue(*value));
    for (const auto& [key, member] : PointStrings)
        if (const auto& value = this->*member; !value.isNull())
            point.insert(QLatin1StringView(key), value);
    const auto putCollections = [&](const auto& fields) {
        for (const auto& [key, member] : fields)
            if (const auto& value = this->*member; !value.isEmpty())
                point.insert(QLatin1StringView(key), value);
    };
    putCollections(PointArrays);
    putCollections(PointObjects);
    for (auto it = levels.cbegin(); it != levels.cend(); ++it)
        point.insert(it.key(), encodeLevel(it.value()));
    return point;
}

double RecordingPoint::level(const QString& key) const
{
    return levels.value(key).value_or(std::numeric_limits<double>::quiet_NaN());
}

bool RecordingPoint::operator==(const RecordingPoint& other) const
{
    const auto equal = [&](const auto& fields) {
        return std::all_of(std::begin(fields), std::end(fields),
                           [&](const auto& field) { return this->*field.second == other.*field.second; });
    };
    return equal(PointCounts) && equal(PointNumbers) && equal(PointIntegers) && equal(PointFlags) &&
           equal(PointTimes) && equal(PointStrings) && equal(PointArrays) && equal(PointObjects) &&
           levels == other.levels && peakSampleUnavailable == other.peakSampleUnavailable;
}

RecordingAssessment RecordingAssessment::fromJson(const QJsonObject& assessment)
{
    RecordingAssessment result;
    result.status = assessment.value("status").toString();
    result.reason = assessment.value("reason").toString();
    result.points = assessment.value("points").toArray();
    result.profileSnapshot = assessment.value("profile").toObject();
    result.scope = assessment.value("scope").toString();
    result.durationBasis = assessment.value("durationBasis").toString();
    result.lex8hScope = assessment.value("lex8hScope").toString();
    if (const auto flag = assessment.value("provisional"); flag.isBool())
        result.provisional = flag.toBool();
    if (const auto flag = assessment.value("incompleteEvidence"); flag.isBool())
        result.incompleteEvidence = flag.toBool();
    return result;
}

QJsonObject RecordingAssessment::toJson() const
{
    QJsonObject result;
    if (!status.isNull())
        result.insert("status", status);
    if (!reason.isNull())
        result.insert("reason", reason);
    if (!points.isEmpty())
        result.insert("points", points);
    if (!profileSnapshot.isEmpty())
        result.insert("profile", profileSnapshot);
    if (!scope.isNull())
        result.insert("scope", scope);
    if (!durationBasis.isNull())
        result.insert("durationBasis", durationBasis);
    if (!lex8hScope.isNull())
        result.insert("lex8hScope", lex8hScope);
    if (provisional)
        result.insert("provisional", *provisional);
    if (incompleteEvidence)
        result.insert("incompleteEvidence", *incompleteEvidence);
    return result;
}

bool RecordingAssessment::operator==(const RecordingAssessment& other) const
{
    return status == other.status && reason == other.reason && points == other.points &&
           profileSnapshot == other.profileSnapshot && scope == other.scope && durationBasis == other.durationBasis &&
           lex8hScope == other.lex8hScope && provisional == other.provisional &&
           incompleteEvidence == other.incompleteEvidence;
}

RecordingEvidence RecordingEvidence::fromJson(const QJsonObject& evidence)
{
    RecordingEvidence result;
    result.m_snapshot = evidence;
    result.startedUtc = evidence.value("startedUtc").toString();
    result.endedUtc = evidence.value("endedUtc").toString();
    const auto points = evidence.value("points").toArray();
    result.points.reserve(points.size());
    for (const auto& point : points)
        result.points.append(RecordingPoint::fromJson(point.toObject()));
    return result;
}

bool RecordingEvidence::operator==(const RecordingEvidence& other) const
{
    return m_snapshot == other.m_snapshot;
}

Recording Recording::fromJson(const QString& measurementId, const QJsonObject& recording)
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
        const auto age = recording.value("statusAgeMs");
        result.statusAgeMs = age.isDouble() ? static_cast<qint64>(age.toDouble()) : -1;
    }
    const auto points = recording.value("points").toArray();
    result.points.reserve(points.size());
    for (const auto& point : points)
        result.points.append(RecordingPoint::fromJson(point.toObject()));
    result.assessment = RecordingAssessment::fromJson(recording.value("assessment").toObject());
    result.assessmentLabel = recording.value("assessmentLabel").toString();
    result.kind = recording.value("kind").toString();
    result.captureKind = recording.value("captureKind").toString();
    result.postCheck = recording.value("postCheck").toString();
    result.endedUtc = recording.value("endedUtc").toString();
    result.updatedUtc = recording.value("updatedUtc").toString();
    result.schema = recording.value("schema").toInt();
    result.fieldCheck = recording.value("fieldCheck").toObject();
    result.request = recording.value("request").toObject();
    return result;
}

QJsonObject Recording::toJson() const
{
    QJsonObject object;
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
    if (const auto data = assessment.toJson(); !data.isEmpty())
        object.insert("assessment", data);
    if (!assessmentLabel.isNull())
        object.insert("assessmentLabel", assessmentLabel);
    if (!kind.isNull())
        object.insert("kind", kind);
    if (!captureKind.isNull())
        object.insert("captureKind", captureKind);
    if (!postCheck.isNull())
        object.insert("postCheck", postCheck);
    if (!endedUtc.isNull())
        object.insert("endedUtc", endedUtc);
    if (!updatedUtc.isNull())
        object.insert("updatedUtc", updatedUtc);
    if (schema != 0)
        object.insert("schema", schema);
    if (!fieldCheck.isEmpty())
        object.insert("fieldCheck", fieldCheck);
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

bool Recording::isReviewable(RecordingState::State state)
{
    return state == RecordingState::Stopped || state == RecordingState::Incomplete ||
           state == RecordingState::Interrupted;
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
           assessment == other.assessment && statusAgeMs == other.statusAgeMs &&
           hasStatusAgeMs == other.hasStatusAgeMs && assessmentLabel == other.assessmentLabel && kind == other.kind &&
           captureKind == other.captureKind && postCheck == other.postCheck && endedUtc == other.endedUtc &&
           updatedUtc == other.updatedUtc && schema == other.schema && fieldCheck == other.fieldCheck &&
           request == other.request;
}

Recordings Recordings::fromJson(const QJsonObject& recordings)
{
    Recordings result;
    result.count = static_cast<int>(recordings.size());
    result.entries.reserve(recordings.size());
    for (auto it = recordings.constBegin(); it != recordings.constEnd(); ++it)
        result.entries.append(Recording::fromJson(it.key(), it.value().toObject()));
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

RecordingImportStatus RecordingImportStatus::fromJson(const QJsonObject& status)
{
    RecordingImportStatus result;
    result.measurementId = status.value("measurementId").toString();
    result.state = status.value("state").toString();
    result.error = status.value("error").toString();
    return result;
}

QJsonObject RecordingImportStatus::toJson() const
{
    return {{"measurementId", measurementId}, {"state", state}, {"error", error}};
}

RecordingImportState::State RecordingImportStatus::stateValue() const
{
    return RecordingImportState::fromString(state);
}

RecordingImports RecordingImports::fromJson(const QJsonArray& imports)
{
    RecordingImports result;
    result.entries.reserve(imports.size());
    for (const auto& entry : imports)
        result.entries.append(RecordingImportStatus::fromJson(entry.toObject()));
    result.count = static_cast<int>(result.entries.size());
    return result;
}

QJsonArray RecordingImports::toJson() const
{
    QJsonArray result;
    for (const auto& entry : entries)
        result.append(entry.toJson());
    return result;
}

RecordingImportStatus RecordingImports::forMeasurement(const QString& measurementId) const
{
    for (const auto& entry : entries)
        if (entry.measurementId == measurementId)
            return entry;
    return {};
}

bool RecordingImports::containsError(const QString& error) const
{
    return !error.isEmpty() &&
           std::any_of(entries.cbegin(), entries.cend(), [&error](const auto& entry) { return entry.error == error; });
}

ProfileRule ProfileRule::fromJson(const QJsonObject& rule)
{
    ProfileRule result;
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
    result.hasLimitDb = rule.value("limitDb").isDouble();
    result.hasWarningDb = rule.value("warningDb").isDouble();
    result.doseId = rule.value("doseId").toString();
    if (const auto seconds = rule.value("window").toObject().value("currentRemainingSeconds"); seconds.isDouble())
        result.currentRemainingSeconds = seconds.toDouble();
    if (const auto budget = rule.value("remainingBudgetDb"); budget.isDouble())
        result.remainingBudgetDb = budget.toDouble();
    result.hasWindowMinutes = rule.contains("windowMinutes");
    result.hasAction = rule.contains("action");
    result.hasProvisional = rule.contains("provisional");
    if (rule.contains("requiresHearingProtectionAttenuation"))
        result.requiresHearingProtectionAttenuation = rule.value("requiresHearingProtectionAttenuation").toBool();
    if (rule.contains("thresholdPa"))
        result.thresholdPa = rule.value("thresholdPa").toDouble();
    if (rule.contains("doseLimitPercent"))
        result.doseLimitPercent = rule.value("doseLimitPercent").toDouble();
    if (rule.value("dosimeter").isObject()) {
        const auto dose = rule.value("dosimeter").toObject();
        result.dosimeter =
            math::DosimeterSettings{dose.value("criterionLevelDb").toDouble(), dose.value("criterionHours").toDouble(),
                                    dose.value("exchangeRateDb").toDouble(), dose.value("thresholdDb").toDouble(),
                                    dose.value("twaLog10FactorDb").toDouble()};
    }
    return result;
}

QJsonObject ProfileRule::toJson() const
{
    QJsonObject result{
        {"id", id},
        {"metric", metric},
        {"comparison", comparison},
    };
    if (hasLimitDb)
        result.insert("limitDb", limitDb);
    if (!doseId.isNull())
        result.insert("doseId", doseId);
    if (currentRemainingSeconds)
        result.insert("window", QJsonObject{{"currentRemainingSeconds", *currentRemainingSeconds}});
    if (remainingBudgetDb)
        result.insert("remainingBudgetDb", *remainingBudgetDb);
    if (!label.isNull())
        result.insert("label", label);
    if (!unit.isNull())
        result.insert("unit", unit);
    if (!correction.isNull())
        result.insert("correction", correction);
    if (!profileName.isNull())
        result.insert("profileName", profileName);
    if (hasWindowMinutes || windowMinutes != 0)
        result.insert("windowMinutes", windowMinutes);
    if (hasWarningDb || warningDb != 0.0)
        result.insert("warningDb", warningDb);
    if (hasAction || action)
        result.insert("action", action);
    if (hasProvisional || provisional)
        result.insert("provisional", provisional);
    if (requiresHearingProtectionAttenuation)
        result.insert("requiresHearingProtectionAttenuation", *requiresHearingProtectionAttenuation);
    if (thresholdPa)
        result.insert("thresholdPa", *thresholdPa);
    if (doseLimitPercent)
        result.insert("doseLimitPercent", *doseLimitPercent);
    if (dosimeter)
        result.insert("dosimeter", QJsonObject{{"criterionLevelDb", dosimeter->criterionLevelDb},
                                               {"criterionHours", dosimeter->criterionHours},
                                               {"exchangeRateDb", dosimeter->exchangeRateDb},
                                               {"thresholdDb", dosimeter->thresholdDb},
                                               {"twaLog10FactorDb", dosimeter->twaLog10FactorDb}});
    return result;
}

bool ProfileRule::operator==(const ProfileRule& other) const
{
    const auto doseEquals = [&]() {
        if (!dosimeter || !other.dosimeter)
            return dosimeter.has_value() == other.dosimeter.has_value();
        const auto& a = *dosimeter;
        const auto& b = *other.dosimeter;
        return a.criterionLevelDb == b.criterionLevelDb && a.criterionHours == b.criterionHours &&
               a.exchangeRateDb == b.exchangeRateDb && a.thresholdDb == b.thresholdDb &&
               a.twaLog10FactorDb == b.twaLog10FactorDb;
    };
    return id == other.id && metric == other.metric && label == other.label && unit == other.unit &&
           comparison == other.comparison && limitDb == other.limitDb && warningDb == other.warningDb &&
           correction == other.correction && windowMinutes == other.windowMinutes && profileName == other.profileName &&
           action == other.action && provisional == other.provisional && hasWarningDb == other.hasWarningDb &&
           hasWindowMinutes == other.hasWindowMinutes && hasAction == other.hasAction &&
           hasProvisional == other.hasProvisional && hasLimitDb == other.hasLimitDb && doseId == other.doseId &&
           currentRemainingSeconds == other.currentRemainingSeconds && remainingBudgetDb == other.remainingBudgetDb &&
           requiresHearingProtectionAttenuation == other.requiresHearingProtectionAttenuation &&
           thresholdPa == other.thresholdPa && doseLimitPercent == other.doseLimitPercent && doseEquals();
}

QJsonObject Profile::toJson() const
{
    QJsonArray rules;
    for (const auto& rule : assessmentRules)
        rules.append(rule.toJson());
    QJsonObject result{{"id", id},         {"name", name},         {"scope", scope},
                       {"source", source}, {"revision", revision}, {"assessmentRules", rules}};
    if (!kind.isNull())
        result.insert("kind", kind);
    if (saved)
        result.insert("saved", true);
    if (!templateId.isNull())
        result.insert("templateId", templateId);
    if (templateRevision != 0)
        result.insert("templateRevision", templateRevision);
    if (!instructions.isEmpty())
        result.insert("instructions", QJsonArray::fromStringList(instructions));
    if (!sources.isEmpty())
        result.insert("sources", QJsonArray::fromStringList(sources));
    if (!basis.isNull())
        result.insert("basis", basis);
    if (!legalStatus.isNull())
        result.insert("legalStatus", legalStatus);
    if (!validation.isNull())
        result.insert("validation", validation);
    return result;
}

Profile Profile::fromJson(const QJsonObject& profile)
{
    Profile result;
    result.id = profile.value("id").toString();
    result.name = profile.value("name").toString();
    result.kind = profile.value("kind").toString();
    result.scope = profile.value("scope").toString();
    result.source = profile.value("source").toString();
    result.revision = profile.value("revision").toInt();
    result.saved = profile.value("saved").toBool();
    result.templateId = profile.value("templateId").toString();
    result.templateRevision = profile.value("templateRevision").toInt();
    result.basis = profile.value("basis").toString();
    result.legalStatus = profile.value("legalStatus").toString();
    result.validation = profile.value("validation").toString();
    for (const auto& source : profile.value("sources").toArray())
        result.sources.append(source.toString());
    for (const auto& instruction : profile.value("instructions").toArray())
        result.instructions.append(instruction.toString());
    const auto rules = profile.value("assessmentRules").toArray();
    result.assessmentRules.reserve(rules.size());
    for (const auto& entry : rules)
        result.assessmentRules.append(ProfileRule::fromJson(entry.toObject()));
    return result;
}

bool Profile::operator==(const Profile& other) const
{
    return id == other.id && name == other.name && kind == other.kind && scope == other.scope &&
           source == other.source && revision == other.revision && saved == other.saved &&
           templateId == other.templateId && templateRevision == other.templateRevision &&
           instructions == other.instructions && assessmentRules == other.assessmentRules && basis == other.basis &&
           legalStatus == other.legalStatus && validation == other.validation && sources == other.sources;
}

SourceSnapshot SourceSnapshot::fromJson(const QJsonObject& snapshot)
{
    SourceSnapshot result;
    result.capturedSource = snapshot;
    result.name = snapshot.value("name").toString();
    result.deviceName = snapshot.value("deviceName").toString();
    if (snapshot.contains("dataChanel")) {
        result.dataChanel = snapshot.value("dataChanel").toInt();
        result.hasDataChanel = true;
    }
    if (snapshot.contains("gain")) {
        result.gain = snapshot.value("gain").toDouble();
        result.hasGain = true;
    }
    return result;
}

QJsonObject SourceSnapshot::toJson() const
{
    return capturedSource;
}

bool SourceSnapshot::operator==(const SourceSnapshot& other) const
{
    return name == other.name && dataChanel == other.dataChanel && deviceName == other.deviceName &&
           gain == other.gain && hasDataChanel == other.hasDataChanel && hasGain == other.hasGain &&
           capturedSource == other.capturedSource;
}

MeasurementChain MeasurementChain::fromJson(const QJsonObject& chain)
{
    MeasurementChain result;
    result.microphone = chain.value("microphone").toString();
    result.interfaceName = chain.value("interface").toString();
    result.calibrator = chain.value("calibrator").toString();
    result.sourceSnapshot = SourceSnapshot::fromJson(chain.value("sourceSnapshot").toObject());
    result.acousticCalibration = AcousticCalibration::fromJson(chain.value("acousticCalibration").toObject());
    result.audienceLocation = LocationCorrection::fromJson(chain.value("audienceLocation").toObject());
    return result;
}

QJsonObject MeasurementChain::toJson() const
{
    QJsonObject result{{"microphone", microphone}, {"interface", interfaceName}, {"calibrator", calibrator}};
    if (!sourceSnapshot.capturedSource.isEmpty())
        result.insert("sourceSnapshot", sourceSnapshot.toJson());
    if (acousticCalibration.available())
        result.insert("acousticCalibration", acousticCalibration.toJson());
    const auto location = audienceLocation.toJson();
    if (!location.isEmpty())
        result.insert("audienceLocation", location);
    return result;
}

bool MeasurementChain::operator==(const MeasurementChain& other) const
{
    return microphone == other.microphone && interfaceName == other.interfaceName && calibrator == other.calibrator &&
           sourceSnapshot == other.sourceSnapshot && acousticCalibration == other.acousticCalibration &&
           audienceLocation == other.audienceLocation;
}

JobPoint JobPoint::fromJson(const QJsonObject& point)
{
    JobPoint result;
    result.id = point.value("id").toString();
    result.name = point.value("name").toString();
    result.sourceId = point.value("sourceId").toString();
    result.chain = MeasurementChain::fromJson(point.value("chain").toObject());
    return result;
}

QJsonObject JobPoint::toJson() const
{
    return {{"id", id}, {"name", name}, {"sourceId", sourceId}, {"chain", chain.toJson()}};
}

bool JobPoint::operator==(const JobPoint& other) const
{
    return id == other.id && name == other.name && sourceId == other.sourceId && chain == other.chain;
}

Job Job::fromJson(const QJsonObject& job)
{
    Job result;
    result.id = job.value("id").toString();
    result.name = job.value("name").toString();
    result.profileSnapshot = job.value("profile").toObject();
    result.profile = Profile::fromJson(result.profileSnapshot);
    result.createdUtc = job.value("createdUtc").toString();
    result.state = job.value("state").toString();
    result.venue = job.value("venue").toString();
    result.client = job.value("client").toString();
    const auto pointsList = job.value("points").toArray();
    result.points.reserve(pointsList.size());
    for (const auto& entry : pointsList)
        result.points.append(JobPoint::fromJson(entry.toObject()));
    return result;
}

QJsonObject Job::toJson() const
{
    QJsonArray pointArray;
    for (const auto& point : points)
        pointArray.append(point.toJson());
    return {{"id", id},       {"name", name},   {"profile", profileSnapshot}, {"createdUtc", createdUtc},
            {"state", state}, {"venue", venue}, {"client", client},           {"points", pointArray}};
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
    return id == other.id && name == other.name && profileSnapshot == other.profileSnapshot &&
           createdUtc == other.createdUtc && state == other.state && venue == other.venue && client == other.client &&
           points == other.points;
}

PointSnapshot PointSnapshot::fromJson(const QJsonObject& snapshot)
{
    PointSnapshot result;
    result.capturedPoint = snapshot;
    result.name = snapshot.value("name").toString();
    result.sourceId = snapshot.value("sourceId").toString();
    result.chain = MeasurementChain::fromJson(snapshot.value("chain").toObject());
    return result;
}

QJsonObject PointSnapshot::toJson() const
{
    return capturedPoint;
}

bool PointSnapshot::operator==(const PointSnapshot& other) const
{
    return name == other.name && sourceId == other.sourceId && chain == other.chain;
}

FieldCheckEvidence FieldCheckEvidence::fromJson(const QJsonObject& evidence)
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

QJsonObject FieldCheckEvidence::toJson() const
{
    return {{"referenceDb", referenceDb},
            {"leqDb", leqDb},
            {"deviationDb", deviationDb},
            {"stabilityRangeDb", stabilityRangeDb},
            {"sampleCount", sampleCount},
            {"clippedSampleCount", clippedSampleCount},
            {"invalidSampleCount", invalidSampleCount}};
}

bool FieldCheckEvidence::operator==(const FieldCheckEvidence& other) const
{
    return referenceDb == other.referenceDb && leqDb == other.leqDb && deviationDb == other.deviationDb &&
           stabilityRangeDb == other.stabilityRangeDb && sampleCount == other.sampleCount &&
           clippedSampleCount == other.clippedSampleCount && invalidSampleCount == other.invalidSampleCount;
}

FieldCheckObservation FieldCheckObservation::fromJson(const QJsonObject& observation)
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
    result.evidence = FieldCheckEvidence::fromJson(observation.value("evidence").toObject());
    return result;
}

QJsonObject FieldCheckObservation::toJson() const
{
    QJsonObject result{{"phase", phase},
                       {"observedUtc", observedUtc},
                       {"levelsAvailable", levelsAvailable},
                       {"stabilityAvailable", stabilityAvailable},
                       {"durationSeconds", durationSeconds},
                       {"inputComplete", inputComplete},
                       {"operatorName", operatorName},
                       {"evidenceReference", evidenceReference},
                       {"capturedDigest", capturedDigest},
                       {"evidence", evidence.toJson()}};
    if (hasSuggestedGain)
        result.insert("suggestedGainDb", suggestedGainDb);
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

FieldCheck FieldCheck::fromJson(const QJsonObject& check)
{
    FieldCheck result;
    result.id = check.value("id").toString();
    result.recordedUtc = check.value("recordedUtc").toString();
    result.outdated = check.value("outdated").toBool();
    result.capturedObservation = check.value("observation").toObject();
    result.observation = FieldCheckObservation::fromJson(result.capturedObservation);
    return result;
}

QJsonObject FieldCheck::toJson() const
{
    return {{"id", id}, {"recordedUtc", recordedUtc}, {"outdated", outdated}, {"observation", capturedObservation}};
}

bool FieldCheck::operator==(const FieldCheck& other) const
{
    return id == other.id && recordedUtc == other.recordedUtc && outdated == other.outdated &&
           capturedObservation == other.capturedObservation;
}

MeasurementPoint MeasurementPoint::fromJson(const QJsonObject& point)
{
    MeasurementPoint result;
    result.id = point.value("id").toString();
    result.jobPointId = point.value("jobPointId").toString();
    result.snapshot = PointSnapshot::fromJson(point.value("snapshot").toObject());
    const auto checksList = point.value("checks").toArray();
    result.checks.reserve(checksList.size());
    for (const auto& entry : checksList)
        result.checks.append(FieldCheck::fromJson(entry.toObject()));
    result.preCheckStatus = point.value("preCheckStatus").toString();
    result.postCheckStatus = point.value("postCheckStatus").toString();
    result.calibrationState = point.value("calibrationState").toString();
    result.calibrationChanges = point.value("calibrationChanges").toString();
    result.calibrationUtc = point.value("calibrationUtc").toString();
    result.quickAlignment = point.value("quickAlignment").toBool();
    result.measurementRange = MeasurementRange::fromJson(point.value("measurementRange").toObject());
    return result;
}

QJsonObject MeasurementPoint::toJson() const
{
    QJsonArray checkArray;
    for (const auto& check : checks)
        checkArray.append(check.toJson());
    return {{"id", id},
            {"jobPointId", jobPointId},
            {"snapshot", snapshot.toJson()},
            {"checks", checkArray},
            {"preCheckStatus", preCheckStatus},
            {"postCheckStatus", postCheckStatus},
            {"calibrationState", calibrationState},
            {"calibrationChanges", calibrationChanges},
            {"calibrationUtc", calibrationUtc},
            {"quickAlignment", quickAlignment},
            {"measurementRange", measurementRange.toJson()}};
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
    for (const auto& point : m_data.points)
        if (point.id == measurementPointId)
            return point.snapshot.name;
    return measurementPointId;
}

MeasurementData MeasurementData::fromJson(const QJsonObject& measurement)
{
    MeasurementData result;
    result.id = measurement.value("id").toString();
    result.jobId = measurement.value("jobId").toString();
    result.name = measurement.value("name").toString();
    result.operatorName = measurement.value("operatorName").toString();
    result.displayName = measurement.value("displayName").toString();
    result.createdUtc = measurement.value("createdUtc").toString();
    result.profileSnapshot = measurement.value("profile").toObject();
    result.profile = Profile::fromJson(result.profileSnapshot);
    result.state = measurement.value("state").toString();
    const auto pointsList = measurement.value("points").toArray();
    result.points.reserve(pointsList.size());
    for (const auto& entry : pointsList)
        result.points.append(MeasurementPoint::fromJson(entry.toObject()));
    result.recordingEvidence = RecordingEvidence::fromJson(measurement.value("recordingEvidence").toObject());
    result.profileAssessmentSnapshot = measurement.value("profileAssessment").toObject();
    result.profileAssessment = RecordingAssessment::fromJson(result.profileAssessmentSnapshot);
    result.evidenceStatus = measurement.value("evidenceStatus").toString();
    result.recording = measurement.value("recording").toBool();
    return result;
}

QJsonObject MeasurementData::toJson() const
{
    QJsonArray pointArray;
    for (const auto& point : points)
        pointArray.append(point.toJson());
    return {{"id", id},
            {"jobId", jobId},
            {"name", name},
            {"operatorName", operatorName},
            {"displayName", displayName},
            {"createdUtc", createdUtc},
            {"profile", profileSnapshot},
            {"state", state},
            {"points", pointArray},
            {"recordingEvidence", recordingEvidence.toJson()},
            {"profileAssessment", profileAssessmentSnapshot},
            {"evidenceStatus", evidenceStatus},
            {"recording", recording}};
}

bool MeasurementData::operator==(const MeasurementData& other) const
{
    return id == other.id && jobId == other.jobId && name == other.name && operatorName == other.operatorName &&
           displayName == other.displayName && createdUtc == other.createdUtc &&
           profileSnapshot == other.profileSnapshot && state == other.state && points == other.points &&
           recordingEvidence == other.recordingEvidence &&
           profileAssessmentSnapshot == other.profileAssessmentSnapshot && evidenceStatus == other.evidenceStatus &&
           recording == other.recording;
}

void Measurement::update(MeasurementData measurement)
{
    if (m_data == measurement)
        return;
    m_data = std::move(measurement);
    emit changed();
}

MeasurementState::State Measurement::stateValue() const
{
    if (state() == QStringLiteral("preparing"))
        return MeasurementState::Preparing;
    if (state() == QStringLiteral("recording-requested"))
        return MeasurementState::RecordingRequested;
    if (state() == QStringLiteral("recorded"))
        return MeasurementState::Recorded;
    if (state() == QStringLiteral("cancelled"))
        return MeasurementState::Cancelled;
    return MeasurementState::Unknown;
}

} // namespace workspace
