#include "eventaudiorecorder.h"

#include "common/wavfile.h"
#include "math/energyaccumulator.h"
#include "storage/eventaudioarchive.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace audio
{
namespace
{

constexpr quint64 PreRollSeconds = storage::EventAudioArchive::PreRollSeconds;
constexpr quint64 PostRollSeconds = storage::EventAudioArchive::PostRollSeconds;
constexpr quint64 MaximumClipSeconds = storage::EventAudioArchive::MaximumClipSeconds;
constexpr quint64 BufferSeconds = PreRollSeconds + 1;
constexpr quint64 WaveHeaderBytes = 44;
constexpr quint8 InvalidSample = 1;
constexpr quint8 ClippedSample = 2;
constexpr quint8 UncertainClock = 4;

quint64 addSaturated(quint64 left, quint64 right)
{
    return right > std::numeric_limits<quint64>::max() - left ? std::numeric_limits<quint64>::max() : left + right;
}

QJsonValue levelValue(double value)
{
    return std::isinf(value) && value < 0 ? QJsonValue("-inf") : QJsonValue(value);
}

QString newId()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

quint8 sampleTag(float sample, quint32 quality)
{
    quint8 tag = 0;
    if (!std::isfinite(sample))
        tag |= InvalidSample;
    else if (std::abs(sample) >= 1.0f)
        tag |= ClippedSample;
    if (quality & math::EnergyInterval::ClockUncertain)
        tag |= UncertainClock;
    return tag;
}

QJsonArray referencesWithCoverage(QJsonArray references, quint64 first, quint64 end)
{
    for (qsizetype i = 0; i < references.size(); ++i) {
        auto reference = references.at(i).toObject();
        bool ok = false;
        const auto frame = reference.value("lastDecisionSample").toString().toULongLong(&ok);
        reference["decisionWithinAudio"] = ok && frame >= first && frame <= end;
        references[i] = reference;
    }
    return references;
}

} // namespace

struct EventAudioRecorder::RuleState {
    assessment::EventTriggerRule rule;
    bool active = false;
};

struct EventAudioRecorder::Trigger {
    std::size_t ruleIndex;
    double rawDb;
    quint64 frame;
    qint64 utcMs;
    quint64 resolutionFrames;
    std::optional<quint64> clockFirstFrame;
    bool clockUncertain;
};

struct EventAudioRecorder::Clip {
    QString id;
    QString previousId;
    QString nextId;
    quint64 firstFrame = 0;
    quint64 triggerFrame = 0;
    quint64 endFrame = 0;
    quint64 invalidSamples = 0;
    quint64 clippedSamples = 0;
    bool clockUncertain = false;
    bool metadataCreated = false;
    bool audioCreated = false;
    QString state = QStringLiteral("writing");
    QString reason;
    QByteArray dataDigest;
    QJsonArray references;
    WavFile writer;
};

EventAudioBudget::EventAudioBudget(quint64 audioBytes) : m_audioLimit(audioBytes) {}

bool EventAudioBudget::reserveAudio(quint64 bytes)
{
    if (bytes > m_audioLimit - m_audioUsed)
        return false;
    m_audioUsed += bytes;
    return true;
}

void EventAudioBudget::releaseAudio(quint64 bytes)
{
    Q_ASSERT(bytes <= m_audioUsed);
    m_audioUsed -= bytes;
}

bool EventAudioBudget::reserveBuffer(quint64 bytes)
{
    if (bytes > MaximumBufferBytes - m_bufferUsed)
        return false;
    m_bufferUsed += bytes;
    return true;
}

void EventAudioBudget::releaseBuffer(quint64 bytes)
{
    Q_ASSERT(bytes <= m_bufferUsed);
    m_bufferUsed -= bytes;
}

bool EventAudioBudget::reserveMetadata(quint64 bytes)
{
    if (bytes > MaximumMetadataBudgetBytes - m_metadataUsed)
        return false;
    m_metadataUsed += bytes;
    return true;
}

void EventAudioBudget::releaseMetadata(quint64 bytes)
{
    Q_ASSERT(bytes <= m_metadataUsed);
    m_metadataUsed -= bytes;
}

quint64 EventAudioBudget::availableAudio() const
{
    return m_audioLimit - m_audioUsed;
}
quint64 EventAudioBudget::audioLimit() const
{
    return m_audioLimit;
}
quint64 EventAudioBudget::audioUsed() const
{
    return m_audioUsed;
}
quint64 EventAudioBudget::metadataUsed() const
{
    return m_metadataUsed;
}

EventAudioRecorder::EventAudioRecorder(EventAudioConfiguration configuration, std::shared_ptr<EventAudioBudget> budget)
    : m_configuration(std::move(configuration)), m_budget(std::move(budget))
{
}

EventAudioRecorder::~EventAudioRecorder()
{
    if (m_clip)
        qWarning() << "Event audio recorder destroyed with an unfinished clip; partial evidence remains.";
    if (m_bufferBytes)
        m_budget->releaseBuffer(m_bufferBytes);
}

bool EventAudioRecorder::fail(const QString& message)
{
    m_error = message;
    if (m_clip) {
        m_clip->writer.cancelWrite();
        m_clip->state = QStringLiteral("failed");
        m_clip->reason = message;
        QString error;
        if (m_clip->metadataCreated && !writeMetadata(*m_clip, false, error))
            m_error += QStringLiteral("\nCannot persist the clip failure: ") + error;
        m_clip.reset();
    }
    m_state = QStringLiteral("failed");
    qWarning().noquote() << "Event audio:" << m_error;
    return false;
}

bool EventAudioRecorder::stopWithError(const QString& state, const QString& message)
{
    if (m_clip && !finishClip(QStringLiteral("partial"), message))
        return false;
    m_state = state;
    m_error = message;
    qWarning().noquote() << "Event audio:" << message;
    return false;
}

bool EventAudioRecorder::prepare()
{
    if (m_state != "unprepared" || !m_budget || m_configuration.format.measurementId.isNull() ||
        m_configuration.format.measurementPointId.isNull() || m_configuration.sourceId.isNull() ||
        !m_configuration.format.sampleRate ||
        m_configuration.format.sampleRate > quint32(std::numeric_limits<qint32>::max() / 4) ||
        !std::isfinite(m_configuration.format.pascalsPerFullScale) || m_configuration.format.pascalsPerFullScale <= 0 ||
        m_configuration.profile.isEmpty())
        return fail(QStringLiteral("Event audio requires a fresh, identified input, profile, rules and budget."));
    QVector<assessment::EventTriggerRule> rules;
    QString error;
    if (!assessment::eventTriggerRules(m_configuration.profile, m_configuration.location, rules, m_unavailableRules,
                                       error))
        return fail(error);
    if (rules.isEmpty())
        return fail(QStringLiteral("The profile has no supported event-audio trigger rules."));
    const QFileInfo directory(m_configuration.directory);
    if (!directory.isAbsolute() || directory.isSymLink() || !directory.isDir() ||
        directory.canonicalFilePath().isEmpty())
        return fail(QStringLiteral("Event audio requires the existing, unlinked point archive directory."));
    m_configuration.directory = directory.canonicalFilePath();
    const quint64 frames = quint64(m_configuration.format.sampleRate) * BufferSeconds;
    const quint64 bytes = frames * (sizeof(float) + sizeof(quint8));
    if (frames > std::numeric_limits<std::size_t>::max() || !m_budget->reserveBuffer(bytes))
        return fail(QStringLiteral("Event-audio pre-roll exceeds the shared 256 MiB memory limit."));
    m_bufferBytes = bytes;
    m_ring.resize(static_cast<std::size_t>(frames));
    m_tags.resize(static_cast<std::size_t>(frames));
    m_rules.reserve(rules.size());
    std::vector<math::RollingLeqSet::Request> windows;
    for (const auto& rule : rules) {
        m_rules.push_back({rule, false});
        const bool a = rule.trigger == assessment::EventTriggerMetric::SlidingLeqA;
        if ((a || rule.trigger == assessment::EventTriggerMetric::SlidingLeqC) && rule.windowMinutes > 0)
            windows.push_back({quint32(rule.windowMinutes) * 60, !a});
    }
    if (!windows.empty())
        m_rolling.emplace(m_configuration.format.sampleRate, windows);
    m_profileDigest = storage::EventAudioArchive::profileDigest(m_configuration.profile);
    m_state = QStringLiteral("armed");
    return true;
}

bool EventAudioRecorder::writeMetadata(const Clip& clip, bool create, QString& error)
{
    const auto& format = m_configuration.format;
    const auto audioName = QStringLiteral("event-%1.wav").arg(clip.id);
    const auto references = referencesWithCoverage(clip.references, clip.firstFrame, clip.endFrame);
    const QJsonObject object{
        {"schema", 1},
        {"kind", "raw-event-audio"},
        {"id", clip.id},
        {"state", clip.state},
        {"reason", clip.reason},
        {"measurementId", format.measurementId.toString(QUuid::WithoutBraces)},
        {"measurementPointId", format.measurementPointId.toString(QUuid::WithoutBraces)},
        {"sourceId", m_configuration.sourceId.toString(QUuid::WithoutBraces)},
        {"channel", int(m_configuration.channel)},
        {"sampleRate", int(format.sampleRate)},
        {"pascalsPerFullScale", format.pascalsPerFullScale},
        {"profileId", m_configuration.profile.value("id")},
        {"profileRevision", m_configuration.profile.value("revision")},
        {"profileSnapshotSha256", QString::fromLatin1(m_profileDigest.toHex())},
        {"audienceLocation", m_configuration.location},
        {"encoding", "mono-float32le-raw"},
        {"audioFile", audioName},
        {"audioCreated", clip.audioCreated},
        {"firstSample", QString::number(clip.firstFrame)},
        {"endSample", QString::number(clip.endFrame)},
        {"triggerSample", QString::number(clip.triggerFrame)},
        {"requestedPreRollFrames", QString::number(quint64(format.sampleRate) * PreRollSeconds)},
        {"actualPreRollFrames",
         QString::number(clip.triggerFrame >= clip.firstFrame ? clip.triggerFrame - clip.firstFrame : 0)},
        {"requestedPostRollFrames", QString::number(quint64(format.sampleRate) * PostRollSeconds)},
        {"maximumClipFrames", QString::number(quint64(format.sampleRate) * MaximumClipSeconds)},
        {"invalidSamples", QString::number(clip.invalidSamples)},
        {"clippedSamples", QString::number(clip.clippedSamples)},
        {"clockUncertain", clip.clockUncertain},
        {"previousClipId", clip.previousId},
        {"nextClipId", clip.nextId},
        {"samplesSha256", clip.dataDigest.isEmpty() ? QJsonValue(QJsonValue::Null)
                                                    : QJsonValue(QString::fromLatin1(clip.dataDigest.toHex()))},
        {"triggerReferences", references}};
    const auto bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);
    if (bytes.size() > storage::EventAudioArchive::MaximumMetadataBytes) {
        error = QStringLiteral("Event metadata exceeds its size limit.");
        return false;
    }
    const auto path = QDir(m_configuration.directory).filePath(QStringLiteral("event-%1.ofmea").arg(clip.id));
    if (create) {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly) || file.write(bytes) != bytes.size() ||
            !file.flush()) {
            error = file.errorString();
            return false;
        }
        return true;
    }
    QJsonObject previous;
    return readMetadata(clip.id, previous, error) && commitMetadata(clip.id, object, error);
}

bool EventAudioRecorder::readMetadata(const QString& id, QJsonObject& object, QString& error) const
{
    if (QUuid(id).isNull() || QUuid(id).toString(QUuid::WithoutBraces) != id) {
        error = QStringLiteral("The event metadata has an invalid clip identifier.");
        return false;
    }
    const auto path = QDir(m_configuration.directory).filePath(QStringLiteral("event-%1.ofmea").arg(id));
    const QFileInfo existing(path);
    if (existing.isSymLink() || !existing.isFile()) {
        error = QStringLiteral("The event metadata is missing or is not a regular file.");
        return false;
    }
    QFile current(path);
    if (!current.open(QIODevice::ReadOnly) || current.size() > storage::EventAudioArchive::MaximumMetadataBytes) {
        error = QStringLiteral("Cannot verify the existing event metadata.");
        return false;
    }
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(current.readAll(), &parseError);
    object = document.object();
    if (current.error() != QFileDevice::NoError || parseError.error != QJsonParseError::NoError ||
        !document.isObject() || object.value("kind") != "raw-event-audio" || object.value("id") != id ||
        object.value("measurementId") != m_configuration.format.measurementId.toString(QUuid::WithoutBraces) ||
        object.value("measurementPointId") !=
            m_configuration.format.measurementPointId.toString(QUuid::WithoutBraces)) {
        error = QStringLiteral("The existing event metadata does not match this clip.");
        return false;
    }
    return true;
}

bool EventAudioRecorder::commitMetadata(const QString& id, const QJsonObject& object, QString& error)
{
    const auto path = QDir(m_configuration.directory).filePath(QStringLiteral("event-%1.ofmea").arg(id));
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    const auto bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);
    if (bytes.size() > storage::EventAudioArchive::MaximumMetadataBytes) {
        error = QStringLiteral("Event metadata exceeds its size limit.");
        return false;
    }
    auto reservation = m_metadataReservations.find(id);
    if (reservation == m_metadataReservations.end()) {
        error = QStringLiteral("Event metadata has no storage reservation.");
        return false;
    }
    const auto size = quint64(bytes.size());
    const auto additional = size > reservation.value() ? size - reservation.value() : 0;
    if (additional && !m_budget->reserveMetadata(additional)) {
        error = QStringLiteral("The shared event-metadata budget is exhausted.");
        return false;
    }
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        error = file.errorString();
        if (additional)
            m_budget->releaseMetadata(additional);
        return false;
    }
    reservation.value() += additional;
    if (object.value("state") != "writing" && reservation.value() > size) {
        m_budget->releaseMetadata(reservation.value() - size);
        reservation.value() = size;
    }
    return true;
}

bool EventAudioRecorder::linkPreviousClip(const QString& nextId, QString& error)
{
    QJsonObject previous;
    if (!readMetadata(m_lastCompleteId, previous, error))
        return false;
    if (previous.value("state") != "complete" || !previous.value("nextClipId").toString().isEmpty() ||
        previous.value("endSample").toString() != QString::number(m_lastCompleteEnd)) {
        error = QStringLiteral("The previous event clip changed before it could be linked.");
        return false;
    }
    previous["nextClipId"] = nextId;
    return commitMetadata(m_lastCompleteId, previous, error);
}

bool EventAudioRecorder::addPreviousReferences(const QString& lastId, quint64 lastEnd, quint64 frame,
                                               const QVector<Trigger>& triggers, QString& error)
{
    QString id = lastId;
    QString nextId;
    quint64 expectedEnd = lastEnd;
    QSet<QString> visited;
    while (!id.isEmpty() && !visited.contains(id)) {
        visited.insert(id);
        QJsonObject metadata;
        if (!readMetadata(id, metadata, error))
            return false;
        bool firstOk = false, endOk = false;
        const auto first = metadata.value("firstSample").toString().toULongLong(&firstOk);
        const auto end = metadata.value("endSample").toString().toULongLong(&endOk);
        if (metadata.value("state") != "complete" || !firstOk || !endOk || first > end || end != expectedEnd ||
            (!nextId.isEmpty() && metadata.value("nextClipId") != nextId) ||
            !metadata.value("triggerReferences").isArray()) {
            error = QStringLiteral("The completed event chain changed before the decision was recorded.");
            return false;
        }
        if (first <= frame && frame <= end) {
            auto references = metadata.value("triggerReferences").toArray();
            addReferences(references, triggers);
            metadata["triggerReferences"] = referencesWithCoverage(references, first, end);
            return commitMetadata(id, metadata, error);
        }
        if (frame > end)
            break;
        expectedEnd = first;
        nextId = id;
        id = metadata.value("previousClipId").toString();
    }
    error = QStringLiteral("The event decision could not be located in the completed clip chain.");
    return false;
}

void EventAudioRecorder::addReferences(QJsonArray& references, const QVector<Trigger>& triggers)
{
    for (const auto& trigger : triggers) {
        const auto& rule = m_rules.at(trigger.ruleIndex).rule;
        qsizetype existing = -1;
        for (qsizetype i = 0; i < references.size(); ++i)
            if (references.at(i).toObject().value("ruleId") == rule.id) {
                existing = i;
                break;
            }
        QJsonObject reference = existing >= 0 ? references.at(existing).toObject()
                                              : QJsonObject{{"ruleId", rule.id},
                                                            {"metric", rule.metric},
                                                            {"limitDb", rule.limitDb},
                                                            {"comparison", rule.comparison},
                                                            {"correctionDb", rule.correctionDb},
                                                            {"firstDecisionSample", QString::number(trigger.frame)},
                                                            {"crossings", 0}};
        reference["lastDecisionSample"] = QString::number(trigger.frame);
        reference["decisionUtcMs"] =
            trigger.utcMs > 0 ? QJsonValue(QString::number(trigger.utcMs)) : QJsonValue(QJsonValue::Null);
        reference["resolutionFrames"] = QString::number(trigger.resolutionFrames);
        reference["rawDb"] = levelValue(trigger.rawDb);
        reference["correctedDb"] = levelValue(trigger.rawDb + rule.correctionDb);
        reference["clockUncertain"] = trigger.clockUncertain;
        reference["crossings"] = reference.value("crossings").toInt() + 1;
        if (trigger.clockFirstFrame)
            reference["clockFirstSample"] = QString::number(*trigger.clockFirstFrame);
        if (existing >= 0)
            references[existing] = reference;
        else
            references.append(reference);
    }
}

bool EventAudioRecorder::reserveClipBudget()
{
    if (!m_budget->reserveAudio(WaveHeaderBytes))
        return stopWithError(QStringLiteral("budget-exhausted"),
                             QStringLiteral("The event-audio budget is exhausted."));
    if (!m_budget->reserveMetadata(quint64(storage::EventAudioArchive::MaximumMetadataBytes))) {
        m_budget->releaseAudio(WaveHeaderBytes);
        return stopWithError(QStringLiteral("budget-exhausted"),
                             QStringLiteral("The shared event-metadata budget is exhausted."));
    }
    return true;
}

void EventAudioRecorder::releaseClipBudget()
{
    m_budget->releaseAudio(WaveHeaderBytes);
    m_budget->releaseMetadata(quint64(storage::EventAudioArchive::MaximumMetadataBytes));
}

bool EventAudioRecorder::startClip(quint64 firstFrame, quint64 triggerFrame, const QVector<Trigger>& triggers,
                                   const QString& clipId, const QString& previousId,
                                   const QJsonArray& previousReferences, bool budgetReserved)
{
    if (!budgetReserved && !reserveClipBudget())
        return false;
    m_clip = std::make_unique<Clip>();
    m_clip->id = clipId.isEmpty() ? newId() : clipId;
    m_metadataReservations.insert(m_clip->id, quint64(storage::EventAudioArchive::MaximumMetadataBytes));
    m_clip->previousId = previousId;
    m_clip->firstFrame = m_clip->endFrame = firstFrame;
    m_clip->triggerFrame = triggerFrame;
    m_clip->references = previousReferences;
    addReferences(m_clip->references, triggers);
    QString error;
    if (!writeMetadata(*m_clip, true, error))
        return fail(QStringLiteral("Cannot create event metadata: %1").arg(error));
    m_clip->metadataCreated = true;
    const auto path = QDir(m_configuration.directory).filePath(QStringLiteral("event-%1.wav").arg(m_clip->id));
    if (!m_clip->writer.beginExclusiveWrite(path, int(m_configuration.format.sampleRate)))
        return fail(m_clip->writer.lastError());
    m_clip->audioCreated = true;
    if (!writeMetadata(*m_clip, false, error))
        return fail(QStringLiteral("Cannot record event-audio ownership: %1").arg(error));
    m_state = QStringLiteral("recording");
    return true;
}

bool EventAudioRecorder::finishClip(const QString& state, const QString& reason, const QString& nextId)
{
    if (!m_clip)
        return true;
    if (!m_clip->writer.finishWrite())
        return fail(m_clip->writer.lastError());
    m_clip->dataDigest = m_clip->writer.dataSha256();
    if (m_clip->dataDigest.size() != 32)
        return fail(QStringLiteral("The completed event-audio digest is unavailable."));
    m_clip->state = state;
    m_clip->reason = reason;
    m_clip->nextId = nextId;
    QString error;
    if (!writeMetadata(*m_clip, false, error))
        return fail(QStringLiteral("Cannot commit event metadata: %1").arg(error));
    if (state == "complete" && nextId.isEmpty()) {
        m_lastCompleteId = m_clip->id;
        m_lastCompleteEnd = m_clip->endFrame;
    } else {
        m_lastCompleteId.clear();
    }
    ++m_completedClips;
    m_clip.reset();
    m_state = QStringLiteral("armed");
    return true;
}

bool EventAudioRecorder::appendAudio(const float* samples, const quint8* tags, quint64 count, quint32 quality)
{
    if (!m_clip || (count && !samples))
        return fail(QStringLiteral("Event audio requires an open clip and valid input samples."));
    const auto allowed = std::min(count, m_budget->availableAudio() / sizeof(float));
    if (allowed && (!m_budget->reserveAudio(allowed * sizeof(float)) ||
                    !m_clip->writer.appendSamples(samples, static_cast<std::size_t>(allowed))))
        return fail(m_clip->writer.lastError().isEmpty() ? QStringLiteral("Cannot reserve event-audio storage.")
                                                         : m_clip->writer.lastError());
    for (quint64 i = 0; i < allowed; ++i) {
        const auto tag = tags ? tags[i] : sampleTag(samples[i], quality);
        m_clip->invalidSamples += (tag & InvalidSample) != 0;
        m_clip->clippedSamples += (tag & ClippedSample) != 0;
        m_clip->clockUncertain |= (tag & UncertainClock) != 0;
    }
    m_clip->endFrame += allowed;
    if (allowed != count) {
        const auto message = QStringLiteral("The event-audio budget was exhausted; the clip is incomplete.");
        if (!finishClip(QStringLiteral("partial"), message))
            return false;
        return stopWithError(QStringLiteral("budget-exhausted"), message);
    }
    return true;
}

bool EventAudioRecorder::appendRing(quint64 firstFrame, quint64 endFrame)
{
    const auto oldest = m_nextFrame - m_ringCount;
    if (firstFrame < oldest || endFrame < firstFrame || endFrame > m_nextFrame)
        return fail(QStringLiteral("The requested event pre-roll is outside the retained input."));
    const auto size = quint64(m_ring.size());
    auto index = (m_ringWrite + size - m_ringCount + firstFrame - oldest) % size;
    auto remaining = endFrame - firstFrame;
    while (remaining) {
        const auto count = std::min(remaining, size - index);
        if (!appendAudio(m_ring.data() + index, m_tags.data() + index, count, 0))
            return false;
        remaining -= count;
        index = 0;
    }
    return true;
}

bool EventAudioRecorder::anyActive() const
{
    return std::any_of(m_rules.cbegin(), m_rules.cend(), [](const RuleState& rule) { return rule.active; });
}

bool EventAudioRecorder::advanceAudio(const float* samples, quint64 count, quint32 quality)
{
    quint64 offset = 0;
    const auto maximum = quint64(m_configuration.format.sampleRate) * MaximumClipSeconds;
    while (offset < count && m_clip) {
        const auto frame = m_nextFrame + offset;
        if (m_clip->endFrame != frame)
            return fail(QStringLiteral("Event audio is not contiguous with the input stream."));
        const auto clipLimit = addSaturated(m_clip->firstFrame, maximum);
        if (frame == clipLimit) {
            if (anyActive() || m_postUntil > frame) {
                const auto oldId = m_clip->id;
                const auto references = m_clip->references;
                const auto nextId = newId();
                if (!reserveClipBudget())
                    return false;
                if (!finishClip(QStringLiteral("complete"), QStringLiteral("duration-limit"), nextId)) {
                    releaseClipBudget();
                    return false;
                }
                if (!startClip(frame, frame, {}, nextId, oldId, references, true))
                    return false;
                continue;
            }
            if (!finishClip(QStringLiteral("complete"), QStringLiteral("post-roll-complete")))
                return false;
            break;
        }
        const auto end = anyActive() ? clipLimit : std::min(clipLimit, m_postUntil);
        if (frame >= end) {
            if (!finishClip(QStringLiteral("complete"), QStringLiteral("post-roll-complete")))
                return false;
            break;
        }
        const auto frames = std::min(count - offset, end - frame);
        if (!appendAudio(samples + offset, nullptr, frames, quality))
            return false;
        offset += frames;
        if (!anyActive() && m_clip && m_clip->endFrame == m_postUntil &&
            !finishClip(QStringLiteral("complete"), QStringLiteral("post-roll-complete")))
            return false;
    }
    return true;
}

void EventAudioRecorder::rememberSamples(const float* samples, quint64 count, quint32 quality)
{
    const auto size = quint64(m_ring.size());
    for (quint64 i = 0; i < count; ++i) {
        m_ring[m_ringWrite] = samples[i];
        m_tags[m_ringWrite] = sampleTag(samples[i], quality);
        if (++m_ringWrite == size)
            m_ringWrite = 0;
        m_ringCount = std::min(size, m_ringCount + 1);
    }
}

bool EventAudioRecorder::trigger(const QVector<Trigger>& triggers, quint64 frame)
{
    if (triggers.isEmpty())
        return true;
    if (frame > m_nextFrame)
        return fail(QStringLiteral("An event decision cannot precede its input samples."));
    const auto pre = quint64(m_configuration.format.sampleRate) * PreRollSeconds;
    const auto post = quint64(m_configuration.format.sampleRate) * PostRollSeconds;
    m_postUntil = std::max(m_postUntil, addSaturated(frame, post));
    if (m_clip) {
        if (frame < m_clip->firstFrame) {
            QString error;
            if (!addPreviousReferences(m_clip->previousId, m_clip->firstFrame, frame, triggers, error))
                return fail(QStringLiteral("Cannot record the delayed event decision: %1").arg(error));
        }
        addReferences(m_clip->references, triggers);
        return true;
    }
    const auto oldest = m_nextFrame - m_ringCount;
    if (oldest > frame)
        return stopWithError(QStringLiteral("incomplete"),
                             QStringLiteral("The event decision arrived after its audio left the pre-roll buffer."));
    const auto requestedStart = frame > pre ? frame - pre : 0;
    auto first = std::max(oldest, requestedStart);
    const auto end = std::min(m_nextFrame, m_postUntil);
    QString previousId, clipId;
    bool budgetReserved = false;
    if (!m_lastCompleteId.isEmpty() && first < m_lastCompleteEnd) {
        QString error;
        if (frame < m_lastCompleteEnd &&
            !addPreviousReferences(m_lastCompleteId, m_lastCompleteEnd, frame, triggers, error))
            return fail(QStringLiteral("Cannot record the delayed event decision: %1").arg(error));
        if (m_postUntil <= m_lastCompleteEnd)
            return true;
        previousId = m_lastCompleteId;
        clipId = newId();
        if (!reserveClipBudget())
            return false;
        budgetReserved = true;
        if (!linkPreviousClip(clipId, error)) {
            releaseClipBudget();
            return fail(QStringLiteral("Cannot link overlapping event context: %1").arg(error));
        }
        first = m_lastCompleteEnd;
        m_lastCompleteId.clear();
    }
    if (!startClip(first, frame, triggers, clipId, previousId, {}, budgetReserved) || !appendRing(first, end))
        return false;
    if (!anyActive() && m_nextFrame >= m_postUntil)
        return finishClip(QStringLiteral("complete"), QStringLiteral("post-roll-complete"));
    return true;
}

bool EventAudioRecorder::consume(const math::EnergyInterval& interval, const float* samples)
{
    if (m_state != "armed" && m_state != "recording")
        return false;
    if (!samples || !interval.sampleCount ||
        interval.sampleCount > std::numeric_limits<quint64>::max() - interval.firstSample)
        return fail(QStringLiteral("Invalid event-audio input interval."));
    if (interval.firstSample != m_nextFrame ||
        (interval.quality & (math::EnergyInterval::GapBefore | math::EnergyInterval::DeviceDiscontinuity)))
        return stopWithError(QStringLiteral("incomplete"),
                             QStringLiteral("Event audio stopped because input continuity was lost."));
    const bool clockUncertain = math::intervalHasUncertainClock(
        interval, m_previousInterval ? &*m_previousInterval : nullptr, m_configuration.format.sampleRate);
    const auto quality =
        interval.quality | (clockUncertain ? quint32{math::EnergyInterval::ClockUncertain} : quint32{0});
    if (!advanceAudio(samples, interval.sampleCount, quality))
        return false;
    rememberSamples(samples, interval.sampleCount, quality);
    m_nextFrame += interval.sampleCount;
    m_previousInterval = interval;
    if (interval.invalidSampleCount)
        return stopWithError(QStringLiteral("incomplete"),
                             QStringLiteral("Event audio stopped after invalid input samples."));

    if (m_rolling) {
        const auto bad = [&](const math::WeightedInterval& weighted) { return clockUncertain || !weighted.available; };
        m_rolling->add(interval.firstSample, interval.sampleCount, interval.a.sumSquaredFullScale,
                       interval.c.sumSquaredFullScale, bad(interval.a), bad(interval.c));
    }

    QVector<Trigger> triggers;
    const bool previouslyActive = anyActive();
    for (std::size_t i = 0; i < m_rules.size(); ++i) {
        auto& state = m_rules[i];
        const auto kind = state.rule.trigger;
        double value = std::numeric_limits<double>::quiet_NaN();
        if (kind == assessment::EventTriggerMetric::SlidingLeqA ||
            kind == assessment::EventTriggerMetric::SlidingLeqC) {
            // A full valid window of whole intervals; clipped intervals are not a reliable level.
            const auto* window = m_rolling ? m_rolling->find(quint32(state.rule.windowMinutes) * 60,
                                                             kind == assessment::EventTriggerMetric::SlidingLeqC)
                                           : nullptr;
            if (window && window->currentFull() && !interval.clippedSampleCount)
                value = math::EnergyAccumulator::levelFromMeanSquare(window->meanSquare(),
                                                                     m_configuration.format.pascalsPerFullScale);
        } else if (kind == assessment::EventTriggerMetric::SampledPeakC ||
                   kind == assessment::EventTriggerMetric::InterpolatedPeakC) {
            if (interval.c.available && !interval.clippedSampleCount &&
                (kind != assessment::EventTriggerMetric::InterpolatedPeakC || interval.c.interpolatedPeakAvailable)) {
                const auto peak = kind == assessment::EventTriggerMetric::SampledPeakC
                                      ? interval.c.peakFullScale
                                      : interval.c.interpolatedPeakFullScale;
                value = math::EnergyAccumulator::levelFromMeanSquare(peak * peak,
                                                                     m_configuration.format.pascalsPerFullScale);
            }
        } else {
            continue;
        }
        const auto over =
            assessment::exceedsLimit(value + state.rule.correctionDb, state.rule.limitDb, state.rule.comparison);
        if (!over)
            continue;
        if (*over && !state.active) {
            const auto durationMs = interval.sampleCount * 1000 / m_configuration.format.sampleRate;
            const auto utc = interval.utcStartMs > 0 &&
                                     durationMs <= quint64(std::numeric_limits<qint64>::max() - interval.utcStartMs)
                                 ? interval.utcStartMs + qint64(durationMs)
                                 : 0;
            triggers.append({i, value, m_nextFrame, utc, interval.sampleCount, std::nullopt, clockUncertain});
        }
        state.active = *over;
    }
    if (previouslyActive && !anyActive())
        m_postUntil = std::max(m_postUntil,
                               addSaturated(m_nextFrame, quint64(m_configuration.format.sampleRate) * PostRollSeconds));
    return trigger(triggers, m_nextFrame);
}

bool EventAudioRecorder::completedClockWindow(const storage::CompletedClockWindow& window)
{
    if (m_state != "armed" && m_state != "recording")
        return false;
    QVector<Trigger> triggers;
    for (std::size_t i = 0; i < m_rules.size(); ++i) {
        const auto& rule = m_rules[i].rule;
        const auto value = rule.trigger == assessment::EventTriggerMetric::ClockLeqA   ? window.leqADb
                           : rule.trigger == assessment::EventTriggerMetric::ClockLeqC ? window.leqCDb
                                                                                       : std::nullopt;
        if (!value)
            continue;
        const auto over = assessment::exceedsLimit(*value + rule.correctionDb, rule.limitDb, rule.comparison);
        if (over && *over)
            triggers.append({i, *value, window.endSample, window.startUtcMs + 1800000, 1, window.firstSample, false});
    }
    return trigger(triggers, window.endSample);
}

bool EventAudioRecorder::finish()
{
    if (m_state != "armed" && m_state != "recording")
        return false;
    if (m_clip) {
        const bool complete = !anyActive() && m_clip->endFrame >= m_postUntil;
        if (!finishClip(complete ? QStringLiteral("complete") : QStringLiteral("partial"),
                        complete ? QStringLiteral("post-roll-complete")
                                 : QStringLiteral("Recording stopped before event post-roll completed.")))
            return false;
    }
    m_state = QStringLiteral("stopped");
    return true;
}

bool EventAudioRecorder::interrupt(const QString& reason)
{
    if ((m_state != "armed" && m_state != "recording") || reason.isEmpty())
        return fail(QStringLiteral("An active event recorder and interruption reason are required."));
    if (m_clip && !finishClip(QStringLiteral("partial"), reason))
        return false;
    m_state = QStringLiteral("incomplete");
    m_error = reason;
    qWarning().noquote() << "Event audio:" << reason;
    return true;
}

QJsonObject EventAudioRecorder::status() const
{
    QJsonArray unavailable;
    for (const auto& rule : m_unavailableRules)
        unavailable.append(rule);
    return {{"state", m_state},
            {"error", m_error},
            {"completedClips", QString::number(m_completedClips)},
            {"budgetBytes", m_budget ? QString::number(m_budget->audioLimit()) : QString()},
            {"usedBytes", m_budget ? QString::number(m_budget->audioUsed()) : QString()},
            {"metadataBudgetBytes", QString::number(EventAudioBudget::MaximumMetadataBudgetBytes)},
            {"metadataUsedBytes", m_budget ? QString::number(m_budget->metadataUsed()) : QString()},
            {"unavailableRules", unavailable}};
}

QString EventAudioRecorder::lastError() const
{
    return m_error;
}

} // namespace audio
