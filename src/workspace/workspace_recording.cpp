#include "workspace.h"
#include "assessment/assessment.h"
#include "worker/inputprotocol.h"
#include "storage/eventaudioarchive.h"
#include "storage/timeseriesarchive.h"
#include "math/calibration.h"
#include "math/leq.h"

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

namespace soundlevel {

bool Workspace::validateMeasurementInputRate(const QJsonValue &sampleRate)
{
    return inputprotocol::validMeasurementSampleRate(sampleRate) ||
           fail(tr("Measurement input sample rates must be between %1 and %2 Hz.")
                .arg(inputprotocol::MinimumMeasurementSampleRate)
                .arg(inputprotocol::MaximumMeasurementSampleRate));
}

void Workspace::setRecordingPositionReader(const RecordingPositionReader &reader)
{
    m_recordingPositionReader = reader;
}

bool Workspace::recordingPointPosition(const QVariantMap &session, const QString &pointId,
                                       quint64 &lastFrame, quint32 &sampleRate)
{
    const auto state = session.value("state").toString();
    if (state == "recorded") {
        QVariantMap point;
        for (const auto &entry : session.value("recordingEvidence").toMap().value("points").toList())
            if (entry.toMap().value("id").toString() == pointId)
                point = entry.toMap();
        bool countOk = false, missingOk = false, rateOk = false;
        const auto count = point.value("sampleCount").toString().toULongLong(&countOk);
        const auto missing = point.value("missingSamples").toString().toULongLong(&missingOk);
        const auto rate = point.value("sampleRate").toInt(&rateOk);
        if (!countOk || !missingOk || missing > std::numeric_limits<quint64>::max() - count ||
            !rateOk || rate < 1 || rate > 1536000 || point.value("sampleRate").toDouble() != rate)
            return fail(tr("The recorded point's sample range or rate is damaged."));
        lastFrame = count + missing;
        sampleRate = quint32(rate);
        return true;
    }
    if (state != "recording-requested")
        return fail(tr("The measurement has no current recording position."));
    QString error;
    if (!m_recordingPositionReader ||
        !m_recordingPositionReader(session.value("id").toString(), pointId, lastFrame, sampleRate, error))
        return fail(error.isEmpty() ? tr("The current recording position cannot be verified.") : error);
    if (sampleRate < 1 || sampleRate > 1536000)
        return fail(tr("The current recording sample rate cannot be verified."));
    return true;
}

bool Workspace::recordOperatorAnnotation(const QString &sessionId, const QString &pointId,
                                         const QString &sampleFrame, const QString &author,
                                         const QString &category, const QString &text)
{
    clearError();
    // An empty position means "now": the current recording position at save time.
    const bool now = sampleFrame.isEmpty();
    bool frameOk = now;
    quint64 frame = now ? 0 : sampleFrame.toULongLong(&frameOk);
    const auto name = author.trimmed();
    const auto label = category.trimmed();
    const auto note = text.trimmed();
    if (!m_ready || !frameOk || (!now && sampleFrame != QString::number(frame)) ||
        name.isEmpty() || name.size() > 200 || label.size() > 100 || note.size() > 4096 ||
        (label.isEmpty() && note.isEmpty()))
        return fail(tr("Enter an operator, a valid position and a category or note."));
    const auto session = std::find_if(m_sessions.cbegin(), m_sessions.cend(), [&](const QVariant &entry) {
        return entry.toMap().value("id").toString() == sessionId;
    });
    if (session == m_sessions.cend())
        return fail(tr("Select an existing measurement."));
    const auto current = session->toMap();
    const auto state = current.value("state").toString();
    if (state != "recording-requested" && state != "recorded")
        return fail(tr("Operator annotations require a measurement recording."));
    QJsonObject request;
    if (!readRecordingRequest(sessionId, request))
        return false;
    QJsonObject point;
    for (const auto &entry : request.value("points").toArray())
        if (entry.toObject().value("id") == pointId)
            point = entry.toObject();
    const auto requestedRate = point.value("sampleRate").toInt(-1);
    if (point.isEmpty() || requestedRate <= 0 || point.value("sampleRate") != QJsonValue(requestedRate))
        return fail(tr("The annotation point is not part of this recording."));
    quint64 lastFrame = 0;
    quint32 sampleRate = 0;
    if (!recordingPointPosition(current, pointId, lastFrame, sampleRate))
        return false;
    if (now)
        frame = lastFrame;
    if (frame > lastFrame)
        return fail(tr("The annotation position is outside the recorded point."));
    const QJsonObject annotation{
        {"sessionId", sessionId}, {"pointId", pointId},
        {"id", QUuid::createUuid().toString(QUuid::WithoutBraces)},
        {"kind", "operator-assessment"}, {"frameReference", "operator-supplied-source-frame"},
        {"sampleFrame", QString::number(frame)}, {"sampleRate", int(sampleRate)},
        {"author", name}, {"category", label}, {"text", note}};
    if (!transact([&]() {
        return appendEvent(current.value("jobId").toString(), "operator-annotation-recorded", annotation);
    }))
        return false;
    emit operatorAnnotationsChanged(sessionId);
    return true;
}

QVariantMap Workspace::operatorAnnotations(const QString &sessionId, int offset, int limit)
{
    clearError();
    if (!m_ready || offset < 0 || limit < 1 || limit > 100) {
        fail(tr("Select a valid operator-annotation page."));
        return {{"error", m_lastError}};
    }
    const auto session = std::find_if(m_sessions.cbegin(), m_sessions.cend(), [&](const QVariant &entry) {
        return entry.toMap().value("id").toString() == sessionId;
    });
    if (session == m_sessions.cend()) {
        fail(tr("Select an existing measurement."));
        return {{"error", m_lastError}};
    }
    QSqlQuery query(m_database);
    query.prepare("SELECT sequence,utc,payload FROM events WHERE job_id=? AND kind=? AND payload LIKE ? "
                  "ORDER BY sequence LIMIT ? OFFSET ?");
    query.addBindValue(session->toMap().value("jobId"));
    query.addBindValue("operator-annotation-recorded");
    query.addBindValue(QString("%\"sessionId\":\"%1\"%").arg(sessionId));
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
        const auto point = annotation.value("pointId").toString();
        const auto frameText = annotation.value("sampleFrame").toString();
        bool frameOk = false;
        const auto frame = frameText.toULongLong(&frameOk);
        const auto rate = annotation.value("sampleRate").toInt(-1);
        const auto author = annotation.value("author").toString();
        const auto category = annotation.value("category").toString();
        const auto text = annotation.value("text").toString();
        if (error.error != QJsonParseError::NoError || !document.isObject() ||
            annotation.value("sessionId") != sessionId || annotation.value("kind") != "operator-assessment" ||
            annotation.value("frameReference") != "operator-supplied-source-frame" ||
            QUuid(id).isNull() || QUuid(id).toString(QUuid::WithoutBraces) != id ||
            QUuid(point).isNull() || QUuid(point).toString(QUuid::WithoutBraces) != point ||
            !annotation.value("sampleFrame").isString() || !frameOk || frameText != QString::number(frame) ||
            rate <= 0 || annotation.value("sampleRate") != QJsonValue(rate) ||
            !annotation.value("author").isString() || author.isEmpty() || author.size() > 200 ||
            author.trimmed() != author || !annotation.value("category").isString() ||
            category.size() > 100 || category.trimmed() != category || !annotation.value("text").isString() ||
            text.size() > 4096 || text.trimmed() != text || (category.isEmpty() && text.isEmpty()) ||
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

bool Workspace::eventAudioInventory(const QString &sessionId, const QString &pointId,
                                    EventAudioInventory &inventory, QString &state)
{
    const auto canonicalId = [](const QString &id) {
        return !QUuid(id).isNull() && QUuid(id).toString(QUuid::WithoutBraces) == id;
    };
    if (!m_ready || !canonicalId(sessionId) || !canonicalId(pointId))
        return fail(tr("Select an identified measurement and point."));
    const auto session = std::find_if(m_sessions.cbegin(), m_sessions.cend(), [&](const QVariant &entry) {
        return entry.toMap().value("id").toString() == sessionId;
    });
    if (session == m_sessions.cend())
        return fail(tr("Select an existing measurement."));
    const auto sessionValue = session->toMap();
    state = sessionValue.value("state").toString();
    if (state != "recording-requested" && state != "recorded")
        return fail(tr("The measurement has no event-audio recording request."));
    QJsonObject request;
    if (!readRecordingRequest(sessionId, request))
        return false;
    if (request.value("eventAudio").toObject().value("enabled") != QJsonValue(true))
        return fail(tr("Event audio was not enabled for this measurement."));
    QJsonObject point;
    for (const auto &entry : request.value("points").toArray())
        if (entry.toObject().value("id") == pointId)
            point = entry.toObject();
    const auto sourceId = point.value("sourceId").toString();
    const auto channel = point.value("channel").toInt(-1);
    const auto requestedRate = point.value("sampleRate").toInt(-1);
    const auto scale = point.value("pascalsPerFullScale").toDouble();
    const auto profile = request.value("preparation").toObject().value("profile").toObject();
    if (!canonicalId(sourceId) || channel < 0 || requestedRate <= 0 ||
        point.value("channel") != QJsonValue(channel) || point.value("sampleRate") != QJsonValue(requestedRate) ||
        !std::isfinite(scale) || scale <= 0 || profile.isEmpty())
        return fail(tr("The frozen event-audio input binding is damaged."));
    quint64 lastFrame = 0;
    quint32 sampleRate = 0;
    if (!recordingPointPosition(sessionValue, pointId, lastFrame, sampleRate))
        return false;
    inventory = {};
    inventory.identity = {QUuid(sessionId), QUuid(pointId), QUuid(sourceId),
        quint32(channel), sampleRate, scale, EventAudioArchive::profileDigest(profile)};
    inventory.frozen = state == "recorded";
    const auto recordingEvidence = sessionValue.value("recordingEvidence").toMap();
    const auto root = inventory.frozen ? recordingEvidence.value("directory").toString() :
        QDir(QFileInfo(m_databasePath).canonicalPath()).filePath("worker/recordings/" + sessionId);
    inventory.directory = QDir(root).filePath(pointId);
    if (inventory.frozen) {
        QVariantMap eventStatus;
        for (const auto &entry : recordingEvidence.value("points").toList())
            if (entry.toMap().value("id").toString() == pointId)
                eventStatus = entry.toMap().value("eventAudio").toMap();
        if (!eventStatus.contains("clips"))
            return fail(tr("The imported event-audio inventory is unavailable or damaged."));
        for (const auto &entry : eventStatus.value("clips").toList()) {
            const auto clip = entry.toMap();
            const auto id = clip.value("id").toString();
            const auto text = clip.value("metadataSha256").toString().toLatin1();
            const auto digest = QByteArray::fromHex(text);
            if (!canonicalId(id) || text.size() != 64 || digest.size() != 32 ||
                digest.toHex() != text || inventory.frozenDigests.contains(id))
                return fail(tr("The frozen event-audio inventory is damaged."));
            inventory.frozenDigests.insert(id, digest);
        }
    }
    return true;
}

QString Workspace::inspectEventAudioAsync(const QString &sessionId, const QString &pointId,
                                          const QString &clipId, int offset, int limit)
{
    clearError();
    const auto canonicalId = [](const QString &id) {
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
    EventAudioInventory inventory;
    QString state;
    if (!eventAudioInventory(sessionId, pointId, inventory, state))
        return {};

    const auto requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto promise = std::make_shared<QPromise<QVariantMap>>();
    promise->start();
    auto *watcher = new QFutureWatcher<QVariantMap>(this);
    ++m_eventAudioInspections;
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, this, [this, watcher, requestId, sessionId, state]() {
        auto result = watcher->result();
        const auto current = std::find_if(m_sessions.cbegin(), m_sessions.cend(), [&](const QVariant &entry) {
            return entry.toMap().value("id").toString() == sessionId;
        });
        if (!m_ready || current == m_sessions.cend() || current->toMap().value("state").toString() != state)
            result = {{"error", tr("The measurement changed during event-audio inspection. Retry.")}};
        --m_eventAudioInspections;
        watcher->deleteLater();
        emit eventAudioInspectionFinished(requestId, result);
    });
    watcher->setFuture(promise->future());
    QThreadPool::globalInstance()->start(
        [promise, inventory, clipId, offset, limit]() {
            const auto finish = [&](const QVariantMap &result) {
                promise->addResult(result);
                promise->finish();
            };
            QVector<EventAudioEvidence> events;
            QString error;
            if (!EventAudioArchive::inspectInventory(inventory, events, error)) {
                finish({{"error", error}});
                return;
            }
            if (!clipId.isEmpty()) {
                auto event = std::find_if(events.begin(), events.end(), [&](const EventAudioEvidence &item) {
                    return item.metadata.value("id").toString() == clipId;
                });
                if (event == events.end()) {
                    finish({{"error", tr("The selected event clip is unavailable.")}});
                    return;
                }
                if (!EventAudioArchive::verifyClip(*event, error)) {
                    finish({{"error", error}});
                    return;
                }
                finish({{"clip", EventAudioArchive::describe({*event}).first().toObject().toVariantMap()},
                        {"error", QString()}});
                return;
            }
            std::sort(events.begin(), events.end(), [](const auto &left, const auto &right) {
                const auto leftFrame = left.metadata.value("firstSample").toString().toULongLong();
                const auto rightFrame = right.metadata.value("firstSample").toString().toULongLong();
                return leftFrame != rightFrame ? leftFrame < rightFrame :
                    left.metadata.value("id").toString() < right.metadata.value("id").toString();
            });
            const auto page = events.mid(offset, limit);
            finish({{"clips", EventAudioArchive::describe(page).toVariantList()},
                    {"offset", offset}, {"total", events.size()}, {"error", QString()}});
        });
    return requestId;
}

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
    if (phase == "pre" && !syncPreparedSources())
        return {};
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
        if (!validateMeasurementInputRate(binding.value("sampleRate")))
            return false;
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
            (shortWindowCaptured && (requestedShortLeqWindowMinutes <= 0 ||
             !math::Leq::supportsWindowMinutes(unsigned(requestedShortLeqWindowMinutes)))))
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
            if (!validateMeasurementInputRate(QJsonValue(double(first.format.sampleRate))))
                return false;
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
            const auto eventOptions = request.value("eventAudio").toObject();
            QJsonObject eventStatus;
            for (const auto &statusValue : manifest.value("points").toArray()) {
                const auto pointStatus = statusValue.toObject();
                if (pointStatus.value("id") != pointId)
                    continue;
                eventStatus = pointStatus.value("eventAudio").toObject();
                if (pointStatus.value("inputGain").isObject())
                    recordedPoint["inputGain"] = pointStatus.value("inputGain");
            }
            const EventAudioIdentity eventIdentity{
                QUuid(sessionId), QUuid(pointId), source->sourceId, source->channel,
                first.format.sampleRate, first.format.pascalsPerFullScale,
                EventAudioArchive::profileDigest(request.value("preparation").toObject().value("profile").toObject())};
            QVector<EventAudioEvidence> clips;
            QString audioError;
            if (!EventAudioArchive::inspect(pointDirectory, eventIdentity, clips, audioError,
                                            EventAudioArchive::Verification::MetadataOnly)) {
                eventStatus["state"] = "inspection-error";
                eventStatus["error"] = audioError;
            } else if (eventOptions.value("enabled") != QJsonValue(true) && !clips.isEmpty()) {
                eventStatus["state"] = "unexpected";
                eventStatus["error"] = "Event audio exists without an enabled recording request.";
            } else if (eventOptions.value("enabled") == QJsonValue(true)) {
                if (eventStatus.isEmpty())
                    eventStatus["state"] = "unknown";
                eventStatus["clips"] = EventAudioArchive::describe(clips);
            }
            if (!eventStatus.isEmpty())
                recordedPoint["eventAudio"] = eventStatus;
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
                                       bool confirmedUnvalidated, int shortLeqWindowMinutes,
                                       bool eventAudioEnabled, qint64 eventAudioBudgetBytes)
{
    clearError();
    if (!m_ready || !m_recordingSourceResolver || !confirmedUnvalidated) {
        fail(tr("Initialize the workspace, connect existing Measurement sources and explicitly confirm unvalidated recording."));
        return {};
    }
    if (shortLeqWindowMinutes <= 0 || !math::Leq::supportsWindowMinutes(unsigned(shortLeqWindowMinutes))) {
        fail(tr("Select one of the available short Leq windows (1, 5, 10, 15, 30, 60 or 120 minutes)."));
        return {};
    }
    if (eventAudioEnabled && eventAudioBudgetBytes < 48) {
        fail(tr("Event audio requires a budget of at least 48 bytes."));
        return {};
    }
    // The recording binds the current source; a matching calibration is documented with it.
    if (!syncPreparedSources(sessionId, true) || !adoptSourceCalibrations(sessionId))
        return {};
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
            if (eventAudioEnabled) {
                const auto profile = QJsonObject::fromVariantMap(session.value("profile").toMap());
                if (profile.value("id") == "custom" && profile.value("assessmentRules").isArray() &&
                    profile.value("assessmentRules").toArray().isEmpty())
                    return fail(tr("Event audio requires at least one supported threshold in the selected profile."));
                QVector<Assessment::EventTriggerRule> rules;
                QStringList unavailable;
                QString triggerError;
                if (!Assessment::eventTriggerRules(profile, chain.value("audienceLocation").toObject(),
                                                   rules, unavailable, triggerError))
                    return fail(tr("Cannot prepare event triggers: %1").arg(triggerError));
                if (rules.isEmpty())
                    return fail(tr("Event audio requires at least one supported threshold in the selected profile."));
            }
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
                    if (checkValue.toMap().value("outdated").toBool())
                        continue;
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
            if (!validateMeasurementInputRate(binding.value("sampleRate")))
                return false;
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
        if (eventAudioEnabled)
            request["eventAudio"] = QJsonObject{{"enabled", true}, {"budgetBytes", QString::number(eventAudioBudgetBytes)}};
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
