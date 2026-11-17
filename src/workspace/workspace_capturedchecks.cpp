#include "workspace.h"
#include "assessment/assessment.h"
#include "storage/timeseriesarchive.h"
#include "worker/inputprotocol.h"
#include "math/calibration.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonArray>
#include <QSet>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace soundlevel {

namespace {

// The location correction only shifts the assessed levels; the acoustic chain checked by the calibrator is unchanged.
QJsonObject acousticChain(QJsonObject source)
{
    source.remove("locationCorrection");
    return source;
}

QJsonObject expectedAcousticGainAdjustment(QJsonObject source, const QJsonObject &adjusted, bool verified)
{
    source["gain"] = adjusted.value("gain");
    const auto inputGain = source.value("hardwareInputGainSnapshot");
    if (verified && inputGain.isObject()) {
        const auto snapshot = inputGain.toObject();
        if (snapshot.value("available").toBool() && snapshot.value("observable").toBool())
            source["hardwareInputGainCalibrationSnapshot"] = snapshot;
    }
    return source;
}

enum class CalibrationInputGainStatus { Consistent, Changed, Invalid };

CalibrationInputGainStatus inputGainObservationStatus(const QJsonObject &manifest, const QString &pointId)
{
    const auto pointsValue = manifest.value("points");
    if (!pointsValue.isArray())
        return CalibrationInputGainStatus::Invalid;
    const auto points = pointsValue.toArray();
    if (points.size() != 1 || !points.first().isObject())
        return CalibrationInputGainStatus::Invalid;
    const auto point = points.first().toObject();
    const auto monitoringValue = point.value("inputGainMonitoring");
    if (point.value("id") != QJsonValue(pointId) || !monitoringValue.isObject())
        return CalibrationInputGainStatus::Invalid;
    const auto monitoring = monitoringValue.toObject();
    const auto state = monitoring.value("state").toString();
    const auto interval = monitoring.value("pollIntervalMs");
    const auto dropped = monitoring.value("droppedEvents");
    if (monitoring.value("schema") != QJsonValue(1) ||
        monitoring.value("method") != QJsonValue("periodic-read") ||
        !interval.isDouble() || interval.toDouble() != interval.toInt() || interval.toInt() <= 0 ||
        !dropped.isDouble() || dropped.toDouble() < 0 ||
        !monitoring.value("events").isArray() || !monitoring.value("eventsTruncated").isBool() ||
        (state != "observed" && state != "partial" && state != "unavailable"))
        return CalibrationInputGainStatus::Invalid;
    if (monitoring.value("eventsTruncated").toBool() || dropped.toDouble() > 0 ||
        !monitoring.value("events").toArray().isEmpty() || state == "partial")
        return CalibrationInputGainStatus::Changed;
    const auto requestPointsValue = manifest.value("request").toObject().value("points");
    if (!requestPointsValue.isArray())
        return CalibrationInputGainStatus::Invalid;
    const auto requestPoints = requestPointsValue.toArray();
    if (requestPoints.size() != 1 || !requestPoints.first().isObject())
        return CalibrationInputGainStatus::Invalid;
    const auto requestPoint = requestPoints.first().toObject();
    const auto sourceValue = requestPoint.value("sourceSnapshot");
    if (requestPoint.value("id") != QJsonValue(pointId) || !sourceValue.isObject() ||
        sourceValue.toObject().isEmpty())
        return CalibrationInputGainStatus::Invalid;
    const auto requestChannel = requestPoint.value("channel");
    if (!requestChannel.isDouble() || requestChannel.toDouble() != requestChannel.toInt(-1) ||
        requestChannel.toInt() < 0 || requestChannel.toInt() >= int(inputprotocol::MaximumChannels))
        return CalibrationInputGainStatus::Invalid;
    const auto source = sourceValue.toObject();
    const auto expectedGain = source.value("hardwareInputGainSnapshot");
    if (!expectedGain.isUndefined() && !expectedGain.isObject())
        return CalibrationInputGainStatus::Invalid;
    const auto expectedAvailable = expectedGain.toObject().value("available");
    if (!expectedGain.isUndefined() && !expectedAvailable.isBool())
        return CalibrationInputGainStatus::Invalid;
    const auto observedControlsValue = monitoring.value("controls");
    if (!observedControlsValue.isUndefined() && !observedControlsValue.isArray())
        return CalibrationInputGainStatus::Invalid;
    if (expectedAvailable != QJsonValue(true))
        return state == "unavailable" && observedControlsValue.toArray().isEmpty() ?
            CalibrationInputGainStatus::Consistent : CalibrationInputGainStatus::Changed;
    if (state != "observed")
        return CalibrationInputGainStatus::Changed;

    const auto expectedDevice = expectedGain.toObject().value("deviceKey");
    const auto requestDevice = requestPoint.value("device");
    if (!expectedDevice.isString() || expectedDevice.toString().isEmpty() ||
        !requestDevice.isString() || requestDevice.toString().isEmpty() ||
        !expectedGain.toObject().value("observable").isBool())
        return CalibrationInputGainStatus::Invalid;
    if (expectedDevice != requestDevice)
        return CalibrationInputGainStatus::Changed;

    const auto expectedControlsValue = expectedGain.toObject().value("controls");
    if (!expectedControlsValue.isArray() || expectedControlsValue.toArray().isEmpty() ||
        !observedControlsValue.isArray())
        return CalibrationInputGainStatus::Invalid;
    const auto expectedControls = expectedControlsValue.toArray();
    const auto observedControls = observedControlsValue.toArray();
    if (expectedControls.size() != observedControls.size())
        return CalibrationInputGainStatus::Changed;

    QSet<QString> seenControls;
    for (const auto &expectedValue : expectedControls) {
        if (!expectedValue.isObject())
            return CalibrationInputGainStatus::Invalid;
        const auto expected = expectedValue.toObject();
        const auto id = expected.value("controlId").toString();
        const auto type = expected.value("controlType").toString();
        const auto shared = expected.value("shared");
        const auto channel = expected.value("channel");
        const auto value = expected.value("valueDb");
        const auto minimum = expected.value("minimumDb");
        const auto maximum = expected.value("maximumDb");
        if (id.isEmpty() || type.isEmpty() || seenControls.contains(id) || !shared.isBool() ||
            !channel.isDouble() || channel.toDouble() != channel.toInt(-2) ||
            (shared.toBool() ? channel.toInt() != -1 : channel.toInt() != requestChannel.toInt()) ||
            !value.isDouble() || !minimum.isDouble() || !maximum.isDouble() ||
            !std::isfinite(value.toDouble()) || !std::isfinite(minimum.toDouble()) ||
            !std::isfinite(maximum.toDouble()) || minimum.toDouble() >= maximum.toDouble() ||
            value.toDouble() < minimum.toDouble() || value.toDouble() > maximum.toDouble())
            return CalibrationInputGainStatus::Invalid;
        seenControls.insert(id);
        const QJsonObject baseline{
            {"controlId", id}, {"controlType", type},
            {"scope", shared.toBool() ? "device" : "channel"},
            {"channel", shared.toBool() ? QJsonValue(QJsonValue::Null) : QJsonValue(channel.toInt() + 1)},
            {"unit", "dB"}, {"value", value}, {"minimum", minimum}, {"maximum", maximum}
        };
        bool matched = false;
        for (const auto &observedValue : observedControls) {
            if (!observedValue.isObject())
                return CalibrationInputGainStatus::Invalid;
            const auto observed = observedValue.toObject();
            if (observed.value("controlId") != QJsonValue(id))
                continue;
            if (matched || observed.value("state") != QJsonValue("observed") ||
                observed.value("initial") != QJsonValue(baseline) ||
                observed.value("lastKnown") != QJsonValue(baseline))
                return CalibrationInputGainStatus::Changed;
            matched = true;
        }
        if (!matched)
            return CalibrationInputGainStatus::Changed;
    }
    return CalibrationInputGainStatus::Consistent;
}

} // namespace

void Workspace::setSourceActivityGuard(const SourceActivityGuard &guard)
{
    m_sourceActivityGuard = guard;
}

void Workspace::setTestSignalReader(const TestSignalReader &reader)
{
    m_testSignalReader = reader;
}

QVariantMap Workspace::testSignalSettings() const
{
    return m_testSignalReader ? m_testSignalReader() : QVariantMap();
}

void Workspace::setInputChannelNamer(const InputChannelNamer &namer)
{
    m_inputChannelNamer = namer;
}

QString Workspace::inputChannelName(const QVariantMap &sourceSnapshot) const
{
    return formatInputChannelName(sourceSnapshot, m_inputChannelNamer);
}

QString Workspace::formatInputChannelName(const QVariantMap &sourceSnapshot, const InputChannelNamer &namer)
{
    bool ok = false;
    const auto channel = sourceSnapshot.value("dataChanel").toInt(&ok);
    if (!ok || channel < 0)
        return {};
    const auto device = sourceSnapshot.value("deviceName").toString();
    auto name = namer ? namer(device, channel) : QString();
    if (name.isEmpty())
        name = tr("Input %1").arg(channel + 1);
    return device.isEmpty() ? name : tr("%1 · %2").arg(name, device);
}

void Workspace::setLocationAdjuster(const LocationAdjuster &adjuster)
{
    m_locationAdjuster = adjuster;
}

QVariantMap Workspace::prepareLocationCheck(const QString &sessionPointId, const QString &position,
                                           const QString &locationName, int durationSeconds,
                                           const QVariantMap &signalSettings, const QString &baselineId)
{
    clearError();
    const bool internal = signalSettings.value("kind").toString() == "internal-pink-noise";
    const auto signal = internal ? testSignalSettings() : signalSettings;
    if (!m_ready || !m_recordingSourceResolver || (position != "measurement" && position != "target") ||
        locationName.trimmed().isEmpty() || durationSeconds < 15 || durationSeconds > 120 ||
        signal.isEmpty() || (internal && (!signal.contains("type") || signal.value("type").toInt() != 0 || !signal.value("enabled").toBool())) ||
        (!internal && (signal.value("kind").toString() != "external-pink-noise" ||
                       signal.value("unchangedConfirmed").metaType().id() != QMetaType::Bool ||
                       !signal.value("unchangedConfirmed").toBool()))) {
        fail(tr("Select a location, an unchanged test signal and a 15-120 second comparison."));
        return {};
    }
    QJsonObject request;
    if (!transact([&]() {
        QSqlQuery query(m_database);
        query.prepare("SELECT s.id,s.job_id,s.operator,s.state,p.snapshot FROM session_points p "
                      "JOIN sessions s ON s.id=p.session_id WHERE p.id=?");
        query.addBindValue(sessionPointId);
        if (!query.exec() || !query.next())
            return fail(tr("Select an existing measurement preparation."));
        const auto sessionId = query.value(0).toString();
        if (query.value(3).toString() != "preparing" || !requireUnrecordedPreparation(sessionId))
            return fail(tr("Location correction must be determined before recording."));
        const auto snapshot = QJsonDocument::fromJson(query.value(4).toString().toUtf8()).object();
        QString activityError;
        if (m_sourceActivityGuard && !m_sourceActivityGuard(snapshot.value("sourceId").toString(), activityError))
            return fail(activityError);
        const auto source = snapshot.value("chain").toObject().value("sourceSnapshot").toObject();
        if (!source.value("gain").isDouble())
            return fail(tr("The prepared source has no acoustic gain."));
        QJsonObject binding;
        QString error;
        if (!m_recordingSourceResolver(snapshot.value("sourceId").toString(), source, binding, error))
            return fail(tr("The prepared source cannot be bound: %1").arg(error));
        if (!validateMeasurementInputRate(binding.value("sampleRate")))
            return false;
        if (position == "target") {
            const auto baseline = inspectLocationCheck(sessionPointId, baselineId);
            if (baseline.isEmpty())
                return false;
            if (baseline.value("position").toString() != "measurement" ||
                baseline.value("durationSeconds").toInt() != durationSeconds ||
                baseline.value("signalSettings").toMap() != signal ||
                baseline.value("sourceSnapshot").toMap() != source.toVariantMap())
                return fail(tr("Keep the source, test signal and duration unchanged between both locations."));
        } else if (!baselineId.isEmpty()) {
            return fail(tr("A measurement-location capture cannot reference another capture."));
        }
        binding["id"] = sessionPointId;
        binding["sourceId"] = snapshot.value("sourceId");
        binding["sourceSnapshot"] = source;
        binding["pascalsPerFullScale"] = math::Calibration::pressureScaleFromGainDb(source.value("gain").toDouble());
        request = {{"sessionId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                   {"operatorName", query.value(2).toString()}, {"confirmedUnvalidated", true},
                   {"points", QJsonArray{binding}},
                   {"locationCheck", QJsonObject{{"measurementSessionId", sessionId}, {"position", position},
                       {"locationName", locationName.trimmed()}, {"durationSeconds", durationSeconds},
                       {"signalSettings", QJsonObject::fromVariantMap(signal)}, {"baselineId", baselineId}}}};
        if (QJsonDocument(request).toJson(QJsonDocument::Compact).size() + 1024 > inputprotocol::MaximumControlBytes)
            return fail(tr("The location source snapshot is too large."));
        return appendEvent(query.value(1).toString(), "location-check-requested",
                           {{"sessionId", sessionId}, {"sessionPointId", sessionPointId}, {"request", request}});
    }))
        return {};
    return request.toVariantMap();
}

QVariantMap Workspace::inspectLocationCheck(const QString &sessionPointId, const QString &captureId)
{
    clearError();
    if (!m_ready || QUuid(captureId).isNull() || QUuid(captureId).toString(QUuid::WithoutBraces) != captureId) {
        fail(tr("Select an identified location capture."));
        return {};
    }
    QSqlQuery query(m_database);
    query.prepare("SELECT e.payload,s.created_utc FROM events e JOIN sessions s ON s.job_id=e.job_id "
                  "JOIN session_points p ON p.session_id=s.id WHERE p.id=? AND e.kind='location-check-requested'");
    query.addBindValue(sessionPointId);
    if (!query.exec()) {
        fail(tr("Cannot read location capture requests: %1").arg(query.lastError().text()));
        return {};
    }
    QJsonObject request;
    QDateTime preparedUtc;
    while (query.next()) {
        const auto payload = QJsonDocument::fromJson(query.value(0).toString().toUtf8()).object();
        const auto candidate = payload.value("request").toObject();
        if (payload.value("sessionPointId") == QJsonValue(sessionPointId) &&
            candidate.value("sessionId") == QJsonValue(captureId))
        {
            request = candidate;
            preparedUtc = QDateTime::fromString(query.value(1).toString(), Qt::ISODateWithMs);
        }
    }
    if (request.isEmpty()) {
        fail(tr("This capture does not belong to the selected measurement point."));
        return {};
    }
    const auto root = QDir(QFileInfo(m_databasePath).absolutePath()).filePath("worker/recordings/" + captureId);
    const auto managed = QFileInfo(QFileInfo(root).absolutePath()).canonicalFilePath();
    if (QFileInfo(root).isSymLink() || QFileInfo(root).canonicalFilePath() != QDir(managed).filePath(captureId) ||
        QFileInfo(QDir(root).filePath(sessionPointId)).isSymLink() ||
        QFileInfo(QDir(root).filePath("session.json")).isSymLink()) {
        fail(tr("The location capture must remain in its managed recording directory."));
        return {};
    }
    QFile manifestFile(QDir(root).filePath("session.json"));
    if (!manifestFile.open(QIODevice::ReadOnly) || manifestFile.size() > 1024 * 1024) {
        fail(tr("Cannot read the location capture manifest."));
        return {};
    }
    const auto bytes = manifestFile.readAll();
    const auto manifest = QJsonDocument::fromJson(bytes).object();
    const auto started = QDateTime::fromString(manifest.value("startedUtc").toString(), Qt::ISODateWithMs);
    const auto ended = QDateTime::fromString(manifest.value("updatedUtc").toString(), Qt::ISODateWithMs);
    if (manifestFile.error() != QFileDevice::NoError || manifest.value("request").toObject() != request ||
        manifest.value("state") != "stopped" || manifest.value("schema") != 1 ||
        manifest.value("kind") != "unvalidated-recording" || manifest.value("sessionId") != QJsonValue(captureId) ||
        !started.isValid() || !ended.isValid() || !manifest.value("startedUtc").toString().endsWith('Z') ||
        !manifest.value("updatedUtc").toString().endsWith('Z') ||
        !preparedUtc.isValid() || started < preparedUtc || ended < started || ended > QDateTime::currentDateTimeUtc()) {
        fail(tr("A complete, stopped capture matching the original request is required."));
        return {};
    }
    const auto gainStatus = inputGainObservationStatus(manifest, sessionPointId);
    if (gainStatus != CalibrationInputGainStatus::Consistent) {
        fail(gainStatus == CalibrationInputGainStatus::Invalid ?
            tr("The location capture's input-gain monitoring evidence is missing or invalid.") :
            tr("The input gain changed or could not be observed during the location comparison. Repeat both positions."));
        return {};
    }
    const auto spec = request.value("points").toArray().first().toObject();
    const auto check = request.value("locationCheck").toObject();
    const auto signal = check.value("signalSettings").toObject().toVariantMap();
    if (signal.value("kind").toString() == "internal-pink-noise" && signal != testSignalSettings()) {
        fail(tr("The generator changed during the comparison. Repeat both positions with unchanged settings."));
        return {};
    }
    TimeSeriesArchive archive(QDir(root).filePath(sessionPointId),
        {QUuid(check.value("measurementSessionId").toString()), QUuid(sessionPointId),
         quint32(spec.value("sampleRate").toInt()), spec.value("pascalsPerFullScale").toDouble()});
    if (!archive.open()) {
        fail(archive.lastError());
        return {};
    }
    const auto start = archive.sourceStart();
    const auto recovery = archive.recovery();
    const auto levels = archive.levelMetrics(true);
    const double actualDuration = double(recovery.nextSample) / archive.format().sampleRate;
    if (recovery.clippedSamples) {
        fail(tr("The input clipped during this capture. Lower the test noise level, then repeat this position."));
        return {};
    }
    if (!start || start->fieldCheck || start->sourceSnapshot != spec.value("sourceSnapshot").toObject() ||
        start->sourceId != QUuid(spec.value("sourceId").toString()) ||
        start->channelCount != quint32(spec.value("channels").toInt()) ||
        start->channel != quint32(spec.value("channel").toInt()) || !archive.inputComplete() ||
        recovery.invalidSamples || recovery.uncertainIntervals ||
        actualDuration < check.value("durationSeconds").toInt() ||
        actualDuration > check.value("durationSeconds").toInt() + 1 ||
        ended.toMSecsSinceEpoch() - started.toMSecsSinceEpoch() + 1000 < actualDuration * 1000 ||
        !levels.value("leqADb").isDouble() || !levels.value("leqCDb").isDouble() ||
        !std::isfinite(levels.value("leqADb").toDouble()) || !std::isfinite(levels.value("leqCDb").toDouble())) {
        fail(tr("The capture was incomplete or shorter than %1 seconds. Repeat this position.").arg(check.value("durationSeconds").toInt()));
        return {};
    }
    double minimumA = std::numeric_limits<double>::infinity(), maximumA = -minimumA;
    double minimumC = minimumA, maximumC = maximumA;
    int stabilityWindows = 0;
    const quint32 rate = archive.format().sampleRate;
    // Intervals follow the device buffer size, so stability windows aggregate consecutive
    // intervals until they span at least one second; the first second is settling time.
    quint64 windowSamples = 0, nextSample = 0;
    double windowA = 0, windowC = 0, windowPeakA = 0, windowPeakC = 0;
    bool windowUsable = true;
    const auto closeWindow = [&]() {
        if (windowUsable && windowSamples >= rate) try {
            const auto a = EnergyAccumulator::resultFromTotals(rate, archive.format().pascalsPerFullScale,
                windowSamples, 0, 0, windowA, windowPeakA);
            const auto c = EnergyAccumulator::resultFromTotals(rate, archive.format().pascalsPerFullScale,
                windowSamples, 0, 0, windowC, windowPeakC);
            if (std::isfinite(a.leqDb) && std::isfinite(c.leqDb)) {
                minimumA = std::min(minimumA, a.leqDb);
                maximumA = std::max(maximumA, a.leqDb);
                minimumC = std::min(minimumC, c.leqDb);
                maximumC = std::max(maximumC, c.leqDb);
                ++stabilityWindows;
            }
        } catch (const std::invalid_argument &) {
        }
        windowSamples = 0;
        windowA = windowC = windowPeakA = windowPeakC = 0;
        windowUsable = true;
    };
    for (quint64 sequence = 0; sequence < recovery.chunkCount; ++sequence) {
        TimeSeriesChunk chunk;
        QString error;
        if (!TimeSeriesArchive::readChunk(QDir(root).filePath(sessionPointId + "/" +
                QString("%1.ofmts").arg(sequence, 20, 10, QChar('0'))), chunk, error)) {
            fail(error);
            return {};
        }
        for (const auto &interval : chunk.intervals) {
            if (interval.firstSample != nextSample)
                closeWindow();
            nextSample = interval.firstSample + interval.sampleCount;
            if (interval.firstSample < rate)
                continue;
            windowUsable = windowUsable && interval.a.available && interval.c.available;
            windowSamples += interval.sampleCount;
            windowA += interval.a.sumSquaredFullScale;
            windowC += interval.c.sumSquaredFullScale;
            windowPeakA = std::max(windowPeakA, double(interval.a.peakFullScale));
            windowPeakC = std::max(windowPeakC, double(interval.c.peakFullScale));
            if (windowSamples >= rate)
                closeWindow();
        }
    }
    if (stabilityWindows < 2) {
        fail(tr("The stability of the test signal could not be determined. Repeat this position."));
        return {};
    }
    const double variationA = maximumA - minimumA, variationC = maximumC - minimumC;
    if (variationA > 1.5 || variationC > 1.5) {
        const bool cWorse = variationC >= variationA;
        fail(tr("The test signal varied by %1 dB (limit 1.5 dB) in %2-weighting. Raise the test noise further above "
                "the background noise and keep it steady, then repeat this position.")
                 .arg(QString::number(cWorse ? variationC : variationA, 'f', 1), cWorse ? QStringLiteral("C") : QStringLiteral("A")));
        return {};
    }
    return {{"captureId", captureId}, {"digest", QString::fromLatin1(recovery.lastDigest.toHex())},
            {"stabilityADb", maximumA - minimumA}, {"stabilityCDb", maximumC - minimumC},
            {"manifestDigest", QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex())},
            {"position", check.value("position").toString()}, {"locationName", check.value("locationName").toString()},
            {"durationSeconds", check.value("durationSeconds").toInt()}, {"observedSeconds", actualDuration},
            {"signalSettings", check.value("signalSettings").toObject().toVariantMap()},
            {"sourceSnapshot", spec.value("sourceSnapshot").toObject().toVariantMap()},
            {"baselineId", check.value("baselineId").toString()},
            {"leqADb", levels.value("leqADb").toDouble()}, {"leqCDb", levels.value("leqCDb").toDouble()},
            {"startedUtc", manifest.value("startedUtc").toString()},
            {"endedUtc", manifest.value("updatedUtc").toString()}};
}

QVariantMap Workspace::applyCapturedLocation(const QString &sessionPointId, const QString &baselineId,
                                           const QString &targetId, bool confirmed)
{
    clearError();
    if (!m_ready || !m_locationAdjuster || !confirmed) {
        fail(tr("Confirm the measured location correction with an available source."));
        return {};
    }
    const auto baseline = inspectLocationCheck(sessionPointId, baselineId);
    if (baseline.isEmpty())
        return {};
    const auto target = inspectLocationCheck(sessionPointId, targetId);
    if (target.isEmpty())
        return {};
    if (baseline.value("position") != "measurement" || target.value("position") != "target" ||
        target.value("baselineId").toString() != baselineId ||
        baseline.value("signalSettings") != target.value("signalSettings") ||
        baseline.value("sourceSnapshot") != target.value("sourceSnapshot") ||
        baseline.value("durationSeconds") != target.value("durationSeconds") ||
        QDateTime::fromString(target.value("startedUtc").toString(), Qt::ISODateWithMs) <=
            QDateTime::fromString(baseline.value("startedUtc").toString(), Qt::ISODateWithMs) ||
        QDateTime::fromString(target.value("startedUtc").toString(), Qt::ISODateWithMs) <
            QDateTime::fromString(baseline.value("endedUtc").toString(), Qt::ISODateWithMs)) {
        fail(tr("Use the two ordered captures with identical source and test-signal settings."));
        return {};
    }
    const QJsonObject location{{"enabled", true}, {"method", "transfer"},
        {"measurementLocation", baseline.value("locationName").toString()},
        {"referenceLocationA", target.value("locationName").toString()},
        {"referenceLocationC", target.value("locationName").toString()},
        {"correctionADb", target.value("leqADb").toDouble() - baseline.value("leqADb").toDouble()},
        {"correctionCDb", target.value("leqCDb").toDouble() - baseline.value("leqCDb").toDouble()},
        {"evidence", baselineId + " / " + targetId},
        {"captures", QJsonArray{QJsonObject::fromVariantMap(baseline), QJsonObject::fromVariantMap(target)}}};
    return updateLocationCorrection(sessionPointId, location,
                                      QJsonObject::fromVariantMap(baseline.value("sourceSnapshot").toMap()));
}

QVariantMap Workspace::setLocationEnabled(const QString &sessionPointId, bool enabled)
{
    clearError();
    QSqlQuery query(m_database);
    query.prepare("SELECT snapshot FROM session_points WHERE id=?");
    query.addBindValue(sessionPointId);
    if (!m_ready || !query.exec() || !query.next()) {
        fail(tr("Select a prepared location with measured correction evidence."));
        return {};
    }
    const auto snapshot = QJsonDocument::fromJson(query.value(0).toString().toUtf8()).object();
    const auto source = snapshot.value("chain").toObject().value("sourceSnapshot").toObject();
    auto location = source.value("locationCorrection").toObject();
    if (location.value("method") != "transfer" || location.value("captures").toArray().size() != 2) {
        fail(tr("Determine the location correction before enabling it."));
        return {};
    }
    location["enabled"] = enabled;
    return updateLocationCorrection(sessionPointId, location, source);
}

QVariantMap Workspace::updateLocationCorrection(const QString &sessionPointId, const QJsonObject &location,
                                                const QJsonObject &expectedSource)
{
    const auto problem = Assessment::validateAudienceLocation(location);
    if (!m_ready || !m_locationAdjuster || !problem.isEmpty()) {
        fail(problem.isEmpty() ? tr("The source location binding is unavailable.") : problem);
        return {};
    }
    QJsonObject originalSource, adjustedSource;
    QString sourceId, sessionId;
    bool adjusted = false;
    const bool saved = transact([&]() {
        QSqlQuery query(m_database);
        query.prepare("SELECT s.id,s.job_id,s.state,p.point_id,p.snapshot "
                      "FROM session_points p JOIN sessions s ON s.id=p.session_id WHERE p.id=?");
        query.addBindValue(sessionPointId);
        if (!query.exec() || !query.next())
            return fail(tr("Cannot read the location preparation."));
        sessionId = query.value(0).toString();
        if (query.value(2).toString() != "preparing" || !requireUnrecordedPreparation(sessionId))
            return fail(tr("Only an unused preparation can receive a location correction."));
        auto snapshot = QJsonDocument::fromJson(query.value(4).toString().toUtf8()).object();
        auto chain = snapshot.value("chain").toObject();
        originalSource = chain.value("sourceSnapshot").toObject();
        if (originalSource != expectedSource)
            return fail(tr("The captured source no longer matches this preparation."));
        sourceId = snapshot.value("sourceId").toString();
        const auto jobId = query.value(1).toString();
        const auto pointId = query.value(3).toString();
        query.finish();
        query.prepare("SELECT chain FROM points WHERE id=? AND job_id=?");
        query.addBindValue(pointId);
        query.addBindValue(jobId);
        if (!query.exec() || !query.next() ||
            QJsonDocument::fromJson(query.value(0).toString().toUtf8()).object() != chain)
            return fail(tr("The job location changed. Do not overwrite its newer setup."));
        query.finish();
        QString error;
        if (!m_locationAdjuster(sourceId, originalSource, location, adjustedSource, error))
            return fail(tr("Cannot apply the measured source correction: %1").arg(error));
        adjusted = true;
        auto expected = originalSource;
        expected["locationCorrection"] = location;
        if (adjustedSource != expected)
            return fail(tr("The source changed unexpectedly during location adjustment."));
        chain["sourceSnapshot"] = adjustedSource;
        chain["audienceLocation"] = locationSnapshot(location, snapshot.value("name").toString());
        snapshot["chain"] = chain;
        const auto chainText = QString::fromUtf8(QJsonDocument(chain).toJson(QJsonDocument::Compact));
        query.prepare("UPDATE points SET chain=? WHERE id=? AND job_id=?");
        query.addBindValue(chainText);
        query.addBindValue(pointId);
        query.addBindValue(jobId);
        if (!query.exec() || query.numRowsAffected() != 1)
            return fail(tr("Cannot save the measured location correction."));
        query.prepare("UPDATE session_points SET snapshot=? WHERE id=?");
        query.addBindValue(QString::fromUtf8(QJsonDocument(snapshot).toJson(QJsonDocument::Compact)));
        query.addBindValue(sessionPointId);
        if (!query.exec() || query.numRowsAffected() != 1)
            return fail(tr("Cannot save the measured location correction."));
        return appendEvent(jobId, "location-correction-applied",
            {{"sessionId", sessionId}, {"sessionPointId", sessionPointId},
             {"oldSourceSnapshot", originalSource}, {"newSourceSnapshot", adjustedSource}, {"location", location}});
    });
    if (!saved) {
        if (adjusted) {
            const auto savedError = m_lastError;
            QJsonObject restored;
            QString error;
            if (!m_locationAdjuster(sourceId, adjustedSource, originalSource.value("locationCorrection").toObject(),
                                    restored, error) || restored != originalSource)
                fail(tr("%1\nCannot restore the original source correction: %2").arg(savedError, error));
        }
        return {};
    }
    if (!reload())
        return {};
    for (const auto &value : m_sessions)
        if (value.toMap().value("id").toString() == sessionId)
            return value.toMap();
    fail(tr("Cannot reload the measurement."));
    return {};
}

QVariantMap Workspace::inspectGuidedCapture(const QString &sessionPointId, const QString &directory,
                                            bool post, QVariantMap &documentation)
{
    const auto preview = inspectCapturedCheck(sessionPointId, directory, post);
    if (preview.isEmpty())
        return {};
    QSqlQuery query(m_database);
    query.prepare("SELECT s.operator,p.snapshot FROM session_points p JOIN sessions s ON s.id=p.session_id WHERE p.id=?");
    query.addBindValue(sessionPointId);
    if (!query.exec() || !query.next()) {
        fail(tr("Cannot read the guided check's operator and calibrator."));
        return {};
    }
    const auto snapshot = QJsonDocument::fromJson(query.value(1).toString().toUtf8()).object();
    QFile manifest(QDir(QFileInfo(directory).absolutePath()).filePath("session.json"));
    if (!manifest.open(QIODevice::ReadOnly) || manifest.size() > 1024 * 1024) {
        fail(tr("Cannot read the guided capture's start time."));
        return {};
    }
    const auto root = QJsonDocument::fromJson(manifest.readAll()).object();
    const auto request = root.value("request").toObject();
    const auto started = QDateTime::fromString(root.value("startedUtc").toString(), Qt::ISODateWithMs);
    const auto ended = QDateTime::fromString(root.value("updatedUtc").toString(), Qt::ISODateWithMs);
    const auto managedPath = QDir(QFileInfo(m_databasePath).absolutePath()).filePath(
        "worker/recordings/" + root.value("sessionId").toString() + "/" + sessionPointId);
    if (manifest.error() != QFileDevice::NoError || root.value("state") != "stopped" ||
        root.value("schema") != 1 || root.value("kind") != "unvalidated-recording" ||
        !QFileInfo(managedPath).isDir() || QFileInfo(directory).isSymLink() || QFileInfo(manifest.fileName()).isSymLink() ||
        QFileInfo(directory).canonicalFilePath() != QFileInfo(managedPath).canonicalFilePath() ||
        !started.isValid() || !ended.isValid() || !root.value("startedUtc").toString().endsWith('Z') ||
        !root.value("updatedUtc").toString().endsWith('Z') || ended > QDateTime::currentDateTimeUtc() ||
        ended.toMSecsSinceEpoch() - started.toMSecsSinceEpoch() + 1000 < preview.value("durationSeconds").toDouble() * 1000 ||
        request.value("fieldCheck").toObject().value("measurementSessionId").toString() !=
            preview.value("evidence").toMap().value("session").toString() ||
        root.value("sessionId") != request.value("sessionId")) {
        fail(tr("The guided capture manifest does not match this check."));
        return {};
    }
    QSqlQuery requested(m_database);
    requested.prepare("SELECT payload FROM events WHERE kind='acoustic-check-requested' AND "
                      "job_id=(SELECT job_id FROM sessions WHERE id=?)");
    requested.addBindValue(preview.value("evidence").toMap().value("session"));
    if (!requested.exec()) {
        fail(tr("Cannot verify the guided capture request."));
        return {};
    }
    bool matched = false;
    while (requested.next()) {
        const auto payload = QJsonDocument::fromJson(requested.value(0).toString().toUtf8()).object();
        matched |= payload.value("sessionPointId") == QJsonValue(sessionPointId) &&
                   payload.value("request").toObject() == request;
    }
    if (!matched || requested.lastError().isValid()) {
        fail(tr("The guided capture must match its journaled request."));
        return {};
    }
    const auto duration = request.value("fieldCheck").toObject().value("durationSeconds");
    if (!duration.isDouble() || duration != QJsonValue(duration.toInt()) ||
        duration.toInt() < 3 || duration.toInt() > 300) {
        fail(tr("The guided capture request has an invalid duration."));
        return {};
    }
    if (!std::isfinite(preview.value("durationSeconds").toDouble()) ||
        preview.value("durationSeconds").toDouble() < duration.toDouble()) {
        fail(tr("The calibration check stopped before its selected duration. Measure again."));
        return {};
    }
    const auto gainStatus = inputGainObservationStatus(root, sessionPointId);
    if (gainStatus != CalibrationInputGainStatus::Consistent) {
        fail(gainStatus == CalibrationInputGainStatus::Invalid ?
            tr("The calibration capture's input-gain monitoring evidence is missing or invalid.") :
            tr("The input gain changed or could not be observed throughout the calibration. Measure again."));
        return {};
    }
    documentation = {{"operatorName", query.value(0).toString()},
        {"calibrator", snapshot.value("chain").toObject().value("calibrator").toString()},
        {"evidenceReference", root.value("sessionId").toString()},
        {"observedUtc", root.value("startedUtc").toString()}, {"confirmedForThisMeasurement", true}};
    return preview;
}

QVariantMap Workspace::inspectGuidedCheck(const QString &sessionPointId, const QString &directory, bool post)
{
    QVariantMap documentation;
    return inspectGuidedCapture(sessionPointId, directory, post, documentation);
}

bool Workspace::recordGuidedCheck(const QString &sessionPointId, const QString &directory,
                                 const QString &expectedDigest, bool post)
{
    QVariantMap documentation;
    if (inspectGuidedCapture(sessionPointId, directory, post, documentation).isEmpty())
        return false;
    return recordCapturedCheck(sessionPointId, directory, expectedDigest, documentation, post, true);
}

void Workspace::setAcousticGainAdjuster(const AcousticGainAdjuster &adjuster)
{
    m_acousticGainAdjuster = adjuster;
}

QVariantMap Workspace::applyCapturedGain(const QString &sessionPointId, const QString &checkId, bool confirmed)
{
    clearError();
    if (!m_ready || !m_acousticGainAdjuster || !confirmed) {
        fail(tr("Confirm an explicit adjustment of the existing source gain with a ready source binding."));
        return {};
    }
    QJsonObject originalSource, adjustedSource;
    QString sourceId, sessionId;
    bool adjusted = false;
    const bool saved = transact([&]() {
        QSqlQuery query(m_database);
        query.prepare("SELECT s.id,s.job_id,s.state,p.point_id,p.snapshot,f.observation "
                      "FROM session_points p JOIN sessions s ON s.id=p.session_id "
                      "JOIN field_checks f ON f.session_point_id=p.id WHERE p.id=? AND f.id=?");
        query.addBindValue(sessionPointId);
        query.addBindValue(checkId);
        if (!query.exec() || !query.next())
            return fail(tr("Cannot read the documented acoustic pre-check: %1").arg(query.lastError().text()));
        sessionId = query.value(0).toString();
        if (query.value(2).toString() != "preparing" || !requireUnrecordedPreparation(sessionId))
            return fail(tr("Only an unused preparation can receive an acoustic gain adjustment."));
        QJsonParseError snapshotError, observationError;
        const auto snapshotDoc = QJsonDocument::fromJson(query.value(4).toString().toUtf8(), &snapshotError);
        const auto observationDoc = QJsonDocument::fromJson(query.value(5).toString().toUtf8(), &observationError);
        if (snapshotError.error != QJsonParseError::NoError || !snapshotDoc.isObject() ||
            observationError.error != QJsonParseError::NoError || !observationDoc.isObject())
            return fail(tr("The acoustic observation or chain snapshot is damaged."));
        auto snapshot = snapshotDoc.object();
        auto outdated = snapshot.value("outdatedCheckIds").toArray();
        if (outdated.contains(QJsonValue(checkId)))
            return fail(tr("This check was made before the last gain change. Calibrate again."));
        const auto observation = observationDoc.object();
        const auto evidence = observation.value("evidence").toObject();
        if (observation.value("kind") != QJsonValue("captured-observation") ||
            observation.value("phase") != QJsonValue("pre") ||
            observation.value("inputComplete") != QJsonValue(true) ||
            observation.value("levelsAvailable") != QJsonValue(true) ||
            observation.value("stabilityAvailable") != QJsonValue(true) ||
            !evidence.value("deviationDb").isDouble() ||
            !evidence.value("stabilityRangeDb").isDouble() ||
            evidence.value("stabilityRangeDb").toDouble() > 0.5)
            return fail(tr("A complete, unclipped captured pre-check with at least two valid one-second stability windows is required."));
        auto chain = snapshot.value("chain").toObject();
        originalSource = chain.value("sourceSnapshot").toObject();
        sourceId = snapshot.value("sourceId").toString();
        if (!originalSource.value("gain").isDouble() ||
            acousticChain(observation.value("sourceSnapshot").toObject()) != acousticChain(originalSource) ||
            !observation.value("pascalsPerFullScale").isDouble())
            return fail(tr("The documented observation must match the exact prepared source and pressure scale."));
        const auto scale = observation.value("pascalsPerFullScale").toDouble() *
                           std::pow(10.0, -evidence.value("deviationDb").toDouble() / 20.0);
        const auto gain = math::Calibration::gainDbFromPressureScale(scale);
        if (!std::isfinite(scale) || scale <= 0 || !std::isfinite(gain) || gain < -90 || gain > 90)
            return fail(tr("The observed acoustic adjustment is outside the source gain range (-90 to 90 dB)."));
        const auto jobId = query.value(1).toString();
        const auto pointId = query.value(3).toString();
        query.finish();
        // Every pre-check of this point was made with the old gain and no longer documents the chain.
        query.prepare("SELECT id,observation FROM field_checks WHERE session_point_id=? ORDER BY rowid");
        query.addBindValue(sessionPointId);
        if (!query.exec())
            return fail(tr("Cannot read the earlier calibration checks: %1").arg(query.lastError().text()));
        QJsonArray newlyOutdated;
        while (query.next()) {
            const auto id = query.value(0).toString();
            const auto check = QJsonDocument::fromJson(query.value(1).toString().toUtf8()).object();
            if (check.value("phase") == QJsonValue("pre") && !outdated.contains(QJsonValue(id))) {
                outdated.append(id);
                newlyOutdated.append(id);
            }
        }
        query.finish();
        query.prepare("SELECT chain FROM points WHERE id=? AND job_id=?");
        query.addBindValue(pointId);
        query.addBindValue(jobId);
        if (!query.exec() || !query.next() ||
            QJsonDocument::fromJson(query.value(0).toString().toUtf8()).object() != chain)
            return fail(tr("The job point changed; do not overwrite its newer measurement chain."));
        query.finish();
        QString error;
        const bool verified = observation.value("timeProvenance") ==
            QJsonValue("worker-system-clock-not-independent-clock-validation");
        const auto originalCalibration = originalSource.value("hardwareInputGainCalibrationSnapshot").toObject();
        if (!m_acousticGainAdjuster(sourceId, originalSource, gain, verified, originalCalibration,
                                    adjustedSource, error))
            return fail(tr("Cannot adjust the existing Measurement source: %1").arg(error));
        adjusted = true;
        const auto expectedSource = expectedAcousticGainAdjustment(originalSource, adjustedSource, verified);
        if (adjustedSource != expectedSource || !adjustedSource.value("gain").isDouble() ||
            std::abs(adjustedSource.value("gain").toDouble() - gain) > 0.001)
            return fail(tr("The source changed unexpectedly during the acoustic gain adjustment."));
        chain["sourceSnapshot"] = adjustedSource;
        const auto appliedScale = math::Calibration::pressureScaleFromGainDb(adjustedSource.value("gain").toDouble());
        chain["acousticCalibration"] = QJsonObject{
            {"checkId", checkId}, {"capturedDigest", observation.value("capturedDigest")},
            {"referenceDb", observation.value("referenceDb")}, {"frequencyHz", observation.value("frequencyHz")},
            {"pascalsPerFullScale", appliedScale}, {"assessment", "unassessed"}, {"requiresControlCheck", true}};
        const auto chainText = QString::fromUtf8(QJsonDocument(chain).toJson(QJsonDocument::Compact));
        query.prepare("UPDATE points SET chain=? WHERE id=? AND job_id=?");
        query.addBindValue(chainText);
        query.addBindValue(pointId);
        query.addBindValue(jobId);
        if (!query.exec() || query.numRowsAffected() != 1)
            return fail(tr("Cannot retain the adjusted measurement chain: %1").arg(query.lastError().text()));
        snapshot["chain"] = chain;
        snapshot["outdatedCheckIds"] = outdated;
        query.prepare("UPDATE session_points SET snapshot=? WHERE id=?");
        query.addBindValue(QString::fromUtf8(QJsonDocument(snapshot).toJson(QJsonDocument::Compact)));
        query.addBindValue(sessionPointId);
        if (!query.exec() || query.numRowsAffected() != 1)
            return fail(tr("Cannot retain the adjusted measurement chain: %1").arg(query.lastError().text()));
        return appendEvent(jobId, "acoustic-gain-adjusted",
                           {{"sessionId", sessionId}, {"sessionPointId", sessionPointId}, {"checkId", checkId},
                            {"oldGainDb", originalSource.value("gain")}, {"newGainDb", adjustedSource.value("gain")},
                            {"outdatedCheckIds", newlyOutdated}, {"oldSourceSnapshot", originalSource},
                            {"newSourceSnapshot", adjustedSource}, {"pascalsPerFullScale", appliedScale},
                            {"reason", "Explicit gain adjustment; earlier pre-checks are outdated; repeat pre-check required."}});
    });
    if (!saved) {
        if (adjusted) {
            const auto savedError = m_lastError;
            QString error;
            QJsonObject restored;
            if (!m_acousticGainAdjuster(sourceId, adjustedSource, originalSource.value("gain").toDouble(), false,
                    originalSource.value("hardwareInputGainCalibrationSnapshot").toObject(), restored, error) ||
                restored != originalSource)
                fail(tr("%1\nThe source gain could not be restored: %2. Inspect the source before continuing.")
                     .arg(savedError, error));
        }
        return {};
    }
    if (!reload())
        return {};
    for (const auto &value : m_sessions) {
        const auto session = value.toMap();
        if (session.value("id").toString() == sessionId)
            return session;
    }
    fail(tr("Cannot reload the measurement."));
    return {};
}

QVariantMap Workspace::inspectCapturedPreCheck(const QString &sessionPointId, const QString &directory)
{
    return inspectCapturedCheck(sessionPointId, directory, false);
}

QVariantMap Workspace::inspectCapturedPostCheck(const QString &sessionPointId, const QString &directory)
{
    return inspectCapturedCheck(sessionPointId, directory, true);
}

QVariantMap Workspace::inspectCapturedCheck(const QString &sessionPointId, const QString &directory, bool post)
{
    clearError();
    if (!m_ready) {
        fail(tr("The workspace is not ready."));
        return {};
    }
    if (directory.trimmed().isEmpty()) {
        fail(tr("Select a local capture archive directory."));
        return {};
    }
    QSqlQuery point(m_database);
    point.prepare("SELECT s.id,s.state,p.snapshot,s.profile FROM session_points p "
                  "JOIN sessions s ON s.id=p.session_id WHERE p.id=?");
    point.addBindValue(sessionPointId);
    if (!point.exec()) {
        fail(tr("Cannot read the session measurement chain: %1").arg(point.lastError().text()));
        return {};
    }
    if (!point.next() || point.value(1).toString() != "preparing") {
        fail(tr("Captured checks require an existing measurement preparation."));
        return {};
    }
    const auto sessionId = QUuid(point.value(0).toString());
    QJsonObject recordedPoint;
    if (post) {
        QJsonObject recording;
        if (!readSessionEvent(point.value(0).toString(), "session-recording-imported", recording))
            return {};
        if (recording.isEmpty()) {
            fail(tr("Verify the stopped recording before documenting its post-check."));
            return {};
        }
        for (const auto &value : recording.value("points").toArray())
            if (value.toObject().value("id") == QJsonValue(sessionPointId))
                recordedPoint = value.toObject();
        if (recordedPoint.isEmpty()) {
            fail(tr("The post-check point is missing from the verified recording evidence."));
            return {};
        }
    } else if (!requireUnrecordedPreparation(point.value(0).toString())) {
        return {};
    }
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(point.value(2).toString().toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        fail(tr("The session measurement-chain snapshot is damaged."));
        return {};
    }
    const auto snapshot = document.object();
    const auto chain = snapshot.value("chain").toObject();
    const auto requiredScale = post ? recordedPoint.value("pascalsPerFullScale").toDouble() :
        chain.value("acousticCalibration").toObject().value("pascalsPerFullScale").toDouble();
    if ((post || chain.contains("acousticCalibration")) && (!std::isfinite(requiredScale) || requiredScale <= 0)) {
        fail(tr("The retained acoustic calibration pressure factor is invalid."));
        return {};
    }
    const auto profile = QJsonDocument::fromJson(point.value(3).toString().toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !profile.isObject()) {
        fail(tr("The session rule profile is damaged."));
        return {};
    }
    return inspectAcousticArchive(directory, sessionId.toString(QUuid::WithoutBraces), sessionPointId,
        snapshot.value("sourceId").toString(), chain.value("sourceSnapshot").toObject(), post, requiredScale,
        profile.object(), chain.value("audienceLocation").toObject());
}

QVariantMap Workspace::inspectAcousticArchive(const QString &directory, const QString &sessionId,
                                              const QString &pointId, const QString &sourceId,
                                              const QJsonObject &source, bool post, double requiredScale,
                                              const QJsonObject &profile, const QJsonObject &location)
{
    TimeSeriesChunk first;
    QString error;
    if (!TimeSeriesArchive::readChunk(QDir(directory).filePath("00000000000000000000.ofmts"), first, error)) {
        fail(tr("Cannot inspect captured check: %1").arg(error));
        return {};
    }
    if (!validateMeasurementInputRate(QJsonValue(double(first.format.sampleRate))))
        return {};
    if (first.format.sessionId != QUuid(sessionId) || first.format.sessionPointId != QUuid(pointId)) {
        fail(tr("The archive belongs to a different measurement or session point."));
        return {};
    }
    if (requiredScale != 0 && first.format.pascalsPerFullScale != requiredScale) {
        fail(tr("The check must retain the measurement's pressure factor."));
        return {};
    }
    TimeSeriesArchive archive(directory, first.format);
    if (!archive.open()) {
        fail(archive.lastError());
        return {};
    }
    const auto start = archive.sourceStart();
    const auto check = archive.fieldCheck();
    const auto phase = post ? FieldCheckConfiguration::Phase::Post : FieldCheckConfiguration::Phase::Pre;
    if (!start || !check || check->configuration.phase != phase ||
        !start->fieldCheck || start->fieldCheck->phase != phase) {
        fail(tr("A finalized captured check with the requested pre/post phase is required."));
        return {};
    }
    if (start->sourceId != QUuid(sourceId) || acousticChain(start->sourceSnapshot) != acousticChain(source)) {
        fail(tr("The captured source configuration does not match this measurement's immutable chain."));
        return {};
    }
    const auto evidence = archive.fieldCheckEvidence();
    const auto bytes = QJsonDocument(evidence).toJson(QJsonDocument::Compact);
    QVariantMap preview{{"digest", QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex())},
            {"evidence", evidence.toVariantMap()}, {"durationSeconds", check->energy.durationSeconds},
            {"inputComplete", archive.inputComplete()}, {"levelsAvailable", check->levelsAvailable},
            {"stabilityAvailable", check->stabilityAvailable},
            {"referenceDb", check->configuration.referenceDb}, {"frequencyHz", check->configuration.nominalFrequencyHz},
            {"sourceId", start->sourceId.toString(QUuid::WithoutBraces)},
            {"sourceSnapshot", start->sourceSnapshot.toVariantMap()},
            {"channel", start->channel}, {"channels", start->channelCount},
            {"sampleRate", first.format.sampleRate}, {"pascalsPerFullScale", first.format.pascalsPerFullScale}};
    if (!post && archive.inputComplete() && check->levelsAvailable && check->stabilityAvailable) {
        const auto scale = first.format.pascalsPerFullScale * std::pow(10.0, -check->deviationDb / 20.0);
        const auto gain = math::Calibration::gainDbFromPressureScale(scale);
        if (std::isfinite(gain) && gain >= -90 && gain <= 90) {
            preview["suggestedGainDb"] = gain;
            // The calibrator fixes the clip level, so the range is shown before the correction is applied.
            preview["measurementRange"] = Assessment::measurementRange(profile, location, scale).toVariantMap();
        }
    }
    return preview;
}

void Workspace::setCalibrationSourceResolver(const RecordingSourceResolver &resolver)
{
    m_calibrationSourceResolver = resolver;
}

QVariantMap Workspace::prepareSourceAcousticCheck(const QString &sourceId, double referenceDb,
                                                  double frequencyHz, int durationSeconds)
{
    clearError();
    if (!m_ready || !m_sourceSnapshotReader || !m_calibrationSourceResolver ||
        QUuid(sourceId).isNull() || QUuid(sourceId).toString(QUuid::WithoutBraces) != sourceId ||
        durationSeconds < 3 || durationSeconds > 300) {
        fail(tr("Select an available local Measurement source and a 3-300 second calibration."));
        return {};
    }
    QJsonObject source, binding;
    QString error;
    if ((m_sourceActivityGuard && !m_sourceActivityGuard(sourceId, error)) ||
        !m_sourceSnapshotReader(sourceId, source, error) ||
        !m_calibrationSourceResolver(sourceId, source, binding, error)) {
        fail(tr("Cannot bind the source for calibration: %1").arg(error));
        return {};
    }
    const FieldCheckConfiguration configuration{FieldCheckConfiguration::Phase::Pre, referenceDb, frequencyHz};
    const auto gain = source.value("gain");
    if (!validateMeasurementInputRate(binding.value("sampleRate")))
        return {};
    if (!gain.isDouble() || !std::isfinite(gain.toDouble()) || gain.toDouble() < -90 || gain.toDouble() > 90 ||
        !configuration.isValid(binding.value("sampleRate").toInt())) {
        fail(tr("A finite reference level, valid frequency and usable source gain are required."));
        return {};
    }
    const auto captureId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    binding["id"] = sourceId;
    binding["sourceId"] = sourceId;
    binding["sourceSnapshot"] = source;
    binding["pascalsPerFullScale"] = math::Calibration::pressureScaleFromGainDb(gain.toDouble());
    const QJsonObject request{{"sessionId", captureId}, {"operatorName", tr("Source calibration (operator not documented)")},
        {"confirmedUnvalidated", true}, {"points", QJsonArray{binding}},
        {"fieldCheck", QJsonObject{{"measurementSessionId", captureId}, {"phase", "pre"},
            {"referenceDb", referenceDb}, {"nominalFrequencyHz", frequencyHz},
            {"durationSeconds", durationSeconds}, {"pressureScaleProvenance", "existing-osm-spl-gain"}}}};
    if (QJsonDocument(request).toJson(QJsonDocument::Compact).size() + 1024 > inputprotocol::MaximumControlBytes) {
        fail(tr("The acoustic source snapshot is too large for a worker request."));
        return {};
    }
    m_sourceAcousticRequests.insert(sourceId, request);
    return request.toVariantMap();
}

QVariantMap Workspace::inspectSourceAcousticCheck(const QString &sourceId, const QString &captureId)
{
    clearError();
    const auto request = m_sourceAcousticRequests.value(sourceId);
    if (!m_ready || request.isEmpty() || request.value("sessionId") != QJsonValue(captureId)) {
        fail(tr("This source calibration is no longer current. Measure again."));
        return {};
    }
    const auto root = QDir(QFileInfo(m_databasePath).absolutePath()).filePath("worker/recordings/" + captureId);
    const auto directory = QDir(root).filePath(sourceId);
    QFile manifestFile(QDir(root).filePath("session.json"));
    if (QFileInfo(root).isSymLink() || QFileInfo(directory).isSymLink() ||
        QFileInfo(manifestFile.fileName()).isSymLink() || !manifestFile.open(QIODevice::ReadOnly) ||
        manifestFile.size() > 1024 * 1024) {
        fail(tr("Cannot read the managed source calibration capture."));
        return {};
    }
    const auto manifest = QJsonDocument::fromJson(manifestFile.readAll()).object();
    const auto started = QDateTime::fromString(manifest.value("startedUtc").toString(), Qt::ISODateWithMs);
    const auto ended = QDateTime::fromString(manifest.value("updatedUtc").toString(), Qt::ISODateWithMs);
    if (manifestFile.error() != QFileDevice::NoError || manifest.value("schema") != 1 ||
        manifest.value("kind") != "unvalidated-recording" || manifest.value("state") != "stopped" ||
        manifest.value("sessionId") != QJsonValue(captureId) || manifest.value("request").toObject() != request ||
        !started.isValid() || !ended.isValid() || !manifest.value("startedUtc").toString().endsWith('Z') ||
        !manifest.value("updatedUtc").toString().endsWith('Z') || ended < started ||
        ended > QDateTime::currentDateTimeUtc()) {
        fail(tr("A complete, stopped capture matching the source calibration request is required."));
        return {};
    }
    const auto gainStatus = inputGainObservationStatus(manifest, sourceId);
    if (gainStatus != CalibrationInputGainStatus::Consistent) {
        fail(gainStatus == CalibrationInputGainStatus::Invalid ?
            tr("The calibration capture's input-gain monitoring evidence is missing or invalid.") :
            tr("The input gain changed or could not be observed throughout the calibration. Measure again."));
        return {};
    }
    const auto spec = request.value("points").toArray().first().toObject();
    const auto check = request.value("fieldCheck").toObject();
    const auto preview = inspectAcousticArchive(directory, captureId, sourceId, sourceId,
        spec.value("sourceSnapshot").toObject(), false, spec.value("pascalsPerFullScale").toDouble());
    if (preview.isEmpty())
        return {};
    const auto duration = preview.value("durationSeconds").toDouble();
    if (!std::isfinite(duration) || duration < check.value("durationSeconds").toDouble() ||
        ended.toMSecsSinceEpoch() - started.toMSecsSinceEpoch() + 1000 < duration * 1000 ||
        preview.value("referenceDb").toDouble() != check.value("referenceDb").toDouble() ||
        preview.value("frequencyHz").toDouble() != check.value("nominalFrequencyHz").toDouble() ||
        preview.value("sampleRate").toInt() != spec.value("sampleRate").toInt() ||
        preview.value("channel").toInt() != spec.value("channel").toInt() ||
        preview.value("channels").toInt() != spec.value("channels").toInt()) {
        fail(tr("The calibration capture does not match the requested reference, input or duration. Measure again."));
        return {};
    }
    return preview;
}

bool Workspace::applySourceAcousticGain(const QString &sourceId, const QString &captureId,
                                        const QString &expectedDigest, bool confirmed, bool keepExistingGain)
{
    clearError();
    if (!confirmed || !m_acousticGainAdjuster || !m_calibrationSourceResolver)
        return fail(tr("Confirm the source gain adjustment after inspecting the calibration."));
    const auto preview = inspectSourceAcousticCheck(sourceId, captureId);
    if (preview.isEmpty())
        return false;
    if (expectedDigest.isEmpty() || preview.value("digest").toString() != expectedDigest ||
        !preview.value("inputComplete").toBool() || !preview.value("levelsAvailable").toBool() ||
        !preview.value("stabilityAvailable").toBool() ||
        preview.value("evidence").toMap().value("stabilityRangeDb").toDouble() > 0.5 ||
        !preview.contains("suggestedGainDb"))
        return fail(tr("A complete, unclipped and stable calibration matching the inspected result is required."));
    bool deviationOk = false;
    const auto deviation = preview.value("evidence").toMap().value("deviationDb").toDouble(&deviationOk);
    if (keepExistingGain && (!deviationOk || !std::isfinite(deviation) || std::abs(deviation) >= 0.1))
        return fail(tr("The measured deviation requires a gain adjustment."));
    const auto spec = m_sourceAcousticRequests.value(sourceId).value("points").toArray().first().toObject();
    const auto original = spec.value("sourceSnapshot").toObject();
    QJsonObject binding, adjusted;
    QString error;
    if ((m_sourceActivityGuard && !m_sourceActivityGuard(sourceId, error)) ||
        !m_calibrationSourceResolver(sourceId, original, binding, error))
        return fail(tr("The source changed or is in use. Repeat calibration: %1").arg(error));
    for (const auto *key : {"device", "channel", "channels", "sampleRate"})
        if (binding.value(key) != spec.value(key))
            return fail(tr("The source input changed. Repeat calibration."));
    const auto gain = keepExistingGain ? original.value("gain").toDouble() :
                                         preview.value("suggestedGainDb").toDouble();
    if (!m_acousticGainAdjuster(sourceId, original, gain, true,
            original.value("hardwareInputGainCalibrationSnapshot").toObject(), adjusted, error))
        return fail(tr("Cannot adjust the existing Measurement source: %1").arg(error));
    const auto expected = expectedAcousticGainAdjustment(original, adjusted, true);
    if (adjusted != expected || !adjusted.value("gain").isDouble() ||
        !std::isfinite(adjusted.value("gain").toDouble()) ||
        std::abs(adjusted.value("gain").toDouble() - gain) > 0.001) {
        QJsonObject restored;
        if (!m_acousticGainAdjuster(sourceId, adjusted, original.value("gain").toDouble(), false,
                original.value("hardwareInputGainCalibrationSnapshot").toObject(), restored, error) ||
            restored != original)
            return fail(tr("Calibration changed the source unexpectedly and its gain could not be restored: %1").arg(error));
        return fail(tr("Calibration changed the source unexpectedly. The original gain was restored."));
    }
    m_sourceAcousticRequests.remove(sourceId);
    return true;
}

bool Workspace::recordCapturedPreCheck(const QString &sessionPointId, const QString &directory,
                                      const QString &expectedDigest, const QVariantMap &documentation)
{
    return recordCapturedCheck(sessionPointId, directory, expectedDigest, documentation, false);
}

bool Workspace::recordCapturedPostCheck(const QString &sessionPointId, const QString &directory,
                                       const QString &expectedDigest, const QVariantMap &documentation)
{
    return recordCapturedCheck(sessionPointId, directory, expectedDigest, documentation, true);
}

bool Workspace::recordCapturedCheck(const QString &sessionPointId, const QString &directory,
                                   const QString &expectedDigest, const QVariantMap &documentation, bool post,
                                   bool capturedTime)
{
    clearError();
    for (const auto *key : {"operatorName", "calibrator", "evidenceReference"}) {
        if (documentation.value(key).toString().trimmed().isEmpty())
            return fail(tr("An operator, calibrator identification and protocol reference are required."));
    }
    if (documentation.value("confirmedForThisMeasurement").metaType().id() != QMetaType::Bool ||
        !documentation.value("confirmedForThisMeasurement").toBool())
        return fail(tr("Confirm that this acoustic check was performed for this individual measurement."));
    const auto observed = QDateTime::fromString(documentation.value("observedUtc").toString(), Qt::ISODateWithMs);
    if (!observed.isValid() || observed.timeSpec() == Qt::LocalTime)
        return fail(tr("The observation time must include a UTC offset."));
    const auto checkId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (!transact([&]() {
        const auto inspected = inspectCapturedCheck(sessionPointId, directory, post);
        if (inspected.isEmpty())
            return false;
        if (expectedDigest.isEmpty() || inspected.value("digest").toString() != expectedDigest)
            return fail(tr("The captured observation changed. Inspect it again before confirming."));
        QSqlQuery point(m_database);
        point.prepare("SELECT s.id,s.job_id,s.created_utc,p.snapshot FROM session_points p "
                      "JOIN sessions s ON s.id=p.session_id WHERE p.id=?");
        point.addBindValue(sessionPointId);
        if (!point.exec() || !point.next())
            return fail(tr("Cannot read measurement preparation: %1").arg(point.lastError().text()));
        const auto sessionId = point.value(0).toString();
        const auto jobId = point.value(1).toString();
        const auto created = QDateTime::fromString(point.value(2).toString(), Qt::ISODateWithMs);
        const auto snapshot = QJsonDocument::fromJson(point.value(3).toString().toUtf8()).object();
        if (!created.isValid() || observed < created ||
            observed.msecsTo(QDateTime::currentDateTimeUtc()) / 1000.0 < inspected.value("durationSeconds").toDouble())
            return fail(tr("The entire documented check must be after this preparation and in the past."));
        if (post) {
            QJsonObject recording;
            if (!readSessionEvent(sessionId, "session-recording-imported", recording))
                return false;
            const auto ended = QDateTime::fromString(recording.value("endedUtc").toString(), Qt::ISODateWithMs);
            if (!ended.isValid() || observed < ended)
                return fail(tr("A post-check must start after the recorded measurement ended."));
        }
        if (documentation.value("calibrator").toString().trimmed() !=
            snapshot.value("chain").toObject().value("calibrator").toString().trimmed())
            return fail(tr("The observed calibrator does not match this session's documented chain."));
        point.finish();
        QSqlQuery duplicate(m_database);
        duplicate.prepare("SELECT observation FROM field_checks WHERE session_point_id=?");
        duplicate.addBindValue(sessionPointId);
        if (!duplicate.exec())
            return fail(tr("Cannot read earlier field checks: %1").arg(duplicate.lastError().text()));
        while (duplicate.next()) {
            QJsonParseError error;
            const auto priorDocument = QJsonDocument::fromJson(duplicate.value(0).toString().toUtf8(), &error);
            if (error.error != QJsonParseError::NoError || !priorDocument.isObject())
                return fail(tr("An earlier field-check observation is damaged."));
            const auto prior = priorDocument.object();
            if (prior.value("capturedDigest").toString() == expectedDigest)
                return fail(tr("This captured observation is already documented for this measurement."));
        }
        if (duplicate.lastError().isValid())
            return fail(tr("Cannot finish reading earlier field checks: %1").arg(duplicate.lastError().text()));
        QJsonObject record = QJsonObject::fromVariantMap(inspected);
        record.remove("digest");
        record.remove("measurementRange");
        record.insert("kind", "captured-observation");
        record.insert("phase", post ? "post" : "pre");
        record.insert("capturedDigest", expectedDigest);
        record.insert("assessment", "unassessed");
        record.insert("observedUtc", observed.toUTC().toString(Qt::ISODateWithMs));
        for (const auto *key : {"operatorName", "calibrator", "evidenceReference"})
            record.insert(key, documentation.value(key).toString().trimmed());
        record.insert("timeProvenance", capturedTime ? "worker-system-clock-not-independent-clock-validation" :
                                                     "operator-declared-not-native-clock");
        record.insert("confirmedForThisMeasurement", true);
        QSqlQuery insert(m_database);
        insert.prepare("INSERT INTO field_checks(id,session_point_id,recorded_utc,observation,supersedes_id,reason) "
                       "VALUES(?,?,?,?,NULL,'')");
        insert.addBindValue(checkId);
        insert.addBindValue(sessionPointId);
        insert.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
        insert.addBindValue(QString::fromUtf8(QJsonDocument(record).toJson(QJsonDocument::Compact)));
        if (!insert.exec())
            return fail(tr("Cannot document captured check: %1").arg(insert.lastError().text()));
        return appendEvent(jobId, post ? "captured-post-check-documented" : "captured-pre-check-documented",
                           {{"sessionId", sessionId}, {"sessionPointId", sessionPointId},
                            {"checkId", checkId}, {"capturedDigest", expectedDigest}});
    }))
        return false;
    return reload();
}

} // namespace soundlevel
