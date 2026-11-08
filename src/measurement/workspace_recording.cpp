#include "workspace.h"
#include "assessment.h"
#include "worker/inputprotocol.h"
#include "storage/timeseriesarchive.h"
#include "math/calibration.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSqlQuery>
#include <QSqlError>
#include <QTimeZone>
#include <cmath>

namespace soundlevel {

QVariantMap Workspace::previewProfile(const QVariantMap &profile, const QVariantMap &point, bool current)
{
    auto definition = QJsonObject::fromVariantMap(profile);
    if (definition.value("saved").toBool()) {
        definition["id"] = "custom";
        definition.remove("saved");
    }
    if (definition.value("id") == "custom" && definition.value("assessmentRules").isArray() &&
        definition.value("assessmentRules").toArray().isEmpty()) {
        auto comparable = definition;
        comparable.remove("templateId");
        comparable.remove("templateRevision");
        for (const auto &entry : Assessment::profileCatalog()) {
            const auto original = entry.toObject();
            if (original.value("id") == "custom") {
                comparable["name"] = original.value("name");
                if (comparable == original)
                    return {{"rules", QVariantList{}}};
            }
        }
    }
    const auto error = Assessment::validateProfile(definition);
    if (!error.isEmpty())
        return {{"rules", QVariantList{}}, {"error", error}};
    return {{"rules", Assessment::previewRules(definition, QJsonObject::fromVariantMap(point), current).toVariantList()}};
}

QVariantMap Workspace::assessRecording(const QString &sessionId, const QVariantList &points, bool live)
{
    for (const auto &sessionValue : m_sessions) {
        const auto session = sessionValue.toMap();
        if (session.value("id").toString() != sessionId)
            continue;
        const auto profile = QJsonObject::fromVariantMap(session.value("profile").toMap());
        QJsonArray observations;
        for (const auto &value : points) {
            auto point = QJsonObject::fromVariantMap(value.toMap());
            const auto rate = point.value("sampleRate").toInt();
            bool countOk = false;
            const auto frames = point.value("committedFrames").toString().toULongLong(&countOk);
            point["durationSeconds"] = countOk && rate > 0 ? QJsonValue(double(frames) / rate) :
                QJsonValue(QJsonValue::Null);
            point["missingSamples"] = point.value("droppedFrames");
            if (live && !point.value("finished").toBool())
                point["inputComplete"] = point.value("levelsValid").toBool();
            for (const auto &snapshotValue : session.value("points").toList()) {
                const auto snapshotPoint = snapshotValue.toMap();
                if (snapshotPoint.value("id").toString() == point.value("id").toString())
                    point["audienceLocation"] = QJsonObject::fromVariantMap(snapshotPoint.value("snapshot").toMap())
                        .value("chain").toObject().value("audienceLocation");
            }
            observations.append(point);
        }
        return Assessment::evaluate(profile, observations).toVariantMap();
    }
    fail(tr("Select an existing measurement before evaluating its levels."));
    return {};
}

void Workspace::setRecordingSourceResolver(const RecordingSourceResolver &resolver)
{
    m_recordingSourceResolver = resolver;
}

bool Workspace::readRecordingRequest(const QString &sessionId, QJsonObject &request)
{
    return readSessionEvent(sessionId, "session-recording-requested", request);
}

bool Workspace::readSessionEvent(const QString &sessionId, const QString &kind, QJsonObject &request)
{
    request = {};
    QSqlQuery query(m_database);
    query.prepare("SELECT payload FROM events WHERE kind=? "
                  "AND job_id=(SELECT job_id FROM sessions WHERE id=?) ORDER BY sequence");
    query.addBindValue(kind);
    query.addBindValue(sessionId);
    if (!query.exec())
        return fail(tr("Cannot read the recording request journal: %1").arg(query.lastError().text()));
    while (query.next()) {
        QJsonParseError error;
        const auto document = QJsonDocument::fromJson(query.value(0).toString().toUtf8(), &error);
        if (error.error != QJsonParseError::NoError || !document.isObject())
            return fail(tr("The recording request journal is damaged."));
        if (document.object().value("sessionId") == QJsonValue(sessionId)) {
            if (!request.isEmpty())
                return fail(tr("The session has duplicate %1 events.").arg(kind));
            request = document.object();
        }
    }
    if (query.lastError().isValid())
        return fail(tr("Cannot finish reading the recording request: %1").arg(query.lastError().text()));
    return true;
}

bool Workspace::requireUnrecordedPreparation(const QString &sessionId)
{
    QJsonObject request;
    return readRecordingRequest(sessionId, request) &&
           (request.isEmpty() || fail(tr("Recording was requested for this preparation; its original pre-check history is now frozen.")));
}

QVariantMap Workspace::recordingRequest(const QString &sessionId)
{
    clearError();
    QJsonObject request;
    if (!m_ready || !readRecordingRequest(sessionId, request)) {
        if (!m_ready)
            fail(tr("The workspace is not ready."));
        return {};
    }
    if (request.isEmpty())
        fail(tr("This measurement has no recording request."));
    return request.toVariantMap();
}

bool Workspace::validateRecordingRequest(const QString &sessionId, QVariantMap &request)
{
    request = recordingRequest(sessionId);
    if (request.isEmpty())
        return false;
    if (!m_recordingSourceResolver)
        return fail(tr("The existing Measurement input binding is unavailable."));
    const auto points = request.value("points").toList();
    if (points.isEmpty())
        return fail(tr("The recording request has no measurement points."));
    for (const auto &value : points) {
        const auto point = QJsonObject::fromVariantMap(value.toMap());
        QJsonObject binding;
        QString error;
        if (!m_recordingSourceResolver(point.value("sourceId").toString(),
                                       point.value("sourceSnapshot").toObject(), binding, error))
            return fail(tr("The prepared Measurement source cannot be bound: %1").arg(error));
        for (const auto &key : {"device", "channel", "channels", "sampleRate"}) {
            if (!binding.contains(key) || binding.value(key) != point.value(key))
                return fail(tr("The prepared Measurement input changed. Create a new preparation."));
        }
    }
    return true;
}

QVariantMap Workspace::prepareAcousticCheck(const QString &sessionPointId, const QString &phase,
                                           double referenceDb, double frequencyHz, int durationSeconds)
{
    clearError();
    if (!m_ready || !m_recordingSourceResolver) {
        fail(tr("A ready workspace and the existing Measurement input binding are required."));
        return {};
    }
    if ((phase != "pre" && phase != "post") || durationSeconds < 3 || durationSeconds > 300) {
        fail(tr("Select a pre/post check and 3-300 whole seconds."));
        return {};
    }
    QJsonObject request;
    if (!transact([&]() {
        QSqlQuery query(m_database);
        query.prepare("SELECT s.id,s.job_id,s.operator,s.state,p.snapshot FROM session_points p "
                      "JOIN sessions s ON s.id=p.session_id WHERE p.id=?");
        query.addBindValue(sessionPointId);
        if (!query.exec() || !query.next())
            return fail(tr("Cannot read the acoustic check point: %1").arg(query.lastError().text()));
        if (query.value(3).toString() != "preparing")
            return fail(tr("This measurement is no longer available for acoustic checks."));
        const auto sessionId = query.value(0).toString();
        const auto jobId = query.value(1).toString();
        if (phase == "post") {
            QJsonObject recording;
            if (!readSessionEvent(sessionId, "session-recording-imported", recording))
                return false;
            if (recording.isEmpty())
                return fail(tr("Verify the stopped recording before starting its post-check."));
        } else if (!requireUnrecordedPreparation(sessionId)) {
            return false;
        }
        QJsonParseError error;
        const auto document = QJsonDocument::fromJson(query.value(4).toString().toUtf8(), &error);
        if (error.error != QJsonParseError::NoError || !document.isObject())
            return fail(tr("The session measurement-chain snapshot is damaged."));
        const auto snapshot = document.object();
        QString activityError;
        if (m_sourceActivityGuard && !m_sourceActivityGuard(snapshot.value("sourceId").toString(), activityError))
            return fail(activityError);
        const auto source = snapshot.value("chain").toObject().value("sourceSnapshot").toObject();
        if (!source.value("gain").isDouble() || !std::isfinite(source.value("gain").toDouble()))
            return fail(tr("The prepared source needs its existing measurement gain."));
        QJsonObject binding;
        QString bindingError;
        if (!m_recordingSourceResolver(snapshot.value("sourceId").toString(), source, binding, bindingError))
            return fail(tr("The prepared Measurement source cannot be bound: %1").arg(bindingError));
        const FieldCheckConfiguration configuration{
            phase == "post" ? FieldCheckConfiguration::Phase::Post : FieldCheckConfiguration::Phase::Pre,
            referenceDb, frequencyHz};
        auto scale = math::Calibration::pressureScaleFromGainDb(source.value("gain").toDouble());
        if (phase == "post") {
            QJsonObject recording;
            if (!readRecordingRequest(sessionId, recording))
                return false;
            bool found = false;
            for (const auto &value : recording.value("points").toArray()) {
                const auto point = value.toObject();
                if (point.value("id") == QJsonValue(sessionPointId)) {
                    scale = point.value("pascalsPerFullScale").toDouble();
                    found = true;
                }
            }
            if (!found)
                return fail(tr("The post-check point has no frozen recording pressure factor."));
        }
        if (!configuration.isValid(binding.value("sampleRate").toInt()) || !std::isfinite(scale) || scale <= 0)
            return fail(tr("A finite reference level, valid frequency and usable source gain are required."));
        binding["id"] = sessionPointId;
        binding["sourceId"] = snapshot.value("sourceId");
        binding["sourceSnapshot"] = source;
        binding["pascalsPerFullScale"] = scale;
        request = {{"sessionId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                   {"operatorName", query.value(2).toString()}, {"confirmedUnvalidated", true},
                   {"points", QJsonArray{binding}},
                   {"fieldCheck", QJsonObject{{"measurementSessionId", sessionId}, {"phase", phase},
                       {"referenceDb", referenceDb}, {"nominalFrequencyHz", frequencyHz},
                       {"durationSeconds", durationSeconds},
                       {"pressureScaleProvenance", phase == "post" ? "frozen-recording-factor" : "existing-osm-spl-gain"}}}};
        query.finish();
        if (QJsonDocument(request).toJson(QJsonDocument::Compact).size() + 1024 > inputprotocol::MaximumControlBytes)
            return fail(tr("The acoustic source snapshot is too large for a worker request."));
        return appendEvent(jobId, "acoustic-check-requested",
                           {{"sessionId", sessionId}, {"sessionPointId", sessionPointId}, {"request", request}});
    }))
        return {};
    return request.toVariantMap();
}

bool Workspace::importRecordedSession(const QString &sessionId, const QString &directory)
{
    clearError();
    if (!m_ready)
        return fail(tr("The workspace is not ready."));
    const QFileInfo root(directory);
    if (!root.isAbsolute() || !root.isDir())
        return fail(tr("Select an existing local recording directory."));
    if (!transact([&]() {
        QJsonObject request;
        if (!readRecordingRequest(sessionId, request))
            return false;
        if (request.isEmpty())
            return fail(tr("This measurement has no frozen recording request."));
        const bool shortWindowCaptured = request.contains("shortLeqWindowMinutes");
        const auto shortWindowValue = request.value("shortLeqWindowMinutes");
        const int requestedShortLeqWindowMinutes = shortWindowCaptured && shortWindowValue.isDouble() ?
            shortWindowValue.toInt(-1) : shortWindowCaptured ? -1 : 0;
        const bool timeZoneCaptured = request.contains("measurementTimeZone");
        const auto timeZoneValue = request.value("measurementTimeZone");
        const QTimeZone measurementTimeZone(timeZoneValue.isString() ? timeZoneValue.toString().toUtf8() :
            timeZoneCaptured ? QByteArray() : QTimeZone::systemTimeZoneId());
        if (!measurementTimeZone.isValid() ||
            (shortWindowCaptured && shortWindowValue.toDouble(-1) != requestedShortLeqWindowMinutes) ||
            (shortWindowCaptured && requestedShortLeqWindowMinutes != 1 &&
             requestedShortLeqWindowMinutes != 5 && requestedShortLeqWindowMinutes != 10 &&
             requestedShortLeqWindowMinutes != 15 && requestedShortLeqWindowMinutes != 30 &&
             requestedShortLeqWindowMinutes != 60 && requestedShortLeqWindowMinutes != 120))
            return fail(tr("The frozen recording request has an invalid time zone or short Leq window."));
        QFile file(QDir(root.canonicalFilePath()).filePath("session.json"));
        if (!file.open(QIODevice::ReadOnly) || file.size() > 1024 * 1024)
            return fail(tr("Cannot read the terminal recording manifest: %1").arg(file.errorString()));
        const auto bytes = file.readAll();
        if (file.error() != QFileDevice::NoError)
            return fail(tr("Cannot finish reading the recording manifest: %1").arg(file.errorString()));
        QJsonParseError error;
        const auto document = QJsonDocument::fromJson(bytes, &error);
        const auto manifest = document.object();
        if (error.error != QJsonParseError::NoError || manifest.value("schema") != QJsonValue(1) ||
            manifest.value("kind") != QJsonValue("unvalidated-recording") ||
            manifest.value("sessionId") != QJsonValue(sessionId) ||
            manifest.value("request").toObject() != request ||
            !QStringList{"stopped", "incomplete"}.contains(manifest.value("state").toString()))
            return fail(tr("Only a stopped recording matching the exact frozen request can be imported."));
        const auto started = QDateTime::fromString(manifest.value("startedUtc").toString(), Qt::ISODateWithMs);
        const auto ended = QDateTime::fromString(manifest.value("updatedUtc").toString(), Qt::ISODateWithMs);
        if (!started.isValid() || !ended.isValid() || started.timeSpec() == Qt::LocalTime ||
            ended.timeSpec() == Qt::LocalTime || ended < started || ended > QDateTime::currentDateTimeUtc())
            return fail(tr("The recording manifest has inconsistent UTC times."));
        QJsonArray points;
        int effectiveShortLeqWindowMinutes = -1;
        for (const auto &value : request.value("points").toArray()) {
            const auto spec = value.toObject();
            const auto pointId = spec.value("id").toString();
            if (QUuid(pointId).isNull() || QUuid(pointId).toString(QUuid::WithoutBraces) != pointId)
                return fail(tr("The frozen recording point ID is invalid."));
            const auto pointDirectory = QDir(root.canonicalFilePath()).filePath(pointId);
            TimeSeriesChunk first;
            QString archiveError;
            if (!TimeSeriesArchive::readChunk(
                    QDir(pointDirectory).filePath("00000000000000000000.ofmts"), first, archiveError))
                return fail(tr("Cannot verify recorded point %1: %2").arg(pointId, archiveError));
            if (first.format.sessionId != QUuid(sessionId) || first.format.sessionPointId != QUuid(pointId) ||
                first.format.pascalsPerFullScale != spec.value("pascalsPerFullScale").toDouble())
                return fail(tr("The archive format does not match the frozen measurement request."));
            TimeSeriesArchive archive(pointDirectory, first.format);
            if (!archive.open())
                return fail(archive.lastError());
            const auto source = archive.sourceStart();
            const auto closure = archive.closure();
            if (!source || !closure || source->fieldCheck ||
                source->sourceId != QUuid(spec.value("sourceId").toString()) ||
                source->sourceSnapshot != spec.value("sourceSnapshot").toObject() ||
                source->channel != quint32(spec.value("channel").toInt()) ||
                source->channelCount != quint32(spec.value("channels").toInt()))
                return fail(tr("A finalized archive with the exact source and channel binding is required."));
            const auto recovery = archive.recovery();
            const int archiveShortLeqWindowMinutes = int(recovery.shortLeqWindowSeconds / 60);
            if ((shortWindowCaptured && archiveShortLeqWindowMinutes != requestedShortLeqWindowMinutes) ||
                (effectiveShortLeqWindowMinutes >= 0 &&
                 effectiveShortLeqWindowMinutes != archiveShortLeqWindowMinutes))
                return fail(tr("The archived short Leq window does not match the frozen measurement request."));
            effectiveShortLeqWindowMinutes = archiveShortLeqWindowMinutes;
            const auto energy = EnergyAccumulator::resultFromTotals(
                first.format.sampleRate, first.format.pascalsPerFullScale,
                recovery.nextSample - recovery.missingSamples, recovery.invalidSamples,
                recovery.clippedSamples, recovery.sumSquaredFullScale, recovery.peakFullScale);
            const auto level = [&](double value) -> QJsonValue {
                if (!archive.inputComplete() || !energy.valid)
                    return QJsonValue::Null;
                return std::isfinite(value) ? QJsonValue(value) :
                    std::isinf(value) && value < 0 ? QJsonValue("-inf") : QJsonValue(QJsonValue::Null);
            };
            QJsonObject recordedPoint{
                {"id", pointId}, {"sourceId", spec.value("sourceId")},
                {"sampleRate", int(first.format.sampleRate)}, {"pascalsPerFullScale", first.format.pascalsPerFullScale},
                {"sampleCount", QString::number(energy.sampleCount)}, {"durationSeconds", energy.durationSeconds},
                {"missingSamples", QString::number(recovery.missingSamples)},
                {"invalidSamples", QString::number(recovery.invalidSamples)},
                {"clippedSamples", QString::number(recovery.clippedSamples)},
                {"uncertainIntervals", QString::number(recovery.uncertainIntervals)},
                {"droppedFrames", QString::number(closure->droppedFrames)},
                {"rejectedBlocks", QString::number(closure->rejectedBlocks)},
                {"closureReason", int(closure->reason)}, {"inputComplete", archive.inputComplete()},
                {"chunkCount", QString::number(recovery.chunkCount)},
                {"lastDigest", QString::fromLatin1(recovery.lastDigest.toHex())},
                {"sumSquaredFullScale", recovery.sumSquaredFullScale}, {"peakFullScale", recovery.peakFullScale},
                {"leqZDb", level(energy.leqDb)}, {"sampledPeakZDb", level(energy.peakDb)}};
            const auto metrics = archive.levelMetrics(true);
            for (auto it = metrics.begin(); it != metrics.end(); ++it)
                recordedPoint[it.key()] = it.value();
            QJsonObject profileLevels;
            if (!archive.profileLevels(measurementTimeZone, profileLevels, archiveError, timeZoneCaptured))
                return fail(tr("Cannot calculate measurement profile windows: %1").arg(archiveError));
            recordedPoint["profileLevels"] = profileLevels;
            for (const auto &preparedValue : request.value("preparation").toObject().value("points").toArray()) {
                const auto prepared = preparedValue.toObject();
                if (prepared.value("id") == pointId)
                    recordedPoint["audienceLocation"] = prepared.value("snapshot").toObject()
                        .value("chain").toObject().value("audienceLocation");
            }
            QJsonArray halfHourWindows;
            if (!archive.halfHourLeqA(measurementTimeZone, halfHourWindows, archiveError, timeZoneCaptured))
                return fail(tr("Cannot calculate synchronized 30-minute LAeq(A) values: %1").arg(archiveError));
            recordedPoint["halfHourLeqA"] = halfHourWindows;
            recordedPoint["measurementTimeZone"] = timeZoneCaptured ?
                QJsonValue(QString::fromUtf8(measurementTimeZone.id())) : QJsonValue(QJsonValue::Null);
            points.append(recordedPoint);
        }
        if (points.isEmpty())
            return fail(tr("The frozen request has no recorded points."));
        const QJsonObject evidence{{"sessionId", sessionId}, {"directory", root.canonicalFilePath()},
            {"manifestSha256", QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex())},
            {"startedUtc", started.toUTC().toString(Qt::ISODateWithMs)},
            {"endedUtc", ended.toUTC().toString(Qt::ISODateWithMs)},
            {"timeProvenance", "worker-system-clock-not-independent-clock-validation"},
            {"workerState", manifest.value("state")}, {"workerError", manifest.value("error")},
            {"shortLeqWindowMinutes", effectiveShortLeqWindowMinutes > 0 ?
                QJsonValue(effectiveShortLeqWindowMinutes) : QJsonValue(QJsonValue::Null)},
            {"measurementTimeZone", timeZoneCaptured ? QJsonValue(QString::fromUtf8(measurementTimeZone.id())) :
                QJsonValue(QJsonValue::Null)},
            {"assessment", "unvalidated"}, {"points", points},
            {"profileAssessment", Assessment::evaluate(
                request.value("preparation").toObject().value("profile").toObject(), points)}};
        QJsonObject prior;
        if (!readSessionEvent(sessionId, "session-recording-imported", prior))
            return false;
        if (!prior.isEmpty())
            return prior == evidence || fail(tr("This session already has different frozen recording evidence."));
        return appendEvent(request.value("jobId").toString(), "session-recording-imported", evidence);
    }))
        return false;
    return reload();
}

QVariantMap Workspace::prepareRecording(const QString &sessionId, const QVariantMap &pressureScales,
                                       bool confirmedUnvalidated, int shortLeqWindowMinutes)
{
    clearError();
    if (!m_ready || !m_recordingSourceResolver || !confirmedUnvalidated) {
        fail(tr("Initialize the workspace, connect existing Measurement sources and explicitly confirm unvalidated recording."));
        return {};
    }
    if (shortLeqWindowMinutes != 1 && shortLeqWindowMinutes != 5 && shortLeqWindowMinutes != 10 &&
        shortLeqWindowMinutes != 15 && shortLeqWindowMinutes != 30 &&
        shortLeqWindowMinutes != 60 && shortLeqWindowMinutes != 120) {
        fail(tr("Select one of the available short Leq windows (1, 5, 10, 15, 30, 60 or 120 minutes)."));
        return {};
    }
    QJsonObject request;
    if (!transact([&]() {
        QVariantList sessions;
        if (!loadSessions(sessions, sessionId))
            return false;
        if (sessionId.isEmpty() || sessions.size() != 1 ||
            sessions.first().toMap().value("state").toString() != "preparing")
            return fail(tr("Select an unused individual measurement preparation."));
        const auto session = sessions.first().toMap();
        const auto points = session.value("points").toList();
        if (points.isEmpty() || points.size() > 8 || pressureScales.size() != points.size())
            return fail(tr("Supply a Pa/full-scale factor for every point (one to eight points)."));
        QJsonArray bindings;
        for (const auto &value : points) {
            const auto point = value.toMap();
            const auto id = point.value("id").toString();
            const auto scaleValue = pressureScales.value(id);
            bool ok = false;
            const auto scale = scaleValue.toDouble(&ok);
            if (scaleValue.metaType().id() == QMetaType::Bool || scaleValue.metaType().id() == QMetaType::QString ||
                !ok || !std::isfinite(scale) || scale <= 0)
                return fail(tr("Every pressure factor must be a finite positive number in Pa/full scale; gain is not a substitute."));
            const auto snapshot = QJsonObject::fromVariantMap(point.value("snapshot").toMap());
            const auto chain = snapshot.value("chain").toObject();
            const auto correction = chain.value("sourceSnapshot").toObject().value("locationCorrection").toObject();
            if (correction.value("enabled") == QJsonValue(true) &&
                correction.value("measurementLocation") != snapshot.value("name"))
                return fail(tr("The shared source correction was determined at %1. Determine a correction for %2, or disable it before recording.")
                    .arg(correction.value("measurementLocation").toString(), snapshot.value("name").toString()));
            if (chain.contains("acousticCalibration")) {
                const auto calibration = chain.value("acousticCalibration").toObject();
                const auto calibratedScale = calibration.value("pascalsPerFullScale").toDouble();
                bool controlCheck = false;
                for (const auto &checkValue : point.value("checks").toList()) {
                    const auto check = checkValue.toMap().value("observation").toMap();
                    controlCheck |= check.value("kind").toString() == "captured-observation" &&
                        check.value("phase").toString() == "pre" && check.value("inputComplete").toBool() &&
                        check.value("levelsAvailable").toBool() && check.value("stabilityAvailable").toBool();
                }
                if (!std::isfinite(calibratedScale) || calibratedScale <= 0 ||
                    std::abs(scale - calibratedScale) > calibratedScale * 1e-12 || !controlCheck)
                    return fail(tr("After an acoustic gain adjustment, repeat the captured pre-check and use its retained Pa/full-scale factor without another correction."));
            }
            QJsonObject binding;
            QString error;
            if (!m_recordingSourceResolver(snapshot.value("sourceId").toString(),
                    snapshot.value("chain").toObject().value("sourceSnapshot").toObject(), binding, error))
                return fail(tr("The prepared Measurement source cannot be bound: %1").arg(error));
            binding["id"] = id;
            binding["sourceId"] = snapshot.value("sourceId");
            binding["sourceSnapshot"] = snapshot.value("chain").toObject().value("sourceSnapshot");
            binding["pascalsPerFullScale"] = scale;
            bindings.append(binding);
        }
        request = {{"sessionId", sessionId}, {"jobId", session.value("jobId").toString()},
                   {"operatorName", session.value("operatorName").toString()}, {"confirmedUnvalidated", true},
                   {"points", bindings}, {"preparation", QJsonObject::fromVariantMap(session)},
                   {"shortLeqWindowMinutes", shortLeqWindowMinutes},
                   {"measurementTimeZone", QString::fromUtf8(QTimeZone::systemTimeZoneId())}};
        // The entire authenticated envelope, not just point data, must fit the transport.
        if (QJsonDocument(QJsonObject{{"protocol", 1}, {"id", QString(20, '9')},
                {"method", "session-start"}, {"session", request}}).toJson(QJsonDocument::Compact).size() + 1 >
                    inputprotocol::MaximumControlBytes)
            return fail(tr("The preparation is too large for the current worker session request limit."));
        return appendEvent(session.value("jobId").toString(), "session-recording-requested", request);
    }))
        return {};
    if (!reload())
        return {};
    return request.toVariantMap();
}

} // namespace soundlevel
