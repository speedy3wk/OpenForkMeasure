#include "workspace.h"
#include "assessment/assessment.h"
#include "worker/inputprotocol.h"
#include "storage/eventaudioarchive.h"
#include "storage/timeseriesarchive.h"
#include "math/calibration.h"
#include "math/leq.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPromise>
#include <QSqlQuery>
#include <QSqlError>
#include <QThreadPool>
#include <QTimeZone>
#include <algorithm>
#include <cmath>
#include <limits>

namespace workspace
{

bool Workspace::validateMeasurementInputRate(const QJsonValue& sampleRate)
{
    return worker::inputprotocol::validMeasurementSampleRate(sampleRate) ||
           fail(tr("Input sample rates must be between %1 and %2 Hz.")
                    .arg(worker::inputprotocol::MinimumMeasurementSampleRate)
                    .arg(worker::inputprotocol::MaximumMeasurementSampleRate));
}

void Workspace::setRecordingPositionReader(const RecordingPositionReader& reader)
{
    m_recordingPositionReader = reader;
}

bool Workspace::recordingPointPosition(const QVariantMap& measurement, const QString& measurementPointId,
                                       quint64& lastFrame, quint32& sampleRate)
{
    const auto state = measurement.value("state").toString();
    if (state == "recorded") {
        QVariantMap point;
        for (const auto& entry : measurement.value("recordingEvidence").toMap().value("points").toList())
            if (entry.toMap().value("id").toString() == measurementPointId)
                point = entry.toMap();
        bool countOk = false, missingOk = false, rateOk = false;
        const auto count = point.value("sampleCount").toString().toULongLong(&countOk);
        const auto missing = point.value("missingSamples").toString().toULongLong(&missingOk);
        const auto rate = point.value("sampleRate").toInt(&rateOk);
        if (!countOk || !missingOk || missing > std::numeric_limits<quint64>::max() - count || !rateOk || rate < 1 ||
            rate > 1536000 || point.value("sampleRate").toDouble() != rate)
            return fail(tr("The recorded point's sample range or rate is damaged."));
        lastFrame = count + missing;
        sampleRate = quint32(rate);
        return true;
    }
    if (state != "recording-requested")
        return fail(tr("The measurement has no current recording position."));
    QString error;
    if (!m_recordingPositionReader || !m_recordingPositionReader(measurement.value("id").toString(), measurementPointId,
                                                                 lastFrame, sampleRate, error))
        return fail(error.isEmpty() ? tr("The current recording position cannot be verified.") : error);
    if (sampleRate < 1 || sampleRate > 1536000)
        return fail(tr("The current recording sample rate cannot be verified."));
    return true;
}

bool Workspace::recordOperatorAnnotation(const QString& measurementId, const QString& measurementPointId,
                                         const QString& sampleFrame, const QString& author, const QString& category,
                                         const QString& text)
{
    clearError();
    // An empty position means "now": the current recording position at save time.
    const bool now = sampleFrame.isEmpty();
    bool frameOk = now;
    quint64 frame = now ? 0 : sampleFrame.toULongLong(&frameOk);
    const auto name = author.trimmed();
    const auto label = category.trimmed();
    const auto note = text.trimmed();
    if (!m_ready || !frameOk || (!now && sampleFrame != QString::number(frame)) || name.isEmpty() ||
        name.size() > 200 || label.size() > 100 || note.size() > 4096 || (label.isEmpty() && note.isEmpty()))
        return fail(tr("Enter an operator, a valid position and a category or note."));
    const auto measurement = std::find_if(m_measurements.cbegin(), m_measurements.cend(), [&](const QVariant& entry) {
        return entry.toMap().value("id").toString() == measurementId;
    });
    if (measurement == m_measurements.cend())
        return fail(tr("Select an existing measurement."));
    const auto current = measurement->toMap();
    const auto state = current.value("state").toString();
    if (state != "recording-requested" && state != "recorded")
        return fail(tr("Operator annotations require a measurement recording."));
    QJsonObject request;
    if (!readRecordingRequest(measurementId, request))
        return false;
    QJsonObject point;
    for (const auto& entry : request.value("points").toArray())
        if (entry.toObject().value("id") == measurementPointId)
            point = entry.toObject();
    const auto requestedRate = point.value("sampleRate").toInt(-1);
    if (point.isEmpty() || requestedRate <= 0 || point.value("sampleRate") != QJsonValue(requestedRate))
        return fail(tr("The annotation point is not part of this recording."));
    quint64 lastFrame = 0;
    quint32 sampleRate = 0;
    if (!recordingPointPosition(current, measurementPointId, lastFrame, sampleRate))
        return false;
    if (now)
        frame = lastFrame;
    if (frame > lastFrame)
        return fail(tr("The annotation position is outside the recorded point."));
    const QJsonObject annotation{{"measurementId", measurementId},
                                 {"measurementPointId", measurementPointId},
                                 {"id", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                                 {"kind", "operator-assessment"},
                                 {"frameReference", "operator-supplied-source-frame"},
                                 {"sampleFrame", QString::number(frame)},
                                 {"sampleRate", int(sampleRate)},
                                 {"author", name},
                                 {"category", label},
                                 {"text", note}};
    if (!transact([&]() {
            return appendEvent(current.value("jobId").toString(), "operator-annotation-recorded", annotation);
        }))
        return false;
    emit operatorAnnotationsChanged(measurementId);
    return true;
}

QVariantMap Workspace::operatorAnnotations(const QString& measurementId, int offset, int limit)
{
    clearError();
    if (!m_ready || offset < 0 || limit < 1 || limit > 100) {
        fail(tr("Select a valid operator-annotation page."));
        return {{"error", m_lastError}};
    }
    const auto measurement = std::find_if(m_measurements.cbegin(), m_measurements.cend(), [&](const QVariant& entry) {
        return entry.toMap().value("id").toString() == measurementId;
    });
    if (measurement == m_measurements.cend()) {
        fail(tr("Select an existing measurement."));
        return {{"error", m_lastError}};
    }
    QSqlQuery query(m_database);
    query.prepare("SELECT sequence,utc,payload FROM events WHERE job_id=? AND kind=? AND payload LIKE ? "
                  "ORDER BY sequence LIMIT ? OFFSET ?");
    query.addBindValue(measurement->toMap().value("jobId"));
    query.addBindValue("operator-annotation-recorded");
    query.addBindValue(QString("%\"measurementId\":\"%1\"%").arg(measurementId));
    query.addBindValue(limit + 1);
    query.addBindValue(offset);
    if (!query.exec()) {
        fail(tr("Cannot read operator annotations: %1").arg(query.lastError().text()));
        return {{"error", m_lastError}};
    }
    QVariantList annotations;
    bool hasMore = false;
    while (query.next()) {
        QJsonParseError error;
        const auto document = QJsonDocument::fromJson(query.value(2).toString().toUtf8(), &error);
        const auto annotation = document.object();
        const auto id = annotation.value("id").toString();
        const auto point = annotation.value("measurementPointId").toString();
        const auto frameText = annotation.value("sampleFrame").toString();
        bool frameOk = false;
        const auto frame = frameText.toULongLong(&frameOk);
        const auto rate = annotation.value("sampleRate").toInt(-1);
        const auto author = annotation.value("author").toString();
        const auto category = annotation.value("category").toString();
        const auto text = annotation.value("text").toString();
        if (error.error != QJsonParseError::NoError || !document.isObject() ||
            annotation.value("measurementId") != measurementId || annotation.value("kind") != "operator-assessment" ||
            annotation.value("frameReference") != "operator-supplied-source-frame" || QUuid(id).isNull() ||
            QUuid(id).toString(QUuid::WithoutBraces) != id || QUuid(point).isNull() ||
            QUuid(point).toString(QUuid::WithoutBraces) != point || !annotation.value("sampleFrame").isString() ||
            !frameOk || frameText != QString::number(frame) || rate <= 0 ||
            annotation.value("sampleRate") != QJsonValue(rate) || !annotation.value("author").isString() ||
            author.isEmpty() || author.size() > 200 || author.trimmed() != author ||
            !annotation.value("category").isString() || category.size() > 100 || category.trimmed() != category ||
            !annotation.value("text").isString() || text.size() > 4096 || text.trimmed() != text ||
            (category.isEmpty() && text.isEmpty()) ||
            !QDateTime::fromString(query.value(1).toString(), Qt::ISODateWithMs).isValid()) {
            fail(tr("The operator-annotation journal is damaged."));
            return {{"error", m_lastError}};
        }
        if (annotations.size() == limit) {
            hasMore = true;
            break;
        }
        auto value = annotation.toVariantMap();
        value["sequence"] = query.value(0).toString();
        value["recordedUtc"] = query.value(1).toString();
        annotations.append(value);
    }
    if (query.lastError().isValid()) {
        fail(tr("Cannot finish reading operator annotations: %1").arg(query.lastError().text()));
        return {{"error", m_lastError}};
    }
    return {{"annotations", annotations}, {"offset", offset}, {"hasMore", hasMore}, {"error", QString()}};
}

bool Workspace::eventAudioInventory(const QString& measurementId, const QString& measurementPointId,
                                    storage::EventAudioInventory& inventory, QString& state)
{
    const auto canonicalId = [](const QString& id) {
        return !QUuid(id).isNull() && QUuid(id).toString(QUuid::WithoutBraces) == id;
    };
    if (!m_ready || !canonicalId(measurementId) || !canonicalId(measurementPointId))
        return fail(tr("Select an identified measurement and point."));
    const auto measurement = std::find_if(m_measurements.cbegin(), m_measurements.cend(), [&](const QVariant& entry) {
        return entry.toMap().value("id").toString() == measurementId;
    });
    if (measurement == m_measurements.cend())
        return fail(tr("Select an existing measurement."));
    const auto measurementValue = measurement->toMap();
    state = measurementValue.value("state").toString();
    if (state != "recording-requested" && state != "recorded")
        return fail(tr("The measurement has no event-audio recording request."));
    QJsonObject request;
    if (!readRecordingRequest(measurementId, request))
        return false;
    if (request.value("eventAudio").toObject().value("enabled") != QJsonValue(true))
        return fail(tr("Event audio was not enabled for this measurement."));
    QJsonObject point;
    for (const auto& entry : request.value("points").toArray())
        if (entry.toObject().value("id") == measurementPointId)
            point = entry.toObject();
    const auto sourceId = point.value("sourceId").toString();
    const auto channel = point.value("channel").toInt(-1);
    const auto requestedRate = point.value("sampleRate").toInt(-1);
    const auto scale = point.value("pascalsPerFullScale").toDouble();
    const auto profile = request.value("preparation").toObject().value("profile").toObject();
    if (!canonicalId(sourceId) || channel < 0 || requestedRate <= 0 || point.value("channel") != QJsonValue(channel) ||
        point.value("sampleRate") != QJsonValue(requestedRate) || !std::isfinite(scale) || scale <= 0 ||
        profile.isEmpty())
        return fail(tr("The frozen event-audio input binding is damaged."));
    quint64 lastFrame = 0;
    quint32 sampleRate = 0;
    if (!recordingPointPosition(measurementValue, measurementPointId, lastFrame, sampleRate))
        return false;
    inventory = {};
    inventory.identity = {QUuid(measurementId),
                          QUuid(measurementPointId),
                          QUuid(sourceId),
                          quint32(channel),
                          sampleRate,
                          scale,
                          storage::EventAudioArchive::profileDigest(profile)};
    inventory.frozen = state == "recorded";
    const auto recordingEvidence = measurementValue.value("recordingEvidence").toMap();
    const auto root =
        inventory.frozen
            ? recordingEvidence.value("directory").toString()
            : QDir(QFileInfo(m_databasePath).canonicalPath()).filePath("worker/recordings/" + measurementId);
    inventory.directory = QDir(root).filePath(measurementPointId);
    if (inventory.frozen) {
        QVariantMap eventStatus;
        for (const auto& entry : recordingEvidence.value("points").toList())
            if (entry.toMap().value("id").toString() == measurementPointId)
                eventStatus = entry.toMap().value("eventAudio").toMap();
        if (!eventStatus.contains("clips"))
            return fail(tr("The imported event-audio inventory is unavailable or damaged."));
        for (const auto& entry : eventStatus.value("clips").toList()) {
            const auto clip = entry.toMap();
            const auto id = clip.value("id").toString();
            const auto text = clip.value("metadataSha256").toString().toLatin1();
            const auto digest = QByteArray::fromHex(text);
            if (!canonicalId(id) || text.size() != 64 || digest.size() != 32 || digest.toHex() != text ||
                inventory.frozenDigests.contains(id))
                return fail(tr("The frozen event-audio inventory is damaged."));
            inventory.frozenDigests.insert(id, digest);
        }
    }
    return true;
}

QString Workspace::inspectEventAudioAsync(const QString& measurementId, const QString& measurementPointId,
                                          const QString& clipId, int offset, int limit)
{
    clearError();
    const auto canonicalId = [](const QString& id) {
        return !QUuid(id).isNull() && QUuid(id).toString(QUuid::WithoutBraces) == id;
    };
    if ((!clipId.isEmpty() && !canonicalId(clipId)) || offset < 0 || limit < 1 || limit > 100) {
        fail(tr("Select a valid event-audio clip and page."));
        return {};
    }
    if (m_eventAudioInspections >= 2) {
        fail(tr("Event-audio inspection is busy. Wait for an existing inspection to finish."));
        return {};
    }
    storage::EventAudioInventory inventory;
    QString state;
    if (!eventAudioInventory(measurementId, measurementPointId, inventory, state))
        return {};

    const auto requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto promise = std::make_shared<QPromise<QVariantMap>>();
    promise->start();
    auto* watcher = new QFutureWatcher<QVariantMap>(this);
    ++m_eventAudioInspections;
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, this, [this, watcher, requestId, measurementId, state]() {
        auto result = watcher->result();
        const auto current = std::find_if(m_measurements.cbegin(), m_measurements.cend(), [&](const QVariant& entry) {
            return entry.toMap().value("id").toString() == measurementId;
        });
        if (!m_ready || current == m_measurements.cend() || current->toMap().value("state").toString() != state)
            result = {{"error", tr("The measurement changed during event-audio inspection. Retry.")}};
        --m_eventAudioInspections;
        watcher->deleteLater();
        emit eventAudioInspectionFinished(requestId, result);
    });
    watcher->setFuture(promise->future());
    QThreadPool::globalInstance()->start([promise, inventory, clipId, offset, limit]() {
        const auto finish = [&](const QVariantMap& result) {
            promise->addResult(result);
            promise->finish();
        };
        QVector<storage::EventAudioEvidence> events;
        QString error;
        if (!storage::EventAudioArchive::inspectInventory(inventory, events, error)) {
            finish({{"error", error}});
            return;
        }
        if (!clipId.isEmpty()) {
            auto event = std::find_if(events.begin(), events.end(), [&](const storage::EventAudioEvidence& item) {
                return item.metadata.value("id").toString() == clipId;
            });
            if (event == events.end()) {
                finish({{"error", tr("The selected event clip is unavailable.")}});
                return;
            }
            if (!storage::EventAudioArchive::verifyClip(*event, error)) {
                finish({{"error", error}});
                return;
            }
            finish({{"clip", storage::EventAudioArchive::describe({*event}).first().toObject().toVariantMap()},
                    {"error", QString()}});
            return;
        }
        std::sort(events.begin(), events.end(), [](const auto& left, const auto& right) {
            const auto leftFrame = left.metadata.value("firstSample").toString().toULongLong();
            const auto rightFrame = right.metadata.value("firstSample").toString().toULongLong();
            return leftFrame != rightFrame
                       ? leftFrame < rightFrame
                       : left.metadata.value("id").toString() < right.metadata.value("id").toString();
        });
        const auto page = events.mid(offset, limit);
        finish({{"clips", storage::EventAudioArchive::describe(page).toVariantList()},
                {"offset", offset},
                {"total", events.size()},
                {"error", QString()}});
    });
    return requestId;
}

QVariantMap Workspace::previewProfile(const QVariantMap& profile, const QVariantMap& point, bool current)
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
        for (const auto& entry : assessment::profileCatalog()) {
            const auto original = entry.toObject();
            if (original.value("id") == "custom") {
                comparable["name"] = original.value("name");
                if (comparable == original)
                    return {{"rules", QVariantList{}}};
            }
        }
    }
    const auto error = assessment::validateProfile(definition);
    if (!error.isEmpty())
        return {{"rules", QVariantList{}}, {"error", error}};
    return {
        {"rules", assessment::previewRules(definition, QJsonObject::fromVariantMap(point), current).toVariantList()}};
}

QVariantMap Workspace::assessRecording(const QString& measurementId, const QVariantList& points, bool live)
{
    for (const auto& measurementValue : m_measurements) {
        const auto measurement = measurementValue.toMap();
        if (measurement.value("id").toString() != measurementId)
            continue;
        const auto profile = QJsonObject::fromVariantMap(measurement.value("profile").toMap());
        QJsonArray observations;
        for (const auto& value : points) {
            auto point = QJsonObject::fromVariantMap(value.toMap());
            const auto rate = point.value("sampleRate").toInt();
            bool countOk = false;
            const auto frames = point.value("committedFrames").toString().toULongLong(&countOk);
            point["durationSeconds"] =
                countOk && rate > 0 ? QJsonValue(double(frames) / rate) : QJsonValue(QJsonValue::Null);
            point["missingSamples"] = point.value("droppedFrames");
            if (live && !point.value("finished").toBool())
                point["inputComplete"] = point.value("levelsValid").toBool();
            for (const auto& snapshotValue : measurement.value("points").toList()) {
                const auto snapshotPoint = snapshotValue.toMap();
                if (snapshotPoint.value("id").toString() == point.value("id").toString())
                    point["audienceLocation"] = QJsonObject::fromVariantMap(snapshotPoint.value("snapshot").toMap())
                                                    .value("chain")
                                                    .toObject()
                                                    .value("audienceLocation");
            }
            observations.append(point);
        }
        return assessment::evaluate(profile, observations).toVariantMap();
    }
    fail(tr("Select an existing measurement before evaluating its levels."));
    return {};
}

void Workspace::setRecordingSourceResolver(const RecordingSourceResolver& resolver)
{
    m_recordingSourceResolver = resolver;
}

void Workspace::setSourceActivator(const SourceActivator& activator)
{
    m_sourceActivator = activator;
}

// The recording needs running inputs. A missing or unstartable input stops the preparation before its
// request is frozen, so the measurement stays in preparation.
bool Workspace::activatePreparedSources(const QString& measurementId)
{
    if (!m_sourceActivator || !m_sourceSnapshotReader)
        return true;
    QVariantList measurements;
    if (!loadMeasurements(measurements, measurementId))
        return false;
    if (measurements.size() != 1)
        return true;
    for (const auto& value : measurements.first().toMap().value("points").toList()) {
        const auto snapshot = value.toMap().value("snapshot").toMap();
        const auto sourceId = snapshot.value("sourceId").toString();
        const auto name = snapshot.value("name").toString();
        QJsonObject current;
        QString error;
        if (!m_sourceSnapshotReader(sourceId, current, error))
            return fail(tr("The input of the point “%1” is no longer available. Choose a new input for it.").arg(name));
        if (!m_sourceActivator(sourceId, error))
            return fail(tr("The input of the point “%1” could not be switched on: %2").arg(name, error));
    }
    return true;
}

bool Workspace::readRecordingRequest(const QString& measurementId, QJsonObject& request)
{
    return readMeasurementEvent(measurementId, "measurement-recording-requested", request);
}

bool Workspace::readMeasurementEvent(const QString& measurementId, const QString& kind, QJsonObject& request)
{
    request = {};
    QSqlQuery query(m_database);
    query.prepare("SELECT payload FROM events WHERE kind=? "
                  "AND job_id=(SELECT job_id FROM measurements WHERE id=?) ORDER BY sequence");
    query.addBindValue(kind);
    query.addBindValue(measurementId);
    if (!query.exec())
        return fail(tr("Cannot read the recording request journal: %1").arg(query.lastError().text()));
    while (query.next()) {
        QJsonParseError error;
        const auto document = QJsonDocument::fromJson(query.value(0).toString().toUtf8(), &error);
        if (error.error != QJsonParseError::NoError || !document.isObject())
            return fail(tr("The recording request journal is damaged."));
        if (document.object().value("measurementId") == QJsonValue(measurementId)) {
            if (!request.isEmpty())
                return fail(tr("The measurement has duplicate %1 events.").arg(kind));
            request = document.object();
        }
    }
    if (query.lastError().isValid())
        return fail(tr("Cannot finish reading the recording request: %1").arg(query.lastError().text()));
    return true;
}

bool Workspace::requireUnrecordedPreparation(const QString& measurementId)
{
    QJsonObject request;
    return readRecordingRequest(measurementId, request) &&
           (request.isEmpty() ||
            fail(tr("Recording was requested for this preparation; its original pre-check history is now frozen.")));
}

QVariantMap Workspace::recordingRequest(const QString& measurementId)
{
    clearError();
    QJsonObject request;
    if (!m_ready || !readRecordingRequest(measurementId, request)) {
        if (!m_ready)
            fail(tr("The workspace is not ready."));
        return {};
    }
    if (request.isEmpty())
        fail(tr("This measurement has no recording request."));
    return request.toVariantMap();
}

bool Workspace::validateRecordingRequest(const QString& measurementId, QVariantMap& request)
{
    request = recordingRequest(measurementId);
    if (request.isEmpty())
        return false;
    if (!m_recordingSourceResolver)
        return fail(tr("The existing input source binding is unavailable."));
    const auto points = request.value("points").toList();
    if (points.isEmpty())
        return fail(tr("The recording request has no measurement points."));
    for (const auto& value : points) {
        const auto point = QJsonObject::fromVariantMap(value.toMap());
        QJsonObject binding;
        QString error;
        if (m_sourceActivator && !m_sourceActivator(point.value("sourceId").toString(), error))
            return fail(tr("The input could not be switched on: %1").arg(error));
        if (!m_recordingSourceResolver(point.value("sourceId").toString(), point.value("sourceSnapshot").toObject(),
                                       binding, error))
            return fail(tr("The prepared input source cannot be bound: %1").arg(error));
        for (const auto& key : {"device", "channel", "channels", "sampleRate"}) {
            if (!binding.contains(key) || binding.value(key) != point.value(key))
                return fail(tr("The prepared input changed. Create a new preparation."));
        }
    }
    return true;
}

QVariantMap Workspace::prepareAcousticCheck(const QString& measurementPointId, const QString& phase, double referenceDb,
                                            double frequencyHz, int durationSeconds)
{
    clearError();
    if (!m_ready || !m_recordingSourceResolver) {
        fail(tr("A ready workspace and the existing input source binding are required."));
        return {};
    }
    if ((phase != "pre" && phase != "post") || durationSeconds < 3 || durationSeconds > 300) {
        fail(tr("Select a pre/post check and 3-300 whole seconds."));
        return {};
    }
    if (phase == "pre" && !syncPreparedSources())
        return {};
    QJsonObject request;
    if (!transact([&]() {
            QSqlQuery query(m_database);
            query.prepare("SELECT s.id,s.job_id,s.operator,s.state,p.snapshot FROM measurement_points p "
                          "JOIN measurements s ON s.id=p.measurement_id WHERE p.id=?");
            query.addBindValue(measurementPointId);
            if (!query.exec() || !query.next())
                return fail(tr("Cannot read the acoustic check point: %1").arg(query.lastError().text()));
            if (query.value(3).toString() != "preparing")
                return fail(tr("This measurement is no longer available for acoustic checks."));
            const auto measurementId = query.value(0).toString();
            const auto jobId = query.value(1).toString();
            if (phase == "post") {
                QJsonObject recording;
                if (!readMeasurementEvent(measurementId, "measurement-recording-imported", recording))
                    return false;
                if (recording.isEmpty())
                    return fail(tr("Verify the stopped recording before starting its post-check."));
            } else if (!requireUnrecordedPreparation(measurementId)) {
                return false;
            }
            QJsonParseError error;
            const auto document = QJsonDocument::fromJson(query.value(4).toString().toUtf8(), &error);
            if (error.error != QJsonParseError::NoError || !document.isObject())
                return fail(tr("The measurement's chain snapshot is damaged."));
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
                return fail(tr("The prepared input source cannot be bound: %1").arg(bindingError));
            if (!validateMeasurementInputRate(binding.value("sampleRate")))
                return false;
            const math::FieldCheckConfiguration configuration{phase == "post"
                                                                  ? math::FieldCheckConfiguration::Phase::Post
                                                                  : math::FieldCheckConfiguration::Phase::Pre,
                                                              referenceDb, frequencyHz};
            auto scale = math::Calibration::pressureScaleFromGainDb(source.value("gain").toDouble());
            if (phase == "post") {
                QJsonObject recording;
                if (!readRecordingRequest(measurementId, recording))
                    return false;
                bool found = false;
                for (const auto& value : recording.value("points").toArray()) {
                    const auto point = value.toObject();
                    if (point.value("id") == QJsonValue(measurementPointId)) {
                        scale = point.value("pascalsPerFullScale").toDouble();
                        found = true;
                    }
                }
                if (!found)
                    return fail(tr("The post-check point has no frozen recording pressure factor."));
            }
            if (!configuration.isValid(binding.value("sampleRate").toInt()) || !std::isfinite(scale) || scale <= 0)
                return fail(tr("A finite reference level, valid frequency and usable source gain are required."));
            binding["id"] = measurementPointId;
            binding["sourceId"] = snapshot.value("sourceId");
            binding["sourceSnapshot"] = source;
            binding["pascalsPerFullScale"] = scale;
            request = {
                {"measurementId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                {"operatorName", query.value(2).toString()},
                {"confirmedUnvalidated", true},
                {"points", QJsonArray{binding}},
                {"fieldCheck", QJsonObject{{"captureId", measurementId},
                                           {"phase", phase},
                                           {"referenceDb", referenceDb},
                                           {"nominalFrequencyHz", frequencyHz},
                                           {"durationSeconds", durationSeconds},
                                           {"pressureScaleProvenance",
                                            phase == "post" ? "frozen-recording-factor" : "existing-ofm-spl-gain"}}}};
            query.finish();
            if (QJsonDocument(request).toJson(QJsonDocument::Compact).size() + 1024 >
                worker::inputprotocol::MaximumControlBytes)
                return fail(tr("The acoustic source snapshot is too large for a worker request."));
            return appendEvent(
                jobId, "acoustic-check-requested",
                {{"measurementId", measurementId}, {"measurementPointId", measurementPointId}, {"request", request}});
        }))
        return {};
    return request.toVariantMap();
}

bool Workspace::prepareRecordingImport(const QString& measurementId, const QString& directory, RecordingImport& input)
{
    clearError();
    if (!m_ready)
        return fail(tr("The workspace is not ready."));
    const QFileInfo root(directory);
    if (!root.isAbsolute() || !root.isDir())
        return fail(tr("Select an existing local recording directory."));
    return transact([&]() {
        QJsonObject request;
        if (!readRecordingRequest(measurementId, request))
            return false;
        if (request.isEmpty())
            return fail(tr("This measurement has no frozen recording request."));
        const bool timeZoneCaptured = request.contains("measurementTimeZone");
        const auto timeZoneValue = request.value("measurementTimeZone");
        const QTimeZone measurementTimeZone(timeZoneValue.isString() ? timeZoneValue.toString().toUtf8()
                                            : timeZoneCaptured       ? QByteArray()
                                                                     : QTimeZone::systemTimeZoneId());
        if (!measurementTimeZone.isValid())
            return fail(tr("The frozen recording request has an invalid time zone."));
        QFile file(QDir(root.canonicalFilePath()).filePath("measurement.json"));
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
            manifest.value("measurementId") != QJsonValue(measurementId) ||
            manifest.value("request").toObject() != request ||
            !QStringList{"stopped", "incomplete", "interrupted"}.contains(manifest.value("state").toString()))
            return fail(tr("Only a stopped or recovered recording matching the exact frozen request can be imported."));
        const auto started = QDateTime::fromString(manifest.value("startedUtc").toString(), Qt::ISODateWithMs);
        const auto ended = QDateTime::fromString(manifest.value("updatedUtc").toString(), Qt::ISODateWithMs);
        if (!started.isValid() || !ended.isValid() || started.timeSpec() == Qt::LocalTime ||
            ended.timeSpec() == Qt::LocalTime || ended < started || ended > QDateTime::currentDateTimeUtc())
            return fail(tr("The recording manifest has inconsistent UTC times."));
        input = {measurementId, root.canonicalFilePath(), request,         bytes, manifest, started,
                 ended,         measurementTimeZone,      timeZoneCaptured};
        return true;
    });
}

namespace
{

struct EvidenceContext {
    const QString& measurementId;
    const QJsonObject& request;
    const QJsonObject& manifest;
    const QTimeZone& zone;
    bool timeZoneCaptured;
    //! The worker restarted before it saved the final state; the archive decides what is proven.
    bool recovered;
};

bool readFirstChunk(const EvidenceContext& context, const QJsonObject& spec, const QString& measurementPointId,
                    const QString& pointDirectory, storage::TimeSeriesChunk& first, QString& failure)
{
    QString archiveError;
    if (!storage::TimeSeriesArchive::readChunk(QDir(pointDirectory).filePath("00000000000000000000.ofmts"), first,
                                               archiveError)) {
        failure = QCoreApplication::translate("workspace::Workspace", "Cannot verify recorded point %1: %2")
                      .arg(measurementPointId, archiveError);
        return false;
    }
    if (!worker::inputprotocol::validMeasurementSampleRate(QJsonValue(double(first.format.sampleRate)))) {
        failure =
            QCoreApplication::translate("workspace::Workspace", "Input sample rates must be between %1 and %2 Hz.")
                .arg(worker::inputprotocol::MinimumMeasurementSampleRate)
                .arg(worker::inputprotocol::MaximumMeasurementSampleRate);
        return false;
    }
    if (first.format.measurementId != QUuid(context.measurementId) ||
        first.format.measurementPointId != QUuid(measurementPointId) ||
        first.format.pascalsPerFullScale != spec.value("pascalsPerFullScale").toDouble()) {
        failure = QCoreApplication::translate("workspace::Workspace",
                                              "The archive format does not match the frozen measurement request.");
        return false;
    }
    return true;
}

bool openBoundArchive(storage::TimeSeriesArchive& archive, const QJsonObject& spec, bool recovered, QString& failure)
{
    if (!archive.open()) {
        failure = archive.lastError();
        return false;
    }
    const auto source = archive.sourceStart();
    const auto closure = archive.closure();
    // A recovered recording may lack its closure, but never the proof that its chunks are whole.
    if (!source || (!closure && !(recovered && archive.recoveredWithoutClosure())) || source->fieldCheck ||
        source->sourceId != QUuid(spec.value("sourceId").toString()) ||
        source->sourceSnapshot != spec.value("sourceSnapshot").toObject() ||
        source->channel != quint32(spec.value("channel").toInt()) ||
        source->channelCount != quint32(spec.value("channels").toInt())) {
        failure = QCoreApplication::translate(
            "workspace::Workspace", "A finalized archive with the exact source and channel binding is required.");
        return false;
    }
    return true;
}

QJsonObject recordedPointTotals(const storage::TimeSeriesArchive& archive, const storage::TimeSeriesChunk& first,
                                const QJsonObject& spec, const QString& measurementPointId)
{
    const auto closure = archive.closure();
    const auto recovery = archive.recovery();
    const bool inputComplete = closure ? archive.inputComplete() : archive.recoveredWithoutClosure();
    const auto energy = math::EnergyAccumulator::resultFromTotals(
        first.format.sampleRate, first.format.pascalsPerFullScale, recovery.nextSample - recovery.missingSamples,
        recovery.invalidSamples, recovery.clippedSamples, recovery.sumSquaredFullScale, recovery.peakFullScale);
    const auto level = [&](double value) -> QJsonValue {
        if (!inputComplete || !energy.valid)
            return QJsonValue::Null;
        return std::isfinite(value)             ? QJsonValue(value)
               : std::isinf(value) && value < 0 ? QJsonValue("-inf")
                                                : QJsonValue(QJsonValue::Null);
    };
    QJsonObject recordedPoint{
        {"id", measurementPointId},
        {"sourceId", spec.value("sourceId")},
        {"sampleRate", int(first.format.sampleRate)},
        {"pascalsPerFullScale", first.format.pascalsPerFullScale},
        {"sampleCount", QString::number(energy.sampleCount)},
        {"durationSeconds", energy.durationSeconds},
        {"missingSamples", QString::number(recovery.missingSamples)},
        {"invalidSamples", QString::number(recovery.invalidSamples)},
        {"clippedSamples", QString::number(recovery.clippedSamples)},
        {"uncertainIntervals", QString::number(recovery.uncertainIntervals)},
        {"droppedFrames", QString::number(closure ? closure->droppedFrames : recovery.missingSamples)},
        {"rejectedBlocks", QString::number(closure ? closure->rejectedBlocks : 0)},
        {"closureReason", closure ? int(closure->reason) : 0},
        {"inputComplete", inputComplete},
        {"endedIrregularly", !closure},
        {"chunkCount", QString::number(recovery.chunkCount)},
        {"lastDigest", QString::fromLatin1(recovery.lastDigest.toHex())},
        {"sumSquaredFullScale", recovery.sumSquaredFullScale},
        {"peakFullScale", recovery.peakFullScale},
        {"leqZDb", level(energy.leqDb)},
        {"sampledPeakZDb", level(energy.peakDb)}};
    const auto metrics = archive.levelMetrics(bool(closure));
    for (auto it = metrics.begin(); it != metrics.end(); ++it)
        recordedPoint[it.key()] = it.value();
    return recordedPoint;
}

bool addProfileEvidence(const EvidenceContext& context, const storage::TimeSeriesArchive& archive,
                        const QString& measurementPointId, QJsonObject& recordedPoint, QString& failure)
{
    QString archiveError;
    QJsonObject profileLevels;
    if (!archive.profileLevels(context.zone, profileLevels, archiveError, context.timeZoneCaptured)) {
        failure =
            QCoreApplication::translate("workspace::Workspace", "Cannot calculate measurement profile windows: %1")
                .arg(archiveError);
        return false;
    }
    recordedPoint["profileLevels"] = profileLevels;
    for (const auto& preparedValue : context.request.value("preparation").toObject().value("points").toArray()) {
        const auto prepared = preparedValue.toObject();
        if (prepared.value("id") == measurementPointId)
            recordedPoint["audienceLocation"] =
                prepared.value("snapshot").toObject().value("chain").toObject().value("audienceLocation");
    }
    return true;
}

void addEventAudioEvidence(const EvidenceContext& context, const storage::TimeSeriesArchive& archive,
                           const storage::TimeSeriesChunk& first, const QString& pointDirectory,
                           const QString& measurementPointId, QJsonObject& recordedPoint)
{
    const auto source = archive.sourceStart();
    const auto eventOptions = context.request.value("eventAudio").toObject();
    QJsonObject eventStatus;
    for (const auto& statusValue : context.manifest.value("points").toArray()) {
        const auto pointStatus = statusValue.toObject();
        if (pointStatus.value("id") != measurementPointId)
            continue;
        eventStatus = pointStatus.value("eventAudio").toObject();
        if (pointStatus.value("inputGain").isObject())
            recordedPoint["inputGain"] = pointStatus.value("inputGain");
    }
    const storage::EventAudioIdentity eventIdentity{
        QUuid(context.measurementId),
        QUuid(measurementPointId),
        source->sourceId,
        source->channel,
        first.format.sampleRate,
        first.format.pascalsPerFullScale,
        storage::EventAudioArchive::profileDigest(
            context.request.value("preparation").toObject().value("profile").toObject())};
    QVector<storage::EventAudioEvidence> clips;
    QString audioError;
    if (!storage::EventAudioArchive::inspect(pointDirectory, eventIdentity, clips, audioError,
                                             storage::EventAudioArchive::Verification::MetadataOnly)) {
        eventStatus["state"] = "inspection-error";
        eventStatus["error"] = audioError;
    } else if (eventOptions.value("enabled") != QJsonValue(true) && !clips.isEmpty()) {
        eventStatus["state"] = "unexpected";
        eventStatus["error"] = "Event audio exists without an enabled recording request.";
    } else if (eventOptions.value("enabled") == QJsonValue(true)) {
        if (eventStatus.isEmpty())
            eventStatus["state"] = "unknown";
        eventStatus["clips"] = storage::EventAudioArchive::describe(clips);
    }
    if (!eventStatus.isEmpty())
        recordedPoint["eventAudio"] = eventStatus;
}

bool addHalfHourEvidence(const EvidenceContext& context, const storage::TimeSeriesArchive& archive,
                         QJsonObject& recordedPoint, QString& failure)
{
    // Only a profile with a clock-aligned rule has 30-minute windows to report.
    if (assessment::usesClockWindows(context.request.value("preparation").toObject().value("profile").toObject())) {
        QString archiveError;
        QJsonArray halfHourWindows;
        if (!archive.halfHourLeqA(context.zone, halfHourWindows, archiveError, context.timeZoneCaptured)) {
            failure = QCoreApplication::translate("workspace::Workspace",
                                                  "Cannot calculate synchronized 30-minute LAeq(A) values: %1")
                          .arg(archiveError);
            return false;
        }
        recordedPoint["halfHourLeqA"] = halfHourWindows;
    }
    recordedPoint["measurementTimeZone"] =
        context.timeZoneCaptured ? QJsonValue(QString::fromUtf8(context.zone.id())) : QJsonValue(QJsonValue::Null);
    return true;
}

bool collectPointEvidence(const EvidenceContext& context, const QString& root, const QJsonObject& spec,
                          QJsonObject& recordedPoint, QString& failure)
{
    const auto measurementPointId = spec.value("id").toString();
    if (QUuid(measurementPointId).isNull() ||
        QUuid(measurementPointId).toString(QUuid::WithoutBraces) != measurementPointId) {
        failure = QCoreApplication::translate("workspace::Workspace", "The frozen recording point ID is invalid.");
        return false;
    }
    const auto pointDirectory = QDir(root).filePath(measurementPointId);
    storage::TimeSeriesChunk first;
    if (!readFirstChunk(context, spec, measurementPointId, pointDirectory, first, failure))
        return false;
    storage::TimeSeriesArchive archive(pointDirectory, first.format);
    if (!openBoundArchive(archive, spec, context.recovered, failure))
        return false;
    recordedPoint = recordedPointTotals(archive, first, spec, measurementPointId);
    if (!addProfileEvidence(context, archive, measurementPointId, recordedPoint, failure))
        return false;
    addEventAudioEvidence(context, archive, first, pointDirectory, measurementPointId, recordedPoint);
    return addHalfHourEvidence(context, archive, recordedPoint, failure);
}

} // namespace

// Reads the whole archive: the cost grows with the recording, so this runs without workspace state.
bool Workspace::collectRecordingEvidence(const RecordingImport& input, QJsonObject& evidence, QString& failure)
{
    const auto& request = input.request;
    const auto& manifest = input.manifest;
    const bool recovered = manifest.value("state") == QJsonValue("interrupted");
    const EvidenceContext context{input.measurementId,    request,  manifest, input.zone,
                                  input.timeZoneCaptured, recovered};
    QJsonArray points;
    for (const auto& value : request.value("points").toArray()) {
        QJsonObject recordedPoint;
        if (!collectPointEvidence(context, input.root, value.toObject(), recordedPoint, failure))
            return false;
        points.append(recordedPoint);
    }
    if (points.isEmpty()) {
        failure = tr("The frozen request has no recorded points.");
        return false;
    }
    // The manifest of a recovered recording was last written when the worker restarted, long after
    // the recording ended; its end follows from the recorded duration instead.
    auto ended = input.ended;
    if (recovered) {
        double longest = 0;
        for (const auto& point : points)
            longest = std::max(longest, point.toObject().value("durationSeconds").toDouble());
        ended = input.started.addMSecs(qint64(std::llround(longest * 1000)));
    }
    evidence = QJsonObject{
        {"measurementId", input.measurementId},
        {"directory", input.root},
        {"manifestSha256",
         QString::fromLatin1(QCryptographicHash::hash(input.manifestBytes, QCryptographicHash::Sha256).toHex())},
        {"startedUtc", input.started.toUTC().toString(Qt::ISODateWithMs)},
        {"endedUtc", ended.toUTC().toString(Qt::ISODateWithMs)},
        {"timeProvenance", "worker-system-clock-not-independent-clock-validation"},
        {"workerState", manifest.value("state")},
        {"workerError", recovered ? QJsonValue(QString()) : manifest.value("error")},
        {"measurementTimeZone",
         input.timeZoneCaptured ? QJsonValue(QString::fromUtf8(input.zone.id())) : QJsonValue(QJsonValue::Null)},
        {"assessment", "unvalidated"},
        {"points", points},
        {"profileAssessment",
         assessment::evaluate(request.value("preparation").toObject().value("profile").toObject(), points)}};
    return true;
}

bool Workspace::commitRecordingImport(const RecordingImport& input, const QJsonObject& evidence)
{
    clearError();
    if (!m_ready)
        return fail(tr("The workspace is not ready."));
    if (!transact([&]() {
            QJsonObject request;
            if (!readRecordingRequest(input.measurementId, request))
                return false;
            if (request != input.request)
                return fail(tr("The recording request changed while the archive was verified. Retry."));
            QJsonObject prior;
            if (!readMeasurementEvent(input.measurementId, "measurement-recording-imported", prior))
                return false;
            if (!prior.isEmpty())
                return prior == evidence ||
                       fail(tr("This measurement already has different frozen recording evidence."));
            return appendEvent(request.value("jobId").toString(), "measurement-recording-imported", evidence);
        }))
        return false;
    return reload();
}

bool Workspace::importRecordedMeasurement(const QString& measurementId, const QString& directory)
{
    RecordingImport input;
    if (!prepareRecordingImport(measurementId, directory, input))
        return false;
    QJsonObject evidence;
    QString failure;
    if (!collectRecordingEvidence(input, evidence, failure))
        return fail(failure);
    return commitRecordingImport(input, evidence);
}

bool Workspace::importRecordedMeasurementAsync(const QString& measurementId, const QString& directory)
{
    if (m_recordingImports.contains(measurementId))
        return true;
    RecordingImport input;
    if (!prepareRecordingImport(measurementId, directory, input))
        return false;
    m_recordingImports.append(measurementId);
    emit recordingImportsChanged();
    auto promise = std::make_shared<QPromise<QVariantMap>>();
    promise->start();
    auto* watcher = new QFutureWatcher<QVariantMap>(this);
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, this, [this, watcher, input]() {
        const auto result = watcher->result();
        watcher->deleteLater();
        const bool collected = result.value("error").toString().isEmpty();
        const bool ok =
            collected && commitRecordingImport(input, QJsonObject::fromVariantMap(result.value("evidence").toMap()));
        const auto error = ok ? QString() : collected ? lastError() : result.value("error").toString();
        if (!collected)
            fail(error);
        m_recordingImports.removeAll(input.measurementId);
        emit recordingImportsChanged();
        emit recordingImportFinished(input.measurementId, ok, error);
    });
    watcher->setFuture(promise->future());
    QThreadPool::globalInstance()->start([promise, input]() {
        QJsonObject evidence;
        QString failure;
        if (collectRecordingEvidence(input, evidence, failure))
            promise->addResult(QVariantMap{{"evidence", evidence.toVariantMap()}});
        else
            promise->addResult(
                QVariantMap{{"error", failure.isEmpty() ? tr("The recording could not be verified.") : failure}});
        promise->finish();
    });
    return true;
}

QVariantMap Workspace::prepareRecording(const QString& measurementId, bool confirmedUnvalidated, bool eventAudioEnabled,
                                        qint64 eventAudioBudgetBytes)
{
    clearError();
    if (!m_ready || !m_recordingSourceResolver || !confirmedUnvalidated) {
        fail(tr(
            "Initialize the workspace, connect existing input sources and explicitly confirm unvalidated recording."));
        return {};
    }
    if (eventAudioEnabled && eventAudioBudgetBytes < 48) {
        fail(tr("Event audio requires a budget of at least 48 bytes."));
        return {};
    }
    if (!activatePreparedSources(measurementId))
        return {};
    // The recording binds the current source; a matching calibration is documented with it.
    if (!syncPreparedSources(measurementId, true) || !adoptSourceCalibrations(measurementId))
        return {};
    QJsonObject request;
    if (!transact([&]() {
            QVariantList measurements;
            if (!loadMeasurements(measurements, measurementId))
                return false;
            if (measurementId.isEmpty() || measurements.size() != 1 ||
                measurements.first().toMap().value("state").toString() != "preparing")
                return fail(tr("Select an unused individual measurement preparation."));
            const auto measurement = measurements.first().toMap();
            const auto points = measurement.value("points").toList();
            if (points.isEmpty() || points.size() > 8)
                return fail(tr("A recording needs one to eight measurement points."));
            QJsonArray bindings;
            for (const auto& value : points) {
                const auto point = value.toMap();
                const auto id = point.value("id").toString();
                const auto snapshot = QJsonObject::fromVariantMap(point.value("snapshot").toMap());
                const auto chain = snapshot.value("chain").toObject();
                // The source gain is the only calibration; the recording freezes its factor.
                const auto scale = preparedPressureScale(chain);
                if (!std::isfinite(scale) || scale <= 0)
                    return fail(tr("The prepared source needs a finite calibration gain."));
                if (eventAudioEnabled) {
                    const auto profile = QJsonObject::fromVariantMap(measurement.value("profile").toMap());
                    if (profile.value("id") == "custom" && profile.value("assessmentRules").isArray() &&
                        profile.value("assessmentRules").toArray().isEmpty())
                        return fail(
                            tr("Event audio requires at least one supported threshold in the selected profile."));
                    QVector<assessment::EventTriggerRule> rules;
                    QStringList unavailable;
                    QString triggerError;
                    if (!assessment::eventTriggerRules(profile, chain.value("audienceLocation").toObject(), rules,
                                                       unavailable, triggerError))
                        return fail(tr("Cannot prepare event triggers: %1").arg(triggerError));
                    if (rules.isEmpty())
                        return fail(
                            tr("Event audio requires at least one supported threshold in the selected profile."));
                }
                const auto correction = chain.value("sourceSnapshot").toObject().value("locationCorrection").toObject();
                if (correction.value("enabled") == QJsonValue(true) &&
                    correction.value("measurementLocation") != snapshot.value("name"))
                    return fail(
                        tr("The shared source correction was determined at %1. Determine a correction for %2, or disable it before recording.")
                            .arg(correction.value("measurementLocation").toString(),
                                 snapshot.value("name").toString()));
                if (chain.contains("acousticCalibration")) {
                    bool controlCheck = false;
                    for (const auto& checkValue : point.value("checks").toList()) {
                        if (checkValue.toMap().value("outdated").toBool())
                            continue;
                        const auto check = checkValue.toMap().value("observation").toMap();
                        controlCheck |=
                            check.value("kind").toString() == "captured-observation" &&
                            check.value("phase").toString() == "pre" && check.value("inputComplete").toBool() &&
                            check.value("levelsAvailable").toBool() && check.value("stabilityAvailable").toBool();
                    }
                    if (!controlCheck)
                        return fail(
                            tr("After an acoustic gain adjustment, repeat the captured pre-check before recording."));
                }
                QJsonObject binding;
                QString error;
                if (!m_recordingSourceResolver(snapshot.value("sourceId").toString(),
                                               snapshot.value("chain").toObject().value("sourceSnapshot").toObject(),
                                               binding, error))
                    return fail(tr("The prepared input source cannot be bound: %1").arg(error));
                if (!validateMeasurementInputRate(binding.value("sampleRate")))
                    return false;
                binding["id"] = id;
                binding["sourceId"] = snapshot.value("sourceId");
                binding["sourceSnapshot"] = snapshot.value("chain").toObject().value("sourceSnapshot");
                binding["pascalsPerFullScale"] = scale;
                bindings.append(binding);
            }
            request = {{"measurementId", measurementId},
                       {"jobId", measurement.value("jobId").toString()},
                       {"operatorName", measurement.value("operatorName").toString()},
                       {"confirmedUnvalidated", true},
                       {"points", bindings},
                       {"preparation", QJsonObject::fromVariantMap(measurement)},
                       {"measurementTimeZone", QString::fromUtf8(QTimeZone::systemTimeZoneId())}};
            if (eventAudioEnabled)
                request["eventAudio"] =
                    QJsonObject{{"enabled", true}, {"budgetBytes", QString::number(eventAudioBudgetBytes)}};
            // The entire authenticated envelope, not just point data, must fit the transport.
            if (QJsonDocument(QJsonObject{{"protocol", 1},
                                          {"id", QString(20, '9')},
                                          {"method", "measurement-start"},
                                          {"measurement", request}})
                        .toJson(QJsonDocument::Compact)
                        .size() +
                    1 >
                worker::inputprotocol::MaximumControlBytes)
                return fail(tr("The preparation is too large for the current recording request limit."));
            return appendEvent(measurement.value("jobId").toString(), "measurement-recording-requested", request);
        }))
        return {};
    if (!reload())
        return {};
    return request.toVariantMap();
}

} // namespace workspace
