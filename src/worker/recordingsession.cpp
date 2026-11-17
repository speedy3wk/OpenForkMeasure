#include "recordingsession.h"
#include "audio/stream.h"
#include "math/leq.h"
#include "audio/capture/sourcearchiveconsumer.h"
#include "storage/eventaudioarchive.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QTimeZone>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QDebug>
#include <algorithm>
#include <cmath>
#include <exception>
#include <limits>
#include <mutex>

namespace soundlevel {
namespace {

QString utcNow() { return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs); }

bool writeManifest(const QString &directory, const QJsonObject &manifest, QString &error)
{
    QSaveFile file(QDir(directory).filePath("session.json"));
    file.setDirectWriteFallback(false);
    const auto bytes = QJsonDocument(manifest).toJson(QJsonDocument::Indented);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        error = QString("Cannot commit recording state: %1").arg(file.errorString());
        return false;
    }
    return true;
}

bool canonicalId(const QString &id)
{
    return !QUuid(id).isNull() && QUuid(id).toString(QUuid::WithoutBraces) == id;
}

constexpr int GainPollIntervalMs = 100;
// Shared by all points so gain hints keep the manifest far below the 1 MiB recovery/import limit.
constexpr qsizetype MaximumGainEventsPerSession = 256;
constexpr qsizetype MaximumGainControlsPerPoint = 16;

QJsonValue finiteOrNull(double value)
{
    return std::isfinite(value) ? QJsonValue(value) : QJsonValue(QJsonValue::Null);
}

QJsonObject inputGainJson(const audio::InputGainInfo &info)
{
    return {
        {"controlId", info.controlId},
        {"controlType", info.controlType},
        {"scope", info.shared ? "device" : "channel"},
        {"channel", info.shared ? QJsonValue(QJsonValue::Null) : QJsonValue(info.channel + 1)},
        {"unit", "dB"},
        {"value", finiteOrNull(info.valueDb)},
        {"minimum", finiteOrNull(info.minimumDb)},
        {"maximum", finiteOrNull(info.maximumDb)}
    };
}

bool validInputGain(const audio::InputGainInfo &info)
{
    return info.available && !info.controlId.isEmpty() && std::isfinite(info.valueDb) &&
           std::isfinite(info.minimumDb) && std::isfinite(info.maximumDb) && info.minimumDb < info.maximumDb &&
           info.valueDb >= info.minimumDb && info.valueDb <= info.maximumDb;
}

bool sameInputGainControl(const audio::InputGainInfo &left, const audio::InputGainInfo &right)
{
    return left.controlId == right.controlId && left.controlType == right.controlType &&
           left.shared == right.shared && left.channel == right.channel &&
           left.minimumDb == right.minimumDb && left.maximumDb == right.maximumDb;
}

audio::InputGainInfo preparedInputGain(const QJsonObject &control)
{
    const auto number = [&control](const QString &key) {
        const auto value = control.value(key);
        return value.isDouble() ? value.toDouble() : std::numeric_limits<double>::quiet_NaN();
    };
    audio::InputGainInfo info;
    info.controlId = control.value("controlId").toString();
    info.available = !info.controlId.isEmpty();
    info.shared = control.value("shared").toBool();
    info.channel = info.shared ? -1 : control.value("channel").toInt(-1);
    info.controlType = control.value("controlType").toString();
    info.minimumDb = number("minimumDb");
    info.maximumDb = number("maximumDb");
    info.valueDb = number("valueDb");
    return info;
}

// The prepared source snapshot records the controls the request was made with.
QList<audio::InputGainInfo> preparedInputGains(const QJsonObject &snapshot)
{
    QList<audio::InputGainInfo> controls;
    for (const auto &value : snapshot.value("controls").toArray())
        controls.append(preparedInputGain(value.toObject()));
    if (snapshot.value("available") == QJsonValue(true))
        controls.append(preparedInputGain(snapshot));
    return controls;
}

struct InputGainControlState
{
    audio::InputGainInfo last;
    audio::InputGainInfo prepared;
    QJsonObject initial;
    bool everSeen = false;
    bool available = false;
};

} // namespace

struct RecordingSession::Point
{
    QString id;
    QString device;
    int channel = -1;
    InputDevice endpoint{nullptr};
    QPointer<audio::Stream> stream;
    std::shared_ptr<SourceCapture> capture;
    std::unique_ptr<TimeSeriesArchive> archive;
    std::unique_ptr<SourceArchiveConsumer> consumer;
    std::mutex mutex;
    std::atomic<bool> changed{false};
    quint64 lastObservedFrames = 0;
    QJsonObject finalStatus;
    QJsonObject inputGainMonitoring;
    QHash<QString, InputGainControlState> inputGainControls;
    qsizetype inputGainEventLimit = 0;
    bool inputGainPreparedComplete = false;
    bool inputGainChecked = false;
};

RecordingSession::RecordingSession(const QString &root, QObject *parent) : QObject(parent), m_root(root)
{
    m_timer.setInterval(10);
    connect(&m_timer, &QTimer::timeout, this, &RecordingSession::drain);
}

RecordingSession::~RecordingSession()
{
    if (m_active && !stop())
        qCritical().noquote() << "Recording shutdown could not be committed:" << m_error;
    detach();
}

bool RecordingSession::fail(const QString &error)
{
    m_error = error;
    qWarning().noquote() << "Worker recording:" << error;
    return false;
}

bool RecordingSession::persist(const QString &state, const QString &error)
{
    auto manifest = m_manifest;
    manifest["state"] = state;
    manifest["updatedUtc"] = utcNow();
    manifest["error"] = error;
    auto points = pointStatus().value("points").toArray();
    for (qsizetype index = 0; index < points.size(); ++index) {
        auto point = points.at(index).toObject();
        // The live preview is a derived cache, not durable evidence. Keep the
        // manifest small; finalized ranges are read from committed archives.
        point["timeline"] = QJsonArray{};
        points[index] = point;
    }
    manifest["points"] = points;
    if (!writeManifest(m_directory, manifest, m_error)) {
        m_manifest["state"] = "persistence-error";
        m_manifest["error"] = m_error;
        return fail(m_error);
    }
    m_manifest = manifest;
    m_gainManifestDirty = false;
    return true;
}

bool RecordingSession::start(const QJsonObject &request, const WorkerInputOpener &opener,
                             const WorkerInputGainReader &gainReader)
{
    m_error.clear();
    if (m_active || !m_directory.isEmpty() || !opener)
        return fail(tr("A fresh session and a native input owner are required."));
    m_gainReader = gainReader;
    const auto id = request.value("sessionId").toString();
    const auto points = request.value("points").toArray();
    const auto windowValue = request.value("shortLeqWindowMinutes");
    const auto shortLeqWindowMinutes = windowValue.isDouble() ? windowValue.toInt(-1) :
                                       request.contains("shortLeqWindowMinutes") ? -1 : 1;
    const auto timeZoneValue = request.value("measurementTimeZone");
    const auto timeZoneId = timeZoneValue.isString() ? timeZoneValue.toString() :
        request.contains("measurementTimeZone") ? QString() :
        QString::fromUtf8(QTimeZone::systemTimeZoneId());
    const QTimeZone measurementTimeZone(timeZoneId.toUtf8());
    if (!canonicalId(id) || points.isEmpty() || points.size() > 8 ||
        request.value("confirmedUnvalidated") != QJsonValue(true) ||
        request.value("operatorName").toString().trimmed().isEmpty() ||
        (shortLeqWindowMinutes <= 0 ||
         !math::Leq::supportsWindowMinutes(unsigned(shortLeqWindowMinutes))) ||
        (windowValue.isDouble() && windowValue.toDouble() != shortLeqWindowMinutes) ||
        !measurementTimeZone.isValid())
        return fail(tr("Confirm an unvalidated session with an operator, one to eight points, a supported short Leq window and a valid time zone."));
    QSet<QString> ids;
    std::optional<FieldCheckConfiguration> fieldCheck;
    auto archiveSessionId = id;
    if (request.contains("locationCheck")) {
        const auto check = request.value("locationCheck").toObject();
        archiveSessionId = check.value("measurementSessionId").toString();
        const auto duration = check.value("durationSeconds").toInt();
        if (request.contains("fieldCheck") || !canonicalId(archiveSessionId) || points.size() != 1 ||
            duration < 15 || duration > 120 || check.value("durationSeconds") != QJsonValue(duration) ||
            (check.value("position") != "measurement" && check.value("position") != "target"))
            return fail(tr("A location comparison requires one point, an identified position and 15-120 whole seconds."));
    }
    if (request.contains("fieldCheck")) {
        const auto check = request.value("fieldCheck").toObject();
        const auto phase = check.value("phase").toString();
        archiveSessionId = check.value("measurementSessionId").toString();
        fieldCheck = FieldCheckConfiguration{
            phase == "post" ? FieldCheckConfiguration::Phase::Post : FieldCheckConfiguration::Phase::Pre,
            check.value("referenceDb").toDouble(-1), check.value("nominalFrequencyHz").toDouble(-1)};
        const auto duration = check.value("durationSeconds").toInt();
        if ((phase != "pre" && phase != "post") || !canonicalId(archiveSessionId) ||
            points.size() != 1 || duration < 3 || duration > 300 ||
            check.value("durationSeconds") != QJsonValue(duration))
            return fail(tr("An acoustic check needs one point, a measurement ID, pre/post phase and 3-300 whole seconds."));
    }
    std::shared_ptr<EventAudioBudget> eventBudget;
    QJsonObject eventProfile;
    QHash<QString, QJsonObject> eventLocations;
    if (request.contains("eventAudio")) {
        const auto options = request.value("eventAudio");
        const auto object = options.toObject();
        const auto budgetText = object.value("budgetBytes").toString();
        bool ok = false;
        const auto budget = budgetText.toULongLong(&ok);
        const auto preparation = request.value("preparation").toObject();
        eventProfile = preparation.value("profile").toObject();
        if (!options.isObject() || object.value("enabled") != QJsonValue(true) ||
            !object.value("budgetBytes").isString() || !ok || budgetText != QString::number(budget) ||
            budget < 48 || budget > quint64(std::numeric_limits<qint64>::max()) ||
            fieldCheck || request.contains("locationCheck") || !request.contains("measurementTimeZone") ||
            preparation.value("id") != id || eventProfile.isEmpty())
            return fail(tr("Event audio requires an explicit budget and the frozen measurement profile and time zone."));
        for (const auto &preparedValue : preparation.value("points").toArray()) {
            const auto prepared = preparedValue.toObject();
            const auto pointId = prepared.value("id").toString();
            const auto snapshot = prepared.value("snapshot").toObject();
            if (!canonicalId(pointId) || eventLocations.contains(pointId))
                return fail(tr("The event-audio preparation has invalid or duplicate measurement points."));
            eventLocations.insert(pointId, snapshot.value("chain").toObject().value("audienceLocation").toObject());
        }
        eventBudget = std::make_shared<EventAudioBudget>(budget);
    }
    for (const auto &value : points) {
        const auto point = value.toObject();
        const auto pointId = point.value("id").toString();
        const auto sourceId = point.value("sourceId").toString();
        const auto channels = point.value("channels").toInt();
        const auto channel = point.value("channel").toInt(-1);
        const auto rate = point.value("sampleRate").toInt();
        const auto scale = point.value("pascalsPerFullScale").toDouble();
        if (!inputprotocol::validMeasurementSampleRate(point.value("sampleRate")))
            return fail(tr("Measurement input sample rates must be between %1 and %2 Hz.")
                        .arg(inputprotocol::MinimumMeasurementSampleRate)
                        .arg(inputprotocol::MaximumMeasurementSampleRate));
        if (!canonicalId(pointId) || !canonicalId(sourceId) || ids.contains(pointId) ||
            point.value("sourceSnapshot").toObject().isEmpty() ||
            point.value("device").toString().isEmpty() || point.value("device").toString().size() > 2048 ||
            channels < 1 || channels > int(inputprotocol::MaximumChannels) || channel < 0 || channel >= channels ||
            !std::isfinite(scale) || scale <= 0 ||
            point.value("channels") != QJsonValue(channels) || point.value("channel") != QJsonValue(channel))
            return fail(tr("A point needs unique IDs, an exact source snapshot, device/channel/rate and a positive Pa/full-scale factor."));
        if (fieldCheck && !fieldCheck->isValid(rate))
            return fail(tr("The acoustic reference level or frequency is invalid for this input."));
        if (eventBudget) {
            const auto preparationPoints = request.value("preparation").toObject().value("points").toArray();
            bool matchingSnapshot = false;
            for (const auto &preparedValue : preparationPoints) {
                const auto prepared = preparedValue.toObject();
                if (prepared.value("id") == pointId &&
                    prepared.value("snapshot").toObject().value("sourceId") == sourceId &&
                    prepared.value("snapshot").toObject().value("chain").toObject().value("sourceSnapshot") ==
                        point.value("sourceSnapshot"))
                    matchingSnapshot = true;
            }
            QVector<Assessment::EventTriggerRule> rules;
            QStringList unavailable;
            QString triggerError;
            if (!eventLocations.contains(pointId) || !matchingSnapshot)
                return fail(tr("The event-audio point or source does not match its frozen preparation."));
            if (!Assessment::eventTriggerRules(eventProfile, eventLocations.value(pointId),
                                               rules, unavailable, triggerError))
                return fail(tr("Cannot prepare the frozen event-audio triggers: %1").arg(triggerError));
            if (rules.isEmpty())
                return fail(tr("The frozen profile has no supported event-audio triggers."));
        }
        ids.insert(pointId);
    }
    if (eventBudget && eventLocations.size() != points.size())
        return fail(tr("Event-audio points must match the complete frozen preparation."));
    if (!QDir().mkpath(m_root))
        return fail(tr("Cannot create the recording root."));
    m_directory = QDir(m_root).filePath(id);
    if (!QDir(m_root).mkdir(id)) {
        m_directory.clear();
        return fail(tr("This measurement already has recording evidence; it cannot be overwritten or silently resumed."));
    }
    m_manifest = {{"schema", 1}, {"kind", "unvalidated-recording"}, {"sessionId", id},
                  {"startedUtc", utcNow()}, {"request", request}, {"assessment", "unvalidated"},
                  {"postCheck", "missing"}, {"state", "starting"}, {"points", QJsonArray{}}};
    if (!persist("starting"))
        return false;
    for (const auto &value : points) {
        const auto spec = value.toObject();
        auto point = std::make_unique<Point>();
        point->id = spec.value("id").toString();
        point->device = spec.value("device").toString();
        point->channel = spec.value("channel").toInt();
        auto *raw = point.get();
        // The native registry's detach barrier precedes capture/endpoint destruction.
        point->endpoint.setPacketCallback([raw](const char *bytes, qint64 count, const audio::InputTiming &timing) {
            std::lock_guard<std::mutex> guard(raw->mutex);
            if (raw->capture)
                raw->capture->accept(bytes, count, timing);
        });
        audio::Format format;
        format.channelCount = spec.value("channels").toInt();
        format.sampleRate = spec.value("sampleRate").toInt();
        point->stream = opener(point->device, &point->endpoint, format);
        m_points.push_back(std::move(point));
        if (!raw->stream || !raw->stream->active() || !raw->stream->format().isValid() ||
            raw->stream->format().channelCount != format.channelCount) {
            fail(tr("Cannot open a session point's native input."));
            break;
        }
        format = raw->stream->format();
        if (!inputprotocol::validMeasurementSampleRate(format.sampleRate)) {
            fail(tr("The opened input sample rate must be between %1 and %2 Hz.")
                 .arg(inputprotocol::MinimumMeasurementSampleRate)
                 .arg(inputprotocol::MaximumMeasurementSampleRate));
            break;
        }
        if (fieldCheck && !fieldCheck->isValid(format.sampleRate)) {
            fail(tr("The acoustic reference frequency is invalid at the actual input sample rate."));
            break;
        }
        connect(raw->stream, &audio::Stream::sampleRateChanged, this, [raw]() {
            raw->changed.store(true, std::memory_order_release);
            std::lock_guard<std::mutex> guard(raw->mutex);
            if (raw->capture)
                raw->capture->finish(SourceCapture::State::SourceChanged);
        }, Qt::DirectConnection);
        connect(raw->stream, &QObject::destroyed, this, [raw]() {
            raw->changed.store(true, std::memory_order_release);
        });
        raw->archive = std::make_unique<TimeSeriesArchive>(QDir(m_directory).filePath(raw->id),
            TimeSeriesFormat{QUuid(archiveSessionId), QUuid(raw->id), format.sampleRate,
                             spec.value("pascalsPerFullScale").toDouble()});
        if (!raw->archive->open()) {
            fail(raw->archive->lastError());
            break;
        }
        try {
            auto capture = std::make_shared<SourceCapture>(QUuid(spec.value("sourceId").toString()),
                spec.value("sourceSnapshot").toObject(), format, spec.value("channel").toInt(),
                inputprotocol::MaximumFrames, 32);
            const std::optional<SourceEventAudioRequest> event = eventBudget ?
                std::optional<SourceEventAudioRequest>{{eventProfile, eventLocations.value(raw->id), eventBudget}} :
                std::nullopt;
            raw->consumer = std::make_unique<SourceArchiveConsumer>(capture, *raw->archive, 128, fieldCheck,
                fieldCheck ? 0 : unsigned(shortLeqWindowMinutes), !fieldCheck, measurementTimeZone, event,
                request.contains("measurementTimeZone"));
            std::lock_guard<std::mutex> guard(raw->mutex);
            raw->capture = std::move(capture);
        } catch (const std::exception &error) {
            fail(tr("Cannot prepare the point archive: %1").arg(QString::fromUtf8(error.what())));
            break;
        }
        // Every capture kind is monitored; calibrations must not rely on unobserved gain.
        raw->inputGainEventLimit = MaximumGainEventsPerSession / qsizetype(points.size());
        raw->inputGainMonitoring = {
            {"schema", 1}, {"method", "periodic-read"}, {"pollIntervalMs", GainPollIntervalMs},
            {"state", "unavailable"}, {"events", QJsonArray{}}, {"eventLimit", int(raw->inputGainEventLimit)},
            {"eventsTruncated", false}, {"droppedEvents", 0}
        };
        if (!m_gainReader) {
            raw->inputGainMonitoring["reason"] =
                "The worker has no input-gain reader for this audio backend.";
        } else {
            const auto prepared = spec.value("sourceSnapshot").toObject()
                .value("hardwareInputGainSnapshot").toObject();
            for (const auto &control : preparedInputGains(prepared)) {
                if (!control.available || raw->inputGainControls.contains(control.controlId) ||
                    (!control.shared && control.channel != raw->channel))
                    continue;
                if (raw->inputGainControls.size() >= MaximumGainControlsPerPoint) {
                    raw->inputGainMonitoring["eventsTruncated"] = true;
                    break;
                }
                raw->inputGainControls[control.controlId].prepared = control;
            }
            // Only a complete prepared control list makes an unlisted control a difference.
            raw->inputGainPreparedComplete = prepared.value("controls").isArray() ||
                                             prepared.value("available") == QJsonValue(false);
            observeInputGain(*raw);
        }
        if (fieldCheck)
            m_manifest["fieldCheck"] = request.value("fieldCheck");
    }
    if (!m_error.isEmpty() || !persist("recording")) {
        auto error = m_error;
        detach();
        for (const auto &point : m_points)
            if (point->consumer && !point->consumer->drain())
                error += "\n" + point->id + ": " + point->consumer->lastError();
        const bool saved = persist("failed", error);
        releaseArchives();
        return fail(saved ? error : error + "\n" + m_error);
    }
    m_active = true;
    m_healthCheck.start();
    m_gainPollAge.start();
    m_gainPersistAge.start();
    m_timer.start();
    return true;
}

void RecordingSession::observeInputGain(Point &point)
{
    if (!m_gainReader || point.inputGainMonitoring.isEmpty())
        return;

    const auto detectedUtc = utcNow();
    const bool firstRead = !point.inputGainChecked;
    point.inputGainChecked = true;
    const auto appendEvent = [&](const QString &controlId, const QString &kind, const QJsonObject &previous,
                                 const QJsonObject &current) {
        m_gainManifestDirty = true;
        auto events = point.inputGainMonitoring.value("events").toArray();
        if (events.size() >= point.inputGainEventLimit) {
            point.inputGainMonitoring["eventsTruncated"] = true;
            point.inputGainMonitoring["droppedEvents"] =
                point.inputGainMonitoring.value("droppedEvents").toInteger() + 1;
            return;
        }
        events.append(QJsonObject{
            {"controlId", controlId},
            {"kind", kind},
            {"detectedUtc", detectedUtc},
            // A difference from the prepared source arose at an unknown time before the first reading.
            {"timing", firstRead ? "before-first-observation" : "detection-time"},
            {"previous", previous.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(previous)},
            {"current", current.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(current)}
        });
        point.inputGainMonitoring["events"] = events;
    };

    const auto infos = m_gainReader(point.device, point.channel);
    QHash<QString, audio::InputGainInfo> currentControls;
    for (const auto &info : infos) {
        // Another channel's element does not act on this point's input.
        if (validInputGain(info) && (info.shared || info.channel == point.channel))
            currentControls.insert(info.controlId, info);
    }

    auto knownIds = point.inputGainControls.keys();
    std::sort(knownIds.begin(), knownIds.end());
    for (const auto &controlId : std::as_const(knownIds)) {
        auto &state = point.inputGainControls[controlId];
        if (!currentControls.contains(controlId)) {
            if (state.available)
                appendEvent(controlId, "observation-lost", inputGainJson(state.last), {});
            else if (firstRead)
                appendEvent(controlId, "prepared-control-missing", inputGainJson(state.prepared), {});
            state.available = false;
            continue;
        }
        const auto info = currentControls.take(controlId);
        const auto current = inputGainJson(info);
        if (state.available) {
            if (!sameInputGainControl(state.last, info))
                appendEvent(controlId, "control-changed", inputGainJson(state.last), current);
            else if (state.last.valueDb != info.valueDb)
                appendEvent(controlId, "gain-changed", inputGainJson(state.last), current);
        } else if (firstRead) {
            if (!sameInputGainControl(state.prepared, info) || state.prepared.valueDb != info.valueDb)
                appendEvent(controlId, "prepared-control-changed", inputGainJson(state.prepared), current);
        } else if (state.everSeen) {
            appendEvent(controlId, "observation-restored", inputGainJson(state.last), current);
        } else {
            appendEvent(controlId, "observation-started", {}, current);
        }
        if (!state.everSeen)
            state.initial = current;
        state.last = info;
        state.everSeen = true;
        state.available = true;
    }

    auto newIds = currentControls.keys();
    std::sort(newIds.begin(), newIds.end());
    for (const auto &controlId : std::as_const(newIds)) {
        if (point.inputGainControls.size() >= MaximumGainControlsPerPoint) {
            // Untracked controls leave the observation incomplete.
            if (!point.inputGainMonitoring.value("eventsTruncated").toBool()) {
                point.inputGainMonitoring["eventsTruncated"] = true;
                m_gainManifestDirty = true;
            }
            break;
        }
        const auto info = currentControls.value(controlId);
        const auto current = inputGainJson(info);
        if (!firstRead)
            appendEvent(controlId, "observation-started", {}, current);
        else if (point.inputGainPreparedComplete)
            appendEvent(controlId, "prepared-control-changed", {}, current);
        auto &state = point.inputGainControls[controlId];
        state.initial = current;
        state.last = info;
        state.everSeen = true;
        state.available = true;
    }

    QJsonArray controls;
    auto controlIds = point.inputGainControls.keys();
    std::sort(controlIds.begin(), controlIds.end());
    qsizetype availableControls = 0;
    for (const auto &controlId : std::as_const(controlIds)) {
        const auto state = point.inputGainControls.value(controlId);
        QJsonObject control{{"controlId", controlId},
            {"state", state.available ? "observed" : "unavailable"}};
        if (state.prepared.available)
            control["prepared"] = inputGainJson(state.prepared);
        if (state.everSeen) {
            control["initial"] = state.initial;
            control["lastKnown"] = inputGainJson(state.last);
        }
        controls.append(control);
        availableControls += state.available ? 1 : 0;
    }
    point.inputGainMonitoring["controls"] = controls;
    point.inputGainMonitoring["state"] = availableControls == 0 ? "unavailable" :
        availableControls < controlIds.size() ? "partial" : "observed";
    point.inputGainMonitoring["lastObservedUtc"] = detectedUtc;
}

void RecordingSession::detach()
{
    for (const auto &point : m_points) {
        if (point->stream) {
            disconnect(point->stream, nullptr, this, nullptr);
            point->stream->close();
            point->stream = nullptr;
        }
        point->endpoint.close();
        std::lock_guard<std::mutex> guard(point->mutex);
        if (point->capture)
            point->capture->finish(point->changed.load(std::memory_order_acquire) ?
                SourceCapture::State::SourceChanged : SourceCapture::State::Stopped);
    }
}

void RecordingSession::drain()
{
    bool failed = false;
    const bool flush = ++m_flushTicks >= 100;
    const bool pollGain = m_gainReader && m_gainPollAge.elapsed() >= GainPollIntervalMs;
    const bool checkInput = m_healthCheck.elapsed() >= 5000;
    if (pollGain)
        m_gainPollAge.restart();
    if (checkInput)
        m_healthCheck.restart();
    if (flush)
        m_flushTicks = 0;
    for (const auto &point : m_points) {
        if (pollGain)
            observeInputGain(*point);
        if (checkInput) {
            const auto observed = point->capture->statistics().nextFrame;
            if (observed == point->lastObservedFrames) {
                fail(tr("No recording input progress was observed across the health-check interval."));
                failed = true;
            }
            point->lastObservedFrames = observed;
        }
        if (point->changed.load(std::memory_order_acquire)) {
            fail(tr("A recording input disappeared or its sample rate changed; continuity is lost."));
            failed = true;
        }
        if (!point->consumer->drain(128) || (flush && !point->consumer->flush())) {
            fail(point->consumer->lastError());
            failed = true;
        }
        if (point->capture->state() != SourceCapture::State::Running) {
            fail(tr("An input queue ended with an invalid packet, overflow or source change."));
            failed = true;
        }
    }
    if (m_gainManifestDirty && m_gainPersistAge.elapsed() >= 1000) {
        if (!persist("recording"))
            failed = true;
        else
            m_gainPersistAge.restart();
    }
    if (failed) {
        auto error = m_error;
        if (!stop() && !m_error.isEmpty() && m_error != error)
            error += "\n" + m_error;
        if (persist("failed", error))
            m_error = error;
        else
            m_error = error + "\n" + m_error;
    } else if (m_manifest.contains("fieldCheck") || m_manifest.value("request").toObject().contains("locationCheck")) {
        const auto seconds = m_manifest.contains("fieldCheck") ?
            m_manifest.value("fieldCheck").toObject().value("durationSeconds").toInt() :
            m_manifest.value("request").toObject().value("locationCheck").toObject().value("durationSeconds").toInt();
        const auto &point = m_points.front();
        if (point->capture->statistics().nextFrame >= quint64(seconds) * point->archive->format().sampleRate)
            stop();
    }
}

bool RecordingSession::stop()
{
    if (!m_active)
        return fail(tr("This session is not recording."));
    m_timer.stop();
    // A change after the last periodic read still belongs to the frozen evidence.
    for (const auto &point : m_points)
        observeInputGain(*point);
    detach();
    m_active = false;
    bool complete = true;
    QString error;
    for (const auto &point : m_points) {
        if (!point->consumer->drain(65536)) {
            error = point->consumer->lastError();
            complete = false;
        } else {
            complete &= point->consumer->status().finished && point->consumer->status().inputComplete &&
                        point->consumer->status().committedNextFrame > 0;
        }
    }
    const bool saved = persist(complete ? "stopped" : "incomplete", error);
    releaseArchives();
    if (!saved)
        return false;
    return error.isEmpty() || fail(error);
}

void RecordingSession::releaseArchives()
{
    const auto statuses = pointStatus().value("points").toArray();
    qsizetype statusIndex = 0;
    for (qsizetype i = 0; i < qsizetype(m_points.size()); ++i) {
        if (m_points[i]->consumer)
            m_points[i]->finalStatus = statuses.at(statusIndex++).toObject();
        m_points[i]->consumer.reset();
        m_points[i]->archive.reset();
        m_points[i]->capture.reset();
    }
}

QJsonObject RecordingSession::pointStatus() const
{
    QJsonArray points;
    for (const auto &point : m_points) {
        if (!point->consumer) {
            if (!point->finalStatus.isEmpty())
                points.append(point->finalStatus);
            continue;
        }
        const auto status = point->consumer->status();
        const auto levels = status.committedLevels.levels;
        const auto level = [](double value, bool valid) -> QJsonValue {
            if (!valid)
                return QJsonValue::Null;
            if (std::isfinite(value))
                return value;
            return std::isinf(value) && value < 0 ? QJsonValue("-inf") : QJsonValue(QJsonValue::Null);
        };
        QJsonObject observation{{"id", point->id}, {"device", point->device},
            {"sourceId", m_manifest.value("request").toObject().value("points").toArray()
                .at(points.size()).toObject().value("sourceId")},
            {"sampleRate", int(point->archive->format().sampleRate)},
            {"timeResponse", "exponential"},
            {"pascalsPerFullScale", point->archive->format().pascalsPerFullScale},
            {"committedFrames", QString::number(status.committedNextFrame)},
            {"droppedFrames", QString::number(status.input.droppedFrames)},
            {"invalidSamples", QString::number(levels.energy.invalidSampleCount)},
            {"clippedSamples", QString::number(levels.energy.clippedSampleCount)},
            {"levelsValid", levels.valid}, {"leqZDb", level(levels.energy.leqDb, levels.energy.valid)},
            {"sampledPeakZDb", level(levels.energy.peakDb, levels.energy.valid)},
            {"fastZDb", level(levels.fastDb, levels.valid)}, {"slowZDb", level(levels.slowDb, levels.valid)},
            {"fastMaximumZDb", level(levels.fastMaximumDb, levels.valid)},
            {"slowMaximumZDb", level(levels.slowMaximumDb, levels.valid)},
            {"finished", status.finished}, {"inputComplete", status.inputComplete}};
        if (!status.eventAudio.isEmpty())
            observation["eventAudio"] = status.eventAudio;
        if (!point->inputGainMonitoring.isEmpty())
            observation["inputGainMonitoring"] = point->inputGainMonitoring;
        const auto archivedLevels = point->archive->levelMetrics(status.finished);
        for (auto it = archivedLevels.begin(); it != archivedLevels.end(); ++it)
            observation[it.key()] = it.value();
        observation["timeline"] = point->archive->liveTimeline();
        const auto request = m_manifest.value("request").toObject();
        const bool timeZoneCaptured = request.contains("measurementTimeZone");
        const auto timeZone = QTimeZone(request.value("measurementTimeZone")
            .toString(QString::fromUtf8(QTimeZone::systemTimeZoneId())).toUtf8());
        QJsonObject profiles;
        QString profileError;
        if (point->archive->profileLevels(timeZone, profiles, profileError, timeZoneCaptured))
            observation["profileLevels"] = profiles;
        else
            observation["profileLevelsError"] = profileError;
        if (status.finished) {
            QJsonArray windows;
            QString error;
            if (point->archive->halfHourLeqA(timeZone, windows, error, timeZoneCaptured)) {
                observation["halfHourLeqA"] = windows;
                observation["measurementTimeZone"] = timeZoneCaptured ?
                    QJsonValue(QString::fromUtf8(timeZone.id())) : QJsonValue(QJsonValue::Null);
            } else {
                observation["halfHourLeqAError"] = error;
            }
        }
        if (status.fieldCheck) {
            const auto &check = status.fieldCheck->result;
            const bool clipped = check.energy.clippedSampleCount != 0;
            // A clipped level stays visible as a lower bound so the operator can see the overload.
            observation["fieldCheck"] = QJsonObject{
                {"referenceDb", check.configuration.referenceDb},
                {"durationSeconds", check.energy.durationSeconds},
                {"levelsAvailable", check.levelsAvailable}, {"stabilityAvailable", check.stabilityAvailable},
                {"clippedSamples", QString::number(check.energy.clippedSampleCount)},
                {"leqDb", level(check.energy.leqDb, check.levelsAvailable || (clipped && check.energy.valid))},
                {"deviationDb", level(check.deviationDb, check.levelsAvailable)},
                {"stabilityRangeDb", level(check.stabilityRangeDb, check.stabilityAvailable)}};
        }
        points.append(observation);
    }
    return {{"points", points}};
}

bool RecordingSession::active() const { return m_active; }
bool RecordingSession::guidedCheck() const
{
    const auto request = m_manifest.value("request").toObject();
    return request.contains("fieldCheck") || request.contains("locationCheck");
}
QString RecordingSession::lastError() const { return m_error; }
QJsonObject RecordingSession::status() const
{
    auto result = m_manifest;
    const auto request = result.value("request").toObject();
    result["captureKind"] = request.contains("fieldCheck") ? "field-check" :
                            request.contains("locationCheck") ? "location-check" : "measurement";
    result.remove("request");
    result["directory"] = m_directory;
    result["points"] = pointStatus().value("points");
    if (!m_error.isEmpty())
        result["error"] = m_error;
    return result;
}
QSet<QString> RecordingSession::devices() const
{
    QSet<QString> devices;
    if (m_active)
        for (const auto &point : m_points)
            devices.insert(point->device);
    return devices;
}

bool RecordingSession::recover(const QString &root, QJsonArray &sessions, QString &error)
{
    const QDir directory(root);
    for (const auto &id : directory.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        if (!canonicalId(id))
            continue;
        const auto path = directory.filePath(id);
        QFile file(QDir(path).filePath("session.json"));
        const QFileInfo markerInfo(QDir(path).filePath("session-deleted.ofmd"));
        if (markerInfo.exists() || markerInfo.isSymLink()) {
            QFile marker(markerInfo.absoluteFilePath());
            if (markerInfo.isSymLink() || !markerInfo.isFile() ||
                QFileInfo::exists(file.fileName()) || !marker.open(QIODevice::ReadOnly) ||
                marker.size() != id.toUtf8().size() + 1 || marker.readAll() != id.toUtf8() + '\n') {
                error = QString("Invalid or conflicting recording deletion marker: %1").arg(id);
                return false;
            }
            continue;
        }
        // A directory tree without any file holds no evidence and must not block the worker.
        if (!file.exists() && !QDirIterator(path, QDir::Files | QDir::Hidden | QDir::System,
                                            QDirIterator::Subdirectories).hasNext())
            continue;
        QJsonParseError parseError;
        if (!file.open(QIODevice::ReadOnly) || file.size() > 1024 * 1024) {
            error = QString("Cannot read recording state for %1: %2").arg(id, file.errorString());
            return false;
        }
        const auto document = QJsonDocument::fromJson(file.readAll(), &parseError);
        auto manifest = document.object();
        const auto state = manifest.value("state").toString();
        if (parseError.error != QJsonParseError::NoError || manifest.value("schema") != QJsonValue(1) ||
            manifest.value("kind") != QJsonValue("unvalidated-recording") ||
            manifest.value("sessionId") != QJsonValue(id) ||
            !QStringList{"starting", "recording", "stopped", "incomplete", "failed", "interrupted"}.contains(state)) {
            error = QString("Damaged or unsupported recording state: %1").arg(id);
            return false;
        }
        const bool interrupted = state == "starting" || state == "recording";
        if (interrupted) {
            manifest["state"] = "interrupted";
            manifest["error"] = "Worker restarted without proven continuity; original archives are retained and not resumed.";
            manifest["updatedUtc"] = utcNow();
        }
        const auto request = manifest.value("request").toObject();
        if (request.value("eventAudio").toObject().value("enabled") == QJsonValue(true)) {
            auto points = manifest.value("points").toArray();
            for (const auto &specValue : request.value("points").toArray()) {
                const auto spec = specValue.toObject();
                const auto pointId = spec.value("id").toString();
                qsizetype index = 0;
                while (index < points.size() && points.at(index).toObject().value("id") != pointId)
                    ++index;
                auto point = index < points.size() ? points.at(index).toObject() : QJsonObject{{"id", pointId}};
                auto audio = point.value("eventAudio").toObject();
                const QFileInfo archiveDirectory(QDir(path).filePath(pointId));
                if (!canonicalId(pointId) || archiveDirectory.isSymLink()) {
                    audio["state"] = "inspection-error";
                    audio["error"] = "The event-audio point directory is invalid or symbolic.";
                } else if (archiveDirectory.exists()) {
                    const EventAudioIdentity identity{
                        QUuid(id), QUuid(pointId), QUuid(spec.value("sourceId").toString()),
                        quint32(spec.value("channel").toInt()), std::nullopt,
                        spec.value("pascalsPerFullScale").toDouble(),
                        EventAudioArchive::profileDigest(request.value("preparation").toObject().value("profile").toObject())};
                    QVector<EventAudioEvidence> clips;
                    QString audioError;
                    if (!EventAudioArchive::inspect(archiveDirectory.canonicalFilePath(), identity, clips, audioError,
                                                    EventAudioArchive::Verification::MetadataOnly)) {
                        audio["state"] = "inspection-error";
                        audio["error"] = audioError;
                    } else {
                        int writing = 0, missing = 0, brokenLinks = 0;
                        for (const auto &clip : clips) {
                            writing += clip.integrity == "writing";
                            missing += clip.integrity == "missing";
                            brokenLinks += !clip.linkProblem.isEmpty();
                        }
                        audio["knownClips"] = clips.size();
                        audio["interruptedClips"] = writing;
                        audio["missingClips"] = missing;
                        audio["brokenLinks"] = brokenLinks;
                        if (interrupted) {
                            audio["state"] = "interrupted";
                            audio["error"] = "Worker restarted; unfinished event audio was retained.";
                        }
                    }
                } else if (interrupted) {
                    audio["state"] = "interrupted";
                    audio["error"] = "The event-audio point archive was not created before interruption.";
                }
                point["eventAudio"] = audio;
                if (index < points.size())
                    points[index] = point;
                else
                    points.append(point);
            }
            manifest["points"] = points;
        }
        if (interrupted) {
            if (!writeManifest(path, manifest, error))
                return false;
        }
        manifest.remove("request");
        manifest["directory"] = path;
        sessions.append(manifest);
    }
    return true;
}

} // namespace soundlevel
