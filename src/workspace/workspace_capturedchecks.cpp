#include "workspace.h"
#include "assessment/assessment.h"
#include "audio/inputgain.h"
#include "source/calibrationchain.h"
#include "storage/timeseriesarchive.h"
#include "worker/inputprotocol.h"
#include "math/calibration.h"

#include <QCryptographicHash>
#include <QDebug>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonArray>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace workspace
{

namespace
{

// Below the report's display resolution; a calibration within it needs no gain change (as in CapturedCheck.qml).
constexpr double NegligibleCalibrationDeviationDb = 0.1;

// The location correction only shifts the assessed levels and the calibration record only documents the
// chain; neither changes the acoustic chain checked by the calibrator.
QJsonObject acousticChain(QJsonObject source)
{
    source.remove("locationCorrection");
    source.remove("lastCalibration");
    return source;
}

// Input volume documented by the worker for one captured point; empty when it could not be read.
QJsonObject capturedInputGain(const QJsonObject& manifest, const QString& measurementPointId)
{
    for (const auto& value : manifest.value("points").toArray())
        if (value.toObject().value("id") == QJsonValue(measurementPointId))
            return value.toObject().value("inputGain").toObject();
    return {};
}

bool inputGainChanged(const QJsonObject& evidence)
{
    return !evidence.value("changes").toArray().isEmpty() || evidence.value("omittedChanges").toInt() > 0;
}

QJsonObject inputGainAt(const QVariantMap& preview, const char* key)
{
    return QJsonObject::fromVariantMap(preview.value("inputGain").toMap().value(key).toMap());
}

void describeInputGain(QVariantMap& preview, const QJsonObject& evidence)
{
    if (evidence.isEmpty())
        return;
    preview["inputGain"] = evidence.toVariantMap();
    preview["inputGainText"] = audio::inputgain::describe(evidence.value("end").toObject());
}

// A gain adjustment may change only the gain and the calibration record.
bool onlyGainChanged(QJsonObject before, QJsonObject after)
{
    for (auto* source : {&before, &after}) {
        source->remove("gain");
        source->remove("lastCalibration");
    }
    return before == after;
}

// Calibration chain of a captured calibrator observation or inspection preview.
QJsonObject observedChain(const QVariantMap& observation)
{
    return calibrationchain::of(
        QJsonObject::fromVariantMap(observation.value("sourceSnapshot").toMap()),
        observation.value("sampleRate").toInt(),
        QJsonObject::fromVariantMap(observation.value("inputGain").toMap().value("end").toMap()));
}

bool currentPreCheck(const QVariantMap& entry)
{
    return !entry.value("outdated").toBool() && entry.value("observation").toMap().value("phase") == "pre";
}

// Aggregates the intervals of a capture into windows of at least one second; the first second is
// settling time. Intervals follow the device buffer size, so a window may span several of them.
struct StabilityMeter {
    StabilityMeter(quint32 sampleRate, double pascalsPerFullScale) : rate(sampleRate), pascals(pascalsPerFullScale) {}

    void add(const math::EnergyInterval& interval)
    {
        if (interval.firstSample != nextSample)
            close();
        nextSample = interval.firstSample + interval.sampleCount;
        if (interval.firstSample < rate)
            return;
        usable = usable && interval.a.available && interval.c.available;
        samples += interval.sampleCount;
        sumA += interval.a.sumSquaredFullScale;
        sumC += interval.c.sumSquaredFullScale;
        peakA = std::max(peakA, double(interval.a.peakFullScale));
        peakC = std::max(peakC, double(interval.c.peakFullScale));
        if (samples >= rate)
            close();
    }

    void close()
    {
        if (usable && samples >= rate)
            try {
                const auto a = math::EnergyAccumulator::resultFromTotals(rate, pascals, samples, 0, 0, sumA, peakA);
                const auto c = math::EnergyAccumulator::resultFromTotals(rate, pascals, samples, 0, 0, sumC, peakC);
                if (std::isfinite(a.leqDb) && std::isfinite(c.leqDb)) {
                    minimumA = std::min(minimumA, a.leqDb);
                    maximumA = std::max(maximumA, a.leqDb);
                    minimumC = std::min(minimumC, c.leqDb);
                    maximumC = std::max(maximumC, c.leqDb);
                    ++windows;
                }
            } catch (const std::invalid_argument&) {
            }
        samples = 0;
        sumA = sumC = peakA = peakC = 0;
        usable = true;
    }

    quint32 rate;
    double pascals;
    double minimumA = std::numeric_limits<double>::infinity(), maximumA = -minimumA;
    double minimumC = minimumA, maximumC = maximumA;
    int windows = 0;
    quint64 samples = 0, nextSample = 0;
    double sumA = 0, sumC = 0, peakA = 0, peakC = 0;
    bool usable = true;
};

} // namespace

void Workspace::setCalibrationStateReader(const CalibrationStateReader& reader)
{
    m_calibrationStateReader = reader;
    refreshCalibrationStates();
}

void Workspace::setCalibrationRecorder(const CalibrationRecorder& recorder)
{
    m_calibrationRecorder = recorder;
}

void Workspace::refreshCalibrationStates()
{
    if (!m_ready)
        return;
    if (!syncPreparedSources())
        qWarning().noquote() << "Cannot follow source changes in a preparation:" << m_lastError;
    if (describeCalibrationStates(m_measurements)) {
        syncMeasurementEntries();
        emit measurementsChanged();
    }
}

// A prepared point is calibrated while a current pre-check or the source's last calibration capture
// matches its live chain. Display state only: the stored checks stay untouched. Besides preCheckStatus the point
// gets calibrationState (calibrated, outdated: a calibration exists but the chain changed, missing),
// calibrationChanges (what changed since), calibrationUtc (when the matching calibration was captured) and
// quickAlignment (only an undocumented calibrator alignment, e.g. from Analysis, matches the chain).
bool Workspace::describeCalibrationStates(QVariantList& measurements) const
{
    if (!m_calibrationStateReader)
        return false;
    bool changed = false;
    for (auto& measurementValue : measurements) {
        auto measurement = measurementValue.toMap();
        if (measurement.value("state").toString() != "preparing")
            continue;
        auto points = measurement.value("points").toList();
        bool measurementChanged = false;
        for (auto& pointValue : points) {
            auto point = pointValue.toMap();
            const auto state = m_calibrationStateReader(point.value("snapshot").toMap().value("sourceId").toString());
            if (state.isEmpty())
                continue;
            const auto chain = state.value("chain").toObject();
            const auto record = state.value("lastCalibration").toObject();
            const bool documentedRecord = !record.value("captureId").toString().isEmpty();
            QString calibratedUtc, lastUtc;
            QJsonObject lastChain;
            bool calibrated = false;
            if (documentedRecord) {
                lastChain = record.value("chain").toObject();
                lastUtc = record.value("utc").toString();
                calibrated = lastChain == chain;
                if (calibrated)
                    calibratedUtc = lastUtc;
            }
            for (const auto& check : point.value("checks").toList()) {
                const auto entry = check.toMap();
                if (!currentPreCheck(entry))
                    continue;
                const auto observation = entry.value("observation").toMap();
                const auto observed = observedChain(observation);
                const auto observedUtc = observation.value("observedUtc").toString();
                if (lastChain.isEmpty() || observedUtc > lastUtc) {
                    lastChain = observed;
                    lastUtc = observedUtc;
                }
                if (observed != chain)
                    continue;
                calibrated = true;
                calibratedUtc = std::max(calibratedUtc, observedUtc);
            }
            const bool outdated = !calibrated && !lastChain.isEmpty();
            const QString calibrationState = calibrated ? "calibrated" : outdated ? "outdated" : "missing";
            const QString calibrationChanges =
                outdated ? calibrationchain::changes(lastChain, chain).join(" · ") : QString();
            const bool quickAlignment =
                !calibrated && !record.isEmpty() && !documentedRecord && record.value("chain").toObject() == chain;
            const QString status = calibrated ? "unassessed" : "missing";
            if (point.value("preCheckStatus").toString() == status &&
                point.value("calibrationState").toString() == calibrationState &&
                point.value("calibrationChanges").toString() == calibrationChanges &&
                point.value("calibrationUtc").toString() == calibratedUtc &&
                point.value("quickAlignment").toBool() == quickAlignment)
                continue;
            point["preCheckStatus"] = status;
            point["calibrationState"] = calibrationState;
            point["calibrationChanges"] = calibrationChanges;
            point["calibrationUtc"] = calibratedUtc;
            point["quickAlignment"] = quickAlignment;
            pointValue = point;
            measurementChanged = true;
        }
        if (measurementChanged) {
            measurement["points"] = points;
            measurementValue = measurement;
            changed = true;
        }
    }
    return changed;
}

// A point that gets another input moves its preparations that have not requested recording to that input. The
// checks made on the former input are outdated; the change is journaled.
bool Workspace::movePreparationsToSource(const QString& jobId, const QString& jobPointId, const QString& sourceId,
                                         const QJsonObject& pointChain)
{
    QSqlQuery query(m_database);
    query.prepare("SELECT p.id,p.snapshot,s.id FROM measurement_points p JOIN measurements s ON s.id=p.measurement_id "
                  "WHERE p.job_point_id=? AND s.state='preparing' ORDER BY p.id");
    query.addBindValue(jobPointId);
    if (!query.exec())
        return fail(tr("Cannot read measurement preparations: %1").arg(query.lastError().text()));
    struct Move {
        QString id, measurementId;
        QJsonObject snapshot, previous;
        QJsonArray outdated;
    };
    QList<Move> moves;
    while (query.next()) {
        const auto measurementId = query.value(2).toString();
        QJsonObject request;
        if (!readRecordingRequest(measurementId, request))
            return false;
        if (!request.isEmpty())
            continue;
        QJsonParseError error;
        auto snapshot = QJsonDocument::fromJson(query.value(1).toString().toUtf8(), &error).object();
        if (error.error != QJsonParseError::NoError)
            return fail(tr("A measurement's chain snapshot is damaged."));
        if (snapshot.value("sourceId").toString() == sourceId)
            continue;
        QJsonObject current = pointChain.value("sourceSnapshot").toObject();
        QString readError;
        if (m_sourceSnapshotReader)
            m_sourceSnapshotReader(sourceId, current, readError);
        auto chain = snapshot.value("chain").toObject();
        const auto previous = chain.value("sourceSnapshot").toObject();
        if (!current.isEmpty())
            followSource(chain, current, snapshot.value("name").toString());
        snapshot["sourceId"] = sourceId;
        snapshot["chain"] = chain;
        QJsonArray outdated = snapshot.value("outdatedCheckIds").toArray();
        QJsonArray newlyOutdated;
        QSqlQuery checks(m_database);
        checks.prepare("SELECT id,observation FROM field_checks WHERE measurement_point_id=?");
        checks.addBindValue(query.value(0));
        if (!checks.exec())
            return fail(tr("Cannot read earlier field checks: %1").arg(checks.lastError().text()));
        while (checks.next()) {
            const auto id = checks.value(0).toString();
            const auto observation = QJsonDocument::fromJson(checks.value(1).toString().toUtf8()).object();
            if (observation.value("phase") == "pre" && !outdated.contains(QJsonValue(id))) {
                outdated.append(id);
                newlyOutdated.append(id);
            }
        }
        snapshot["outdatedCheckIds"] = outdated;
        moves.append({query.value(0).toString(), measurementId, snapshot, previous, newlyOutdated});
    }
    query.finish();
    for (const auto& move : std::as_const(moves)) {
        query.prepare("UPDATE measurement_points SET snapshot=? WHERE id=?");
        query.addBindValue(QString::fromUtf8(QJsonDocument(move.snapshot).toJson(QJsonDocument::Compact)));
        query.addBindValue(move.id);
        if (!query.exec() || query.numRowsAffected() != 1)
            return fail(tr("Cannot move the preparation to the new input: %1").arg(query.lastError().text()));
        QJsonObject payload{
            {"measurementId", move.measurementId},
            {"measurementPointId", move.id},
            {"sourceId", sourceId},
            {"oldSourceSnapshot", move.previous},
            {"newSourceSnapshot", move.snapshot.value("chain").toObject().value("sourceSnapshot").toObject()}};
        if (!move.outdated.isEmpty())
            payload["outdatedCheckIds"] = move.outdated;
        if (!appendEvent(jobId, "prepared-source-updated", payload))
            return false;
    }
    return true;
}

// Until recording is requested a preparation follows its sources; each change is journaled. Before recording,
// pre-checks whose chain no longer matches the source are outdated.
bool Workspace::syncPreparedSources(const QString& measurementId, bool outdateChangedChecks)
{
    if (!m_sourceSnapshotReader)
        return true;
    bool changed = false;
    if (!transact([&]() {
            QSqlQuery query(m_database);
            query.prepare(
                "SELECT p.id,p.snapshot,s.id,s.job_id FROM measurement_points p JOIN measurements s ON s.id=p.measurement_id "
                "WHERE s.state='preparing' AND (COALESCE(?,'')='' OR s.id=?) ORDER BY p.id");
            query.addBindValue(measurementId);
            query.addBindValue(measurementId);
            if (!query.exec())
                return fail(tr("Cannot read measurement preparations: %1").arg(query.lastError().text()));
            struct Update {
                QString id, measurementId, jobId;
                QJsonObject snapshot, previous;
                QJsonArray outdated;
            };
            QList<Update> updates;
            QHash<QString, bool> requested;
            while (query.next()) {
                const auto measurement = query.value(2).toString();
                if (!requested.contains(measurement)) {
                    QJsonObject request;
                    if (!readRecordingRequest(measurement, request))
                        return false;
                    requested.insert(measurement, !request.isEmpty());
                }
                if (requested.value(measurement))
                    continue;
                QJsonParseError error;
                auto snapshot = QJsonDocument::fromJson(query.value(1).toString().toUtf8(), &error).object();
                if (error.error != QJsonParseError::NoError)
                    return fail(tr("A measurement's chain snapshot is damaged."));
                const auto sourceId = snapshot.value("sourceId").toString();
                QJsonObject current;
                QString readError;
                if (!m_sourceSnapshotReader(sourceId, current, readError))
                    continue;
                auto chain = snapshot.value("chain").toObject();
                const auto previous = chain.value("sourceSnapshot").toObject();
                Update update{
                    query.value(0).toString(), query.value(2).toString(), query.value(3).toString(), {}, previous, {}};
                if (current != previous)
                    followSource(chain, current, snapshot.value("name").toString());
                if (outdateChangedChecks && m_calibrationStateReader) {
                    const auto live = m_calibrationStateReader(sourceId).value("chain").toObject();
                    auto outdated = snapshot.value("outdatedCheckIds").toArray();
                    QSqlQuery checks(m_database);
                    checks.prepare("SELECT id,observation FROM field_checks WHERE measurement_point_id=?");
                    checks.addBindValue(update.id);
                    if (!checks.exec())
                        return fail(tr("Cannot read earlier field checks: %1").arg(checks.lastError().text()));
                    while (checks.next()) {
                        const auto observation = QJsonDocument::fromJson(checks.value(1).toString().toUtf8()).object();
                        const auto id = checks.value(0).toString();
                        if (!live.isEmpty() && observation.value("phase") == "pre" &&
                            !outdated.contains(QJsonValue(id)) && observedChain(observation.toVariantMap()) != live) {
                            outdated.append(id);
                            update.outdated.append(id);
                        }
                    }
                    snapshot["outdatedCheckIds"] = outdated;
                }
                if (current == previous && update.outdated.isEmpty())
                    continue;
                snapshot["chain"] = chain;
                update.snapshot = snapshot;
                updates.append(update);
            }
            query.finish();
            for (const auto& update : updates) {
                query.prepare("UPDATE measurement_points SET snapshot=? WHERE id=?");
                query.addBindValue(QString::fromUtf8(QJsonDocument(update.snapshot).toJson(QJsonDocument::Compact)));
                query.addBindValue(update.id);
                if (!query.exec() || query.numRowsAffected() != 1)
                    return fail(tr("Cannot follow the source change: %1").arg(query.lastError().text()));
                QJsonObject payload{{"measurementId", update.measurementId}, {"measurementPointId", update.id}};
                const auto current = update.snapshot.value("chain").toObject().value("sourceSnapshot").toObject();
                if (current != update.previous) {
                    payload["oldSourceSnapshot"] = update.previous;
                    payload["newSourceSnapshot"] = current;
                }
                if (!update.outdated.isEmpty())
                    payload["outdatedCheckIds"] = update.outdated;
                if (!appendEvent(update.jobId, "prepared-source-updated", payload))
                    return false;
            }
            changed = !updates.isEmpty();
            return true;
        }))
        return false;
    return !changed || reload();
}

// Documents the source's last calibration capture for prepared points without a current pre-check.
bool Workspace::adoptSourceCalibrations(const QString& measurementId)
{
    if (!m_calibrationStateReader)
        return true;
    QVariantList measurements;
    if (!loadMeasurements(measurements, measurementId) || measurements.size() != 1)
        return false;
    for (const auto& pointValue : measurements.first().toMap().value("points").toList()) {
        const auto point = pointValue.toMap();
        const auto checks = point.value("checks").toList();
        if (std::any_of(checks.cbegin(), checks.cend(),
                        [&](const QVariant& check) { return currentPreCheck(check.toMap()); }))
            continue;
        const auto state = m_calibrationStateReader(point.value("snapshot").toMap().value("sourceId").toString());
        const auto record = state.value("lastCalibration").toObject();
        const auto captureId = record.value("captureId").toString();
        if (captureId.isEmpty() || record.value("chain").toObject() != state.value("chain").toObject())
            continue;
        QVariantMap documentation;
        const auto preview = inspectSourceCalibration(point.value("id").toString(), captureId, documentation);
        // The recording does not depend on it; without a documented pre-check the report says so.
        if (preview.isEmpty() ||
            !recordCapturedCheck(point.value("id").toString(), captureId, preview.value("digest").toString(),
                                 documentation, false, CheckOrigin::SourceCalibration))
            qWarning().noquote() << "Cannot document the source calibration for this measurement:" << m_lastError;
        clearError();
    }
    return true;
}

void Workspace::setSourceActivityGuard(const SourceActivityGuard& guard)
{
    m_sourceActivityGuard = guard;
}

void Workspace::setTestSignalReader(const TestSignalReader& reader)
{
    m_testSignalReader = reader;
}

QVariantMap Workspace::testSignalSettings() const
{
    return m_testSignalReader ? m_testSignalReader() : QVariantMap();
}

void Workspace::setInputChannelNamer(const InputChannelNamer& namer)
{
    m_inputChannelNamer = namer;
}

QString Workspace::inputChannelName(const QVariantMap& sourceSnapshot) const
{
    return formatInputChannelName(sourceSnapshot, m_inputChannelNamer);
}

QString Workspace::formatInputChannelName(const QVariantMap& sourceSnapshot, const InputChannelNamer& namer)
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

void Workspace::setLocationAdjuster(const LocationAdjuster& adjuster)
{
    m_locationAdjuster = adjuster;
}

QVariantMap Workspace::prepareLocationCheck(const QString& measurementPointId, const QString& position,
                                            const QString& locationName, int durationSeconds,
                                            const QVariantMap& signalSettings, const QString& baselineId)
{
    clearError();
    const bool internal = signalSettings.value("kind").toString() == "internal-pink-noise";
    const auto signal = internal ? testSignalSettings() : signalSettings;
    if (!m_ready || !m_recordingSourceResolver || (position != "measurement" && position != "target") ||
        locationName.trimmed().isEmpty() || durationSeconds < 15 || durationSeconds > 120 || signal.isEmpty() ||
        (internal &&
         (!signal.contains("type") || signal.value("type").toInt() != 0 || !signal.value("enabled").toBool())) ||
        (!internal && (signal.value("kind").toString() != "external-pink-noise" ||
                       signal.value("unchangedConfirmed").metaType().id() != QMetaType::Bool ||
                       !signal.value("unchangedConfirmed").toBool()))) {
        fail(tr("Select a location, an unchanged test signal and a 15-120 second comparison."));
        return {};
    }
    QJsonObject request;
    if (!transact([&]() {
            QSqlQuery query(m_database);
            query.prepare("SELECT s.id,s.job_id,s.operator,s.state,p.snapshot FROM measurement_points p "
                          "JOIN measurements s ON s.id=p.measurement_id WHERE p.id=?");
            query.addBindValue(measurementPointId);
            if (!query.exec() || !query.next())
                return fail(tr("Select an existing measurement preparation."));
            const auto measurementId = query.value(0).toString();
            if (query.value(3).toString() != "preparing" || !requireUnrecordedPreparation(measurementId))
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
                const auto baseline = inspectLocationCheck(measurementPointId, baselineId);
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
            binding["id"] = measurementPointId;
            binding["sourceId"] = snapshot.value("sourceId");
            binding["sourceSnapshot"] = source;
            binding["pascalsPerFullScale"] =
                math::Calibration::pressureScaleFromGainDb(source.value("gain").toDouble());
            request = {{"measurementId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                       {"operatorName", query.value(2).toString()},
                       {"confirmedUnvalidated", true},
                       {"points", QJsonArray{binding}},
                       {"locationCheck", QJsonObject{{"captureId", measurementId},
                                                     {"position", position},
                                                     {"locationName", locationName.trimmed()},
                                                     {"durationSeconds", durationSeconds},
                                                     {"signalSettings", QJsonObject::fromVariantMap(signal)},
                                                     {"baselineId", baselineId}}}};
            if (QJsonDocument(request).toJson(QJsonDocument::Compact).size() + 1024 >
                worker::inputprotocol::MaximumControlBytes)
                return fail(tr("The location source snapshot is too large."));
            return appendEvent(
                query.value(1).toString(), "location-check-requested",
                {{"measurementId", measurementId}, {"measurementPointId", measurementPointId}, {"request", request}});
        }))
        return {};
    return request.toVariantMap();
}

struct Workspace::LocationCapture {
    QJsonObject request, manifest, spec, check, levels, inputGain;
    QDateTime preparedUtc, started, ended;
    QString root;
    QByteArray manifestBytes, lastDigest;
    QJsonArray spectrum;
    double actualDuration = 0;
    quint64 chunkCount = 0;
};

bool Workspace::readLocationRequest(const QString& measurementPointId, const QString& captureId,
                                    LocationCapture& capture)
{
    QSqlQuery query(m_database);
    query.prepare(
        "SELECT e.payload,s.created_utc FROM events e JOIN measurements s ON s.job_id=e.job_id "
        "JOIN measurement_points p ON p.measurement_id=s.id WHERE p.id=? AND e.kind='location-check-requested'");
    query.addBindValue(measurementPointId);
    if (!query.exec())
        return fail(tr("Cannot read location capture requests: %1").arg(query.lastError().text()));
    while (query.next()) {
        const auto payload = QJsonDocument::fromJson(query.value(0).toString().toUtf8()).object();
        const auto candidate = payload.value("request").toObject();
        if (payload.value("measurementPointId") == QJsonValue(measurementPointId) &&
            candidate.value("measurementId") == QJsonValue(captureId)) {
            capture.request = candidate;
            capture.preparedUtc = QDateTime::fromString(query.value(1).toString(), Qt::ISODateWithMs);
        }
    }
    if (capture.request.isEmpty())
        return fail(tr("This capture does not belong to the selected measurement point."));
    return true;
}

bool Workspace::readLocationManifest(const QString& measurementPointId, const QString& captureId,
                                     LocationCapture& capture)
{
    const auto root = QDir(QFileInfo(m_databasePath).absolutePath()).filePath("worker/recordings/" + captureId);
    const auto managed = QFileInfo(QFileInfo(root).absolutePath()).canonicalFilePath();
    if (QFileInfo(root).isSymLink() || QFileInfo(root).canonicalFilePath() != QDir(managed).filePath(captureId) ||
        QFileInfo(QDir(root).filePath(measurementPointId)).isSymLink() ||
        QFileInfo(QDir(root).filePath("measurement.json")).isSymLink())
        return fail(tr("The location capture must remain in its managed recording directory."));
    QFile manifestFile(QDir(root).filePath("measurement.json"));
    if (!manifestFile.open(QIODevice::ReadOnly) || manifestFile.size() > 1024 * 1024)
        return fail(tr("Cannot read the location capture manifest."));
    capture.root = root;
    capture.manifestBytes = manifestFile.readAll();
    capture.manifest = QJsonDocument::fromJson(capture.manifestBytes).object();
    const auto& manifest = capture.manifest;
    capture.started = QDateTime::fromString(manifest.value("startedUtc").toString(), Qt::ISODateWithMs);
    capture.ended = QDateTime::fromString(manifest.value("updatedUtc").toString(), Qt::ISODateWithMs);
    const auto& started = capture.started;
    const auto& ended = capture.ended;
    if (manifestFile.error() != QFileDevice::NoError || manifest.value("request").toObject() != capture.request ||
        manifest.value("state") != "stopped" || manifest.value("schema") != 1 ||
        manifest.value("kind") != "unvalidated-recording" || manifest.value("measurementId") != QJsonValue(captureId) ||
        !started.isValid() || !ended.isValid() || !manifest.value("startedUtc").toString().endsWith('Z') ||
        !manifest.value("updatedUtc").toString().endsWith('Z') || !capture.preparedUtc.isValid() ||
        started < capture.preparedUtc || ended < started || ended > QDateTime::currentDateTimeUtc())
        return fail(tr("A complete, stopped capture matching the original request is required."));
    capture.spec = capture.request.value("points").toArray().first().toObject();
    capture.check = capture.request.value("locationCheck").toObject();
    return true;
}

bool Workspace::verifyLocationArchive(const QString& measurementPointId, storage::TimeSeriesArchive& archive,
                                      LocationCapture& capture)
{
    const auto& spec = capture.spec;
    const auto& check = capture.check;
    const auto start = archive.sourceStart();
    const auto recovery = archive.recovery();
    capture.levels = archive.levelMetrics(true);
    const auto& levels = capture.levels;
    capture.actualDuration = double(recovery.nextSample) / archive.format().sampleRate;
    const double actualDuration = capture.actualDuration;
    if (recovery.clippedSamples)
        return fail(
            tr("The input clipped during this capture. Lower the test noise level, then repeat this position."));
    capture.inputGain = capturedInputGain(capture.manifest, measurementPointId);
    if (inputGainChanged(capture.inputGain))
        return fail(tr("The input volume changed during this capture. Repeat this position."));
    for (const auto& band : archive.locationSpectrum())
        capture.spectrum.append(band.toJson());
    if (!start || start->fieldCheck || start->sourceSnapshot != spec.value("sourceSnapshot").toObject() ||
        start->sourceId != QUuid(spec.value("sourceId").toString()) ||
        start->channelCount != quint32(spec.value("channels").toInt()) ||
        start->channel != quint32(spec.value("channel").toInt()) || !archive.inputComplete() ||
        recovery.invalidSamples || recovery.uncertainIntervals ||
        actualDuration < check.value("durationSeconds").toInt() ||
        actualDuration > check.value("durationSeconds").toInt() + 1 ||
        capture.ended.toMSecsSinceEpoch() - capture.started.toMSecsSinceEpoch() + 1000 < actualDuration * 1000 ||
        !levels.value("leqADb").isDouble() || !levels.value("leqCDb").isDouble() ||
        !std::isfinite(levels.value("leqADb").toDouble()) || !std::isfinite(levels.value("leqCDb").toDouble()))
        return fail(tr("The capture was incomplete or shorter than %1 seconds. Repeat this position.")
                        .arg(check.value("durationSeconds").toInt()));
    if (capture.spectrum.isEmpty())
        return fail(tr("The capture has no third-octave spectrum. Repeat this position."));
    capture.lastDigest = recovery.lastDigest;
    capture.chunkCount = recovery.chunkCount;
    return true;
}

// The transfer compares two captures taken one after the other, so it holds only if the
// noise did not drift during either of them.
bool Workspace::verifyLocationStationarity(const storage::TimeSeriesArchive& archive)
{
    const auto stationarity = math::LocationCorrection::stationarity(archive.locationSpectrum());
    if (!stationarity.tested)
        return fail(tr("The capture is too short to check the test noise for drift. Repeat this position."));
    if (!stationarity.drifting.isEmpty()) {
        QStringList frequencies;
        for (const auto frequency : stationarity.drifting.mid(0, 4))
            frequencies.append(QString::number(frequency, 'g', 4));
        return fail(tr("The test noise level drifted during this capture (%1 Hz). Keep the noise and the "
                       "surroundings steady, then repeat this position.")
                        .arg(frequencies.join(QStringLiteral(", "))));
    }
    return true;
}

bool Workspace::verifyLocationStability(const QString& measurementPointId, const storage::TimeSeriesArchive& archive,
                                        const LocationCapture& capture, double& variationA, double& variationC)
{
    StabilityMeter meter(archive.format().sampleRate, archive.format().pascalsPerFullScale);
    for (quint64 sequence = 0; sequence < capture.chunkCount; ++sequence) {
        storage::TimeSeriesChunk chunk;
        QString error;
        if (!storage::TimeSeriesArchive::readChunk(
                QDir(capture.root)
                    .filePath(measurementPointId + "/" + QString("%1.ofmts").arg(sequence, 20, 10, QChar('0'))),
                chunk, error))
            return fail(error);
        for (const auto& interval : chunk.intervals)
            meter.add(interval);
    }
    if (meter.windows < 2)
        return fail(tr("The stability of the test signal could not be determined. Repeat this position."));
    variationA = meter.maximumA - meter.minimumA;
    variationC = meter.maximumC - meter.minimumC;
    if (variationA > 1.5 || variationC > 1.5) {
        const bool cWorse = variationC >= variationA;
        return fail(
            tr("The test signal varied by %1 dB (limit 1.5 dB) in %2-weighting. Raise the test noise further above "
               "the background noise and keep it steady, then repeat this position.")
                .arg(QString::number(cWorse ? variationC : variationA, 'f', 1),
                     cWorse ? QStringLiteral("C") : QStringLiteral("A")));
    }
    return true;
}

QVariantMap Workspace::inspectLocationCheck(const QString& measurementPointId, const QString& captureId)
{
    clearError();
    if (!m_ready || QUuid(captureId).isNull() || QUuid(captureId).toString(QUuid::WithoutBraces) != captureId) {
        fail(tr("Select an identified location capture."));
        return {};
    }
    LocationCapture capture;
    if (!readLocationRequest(measurementPointId, captureId, capture) ||
        !readLocationManifest(measurementPointId, captureId, capture))
        return {};
    const auto& spec = capture.spec;
    const auto& check = capture.check;
    const auto signal = check.value("signalSettings").toObject().toVariantMap();
    if (signal.value("kind").toString() == "internal-pink-noise" && signal != testSignalSettings()) {
        fail(tr("The generator changed during the comparison. Repeat both positions with unchanged settings."));
        return {};
    }
    storage::TimeSeriesArchive archive(QDir(capture.root).filePath(measurementPointId),
                                       {QUuid(check.value("captureId").toString()), QUuid(measurementPointId),
                                        quint32(spec.value("sampleRate").toInt()),
                                        spec.value("pascalsPerFullScale").toDouble()});
    if (!archive.open()) {
        fail(archive.lastError());
        return {};
    }
    double variationA = 0, variationC = 0;
    if (!verifyLocationArchive(measurementPointId, archive, capture) || !verifyLocationStationarity(archive) ||
        !verifyLocationStability(measurementPointId, archive, capture, variationA, variationC))
        return {};
    return {{"captureId", captureId},
            {"digest", QString::fromLatin1(capture.lastDigest.toHex())},
            {"stabilityADb", variationA},
            {"stabilityCDb", variationC},
            {"manifestDigest",
             QString::fromLatin1(QCryptographicHash::hash(capture.manifestBytes, QCryptographicHash::Sha256).toHex())},
            {"position", check.value("position").toString()},
            {"locationName", check.value("locationName").toString()},
            {"durationSeconds", check.value("durationSeconds").toInt()},
            {"observedSeconds", capture.actualDuration},
            {"signalSettings", check.value("signalSettings").toObject().toVariantMap()},
            {"sourceSnapshot", spec.value("sourceSnapshot").toObject().toVariantMap()},
            {"baselineId", check.value("baselineId").toString()},
            {"leqADb", capture.levels.value("leqADb").toDouble()},
            {"leqCDb", capture.levels.value("leqCDb").toDouble()},
            {"spectrum", capture.spectrum},
            {"startedUtc", capture.manifest.value("startedUtc").toString()},
            {"endedUtc", capture.manifest.value("updatedUtc").toString()},
            {"inputGain", capture.inputGain.toVariantMap()}};
}

QVariantMap Workspace::applyCapturedLocation(const QString& measurementPointId, const QString& baselineId,
                                             const QString& targetId, bool confirmed)
{
    clearError();
    if (!m_ready || !m_locationAdjuster || !confirmed) {
        fail(tr("Confirm the measured location correction with an available source."));
        return {};
    }
    const auto baseline = inspectLocationCheck(measurementPointId, baselineId);
    if (baseline.isEmpty())
        return {};
    const auto target = inspectLocationCheck(measurementPointId, targetId);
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
    if (baseline.value("inputGain").toMap().contains("end") && target.value("inputGain").toMap().contains("start") &&
        inputGainAt(baseline, "end") != inputGainAt(target, "start")) {
        fail(tr("The input volume changed between the two positions. Repeat both positions."));
        return {};
    }
    // The transfer is measured per third-octave band, so every weighting curve
    // is corrected from the same measurement instead of only A and C.
    const auto transfer = math::LocationCorrection::transfer(
        math::LocationCorrection::bandsFromJson(QJsonArray::fromVariantList(baseline.value("spectrum").toList())),
        math::LocationCorrection::bandsFromJson(QJsonArray::fromVariantList(target.value("spectrum").toList())));
    QJsonArray bands;
    for (const auto& band : transfer)
        bands.append(QJsonObject{
            {"frequencyHz", band.frequencyHz}, {"transferDb", band.transferDb}, {"monitorDb", band.monitorDb}});
    if (bands.isEmpty()) {
        fail(tr("Both captures need a third-octave spectrum. Repeat both positions."));
        return {};
    }
    const QJsonObject location{
        {"enabled", true},
        {"method", "transfer"},
        {"measurementLocation", baseline.value("locationName").toString()},
        {"referenceLocation", target.value("locationName").toString()},
        {"bands", bands},
        {"evidence", baselineId + " / " + targetId},
        {"captures", QJsonArray{QJsonObject::fromVariantMap(baseline), QJsonObject::fromVariantMap(target)}}};
    return updateLocationCorrection(measurementPointId, location,
                                    QJsonObject::fromVariantMap(baseline.value("sourceSnapshot").toMap()));
}

QVariantMap Workspace::setLocationEnabled(const QString& measurementPointId, bool enabled)
{
    clearError();
    QSqlQuery query(m_database);
    query.prepare("SELECT snapshot FROM measurement_points WHERE id=?");
    query.addBindValue(measurementPointId);
    if (!m_ready || !query.exec() || !query.next()) {
        fail(tr("Select a prepared location with measured correction evidence."));
        return {};
    }
    const auto snapshot = QJsonDocument::fromJson(query.value(0).toString().toUtf8()).object();
    const auto source = snapshot.value("chain").toObject().value("sourceSnapshot").toObject();
    auto location = source.value("locationCorrection").toObject();
    if (location.value("method") != "transfer" || location.value("bands").toArray().isEmpty()) {
        fail(tr("Determine the location correction before enabling it."));
        return {};
    }
    location["enabled"] = enabled;
    return updateLocationCorrection(measurementPointId, location, source);
}

QVariantMap Workspace::updateLocationCorrection(const QString& measurementPointId, const QJsonObject& location,
                                                const QJsonObject& expectedSource)
{
    const auto problem = assessment::validateAudienceLocation(location);
    if (!m_ready || !m_locationAdjuster || !problem.isEmpty()) {
        fail(problem.isEmpty() ? tr("The source location binding is unavailable.") : problem);
        return {};
    }
    QJsonObject originalSource, adjustedSource;
    QString sourceId, measurementId;
    bool adjusted = false;
    const bool saved = transact([&]() {
        QSqlQuery query(m_database);
        query.prepare("SELECT s.id,s.job_id,s.state,p.job_point_id,p.snapshot "
                      "FROM measurement_points p JOIN measurements s ON s.id=p.measurement_id WHERE p.id=?");
        query.addBindValue(measurementPointId);
        if (!query.exec() || !query.next())
            return fail(tr("Cannot read the location preparation."));
        measurementId = query.value(0).toString();
        if (query.value(2).toString() != "preparing" || !requireUnrecordedPreparation(measurementId))
            return fail(tr("Only an unused preparation can receive a location correction."));
        auto snapshot = QJsonDocument::fromJson(query.value(4).toString().toUtf8()).object();
        auto chain = snapshot.value("chain").toObject();
        originalSource = chain.value("sourceSnapshot").toObject();
        if (originalSource != expectedSource)
            return fail(tr("The captured source no longer matches this preparation."));
        sourceId = snapshot.value("sourceId").toString();
        const auto jobId = query.value(1).toString();
        const auto jobPointId = query.value(3).toString();
        query.finish();
        query.prepare("SELECT chain FROM points WHERE id=? AND job_id=?");
        query.addBindValue(jobPointId);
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
        query.addBindValue(jobPointId);
        query.addBindValue(jobId);
        if (!query.exec() || query.numRowsAffected() != 1)
            return fail(tr("Cannot save the measured location correction."));
        query.prepare("UPDATE measurement_points SET snapshot=? WHERE id=?");
        query.addBindValue(QString::fromUtf8(QJsonDocument(snapshot).toJson(QJsonDocument::Compact)));
        query.addBindValue(measurementPointId);
        if (!query.exec() || query.numRowsAffected() != 1)
            return fail(tr("Cannot save the measured location correction."));
        return appendEvent(jobId, "location-correction-applied",
                           {{"measurementId", measurementId},
                            {"measurementPointId", measurementPointId},
                            {"oldSourceSnapshot", originalSource},
                            {"newSourceSnapshot", adjustedSource},
                            {"location", location}});
    });
    if (!saved) {
        if (adjusted) {
            const auto savedError = m_lastError;
            QJsonObject restored;
            QString error;
            if (!m_locationAdjuster(sourceId, adjustedSource, originalSource.value("locationCorrection").toObject(),
                                    restored, error) ||
                restored != originalSource)
                fail(tr("%1\nCannot restore the original source correction: %2").arg(savedError, error));
        }
        return {};
    }
    if (!reload())
        return {};
    for (const auto& value : m_measurements)
        if (value.toMap().value("id").toString() == measurementId)
            return value.toMap();
    fail(tr("Cannot reload the measurement."));
    return {};
}

QVariantMap Workspace::inspectGuidedCapture(const QString& measurementPointId, const QString& directory, bool post,
                                            QVariantMap& documentation)
{
    const auto preview = inspectCapturedCheck(measurementPointId, directory, post);
    if (preview.isEmpty())
        return {};
    QSqlQuery query(m_database);
    query.prepare(
        "SELECT s.operator,p.snapshot FROM measurement_points p JOIN measurements s ON s.id=p.measurement_id WHERE p.id=?");
    query.addBindValue(measurementPointId);
    if (!query.exec() || !query.next()) {
        fail(tr("Cannot read the guided check's operator and calibrator."));
        return {};
    }
    const auto snapshot = QJsonDocument::fromJson(query.value(1).toString().toUtf8()).object();
    QFile manifest(QDir(QFileInfo(directory).absolutePath()).filePath("measurement.json"));
    if (!manifest.open(QIODevice::ReadOnly) || manifest.size() > 1024 * 1024) {
        fail(tr("Cannot read the guided capture's start time."));
        return {};
    }
    const auto root = QJsonDocument::fromJson(manifest.readAll()).object();
    const auto request = root.value("request").toObject();
    const auto started = QDateTime::fromString(root.value("startedUtc").toString(), Qt::ISODateWithMs);
    const auto ended = QDateTime::fromString(root.value("updatedUtc").toString(), Qt::ISODateWithMs);
    const auto managedPath =
        QDir(QFileInfo(m_databasePath).absolutePath())
            .filePath("worker/recordings/" + root.value("measurementId").toString() + "/" + measurementPointId);
    if (manifest.error() != QFileDevice::NoError || root.value("state") != "stopped" || root.value("schema") != 1 ||
        root.value("kind") != "unvalidated-recording" || !QFileInfo(managedPath).isDir() ||
        QFileInfo(directory).isSymLink() || QFileInfo(manifest.fileName()).isSymLink() ||
        QFileInfo(directory).canonicalFilePath() != QFileInfo(managedPath).canonicalFilePath() || !started.isValid() ||
        !ended.isValid() || !root.value("startedUtc").toString().endsWith('Z') ||
        !root.value("updatedUtc").toString().endsWith('Z') || ended > QDateTime::currentDateTimeUtc() ||
        ended.toMSecsSinceEpoch() - started.toMSecsSinceEpoch() + 1000 <
            preview.value("durationSeconds").toDouble() * 1000 ||
        request.value("fieldCheck").toObject().value("captureId").toString() !=
            preview.value("evidence").toMap().value("measurement").toString() ||
        root.value("measurementId") != request.value("measurementId")) {
        fail(tr("The guided capture manifest does not match this check."));
        return {};
    }
    QSqlQuery requested(m_database);
    requested.prepare("SELECT payload FROM events WHERE kind='acoustic-check-requested' AND "
                      "job_id=(SELECT job_id FROM measurements WHERE id=?)");
    requested.addBindValue(preview.value("evidence").toMap().value("measurement"));
    if (!requested.exec()) {
        fail(tr("Cannot verify the guided capture request."));
        return {};
    }
    bool matched = false;
    while (requested.next()) {
        const auto payload = QJsonDocument::fromJson(requested.value(0).toString().toUtf8()).object();
        matched |= payload.value("measurementPointId") == QJsonValue(measurementPointId) &&
                   payload.value("request").toObject() == request;
    }
    if (!matched || requested.lastError().isValid()) {
        fail(tr("The guided capture must match its journaled request."));
        return {};
    }
    const auto duration = request.value("fieldCheck").toObject().value("durationSeconds");
    if (!duration.isDouble() || duration != QJsonValue(duration.toInt()) || duration.toInt() < 3 ||
        duration.toInt() > 300) {
        fail(tr("The guided capture request has an invalid duration."));
        return {};
    }
    if (!std::isfinite(preview.value("durationSeconds").toDouble()) ||
        preview.value("durationSeconds").toDouble() < duration.toDouble()) {
        fail(tr("The calibration check stopped before its selected duration. Measure again."));
        return {};
    }
    const auto inputGain = capturedInputGain(root, measurementPointId);
    if (inputGainChanged(inputGain)) {
        fail(tr("The input volume changed during the measurement. Measure again."));
        return {};
    }
    auto result = preview;
    describeInputGain(result, inputGain);
    documentation = {{"operatorName", query.value(0).toString()},
                     {"calibrator", snapshot.value("chain").toObject().value("calibrator").toString()},
                     {"evidenceReference", root.value("measurementId").toString()},
                     {"observedUtc", root.value("startedUtc").toString()},
                     {"confirmedForThisMeasurement", true}};
    if (!inputGain.isEmpty())
        documentation["inputGain"] = inputGain.toVariantMap();
    return result;
}

QVariantMap Workspace::inspectGuidedCheck(const QString& measurementPointId, const QString& directory, bool post)
{
    QVariantMap documentation;
    return inspectGuidedCapture(measurementPointId, directory, post, documentation);
}

bool Workspace::recordGuidedCheck(const QString& measurementPointId, const QString& directory,
                                  const QString& expectedDigest, bool post)
{
    QVariantMap documentation;
    if (inspectGuidedCapture(measurementPointId, directory, post, documentation).isEmpty())
        return false;
    return recordCapturedCheck(measurementPointId, directory, expectedDigest, documentation, post, CheckOrigin::Guided);
}

void Workspace::setAcousticGainAdjuster(const AcousticGainAdjuster& adjuster)
{
    m_acousticGainAdjuster = adjuster;
}

namespace
{

// State of one explicit acoustic gain adjustment of a prepared point's source.
struct GainAdjustment {
    QString measurementId, measurementState, jobId, jobPointId, sourceId;
    QString snapshotText, observationText;
    QJsonObject snapshot, observation, chain, originalSource, adjustedSource;
    QJsonArray outdated;
    double gain = 0.0;
};

QString readGainAdjustmentRow(const QSqlDatabase& database, const QString& measurementPointId, const QString& checkId,
                              GainAdjustment& adjustment)
{
    QSqlQuery query(database);
    query.prepare("SELECT s.id,s.job_id,s.state,p.job_point_id,p.snapshot,f.observation "
                  "FROM measurement_points p JOIN measurements s ON s.id=p.measurement_id "
                  "JOIN field_checks f ON f.measurement_point_id=p.id WHERE p.id=? AND f.id=?");
    query.addBindValue(measurementPointId);
    query.addBindValue(checkId);
    if (!query.exec() || !query.next())
        return Workspace::tr("Cannot read the documented acoustic pre-check: %1").arg(query.lastError().text());
    adjustment.measurementId = query.value(0).toString();
    adjustment.jobId = query.value(1).toString();
    adjustment.measurementState = query.value(2).toString();
    adjustment.jobPointId = query.value(3).toString();
    adjustment.snapshotText = query.value(4).toString();
    adjustment.observationText = query.value(5).toString();
    return {};
}

// Parses the documented pre-check and derives the source gain that applies its observed deviation.
QString proposeGain(GainAdjustment& adjustment, const QString& checkId)
{
    QJsonParseError snapshotError, observationError;
    const auto snapshotDoc = QJsonDocument::fromJson(adjustment.snapshotText.toUtf8(), &snapshotError);
    const auto observationDoc = QJsonDocument::fromJson(adjustment.observationText.toUtf8(), &observationError);
    if (snapshotError.error != QJsonParseError::NoError || !snapshotDoc.isObject() ||
        observationError.error != QJsonParseError::NoError || !observationDoc.isObject())
        return Workspace::tr("The acoustic observation or chain snapshot is damaged.");
    adjustment.snapshot = snapshotDoc.object();
    adjustment.outdated = adjustment.snapshot.value("outdatedCheckIds").toArray();
    if (adjustment.outdated.contains(QJsonValue(checkId)))
        return Workspace::tr("This check was made before the last gain change. Calibrate again.");
    adjustment.observation = observationDoc.object();
    const auto& observation = adjustment.observation;
    const auto evidence = observation.value("evidence").toObject();
    if (observation.value("kind") != QJsonValue("captured-observation") ||
        observation.value("phase") != QJsonValue("pre") || observation.value("inputComplete") != QJsonValue(true) ||
        observation.value("levelsAvailable") != QJsonValue(true) ||
        observation.value("stabilityAvailable") != QJsonValue(true) || !evidence.value("deviationDb").isDouble() ||
        !evidence.value("stabilityRangeDb").isDouble() || evidence.value("stabilityRangeDb").toDouble() > 0.5)
        return Workspace::tr(
            "A complete, unclipped captured pre-check with at least two valid one-second stability windows is required.");
    adjustment.chain = adjustment.snapshot.value("chain").toObject();
    adjustment.originalSource = adjustment.chain.value("sourceSnapshot").toObject();
    adjustment.sourceId = adjustment.snapshot.value("sourceId").toString();
    if (!adjustment.originalSource.value("gain").isDouble() ||
        acousticChain(observation.value("sourceSnapshot").toObject()) != acousticChain(adjustment.originalSource) ||
        !observation.value("pascalsPerFullScale").isDouble())
        return Workspace::tr("The documented observation must match the exact prepared source and pressure scale.");
    const auto scale = observation.value("pascalsPerFullScale").toDouble() *
                       std::pow(10.0, -evidence.value("deviationDb").toDouble() / 20.0);
    adjustment.gain = math::Calibration::gainDbFromPressureScale(scale);
    if (!std::isfinite(scale) || scale <= 0 || !std::isfinite(adjustment.gain) || adjustment.gain < -90 ||
        adjustment.gain > 90)
        return Workspace::tr("The observed acoustic adjustment is outside the source gain range (-90 to 90 dB).");
    return {};
}

// Every pre-check of this point was made with the old gain and no longer documents the chain.
QString outdateEarlierPreChecks(const QSqlDatabase& database, const QString& measurementPointId,
                                GainAdjustment& adjustment, QJsonArray& newlyOutdated)
{
    QSqlQuery query(database);
    query.prepare("SELECT id,observation FROM field_checks WHERE measurement_point_id=? ORDER BY rowid");
    query.addBindValue(measurementPointId);
    if (!query.exec())
        return Workspace::tr("Cannot read the earlier calibration checks: %1").arg(query.lastError().text());
    while (query.next()) {
        const auto id = query.value(0).toString();
        const auto check = QJsonDocument::fromJson(query.value(1).toString().toUtf8()).object();
        if (check.value("phase") == QJsonValue("pre") && !adjustment.outdated.contains(QJsonValue(id))) {
            adjustment.outdated.append(id);
            newlyOutdated.append(id);
        }
    }
    return {};
}

QString requireUnchangedJobPoint(const QSqlDatabase& database, const GainAdjustment& adjustment)
{
    QSqlQuery query(database);
    query.prepare("SELECT chain FROM points WHERE id=? AND job_id=?");
    query.addBindValue(adjustment.jobPointId);
    query.addBindValue(adjustment.jobId);
    if (!query.exec() || !query.next() ||
        QJsonDocument::fromJson(query.value(0).toString().toUtf8()).object() != adjustment.chain)
        return Workspace::tr("The job point changed; do not overwrite its newer measurement chain.");
    return {};
}

QString adjustSourceGain(const Workspace::AcousticGainAdjuster& adjuster, GainAdjustment& adjustment, bool& adjusted)
{
    QString error;
    if (!adjuster(adjustment.sourceId, adjustment.originalSource, adjustment.gain, std::nullopt,
                  adjustment.adjustedSource, error))
        return Workspace::tr("Cannot adjust the existing input source: %1").arg(error);
    adjusted = true;
    if (!onlyGainChanged(adjustment.originalSource, adjustment.adjustedSource) ||
        !adjustment.adjustedSource.value("gain").isDouble() ||
        std::abs(adjustment.adjustedSource.value("gain").toDouble() - adjustment.gain) > 0.001)
        return Workspace::tr("The source changed unexpectedly during the acoustic gain adjustment.");
    return {};
}

// Retains the adjusted chain in the job point and in the measurement point snapshot.
QString storeAdjustedChain(const QSqlDatabase& database, const QString& measurementPointId, const QString& checkId,
                           GainAdjustment& adjustment, double& appliedScale)
{
    adjustment.chain["sourceSnapshot"] = adjustment.adjustedSource;
    appliedScale = math::Calibration::pressureScaleFromGainDb(adjustment.adjustedSource.value("gain").toDouble());
    const auto& observation = adjustment.observation;
    adjustment.chain["acousticCalibration"] = QJsonObject{{"checkId", checkId},
                                                          {"capturedDigest", observation.value("capturedDigest")},
                                                          {"referenceDb", observation.value("referenceDb")},
                                                          {"frequencyHz", observation.value("frequencyHz")},
                                                          {"pascalsPerFullScale", appliedScale},
                                                          {"assessment", "unassessed"},
                                                          {"requiresControlCheck", true}};
    const auto chainText = QString::fromUtf8(QJsonDocument(adjustment.chain).toJson(QJsonDocument::Compact));
    QSqlQuery query(database);
    query.prepare("UPDATE points SET chain=? WHERE id=? AND job_id=?");
    query.addBindValue(chainText);
    query.addBindValue(adjustment.jobPointId);
    query.addBindValue(adjustment.jobId);
    if (!query.exec() || query.numRowsAffected() != 1)
        return Workspace::tr("Cannot retain the adjusted measurement chain: %1").arg(query.lastError().text());
    adjustment.snapshot["chain"] = adjustment.chain;
    adjustment.snapshot["outdatedCheckIds"] = adjustment.outdated;
    query.prepare("UPDATE measurement_points SET snapshot=? WHERE id=?");
    query.addBindValue(QString::fromUtf8(QJsonDocument(adjustment.snapshot).toJson(QJsonDocument::Compact)));
    query.addBindValue(measurementPointId);
    if (!query.exec() || query.numRowsAffected() != 1)
        return Workspace::tr("Cannot retain the adjusted measurement chain: %1").arg(query.lastError().text());
    return {};
}

QJsonObject gainAdjustedPayload(const GainAdjustment& adjustment, const QString& measurementPointId,
                                const QString& checkId, const QJsonArray& newlyOutdated, double appliedScale)
{
    return {{"measurementId", adjustment.measurementId},
            {"measurementPointId", measurementPointId},
            {"checkId", checkId},
            {"oldGainDb", adjustment.originalSource.value("gain")},
            {"newGainDb", adjustment.adjustedSource.value("gain")},
            {"outdatedCheckIds", newlyOutdated},
            {"oldSourceSnapshot", adjustment.originalSource},
            {"newSourceSnapshot", adjustment.adjustedSource},
            {"pascalsPerFullScale", appliedScale},
            {"reason", "Explicit gain adjustment; earlier pre-checks are outdated; repeat pre-check required."}};
}

// Puts the previous gain back when the workspace could not retain the adjustment.
bool restoreSourceGain(const Workspace::AcousticGainAdjuster& adjuster, const GainAdjustment& adjustment,
                       QString& error)
{
    QJsonObject restored;
    return adjuster(adjustment.sourceId, adjustment.adjustedSource, adjustment.originalSource.value("gain").toDouble(),
                    adjustment.originalSource.value("lastCalibration").toObject(), restored, error) &&
           restored == adjustment.originalSource;
}

} // namespace

QVariantMap Workspace::applyCapturedGain(const QString& measurementPointId, const QString& checkId, bool confirmed)
{
    clearError();
    if (!m_ready || !m_acousticGainAdjuster || !confirmed) {
        fail(tr("Confirm an explicit adjustment of the existing source gain with a ready source binding."));
        return {};
    }
    GainAdjustment adjustment;
    bool adjusted = false;
    const bool saved = transact([&]() {
        QString error = readGainAdjustmentRow(m_database, measurementPointId, checkId, adjustment);
        if (!error.isEmpty())
            return fail(error);
        if (adjustment.measurementState != "preparing" || !requireUnrecordedPreparation(adjustment.measurementId))
            return fail(tr("Only an unused preparation can receive an acoustic gain adjustment."));
        QJsonArray newlyOutdated;
        double appliedScale = 0.0;
        for (const auto& step : std::initializer_list<std::function<QString()>>{
                 [&] { return proposeGain(adjustment, checkId); },
                 [&] { return outdateEarlierPreChecks(m_database, measurementPointId, adjustment, newlyOutdated); },
                 [&] { return requireUnchangedJobPoint(m_database, adjustment); },
                 [&] { return adjustSourceGain(m_acousticGainAdjuster, adjustment, adjusted); },
                 [&] {
                     return storeAdjustedChain(m_database, measurementPointId, checkId, adjustment, appliedScale);
                 }}) {
            error = step();
            if (!error.isEmpty())
                return fail(error);
        }
        return appendEvent(adjustment.jobId, "acoustic-gain-adjusted",
                           gainAdjustedPayload(adjustment, measurementPointId, checkId, newlyOutdated, appliedScale));
    });
    if (!saved) {
        if (adjusted) {
            const auto savedError = m_lastError;
            QString error;
            if (!restoreSourceGain(m_acousticGainAdjuster, adjustment, error))
                fail(tr("%1\nThe source gain could not be restored: %2. Inspect the source before continuing.")
                         .arg(savedError, error));
        }
        return {};
    }
    if (!reload())
        return {};
    for (const auto& value : m_measurements) {
        const auto measurement = value.toMap();
        if (measurement.value("id").toString() == adjustment.measurementId)
            return measurement;
    }
    fail(tr("Cannot reload the measurement."));
    return {};
}

QVariantMap Workspace::inspectCapturedPreCheck(const QString& measurementPointId, const QString& directory)
{
    return inspectCapturedCheck(measurementPointId, directory, false);
}

QVariantMap Workspace::inspectCapturedPostCheck(const QString& measurementPointId, const QString& directory)
{
    return inspectCapturedCheck(measurementPointId, directory, true);
}

QVariantMap Workspace::inspectCapturedCheck(const QString& measurementPointId, const QString& directory, bool post)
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
    point.prepare("SELECT s.id,s.state,p.snapshot,s.profile FROM measurement_points p "
                  "JOIN measurements s ON s.id=p.measurement_id WHERE p.id=?");
    point.addBindValue(measurementPointId);
    if (!point.exec()) {
        fail(tr("Cannot read the measurement's chain: %1").arg(point.lastError().text()));
        return {};
    }
    if (!point.next() || point.value(1).toString() != "preparing") {
        fail(tr("Captured checks require an existing measurement preparation."));
        return {};
    }
    const auto measurementId = QUuid(point.value(0).toString());
    QJsonObject recordedPoint;
    if (post) {
        QJsonObject recording;
        if (!readMeasurementEvent(point.value(0).toString(), "measurement-recording-imported", recording))
            return {};
        if (recording.isEmpty()) {
            fail(tr("Verify the stopped recording before documenting its post-check."));
            return {};
        }
        for (const auto& value : recording.value("points").toArray())
            if (value.toObject().value("id") == QJsonValue(measurementPointId))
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
        fail(tr("The measurement's chain snapshot is damaged."));
        return {};
    }
    const auto snapshot = document.object();
    const auto chain = snapshot.value("chain").toObject();
    const auto requiredScale =
        post ? recordedPoint.value("pascalsPerFullScale").toDouble()
             : chain.value("acousticCalibration").toObject().value("pascalsPerFullScale").toDouble();
    if ((post || chain.contains("acousticCalibration")) && (!std::isfinite(requiredScale) || requiredScale <= 0)) {
        fail(tr("The retained acoustic calibration pressure factor is invalid."));
        return {};
    }
    const auto profile = QJsonDocument::fromJson(point.value(3).toString().toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !profile.isObject()) {
        fail(tr("The measurement rule profile is damaged."));
        return {};
    }
    return inspectAcousticArchive(directory, measurementId.toString(QUuid::WithoutBraces), measurementPointId,
                                  snapshot.value("sourceId").toString(), chain.value("sourceSnapshot").toObject(), post,
                                  requiredScale, profile.object(), chain.value("audienceLocation").toObject());
}

QVariantMap Workspace::inspectAcousticArchive(const QString& directory, const QString& measurementId,
                                              const QString& measurementPointId, const QString& sourceId,
                                              const QJsonObject& source, bool post, double requiredScale,
                                              const QJsonObject& profile, const QJsonObject& location)
{
    storage::TimeSeriesChunk first;
    QString error;
    if (!storage::TimeSeriesArchive::readChunk(QDir(directory).filePath("00000000000000000000.ofmts"), first, error)) {
        fail(tr("Cannot inspect captured check: %1").arg(error));
        return {};
    }
    if (!validateMeasurementInputRate(QJsonValue(double(first.format.sampleRate))))
        return {};
    if (first.format.measurementId != QUuid(measurementId) ||
        first.format.measurementPointId != QUuid(measurementPointId)) {
        fail(tr("The archive belongs to a different measurement or measurement point."));
        return {};
    }
    if (requiredScale != 0 && first.format.pascalsPerFullScale != requiredScale) {
        fail(tr("The check must retain the measurement's pressure factor."));
        return {};
    }
    storage::TimeSeriesArchive archive(directory, first.format);
    if (!archive.open()) {
        fail(archive.lastError());
        return {};
    }
    const auto start = archive.sourceStart();
    const auto check = archive.fieldCheck();
    const auto phase = post ? math::FieldCheckConfiguration::Phase::Post : math::FieldCheckConfiguration::Phase::Pre;
    if (!start || !check || check->configuration.phase != phase || !start->fieldCheck ||
        start->fieldCheck->phase != phase) {
        fail(tr("A finalized captured check with the requested pre/post phase is required."));
        return {};
    }
    if (start->sourceId != QUuid(sourceId) || acousticChain(start->sourceSnapshot) != acousticChain(source)) {
        fail(tr("The captured source configuration does not match this measurement's immutable chain."));
        return {};
    }
    const auto evidence = archive.fieldCheckEvidence();
    const auto bytes = QJsonDocument(evidence).toJson(QJsonDocument::Compact);
    QVariantMap preview{
        {"digest", QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex())},
        {"evidence", evidence.toVariantMap()},
        {"durationSeconds", check->energy.durationSeconds},
        {"inputComplete", archive.inputComplete()},
        {"levelsAvailable", check->levelsAvailable},
        {"stabilityAvailable", check->stabilityAvailable},
        {"referenceDb", check->configuration.referenceDb},
        {"frequencyHz", check->configuration.nominalFrequencyHz},
        {"sourceId", start->sourceId.toString(QUuid::WithoutBraces)},
        {"sourceSnapshot", start->sourceSnapshot.toVariantMap()},
        {"channel", start->channel},
        {"channels", start->channelCount},
        {"sampleRate", first.format.sampleRate},
        {"pascalsPerFullScale", first.format.pascalsPerFullScale}};
    if (!post && archive.inputComplete() && check->levelsAvailable && check->stabilityAvailable) {
        const auto scale = first.format.pascalsPerFullScale * std::pow(10.0, -check->deviationDb / 20.0);
        const auto gain = math::Calibration::gainDbFromPressureScale(scale);
        if (std::isfinite(gain) && gain >= -90 && gain <= 90) {
            preview["suggestedGainDb"] = gain;
            // The calibrator fixes the clip level, so the range is shown before the correction is applied.
            preview["measurementRange"] = assessment::measurementRange(profile, location, scale).toVariantMap();
        }
    }
    return preview;
}

void Workspace::setCalibrationSourceResolver(const RecordingSourceResolver& resolver)
{
    m_calibrationSourceResolver = resolver;
}

QVariantMap Workspace::prepareSourceAcousticCheck(const QString& sourceId, double referenceDb, double frequencyHz,
                                                  int durationSeconds)
{
    clearError();
    if (!m_ready || !m_sourceSnapshotReader || !m_calibrationSourceResolver || QUuid(sourceId).isNull() ||
        QUuid(sourceId).toString(QUuid::WithoutBraces) != sourceId || durationSeconds < 3 || durationSeconds > 300) {
        fail(tr("Select an available local input source and a 3-300 second calibration."));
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
    const math::FieldCheckConfiguration configuration{math::FieldCheckConfiguration::Phase::Pre, referenceDb,
                                                      frequencyHz};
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
    const QJsonObject request{{"measurementId", captureId},
                              {"operatorName", tr("Source calibration (operator not documented)")},
                              {"confirmedUnvalidated", true},
                              {"points", QJsonArray{binding}},
                              {"fieldCheck", QJsonObject{{"captureId", captureId},
                                                         {"phase", "pre"},
                                                         {"referenceDb", referenceDb},
                                                         {"nominalFrequencyHz", frequencyHz},
                                                         {"durationSeconds", durationSeconds},
                                                         {"pressureScaleProvenance", "existing-ofm-spl-gain"}}}};
    if (QJsonDocument(request).toJson(QJsonDocument::Compact).size() + 1024 >
        worker::inputprotocol::MaximumControlBytes) {
        fail(tr("The acoustic source snapshot is too large for a worker request."));
        return {};
    }
    m_sourceAcousticRequests.insert(sourceId, request);
    return request.toVariantMap();
}

QVariantMap Workspace::inspectSourceAcousticCheck(const QString& sourceId, const QString& captureId)
{
    clearError();
    const auto request = m_sourceAcousticRequests.value(sourceId);
    if (!m_ready || request.isEmpty() || request.value("measurementId") != QJsonValue(captureId)) {
        fail(tr("This source calibration is no longer current. Measure again."));
        return {};
    }
    const auto root = QDir(QFileInfo(m_databasePath).absolutePath()).filePath("worker/recordings/" + captureId);
    const auto directory = QDir(root).filePath(sourceId);
    QFile manifestFile(QDir(root).filePath("measurement.json"));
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
        manifest.value("measurementId") != QJsonValue(captureId) || manifest.value("request").toObject() != request ||
        !started.isValid() || !ended.isValid() || !manifest.value("startedUtc").toString().endsWith('Z') ||
        !manifest.value("updatedUtc").toString().endsWith('Z') || ended < started ||
        ended > QDateTime::currentDateTimeUtc()) {
        fail(tr("A complete, stopped capture matching the source calibration request is required."));
        return {};
    }
    const auto spec = request.value("points").toArray().first().toObject();
    const auto check = request.value("fieldCheck").toObject();
    const auto preview =
        inspectAcousticArchive(directory, captureId, sourceId, sourceId, spec.value("sourceSnapshot").toObject(), false,
                               spec.value("pascalsPerFullScale").toDouble());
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
    const auto inputGain = capturedInputGain(manifest, sourceId);
    if (inputGainChanged(inputGain)) {
        fail(tr("The input volume changed during the measurement. Measure again."));
        return {};
    }
    auto result = preview;
    describeInputGain(result, inputGain);
    return result;
}

bool Workspace::applySourceAcousticGain(const QString& sourceId, const QString& captureId,
                                        const QString& expectedDigest, bool confirmed)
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
    const auto spec = m_sourceAcousticRequests.value(sourceId).value("points").toArray().first().toObject();
    const auto original = spec.value("sourceSnapshot").toObject();
    QJsonObject binding, adjusted;
    QString error;
    if ((m_sourceActivityGuard && !m_sourceActivityGuard(sourceId, error)) ||
        !m_calibrationSourceResolver(sourceId, original, binding, error))
        return fail(tr("The source changed or is in use. Repeat calibration: %1").arg(error));
    for (const auto* key : {"device", "channel", "channels", "sampleRate"})
        if (binding.value(key) != spec.value(key))
            return fail(tr("The source input changed. Repeat calibration."));
    const auto gain = preview.value("suggestedGainDb").toDouble();
    if (!m_acousticGainAdjuster(sourceId, original, gain, std::nullopt, adjusted, error))
        return fail(tr("Cannot adjust the existing input source: %1").arg(error));
    if (!onlyGainChanged(original, adjusted) || !adjusted.value("gain").isDouble() ||
        !std::isfinite(adjusted.value("gain").toDouble()) ||
        std::abs(adjusted.value("gain").toDouble() - gain) > 0.001) {
        QJsonObject restored;
        if (!m_acousticGainAdjuster(sourceId, adjusted, original.value("gain").toDouble(),
                                    original.value("lastCalibration").toObject(), restored, error) ||
            restored != original)
            return fail(
                tr("Calibration changed the source unexpectedly and its gain could not be restored: %1").arg(error));
        return fail(tr("Calibration changed the source unexpectedly. The original gain was restored."));
    }
    m_sourceAcousticRequests.remove(sourceId);
    return true;
}

QVariantMap Workspace::inspectSourceCalibration(const QString& measurementPointId, const QString& captureId,
                                                QVariantMap& documentation)
{
    if (!m_ready || !m_recordingSourceResolver || QUuid(captureId).isNull() ||
        QUuid(captureId).toString(QUuid::WithoutBraces) != captureId) {
        fail(tr("Select a source calibration of this workspace."));
        return {};
    }
    QSqlQuery point(m_database);
    point.prepare("SELECT s.id,s.state,s.operator,s.profile,p.snapshot FROM measurement_points p "
                  "JOIN measurements s ON s.id=p.measurement_id WHERE p.id=?");
    point.addBindValue(measurementPointId);
    if (!point.exec() || !point.next() || point.value(1).toString() != "preparing") {
        fail(tr("Only an unused preparation can take over a source calibration."));
        return {};
    }
    const auto measurementId = point.value(0).toString();
    const auto operatorName = point.value(2).toString();
    const auto profile = QJsonDocument::fromJson(point.value(3).toString().toUtf8()).object();
    const auto snapshot = QJsonDocument::fromJson(point.value(4).toString().toUtf8()).object();
    point.finish();
    if (!requireUnrecordedPreparation(measurementId))
        return {};
    const auto sourceId = snapshot.value("sourceId").toString();
    const auto chain = snapshot.value("chain").toObject();
    const auto source = chain.value("sourceSnapshot").toObject();
    const auto calibrator = chain.value("calibrator").toString().trimmed();
    if (sourceId.isEmpty() || !source.value("gain").isDouble() || calibrator.isEmpty()) {
        fail(tr("The measurement point needs its source gain and a documented calibrator."));
        return {};
    }
    const auto root = QDir(QFileInfo(m_databasePath).absolutePath()).filePath("worker/recordings/" + captureId);
    const auto directory = QDir(root).filePath(sourceId);
    QFile manifestFile(QDir(root).filePath("measurement.json"));
    if (QFileInfo(root).isSymLink() || QFileInfo(directory).isSymLink() || !QFileInfo(directory).isDir() ||
        QFileInfo(manifestFile.fileName()).isSymLink() || !manifestFile.open(QIODevice::ReadOnly) ||
        manifestFile.size() > 1024 * 1024) {
        fail(tr("Cannot read the source calibration capture."));
        return {};
    }
    const auto manifest = QJsonDocument::fromJson(manifestFile.readAll()).object();
    const auto request = manifest.value("request").toObject();
    const auto points = request.value("points").toArray();
    const auto spec = points.first().toObject();
    const auto check = request.value("fieldCheck").toObject();
    const auto started = QDateTime::fromString(manifest.value("startedUtc").toString(), Qt::ISODateWithMs);
    const auto ended = QDateTime::fromString(manifest.value("updatedUtc").toString(), Qt::ISODateWithMs);
    if (manifestFile.error() != QFileDevice::NoError || manifest.value("schema") != 1 ||
        manifest.value("kind") != "unvalidated-recording" || manifest.value("state") != "stopped" ||
        manifest.value("measurementId") != QJsonValue(captureId) ||
        request.value("measurementId") != QJsonValue(captureId) || points.size() != 1 ||
        spec.value("id") != QJsonValue(sourceId) || check.value("captureId") != QJsonValue(captureId) ||
        check.value("phase") != "pre" || check.value("pressureScaleProvenance") != "existing-ofm-spl-gain" ||
        !started.isValid() || !ended.isValid() || !manifest.value("startedUtc").toString().endsWith('Z') ||
        !manifest.value("updatedUtc").toString().endsWith('Z') || ended < started ||
        ended > QDateTime::currentDateTimeUtc()) {
        fail(tr("The capture is not a completed source calibration of this measurement point's source."));
        return {};
    }
    const auto preview =
        inspectAcousticArchive(directory, captureId, sourceId, sourceId, spec.value("sourceSnapshot").toObject(), false,
                               math::Calibration::pressureScaleFromGainDb(source.value("gain").toDouble()), profile,
                               chain.value("audienceLocation").toObject());
    if (preview.isEmpty())
        return {};
    QJsonObject binding;
    QString error;
    if (!m_recordingSourceResolver(sourceId, source, binding, error)) {
        fail(tr("The prepared input source cannot be bound: %1").arg(error));
        return {};
    }
    for (const auto* key : {"device", "channel", "channels", "sampleRate"})
        if (binding.value(key) != spec.value(key)) {
            fail(tr("The source input changed after this calibration."));
            return {};
        }
    const auto duration = preview.value("durationSeconds").toDouble();
    if (!std::isfinite(duration) || duration < check.value("durationSeconds").toDouble() ||
        ended.toMSecsSinceEpoch() - started.toMSecsSinceEpoch() + 1000 < duration * 1000) {
        fail(tr("The source calibration stopped before its selected duration."));
        return {};
    }
    const auto evidence = preview.value("evidence").toMap();
    if (!preview.value("inputComplete").toBool() || !preview.value("levelsAvailable").toBool() ||
        !preview.value("stabilityAvailable").toBool() || evidence.value("clippedSampleCount").toLongLong() != 0 ||
        evidence.value("stabilityRangeDb").toDouble() > 0.5 ||
        !(std::abs(evidence.value("deviationDb").toDouble()) < NegligibleCalibrationDeviationDb)) {
        fail(tr("The source calibration must be complete, unclipped, stable and match the calibrator."));
        return {};
    }
    const auto inputGain = capturedInputGain(manifest, sourceId);
    auto result = preview;
    describeInputGain(result, inputGain);
    const auto live =
        m_calibrationStateReader ? m_calibrationStateReader(sourceId).value("chain").toObject() : QJsonObject();
    if (inputGainChanged(inputGain) || live.isEmpty() || observedChain(result) != live) {
        fail(tr("The measurement chain changed after the source calibration."));
        return {};
    }
    result["captureId"] = captureId;
    result["observedUtc"] = manifest.value("startedUtc").toString();
    result["operatorName"] = operatorName;
    result["calibrator"] = calibrator;
    documentation = {{"operatorName", operatorName},
                     {"calibrator", calibrator},
                     {"evidenceReference", captureId},
                     {"observedUtc", manifest.value("startedUtc").toString()},
                     {"confirmedForThisMeasurement", true}};
    if (!inputGain.isEmpty())
        documentation["inputGain"] = inputGain.toVariantMap();
    return result;
}

bool Workspace::confirmSourceCalibration(const QString& sourceId, const QString& captureId,
                                         const QString& expectedDigest)
{
    clearError();
    if (!m_calibrationRecorder || !m_calibrationStateReader)
        return fail(tr("The source calibration cannot be recorded here."));
    const auto preview = inspectSourceAcousticCheck(sourceId, captureId);
    if (preview.isEmpty())
        return false;
    const auto evidence = preview.value("evidence").toMap();
    if (expectedDigest.isEmpty() || preview.value("digest").toString() != expectedDigest ||
        !preview.value("inputComplete").toBool() || !preview.value("levelsAvailable").toBool() ||
        !preview.value("stabilityAvailable").toBool() || evidence.value("clippedSampleCount").toLongLong() != 0 ||
        evidence.value("stabilityRangeDb").toDouble() > 0.5 ||
        !(std::abs(evidence.value("deviationDb").toDouble()) < NegligibleCalibrationDeviationDb))
        return fail(tr("A complete, unclipped and stable calibration matching the calibrator is required."));
    if (observedChain(preview) != m_calibrationStateReader(sourceId).value("chain").toObject())
        return fail(tr("The source changed after the calibration. Measure again."));
    QString error;
    if (!m_calibrationRecorder(sourceId, captureId, error))
        return fail(tr("Cannot record the calibration: %1").arg(error));
    m_sourceAcousticRequests.remove(sourceId);
    return true;
}

bool Workspace::recordCapturedPreCheck(const QString& measurementPointId, const QString& directory,
                                       const QString& expectedDigest, const QVariantMap& documentation)
{
    return recordCapturedCheck(measurementPointId, directory, expectedDigest, documentation, false);
}

bool Workspace::recordCapturedPostCheck(const QString& measurementPointId, const QString& directory,
                                        const QString& expectedDigest, const QVariantMap& documentation)
{
    return recordCapturedCheck(measurementPointId, directory, expectedDigest, documentation, true);
}

bool Workspace::recordCapturedCheck(const QString& measurementPointId, const QString& capture,
                                    const QString& expectedDigest, const QVariantMap& documentation, bool post,
                                    CheckOrigin origin)
{
    const bool adopted = origin == CheckOrigin::SourceCalibration;
    clearError();
    for (const auto* key : {"operatorName", "calibrator", "evidenceReference"}) {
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
            QVariantMap adoptedDocumentation;
            const auto inspected = adopted ? inspectSourceCalibration(measurementPointId, capture, adoptedDocumentation)
                                           : inspectCapturedCheck(measurementPointId, capture, post);
            if (inspected.isEmpty())
                return false;
            if (expectedDigest.isEmpty() || inspected.value("digest").toString() != expectedDigest)
                return fail(tr("The captured observation changed. Inspect it again before confirming."));
            QSqlQuery point(m_database);
            point.prepare("SELECT s.id,s.job_id,s.created_utc,p.snapshot FROM measurement_points p "
                          "JOIN measurements s ON s.id=p.measurement_id WHERE p.id=?");
            point.addBindValue(measurementPointId);
            if (!point.exec() || !point.next())
                return fail(tr("Cannot read measurement preparation: %1").arg(point.lastError().text()));
            const auto measurementId = point.value(0).toString();
            const auto jobId = point.value(1).toString();
            const auto created = QDateTime::fromString(point.value(2).toString(), Qt::ISODateWithMs);
            const auto snapshot = QJsonDocument::fromJson(point.value(3).toString().toUtf8()).object();
            // An adopted Analysis calibration precedes the preparation; its unchanged chain is verified instead.
            if (!created.isValid() || (!adopted && observed < created) ||
                observed.msecsTo(QDateTime::currentDateTimeUtc()) / 1000.0 <
                    inspected.value("durationSeconds").toDouble())
                return fail(tr("The entire documented check must be after this preparation and in the past."));
            if (post) {
                QJsonObject recording;
                if (!readMeasurementEvent(measurementId, "measurement-recording-imported", recording))
                    return false;
                const auto ended = QDateTime::fromString(recording.value("endedUtc").toString(), Qt::ISODateWithMs);
                if (!ended.isValid() || observed < ended)
                    return fail(tr("A post-check must start after the recorded measurement ended."));
            }
            if (documentation.value("calibrator").toString().trimmed() !=
                snapshot.value("chain").toObject().value("calibrator").toString().trimmed())
                return fail(tr("The observed calibrator does not match this measurement's documented chain."));
            point.finish();
            QSqlQuery duplicate(m_database);
            duplicate.prepare("SELECT observation FROM field_checks WHERE measurement_point_id=?");
            duplicate.addBindValue(measurementPointId);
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
            for (const auto* key : {"measurementRange", "captureId", "operatorName", "calibrator", "observedUtc"})
                record.remove(key);
            if (adopted)
                record.insert("provenance", "source-calibration");
            record.insert("kind", "captured-observation");
            record.insert("phase", post ? "post" : "pre");
            record.insert("capturedDigest", expectedDigest);
            record.insert("assessment", "unassessed");
            record.insert("observedUtc", observed.toUTC().toString(Qt::ISODateWithMs));
            for (const auto* key : {"operatorName", "calibrator", "evidenceReference"})
                record.insert(key, documentation.value(key).toString().trimmed());
            if (documentation.value("inputGain").toMap().contains("end"))
                record.insert("inputGain", QJsonObject::fromVariantMap(documentation.value("inputGain").toMap()));
            record.insert("timeProvenance", origin != CheckOrigin::Declared
                                                ? "worker-system-clock-not-independent-clock-validation"
                                                : "operator-declared-not-native-clock");
            record.insert("confirmedForThisMeasurement", true);
            QSqlQuery insert(m_database);
            insert.prepare(
                "INSERT INTO field_checks(id,measurement_point_id,recorded_utc,observation,supersedes_id,reason) "
                "VALUES(?,?,?,?,NULL,'')");
            insert.addBindValue(checkId);
            insert.addBindValue(measurementPointId);
            insert.addBindValue(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
            insert.addBindValue(QString::fromUtf8(QJsonDocument(record).toJson(QJsonDocument::Compact)));
            if (!insert.exec())
                return fail(tr("Cannot document captured check: %1").arg(insert.lastError().text()));
            return appendEvent(jobId, post ? "captured-post-check-documented" : "captured-pre-check-documented",
                               adopted ? QJsonObject{{"measurementId", measurementId},
                                                     {"measurementPointId", measurementPointId},
                                                     {"checkId", checkId},
                                                     {"capturedDigest", expectedDigest},
                                                     {"sourceCalibrationCaptureId", capture}}
                                       : QJsonObject{{"measurementId", measurementId},
                                                     {"measurementPointId", measurementPointId},
                                                     {"checkId", checkId},
                                                     {"capturedDigest", expectedDigest}});
        }))
        return false;
    return reload();
}

} // namespace workspace
