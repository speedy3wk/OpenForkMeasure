#include "recording.h"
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
#include <cmath>
#include <exception>
#include <limits>
#include <mutex>
#include <optional>

namespace worker
{
namespace
{

QString utcNow()
{
    return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
}

bool writeManifest(const QString& directory, const QJsonObject& manifest, QString& error)
{
    QSaveFile file(QDir(directory).filePath("measurement.json"));
    file.setDirectWriteFallback(false);
    const auto bytes = QJsonDocument(manifest).toJson(QJsonDocument::Indented);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        error = QString("Cannot commit recording state: %1").arg(file.errorString());
        return false;
    }
    return true;
}

bool canonicalId(const QString& id)
{
    return !QUuid(id).isNull() && QUuid(id).toString(QUuid::WithoutBraces) == id;
}

} // namespace

struct Recording::Point {
    QString id;
    QString device;
    int channel = 0;
    QJsonObject inputGainStart, inputGain;
    QJsonArray inputGainChanges;
    int omittedInputGainChanges = 0;
    InputDevice endpoint{nullptr};
    QPointer<audio::Stream> stream;
    std::shared_ptr<audio::SourceCapture> capture;
    std::unique_ptr<storage::TimeSeriesArchive> archive;
    std::unique_ptr<audio::SourceArchiveConsumer> consumer;
    std::mutex mutex;
    std::atomic<bool> changed{false};
    quint64 lastObservedFrames = 0;
    QJsonObject finalStatus;
};

Recording::Recording(const QString& root, QObject* parent) : QObject(parent), m_root(root)
{
    m_timer.setInterval(10);
    connect(&m_timer, &QTimer::timeout, this, &Recording::drain);
}

Recording::~Recording()
{
    if (m_active && !stop())
        qCritical().noquote() << "Recording shutdown could not be committed:" << m_error;
    detach();
}

bool Recording::fail(const QString& error)
{
    m_error = error;
    qWarning().noquote() << "Worker recording:" << error;
    return false;
}

bool Recording::persist(const QString& state, const QString& error)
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
        m_pendingState = state;
        m_pendingError = error;
        m_manifest["state"] = "persistence-error";
        m_manifest["error"] = m_error;
        return fail(m_error);
    }
    m_pendingState.clear();
    m_pendingError.clear();
    m_manifest = manifest;
    return true;
}

struct Recording::StartPlan {
    QString id;
    QJsonArray points;
    QTimeZone timeZone;
    QString archiveMeasurementId;
    std::optional<math::FieldCheckConfiguration> fieldCheck;
    std::shared_ptr<audio::EventAudioBudget> eventBudget;
    QJsonObject eventProfile;
    QHash<QString, QJsonObject> eventLocations;
    bool explicitTimeZone = false;
    bool locationCheck = false;
};

struct Recording::PointSetup {
    Point* point = nullptr;
    audio::Format format;
};

bool Recording::start(const QJsonObject& request, const WorkerInputOpener& opener,
                      const WorkerInputGainReader& inputGainReader)
{
    m_error.clear();
    if (m_active || !m_directory.isEmpty() || !opener)
        return fail(tr("A fresh measurement and a native input owner are required."));
    StartPlan plan;
    if (!validateRequest(request, plan) || !validateEventAudio(request, plan) || !validatePoints(request, plan))
        return false;
    if (!createArchiveDirectory(request, plan))
        return false;
    for (const auto& value : plan.points)
        if (!startPoint(value.toObject(), request, plan, opener, inputGainReader))
            break;
    m_inputGainReader = inputGainReader;
    return commitStart();
}

bool Recording::validateRequest(const QJsonObject& request, StartPlan& plan)
{
    plan.id = request.value("measurementId").toString();
    plan.points = request.value("points").toArray();
    const auto& points = plan.points;
    const auto timeZoneValue = request.value("measurementTimeZone");
    const auto timeZoneId = timeZoneValue.isString() ? timeZoneValue.toString()
                            : request.contains("measurementTimeZone")
                                ? QString()
                                : QString::fromUtf8(QTimeZone::systemTimeZoneId());
    plan.timeZone = QTimeZone(timeZoneId.toUtf8());
    plan.explicitTimeZone = request.contains("measurementTimeZone");
    plan.locationCheck = request.contains("locationCheck");
    if (!canonicalId(plan.id) || points.isEmpty() || points.size() > 8 ||
        request.value("confirmedUnvalidated") != QJsonValue(true) ||
        request.value("operatorName").toString().trimmed().isEmpty() || !plan.timeZone.isValid())
        return fail(
            tr("Confirm an unvalidated measurement with an operator, one to eight points and a valid time zone."));
    plan.archiveMeasurementId = plan.id;
    if (request.contains("locationCheck")) {
        const auto check = request.value("locationCheck").toObject();
        plan.archiveMeasurementId = check.value("captureId").toString();
        const auto duration = check.value("durationSeconds").toInt();
        if (request.contains("fieldCheck") || !canonicalId(plan.archiveMeasurementId) || points.size() != 1 ||
            duration < 15 || duration > 120 || check.value("durationSeconds") != QJsonValue(duration) ||
            (check.value("position") != "measurement" && check.value("position") != "target"))
            return fail(
                tr("A location comparison requires one point, an identified position and 15-120 whole seconds."));
    }
    if (request.contains("fieldCheck")) {
        const auto check = request.value("fieldCheck").toObject();
        const auto phase = check.value("phase").toString();
        plan.archiveMeasurementId = check.value("captureId").toString();
        plan.fieldCheck = math::FieldCheckConfiguration{
            phase == "post" ? math::FieldCheckConfiguration::Phase::Post : math::FieldCheckConfiguration::Phase::Pre,
            check.value("referenceDb").toDouble(-1), check.value("nominalFrequencyHz").toDouble(-1)};
        const auto duration = check.value("durationSeconds").toInt();
        if ((phase != "pre" && phase != "post") || !canonicalId(plan.archiveMeasurementId) || points.size() != 1 ||
            duration < 3 || duration > 300 || check.value("durationSeconds") != QJsonValue(duration))
            return fail(
                tr("An acoustic check needs one point, a measurement ID, pre/post phase and 3-300 whole seconds."));
    }
    return true;
}

bool Recording::validateEventAudio(const QJsonObject& request, StartPlan& plan)
{
    if (!request.contains("eventAudio"))
        return true;
    const auto options = request.value("eventAudio");
    const auto object = options.toObject();
    const auto budgetText = object.value("budgetBytes").toString();
    bool ok = false;
    const auto budget = budgetText.toULongLong(&ok);
    const auto preparation = request.value("preparation").toObject();
    plan.eventProfile = preparation.value("profile").toObject();
    if (!options.isObject() || object.value("enabled") != QJsonValue(true) || !object.value("budgetBytes").isString() ||
        !ok || budgetText != QString::number(budget) || budget < 48 ||
        budget > quint64(std::numeric_limits<qint64>::max()) || plan.fieldCheck || request.contains("locationCheck") ||
        !request.contains("measurementTimeZone") || preparation.value("id") != plan.id || plan.eventProfile.isEmpty())
        return fail(tr("Event audio requires an explicit budget and the frozen measurement profile and time zone."));
    for (const auto& preparedValue : preparation.value("points").toArray()) {
        const auto prepared = preparedValue.toObject();
        const auto measurementPointId = prepared.value("id").toString();
        const auto snapshot = prepared.value("snapshot").toObject();
        if (!canonicalId(measurementPointId) || plan.eventLocations.contains(measurementPointId))
            return fail(tr("The event-audio preparation has invalid or duplicate measurement points."));
        plan.eventLocations.insert(measurementPointId,
                                   snapshot.value("chain").toObject().value("audienceLocation").toObject());
    }
    plan.eventBudget = std::make_shared<audio::EventAudioBudget>(budget);
    return true;
}

bool Recording::validatePoints(const QJsonObject& request, const StartPlan& plan)
{
    QSet<QString> ids;
    for (const auto& value : plan.points) {
        const auto point = value.toObject();
        const auto measurementPointId = point.value("id").toString();
        const auto sourceId = point.value("sourceId").toString();
        const auto channels = point.value("channels").toInt();
        const auto channel = point.value("channel").toInt(-1);
        const auto rate = point.value("sampleRate").toInt();
        const auto scale = point.value("pascalsPerFullScale").toDouble();
        if (!worker::inputprotocol::validMeasurementSampleRate(point.value("sampleRate")))
            return fail(tr("Input sample rates must be between %1 and %2 Hz.")
                            .arg(worker::inputprotocol::MinimumMeasurementSampleRate)
                            .arg(worker::inputprotocol::MaximumMeasurementSampleRate));
        if (!canonicalId(measurementPointId) || !canonicalId(sourceId) || ids.contains(measurementPointId) ||
            point.value("sourceSnapshot").toObject().isEmpty() || point.value("device").toString().isEmpty() ||
            point.value("device").toString().size() > 2048 || channels < 1 ||
            channels > int(worker::inputprotocol::MaximumChannels) || channel < 0 || channel >= channels ||
            !std::isfinite(scale) || scale <= 0 || point.value("channels") != QJsonValue(channels) ||
            point.value("channel") != QJsonValue(channel))
            return fail(tr(
                "A point needs unique IDs, an exact source snapshot, device/channel/rate and a positive Pa/full-scale factor."));
        if (plan.fieldCheck && !plan.fieldCheck->isValid(rate))
            return fail(tr("The acoustic reference level or frequency is invalid for this input."));
        if (plan.eventBudget && !validateEventPoint(request, plan, point))
            return false;
        ids.insert(measurementPointId);
    }
    if (plan.eventBudget && plan.eventLocations.size() != plan.points.size())
        return fail(tr("Event-audio points must match the complete frozen preparation."));
    return true;
}

bool Recording::validateEventPoint(const QJsonObject& request, const StartPlan& plan, const QJsonObject& point)
{
    const auto measurementPointId = point.value("id").toString();
    const auto sourceId = point.value("sourceId").toString();
    const auto preparationPoints = request.value("preparation").toObject().value("points").toArray();
    bool matchingSnapshot = false;
    for (const auto& preparedValue : preparationPoints) {
        const auto prepared = preparedValue.toObject();
        if (prepared.value("id") == measurementPointId &&
            prepared.value("snapshot").toObject().value("sourceId") == sourceId &&
            prepared.value("snapshot").toObject().value("chain").toObject().value("sourceSnapshot") ==
                point.value("sourceSnapshot"))
            matchingSnapshot = true;
    }
    QVector<assessment::EventTriggerRule> rules;
    QStringList unavailable;
    QString triggerError;
    if (!plan.eventLocations.contains(measurementPointId) || !matchingSnapshot)
        return fail(tr("The event-audio point or source does not match its frozen preparation."));
    if (!assessment::eventTriggerRules(plan.eventProfile, plan.eventLocations.value(measurementPointId), rules,
                                       unavailable, triggerError))
        return fail(tr("Cannot prepare the frozen event-audio triggers: %1").arg(triggerError));
    if (rules.isEmpty())
        return fail(tr("The frozen profile has no supported event-audio triggers."));
    return true;
}

bool Recording::createArchiveDirectory(const QJsonObject& request, const StartPlan& plan)
{
    if (!QDir().mkpath(m_root))
        return fail(tr("Cannot create the recording root."));
    m_directory = QDir(m_root).filePath(plan.id);
    if (!QDir(m_root).mkdir(plan.id)) {
        m_directory.clear();
        return fail(
            tr("This measurement already has recording evidence; it cannot be overwritten or silently resumed."));
    }
    m_manifest = {{"schema", 1},
                  {"kind", "unvalidated-recording"},
                  {"measurementId", plan.id},
                  {"startedUtc", utcNow()},
                  {"request", request},
                  {"assessment", "unvalidated"},
                  {"postCheck", "missing"},
                  {"state", "starting"},
                  {"points", QJsonArray{}}};
    return persist("starting");
}

bool Recording::startPoint(const QJsonObject& spec, const QJsonObject& request, const StartPlan& plan,
                           const WorkerInputOpener& opener, const WorkerInputGainReader& inputGainReader)
{
    PointSetup setup;
    if (!openPointInput(spec, plan, opener, setup) || !attachPointCapture(spec, plan, setup))
        return false;
    auto* raw = setup.point;
    if (plan.fieldCheck)
        m_manifest["fieldCheck"] = request.value("fieldCheck");
    if (inputGainReader)
        raw->inputGainStart = raw->inputGain = inputGainReader(raw->device, raw->channel);
    return true;
}

bool Recording::openPointInput(const QJsonObject& spec, const StartPlan& plan, const WorkerInputOpener& opener,
                               PointSetup& setup)
{
    auto point = std::make_unique<Point>();
    point->id = spec.value("id").toString();
    point->device = spec.value("device").toString();
    point->channel = spec.value("channel").toInt();
    auto* raw = point.get();
    setup.point = raw;
    // The native registry's detach barrier precedes capture/endpoint destruction.
    point->endpoint.setPacketCallback([raw](const char* bytes, qint64 count, const audio::InputTiming& timing) {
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
        raw->stream->format().channelCount != format.channelCount)
        return fail(tr("Cannot open a measurement point's native input."));
    format = raw->stream->format();
    setup.format = format;
    if (!worker::inputprotocol::validMeasurementSampleRate(format.sampleRate))
        return fail(tr("The opened input sample rate must be between %1 and %2 Hz.")
                        .arg(worker::inputprotocol::MinimumMeasurementSampleRate)
                        .arg(worker::inputprotocol::MaximumMeasurementSampleRate));
    if (plan.fieldCheck && !plan.fieldCheck->isValid(format.sampleRate))
        return fail(tr("The acoustic reference frequency is invalid at the actual input sample rate."));
    connect(
        raw->stream, &audio::Stream::sampleRateChanged, this,
        [raw]() {
            raw->changed.store(true, std::memory_order_release);
            std::lock_guard<std::mutex> guard(raw->mutex);
            if (raw->capture)
                raw->capture->finish(audio::SourceCapture::State::SourceChanged);
        },
        Qt::DirectConnection);
    connect(raw->stream, &QObject::destroyed, this, [raw]() { raw->changed.store(true, std::memory_order_release); });
    return true;
}

bool Recording::attachPointCapture(const QJsonObject& spec, const StartPlan& plan, const PointSetup& setup)
{
    auto* raw = setup.point;
    const auto& format = setup.format;
    raw->archive = std::make_unique<storage::TimeSeriesArchive>(
        QDir(m_directory).filePath(raw->id),
        storage::TimeSeriesFormat{QUuid(plan.archiveMeasurementId), QUuid(raw->id), format.sampleRate,
                                  spec.value("pascalsPerFullScale").toDouble()});
    if (!raw->archive->open())
        return fail(raw->archive->lastError());
    try {
        auto capture = std::make_shared<audio::SourceCapture>(
            QUuid(spec.value("sourceId").toString()), spec.value("sourceSnapshot").toObject(), format,
            spec.value("channel").toInt(), worker::inputprotocol::MaximumFrames, 32);
        const std::optional<audio::SourceEventAudioRequest> event =
            plan.eventBudget
                ? std::optional<audio::SourceEventAudioRequest>{{plan.eventProfile, plan.eventLocations.value(raw->id),
                                                                 plan.eventBudget}}
                : std::nullopt;
        raw->consumer = std::make_unique<audio::SourceArchiveConsumer>(capture, *raw->archive, 128, plan.fieldCheck,
                                                                       !plan.fieldCheck, plan.timeZone, event,
                                                                       plan.explicitTimeZone, plan.locationCheck);
        std::lock_guard<std::mutex> guard(raw->mutex);
        raw->capture = std::move(capture);
    } catch (const std::exception& error) {
        return fail(tr("Cannot prepare the point archive: %1").arg(QString::fromUtf8(error.what())));
    }
    return true;
}

bool Recording::commitStart()
{
    if (!m_error.isEmpty() || !persist("recording")) {
        auto error = m_error;
        detach();
        for (const auto& point : m_points)
            if (point->consumer && !point->consumer->drain())
                error += "\n" + point->id + ": " + point->consumer->lastError();
        const bool saved = persist("failed", error);
        releaseArchives();
        return fail(saved ? error : error + "\n" + m_error);
    }
    m_active = true;
    m_healthCheck.start();
    m_inputGainCheck.start();
    m_timer.start();
    return true;
}

void Recording::detach()
{
    for (const auto& point : m_points) {
        if (point->stream) {
            disconnect(point->stream, nullptr, this, nullptr);
            point->stream->close();
            point->stream = nullptr;
        }
        point->endpoint.close();
        std::lock_guard<std::mutex> guard(point->mutex);
        if (point->capture)
            point->capture->finish(point->changed.load(std::memory_order_acquire)
                                       ? audio::SourceCapture::State::SourceChanged
                                       : audio::SourceCapture::State::Stopped);
    }
}

void Recording::drain()
{
    bool failed = false;
    const bool flush = ++m_flushTicks >= 100;
    const bool checkInput = m_healthCheck.elapsed() >= 5000;
    if (checkInput)
        m_healthCheck.restart();
    if (flush)
        m_flushTicks = 0;
    if (m_inputGainCheck.elapsed() >= 1000) {
        m_inputGainCheck.restart();
        sampleInputGain();
    }
    for (const auto& point : m_points) {
        if (checkInput) {
            const auto observed = point->capture->statistics().nextFrame;
            if (observed == point->lastObservedFrames) {
                fail(tr("The input stopped delivering audio."));
                failed = true;
            }
            point->lastObservedFrames = observed;
        }
        if (point->changed.load(std::memory_order_acquire)) {
            fail(tr("The input was disconnected or changed its sample rate."));
            failed = true;
        }
        if (!point->consumer->drain(128) || (flush && !point->consumer->flush())) {
            fail(point->consumer->lastError());
            failed = true;
        }
        if (point->capture->state() != audio::SourceCapture::State::Running) {
            fail(tr("The input delivered invalid data or could not be read fast enough."));
            failed = true;
        }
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
        const auto seconds = m_manifest.contains("fieldCheck")
                                 ? m_manifest.value("fieldCheck").toObject().value("durationSeconds").toInt()
                                 : m_manifest.value("request")
                                       .toObject()
                                       .value("locationCheck")
                                       .toObject()
                                       .value("durationSeconds")
                                       .toInt();
        const auto& point = m_points.front();
        if (point->capture->statistics().nextFrame >= quint64(seconds) * point->archive->format().sampleRate)
            stop();
    }
}

bool Recording::stop()
{
    if (!m_active && hasUncommittedState() && !m_pendingState.isEmpty()) {
        const auto state = m_pendingState == "starting" ? QStringLiteral("failed") : m_pendingState;
        const auto error = m_pendingState == "starting" ? m_error : m_pendingError;
        if (!persist(state, error))
            return false;
        m_error = error;
        return true;
    }
    if (!m_active)
        return fail(tr("This measurement is not recording."));
    m_timer.stop();
    sampleInputGain();
    detach();
    m_active = false;
    bool complete = true;
    QString error;
    for (const auto& point : m_points) {
        if (!point->consumer->drain(65536)) {
            error = point->consumer->lastError();
            complete = false;
        } else {
            complete &= point->consumer->status().finished && point->consumer->status().inputComplete &&
                        point->consumer->status().committedNextFrame > 0;
        }
    }
    // Releasing first keeps the final status: persisting then reuses it instead of reading the whole archive again.
    releaseArchives();
    const bool saved = persist(complete ? "stopped" : "incomplete", error);
    if (!saved)
        return false;
    return error.isEmpty() || fail(error);
}

// The volume is only documented; a change never interrupts or invalidates the capture itself.
void Recording::sampleInputGain()
{
    if (!m_inputGainReader)
        return;
    for (const auto& point : m_points) {
        const auto gain = m_inputGainReader(point->device, point->channel);
        if (gain == point->inputGain)
            continue;
        if (point->inputGainChanges.size() < MaximumInputGainChanges)
            point->inputGainChanges.append(QJsonObject{{"utc", utcNow()}, {"from", point->inputGain}, {"to", gain}});
        else
            ++point->omittedInputGainChanges;
        point->inputGain = gain;
    }
}

void Recording::releaseArchives()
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

QJsonObject Recording::pointStatus() const
{
    QJsonArray points;
    for (const auto& point : m_points) {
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
        QJsonObject observation{{"id", point->id},
                                {"device", point->device},
                                {"sourceId", m_manifest.value("request")
                                                 .toObject()
                                                 .value("points")
                                                 .toArray()
                                                 .at(points.size())
                                                 .toObject()
                                                 .value("sourceId")},
                                {"sampleRate", int(point->archive->format().sampleRate)},
                                {"timeResponse", "exponential"},
                                {"pascalsPerFullScale", point->archive->format().pascalsPerFullScale},
                                {"committedFrames", QString::number(status.committedNextFrame)},
                                {"droppedFrames", QString::number(status.input.droppedFrames)},
                                {"invalidSamples", QString::number(levels.energy.invalidSampleCount)},
                                {"clippedSamples", QString::number(levels.energy.clippedSampleCount)},
                                {"levelsValid", levels.valid},
                                {"leqZDb", level(levels.energy.leqDb, levels.energy.valid)},
                                {"sampledPeakZDb", level(levels.energy.peakDb, levels.energy.valid)},
                                {"fastZDb", level(levels.fastDb, levels.valid)},
                                {"slowZDb", level(levels.slowDb, levels.valid)},
                                {"fastMaximumZDb", level(levels.fastMaximumDb, levels.valid)},
                                {"slowMaximumZDb", level(levels.slowMaximumDb, levels.valid)},
                                {"finished", status.finished},
                                {"inputComplete", status.inputComplete}};
        if (!status.eventAudio.isEmpty())
            observation["eventAudio"] = status.eventAudio;
        if (!status.locationBands.isEmpty()) {
            QJsonArray bands;
            for (const auto& band : status.locationBands)
                bands.append(band.toJson());
            observation["locationSpectrum"] = bands;
        }
        if (m_inputGainReader)
            observation["inputGain"] = QJsonObject{{"start", point->inputGainStart},
                                                   {"end", point->inputGain},
                                                   {"changes", point->inputGainChanges},
                                                   {"omittedChanges", point->omittedInputGainChanges}};
        const auto archivedLevels = point->archive->levelMetrics(status.finished);
        for (auto it = archivedLevels.begin(); it != archivedLevels.end(); ++it)
            observation[it.key()] = it.value();
        const auto request = m_manifest.value("request").toObject();
        const bool timeZoneCaptured = request.contains("measurementTimeZone");
        const auto timeZone = QTimeZone(
            request.value("measurementTimeZone").toString(QString::fromUtf8(QTimeZone::systemTimeZoneId())).toUtf8());
        observation["timeline"] = point->archive->liveTimeline(timeZone, timeZoneCaptured);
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
                observation["measurementTimeZone"] =
                    timeZoneCaptured ? QJsonValue(QString::fromUtf8(timeZone.id())) : QJsonValue(QJsonValue::Null);
            } else {
                observation["halfHourLeqAError"] = error;
            }
        }
        if (status.fieldCheck) {
            const auto& check = status.fieldCheck->result;
            const bool clipped = check.energy.clippedSampleCount != 0;
            // A clipped level stays visible as a lower bound so the operator can see the overload.
            observation["fieldCheck"] = QJsonObject{
                {"referenceDb", check.configuration.referenceDb},
                {"durationSeconds", check.energy.durationSeconds},
                {"levelsAvailable", check.levelsAvailable},
                {"stabilityAvailable", check.stabilityAvailable},
                {"clippedSamples", QString::number(check.energy.clippedSampleCount)},
                {"leqDb", level(check.energy.leqDb, check.levelsAvailable || (clipped && check.energy.valid))},
                {"deviationDb", level(check.deviationDb, check.levelsAvailable)},
                {"stabilityRangeDb", level(check.stabilityRangeDb, check.stabilityAvailable)}};
        }
        points.append(observation);
    }
    return {{"points", points}};
}

bool Recording::active() const
{
    return m_active;
}
bool Recording::hasUncommittedState() const
{
    return m_manifest.value("state") == QJsonValue("persistence-error");
}
bool Recording::guidedCheck() const
{
    const auto request = m_manifest.value("request").toObject();
    return request.contains("fieldCheck") || request.contains("locationCheck");
}
QString Recording::lastError() const
{
    return m_error;
}
QJsonObject Recording::status() const
{
    auto result = m_manifest;
    const auto request = result.value("request").toObject();
    result["captureKind"] = request.contains("fieldCheck")      ? "field-check"
                            : request.contains("locationCheck") ? "location-check"
                                                                : "measurement";
    result.remove("request");
    result["directory"] = m_directory;
    result["points"] = pointStatus().value("points");
    if (!m_error.isEmpty())
        result["error"] = m_error;
    return result;
}
QSet<QString> Recording::devices() const
{
    QSet<QString> devices;
    if (m_active)
        for (const auto& point : m_points)
            devices.insert(point->device);
    return devices;
}

bool Recording::recover(const QString& root, QJsonArray& measurements, QString& error)
{
    const QDir directory(root);
    for (const auto& id : directory.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        if (!canonicalId(id))
            continue;
        const auto path = directory.filePath(id);
        QFile file(QDir(path).filePath("measurement.json"));
        const QFileInfo markerInfo(QDir(path).filePath("measurement-deleted.ofmd"));
        if (markerInfo.exists() || markerInfo.isSymLink()) {
            QFile marker(markerInfo.absoluteFilePath());
            if (markerInfo.isSymLink() || !markerInfo.isFile() || QFileInfo::exists(file.fileName()) ||
                !marker.open(QIODevice::ReadOnly) || marker.size() != id.toUtf8().size() + 1 ||
                marker.readAll() != id.toUtf8() + '\n') {
                error = QString("Invalid or conflicting recording deletion marker: %1").arg(id);
                return false;
            }
            continue;
        }
        // A directory tree without any file holds no evidence and must not block the worker.
        if (!file.exists() &&
            !QDirIterator(path, QDir::Files | QDir::Hidden | QDir::System, QDirIterator::Subdirectories).hasNext())
            continue;
        QJsonParseError parseError;
        if (!file.open(QIODevice::ReadOnly) || file.size() > 1024 * 1024) {
            error = QString("Cannot read recording state for %1: %2").arg(id, file.errorString());
            return false;
        }
        const auto document = QJsonDocument::fromJson(file.readAll(), &parseError);
        file.close();
        auto manifest = document.object();
        const auto state = manifest.value("state").toString();
        if (parseError.error != QJsonParseError::NoError || manifest.value("schema") != QJsonValue(1) ||
            manifest.value("kind") != QJsonValue("unvalidated-recording") ||
            manifest.value("measurementId") != QJsonValue(id) ||
            !QStringList{"starting", "recording", "stopped", "incomplete", "failed", "interrupted"}.contains(state)) {
            error = QString("Damaged or unsupported recording state: %1").arg(id);
            return false;
        }
        const bool interrupted = state == "starting" || state == "recording";
        if (interrupted) {
            manifest["state"] = "interrupted";
            manifest["updatedUtc"] = utcNow();
        }
        const auto request = manifest.value("request").toObject();
        if (request.value("eventAudio").toObject().value("enabled") == QJsonValue(true)) {
            auto points = manifest.value("points").toArray();
            for (const auto& specValue : request.value("points").toArray()) {
                const auto spec = specValue.toObject();
                const auto measurementPointId = spec.value("id").toString();
                qsizetype index = 0;
                while (index < points.size() && points.at(index).toObject().value("id") != measurementPointId)
                    ++index;
                auto point =
                    index < points.size() ? points.at(index).toObject() : QJsonObject{{"id", measurementPointId}};
                auto audio = point.value("eventAudio").toObject();
                const QFileInfo archiveDirectory(QDir(path).filePath(measurementPointId));
                if (!canonicalId(measurementPointId) || archiveDirectory.isSymLink()) {
                    audio["state"] = "inspection-error";
                    audio["error"] = "The event-audio point directory is invalid or symbolic.";
                } else if (archiveDirectory.exists()) {
                    const storage::EventAudioIdentity identity{
                        QUuid(id),
                        QUuid(measurementPointId),
                        QUuid(spec.value("sourceId").toString()),
                        quint32(spec.value("channel").toInt()),
                        std::nullopt,
                        spec.value("pascalsPerFullScale").toDouble(),
                        storage::EventAudioArchive::profileDigest(
                            request.value("preparation").toObject().value("profile").toObject())};
                    QVector<storage::EventAudioEvidence> clips;
                    QString audioError;
                    if (!storage::EventAudioArchive::inspect(archiveDirectory.canonicalFilePath(), identity, clips,
                                                             audioError,
                                                             storage::EventAudioArchive::Verification::MetadataOnly)) {
                        audio["state"] = "inspection-error";
                        audio["error"] = audioError;
                    } else {
                        int writing = 0, missing = 0, brokenLinks = 0;
                        for (const auto& clip : clips) {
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
        measurements.append(manifest);
    }
    return true;
}

} // namespace worker
