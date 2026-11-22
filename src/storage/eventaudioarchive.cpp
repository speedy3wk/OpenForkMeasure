#include "eventaudioarchive.h"

#include "common/wavfile.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace soundlevel {
namespace {

bool canonicalId(const QString &id)
{
    const QUuid value(id);
    return !value.isNull() && value.toString(QUuid::WithoutBraces) == id;
}

bool unsignedField(const QJsonObject &object, const char *name, quint64 &value)
{
    const auto field = object.value(QLatin1String(name));
    if (!field.isString())
        return false;
    bool ok = false;
    const auto text = field.toString();
    value = text.toULongLong(&ok);
    return ok && text == QString::number(value);
}

bool sha256(const QJsonValue &value, QByteArray &digest)
{
    const auto text = value.toString().toLatin1();
    if (!value.isString() || text.size() != 64)
        return false;
    for (const auto character : text)
        if (!((character >= '0' && character <= '9') || (character >= 'a' && character <= 'f')))
            return false;
    digest = QByteArray::fromHex(text);
    return digest.size() == 32;
}

bool integerField(const QJsonValue &value, int minimum, int maximum, int &result)
{
    if (!value.isDouble())
        return false;
    result = value.toInt(minimum - 1);
    return result >= minimum && result <= maximum && value == QJsonValue(result);
}

bool levelField(const QJsonValue &value)
{
    return (value.isDouble() && std::isfinite(value.toDouble())) || value == QJsonValue("-inf");
}

bool validReferences(const QJsonArray &references, quint64 first, quint64 end, quint32 sampleRate)
{
    if (references.isEmpty())
        return false;
    QSet<QString> ruleIds;
    for (const auto &entry : references) {
        const auto reference = entry.toObject();
        const auto ruleId = reference.value("ruleId").toString();
        quint64 firstDecision = 0, lastDecision = 0, resolution = 0;
        int crossings = 0;
        const auto decisionUtc = reference.value("decisionUtcMs");
        bool timeOk = decisionUtc.isNull();
        if (decisionUtc.isString()) {
            bool ok = false;
            const auto time = decisionUtc.toString().toLongLong(&ok);
            timeOk = ok && time > 0 && decisionUtc.toString() == QString::number(time);
        }
        if (!entry.isObject() || ruleId.isEmpty() || ruleIds.contains(ruleId) ||
            reference.value("metric").toString().isEmpty() ||
            (reference.value("comparison") != "less-than" && reference.value("comparison") != "less-or-equal") ||
            !reference.value("limitDb").isDouble() || !std::isfinite(reference.value("limitDb").toDouble()) ||
            !reference.value("correctionDb").isDouble() || !std::isfinite(reference.value("correctionDb").toDouble()) ||
            !levelField(reference.value("rawDb")) || !levelField(reference.value("correctedDb")) ||
            !unsignedField(reference, "firstDecisionSample", firstDecision) ||
            !unsignedField(reference, "lastDecisionSample", lastDecision) || lastDecision < firstDecision ||
            !unsignedField(reference, "resolutionFrames", resolution) || !resolution || resolution > sampleRate ||
            !integerField(reference.value("crossings"), 1, std::numeric_limits<int>::max(), crossings) ||
            !reference.value("clockUncertain").isBool() || !reference.value("decisionWithinAudio").isBool() ||
            reference.value("decisionWithinAudio").toBool() != (lastDecision >= first && lastDecision <= end) ||
            !timeOk)
            return false;
        if (reference.contains("clockFirstSample")) {
            quint64 clockFirst = 0;
            if (!unsignedField(reference, "clockFirstSample", clockFirst) || clockFirst > lastDecision)
                return false;
        }
        ruleIds.insert(ruleId);
    }
    return true;
}

} // namespace

QByteArray EventAudioArchive::profileDigest(const QJsonObject &profile)
{
    return QCryptographicHash::hash(QJsonDocument(profile).toJson(QJsonDocument::Compact),
                                    QCryptographicHash::Sha256);
}

bool EventAudioArchive::inspect(const QString &directory, const EventAudioIdentity &identity,
                                QVector<EventAudioEvidence> &events, QString &error, Verification verification)
{
    events.clear();
    error.clear();
    const auto reject = [&](const QString &message) {
        events.clear();
        error = message;
        return false;
    };
    const QFileInfo root(directory);
    if (identity.measurementId.isNull() || identity.measurementPointId.isNull() || !root.isAbsolute() ||
        root.isSymLink() || !root.isDir() || root.canonicalFilePath() != root.absoluteFilePath())
        return reject(QStringLiteral("Event audio requires an identified, unlinked local archive directory."));
    const QDir point(root.absoluteFilePath());
    const auto files = point.entryInfoList({"event-*.ofmea", "event-*.wav"},
        QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDir::Name);
    QSet<QString> audioFiles;
    for (const auto &file : files) {
        if (file.isSymLink() || !file.isFile())
            return reject(QStringLiteral("An event-audio entry is symbolic or is not a regular file: %1")
                              .arg(file.fileName()));
        if (file.suffix() == "wav")
            audioFiles.insert(file.fileName());
    }

    QHash<QString, qsizetype> indices;
    for (const auto &entry : files) {
        if (entry.suffix() != "ofmea")
            continue;
        QFile file(entry.absoluteFilePath());
        if (!file.open(QIODevice::ReadOnly) || file.size() > MaximumMetadataBytes)
            return reject(QStringLiteral("Cannot read event metadata: %1").arg(entry.fileName()));
        const auto bytes = file.readAll();
        QJsonParseError parseError;
        const auto document = QJsonDocument::fromJson(bytes, &parseError);
        const auto metadata = document.object();
        const auto id = metadata.value("id").toString();
        const auto sourceId = metadata.value("sourceId").toString();
        const auto audioName = metadata.value("audioFile").toString();
        const auto state = metadata.value("state").toString();
        const auto previous = metadata.value("previousClipId").toString();
        const auto next = metadata.value("nextClipId").toString();
        int sampleRate = 0, channel = -1;
        quint64 first = 0, end = 0, trigger = 0, requestedPre = 0, actualPre = 0;
        quint64 requestedPost = 0, maximum = 0, invalid = 0, clipped = 0;
        QByteArray profileHash;
        if (file.error() != QFileDevice::NoError || parseError.error != QJsonParseError::NoError ||
            !document.isObject() || metadata.value("schema") != QJsonValue(1) ||
            metadata.value("kind") != "raw-event-audio" || !canonicalId(id) ||
            entry.fileName() != QStringLiteral("event-%1.ofmea").arg(id) ||
            metadata.value("measurementId") != identity.measurementId.toString(QUuid::WithoutBraces) ||
            metadata.value("measurementPointId") != identity.measurementPointId.toString(QUuid::WithoutBraces) ||
            !canonicalId(sourceId) || (identity.sourceId && QUuid(sourceId) != *identity.sourceId) ||
            !integerField(metadata.value("channel"), 0, std::numeric_limits<int>::max(), channel) ||
            (identity.channel && quint32(channel) != *identity.channel) ||
            !integerField(metadata.value("sampleRate"), 1, std::numeric_limits<qint32>::max() / 4, sampleRate) ||
            (identity.sampleRate && quint32(sampleRate) != *identity.sampleRate) ||
            !metadata.value("pascalsPerFullScale").isDouble() ||
            !std::isfinite(metadata.value("pascalsPerFullScale").toDouble()) ||
            metadata.value("pascalsPerFullScale").toDouble() <= 0 ||
            (identity.pascalsPerFullScale &&
             metadata.value("pascalsPerFullScale").toDouble() != *identity.pascalsPerFullScale) ||
            !sha256(metadata.value("profileSnapshotSha256"), profileHash) ||
            (!identity.profileDigest.isEmpty() && profileHash != identity.profileDigest) ||
            metadata.value("encoding") != "mono-float32le-raw" ||
            audioName != QStringLiteral("event-%1.wav").arg(id) ||
            !metadata.value("audioCreated").isBool() || !metadata.value("clockUncertain").isBool() ||
            !QStringList{"writing", "complete", "partial", "failed"}.contains(state) ||
            !metadata.value("previousClipId").isString() || !metadata.value("nextClipId").isString() ||
            (!previous.isEmpty() && (!canonicalId(previous) || previous == id)) ||
            (!next.isEmpty() && (!canonicalId(next) || next == id)) ||
            !metadata.value("triggerReferences").isArray() ||
            !unsignedField(metadata, "firstSample", first) || !unsignedField(metadata, "endSample", end) ||
            !unsignedField(metadata, "triggerSample", trigger) ||
            !unsignedField(metadata, "requestedPreRollFrames", requestedPre) ||
            !unsignedField(metadata, "actualPreRollFrames", actualPre) ||
            !unsignedField(metadata, "requestedPostRollFrames", requestedPost) ||
            !unsignedField(metadata, "maximumClipFrames", maximum) ||
            !unsignedField(metadata, "invalidSamples", invalid) ||
            !unsignedField(metadata, "clippedSamples", clipped) ||
            end < first || end - first > maximum ||
            requestedPre != quint64(sampleRate) * PreRollSeconds ||
            requestedPost != quint64(sampleRate) * PostRollSeconds ||
            maximum != quint64(sampleRate) * MaximumClipSeconds ||
            actualPre != (trigger >= first ? trigger - first : 0) || actualPre > requestedPre ||
            (state == "complete" && (trigger > end || end == first)) ||
            ((state == "complete" || state == "partial") &&
             (invalid > end - first || clipped > end - first - invalid)) ||
            !validReferences(metadata.value("triggerReferences").toArray(), first, end, quint32(sampleRate)))
            return reject(QStringLiteral("Event metadata is damaged or does not match the measurement: %1")
                              .arg(entry.fileName()));

        const bool owned = metadata.value("audioCreated").toBool();
        const bool exists = audioFiles.contains(audioName);
        if (!owned && exists)
            return reject(QStringLiteral("Event-audio ownership is unproven; the file was retained: %1").arg(audioName));
        if ((state == "complete" || state == "partial") && (!owned || !exists))
            return reject(QStringLiteral("A finalized event clip is missing its owned audio: %1").arg(audioName));
        EventAudioEvidence evidence;
        evidence.metadata = metadata;
        evidence.metadataPath = entry.absoluteFilePath();
        evidence.metadataDigest = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
        if (owned && exists) {
            evidence.audioPath = point.filePath(audioName);
            audioFiles.remove(audioName);
        }
        if (state == "complete" || state == "partial") {
            QByteArray digest;
            if (!sha256(metadata.value("samplesSha256"), digest))
                return reject(QStringLiteral("The event sample-data SHA-256 is invalid: %1").arg(audioName));
            if (verification == Verification::Full) {
                QString clipError;
                if (!verifyClip(evidence, clipError))
                    return reject(clipError);
            } else {
                evidence.integrity = QStringLiteral("unverified");
            }
        } else {
            evidence.integrity = exists ? state : QStringLiteral("missing");
        }
        indices.insert(id, events.size());
        events.append(evidence);
    }
    if (!audioFiles.isEmpty())
        return reject(QStringLiteral("Unidentified event audio was retained: %1").arg(*audioFiles.cbegin()));
    for (auto &event : events) {
        const auto id = event.metadata.value("id").toString();
        const auto previous = event.metadata.value("previousClipId").toString();
        const auto next = event.metadata.value("nextClipId").toString();
        if (!previous.isEmpty()) {
            if (!indices.contains(previous) ||
                events.at(indices.value(previous)).metadata.value("nextClipId") != id ||
                events.at(indices.value(previous)).metadata.value("endSample") != event.metadata.value("firstSample"))
                event.linkProblem = QStringLiteral("The previous event clip is missing or not contiguous.");
        }
        if (!next.isEmpty()) {
            if (!indices.contains(next) ||
                events.at(indices.value(next)).metadata.value("previousClipId") != id ||
                events.at(indices.value(next)).metadata.value("firstSample") != event.metadata.value("endSample"))
                event.linkProblem = QStringLiteral("The next event clip is missing or not contiguous.");
        }
    }
    return true;
}

bool EventAudioArchive::inspectInventory(const EventAudioInventory &inventory,
                                         QVector<EventAudioEvidence> &events, QString &error)
{
    if (!inspect(inventory.directory, inventory.identity, events, error, Verification::MetadataOnly))
        return false;
    if (inventory.frozen) {
        if (inventory.frozenDigests.size() != events.size()) {
            events.clear();
            error = QStringLiteral("The event-audio inventory changed after import.");
            return false;
        }
        for (const auto &event : events) {
            if (inventory.frozenDigests.value(event.metadata.value("id").toString()) != event.metadataDigest) {
                events.clear();
                error = QStringLiteral("Event metadata changed after import.");
                return false;
            }
        }
    }
    return true;
}

bool EventAudioArchive::verifyClip(EventAudioEvidence &event, QString &error)
{
    error.clear();
    if (event.integrity == "verified")
        event.integrity = QStringLiteral("unverified");
    const auto state = event.metadata.value("state").toString();
    quint64 first = 0, end = 0;
    int rate = 0;
    QByteArray digest;
    const auto metadataUnchanged = [&]() {
        const QFileInfo metadataInfo(event.metadataPath);
        const QFileInfo audioInfo(event.audioPath);
        if (metadataInfo.isSymLink() || !metadataInfo.isFile() ||
            audioInfo.isSymLink() || !audioInfo.isFile() ||
            metadataInfo.canonicalFilePath() != metadataInfo.absoluteFilePath() ||
            audioInfo.canonicalFilePath() != audioInfo.absoluteFilePath())
            return false;
        QFile metadata(event.metadataPath);
        if (!metadata.open(QIODevice::ReadOnly) || metadata.size() > MaximumMetadataBytes)
            return false;
        const auto bytes = metadata.readAll();
        QJsonParseError parseError;
        const auto document = QJsonDocument::fromJson(bytes, &parseError);
        return metadata.error() == QFileDevice::NoError &&
               parseError.error == QJsonParseError::NoError && document.isObject() &&
               document.object() == event.metadata &&
               QCryptographicHash::hash(bytes, QCryptographicHash::Sha256) == event.metadataDigest;
    };
    if ((state != "complete" && state != "partial") || event.metadataDigest.size() != 32 ||
        !integerField(event.metadata.value("sampleRate"), 1, std::numeric_limits<qint32>::max() / 4, rate) ||
        !unsignedField(event.metadata, "firstSample", first) ||
        !unsignedField(event.metadata, "endSample", end) || end < first ||
        !sha256(event.metadata.value("samplesSha256"), digest) || !metadataUnchanged()) {
        error = QStringLiteral("The finalized event metadata or audio changed before verification.");
        return false;
    }
    QString wavError;
    if (!WavFile::verifyFloat32Mono(event.audioPath, rate, end - first, digest, wavError)) {
        error = QStringLiteral("Cannot verify event audio %1: %2")
                    .arg(QFileInfo(event.audioPath).fileName(), wavError);
        return false;
    }
    if (!metadataUnchanged()) {
        error = QStringLiteral("The event metadata or audio changed during verification.");
        return false;
    }
    event.integrity = QStringLiteral("verified");
    return true;
}

bool EventAudioArchive::copyVerifiedClip(const EventAudioEvidence &event, const QString &directory,
                                        QJsonArray &files, QString &error)
{
    files = {};
    error.clear();
    const QFileInfo target(directory);
    const auto id = event.metadata.value("id").toString();
    const auto state = event.metadata.value("state").toString();
    quint64 first = 0, end = 0;
    int rate = 0;
    QByteArray sampleDigest;
    if (!target.isAbsolute() || target.isSymLink() || !target.isDir() ||
        target.canonicalFilePath() != target.absoluteFilePath() || !canonicalId(id) ||
        (state != "complete" && state != "partial") || event.metadataDigest.size() != 32 ||
        !integerField(event.metadata.value("sampleRate"), 1, std::numeric_limits<qint32>::max() / 4, rate) ||
        !unsignedField(event.metadata, "firstSample", first) ||
        !unsignedField(event.metadata, "endSample", end) || end < first ||
        end - first > quint64(rate) * MaximumClipSeconds ||
        !sha256(event.metadata.value("samplesSha256"), sampleDigest)) {
        error = QStringLiteral("A finalized event clip and an unlinked local destination are required.");
        return false;
    }
    const QFileInfo metadataInfo(event.metadataPath);
    const QFileInfo audioInfo(event.audioPath);
    const auto metadataName = QStringLiteral("event-%1.ofmea").arg(id);
    const auto audioName = QStringLiteral("event-%1.wav").arg(id);
    if (metadataInfo.isSymLink() || !metadataInfo.isFile() ||
        metadataInfo.canonicalFilePath() != metadataInfo.absoluteFilePath() ||
        metadataInfo.fileName() != metadataName || audioInfo.isSymLink() || !audioInfo.isFile() ||
        audioInfo.canonicalFilePath() != audioInfo.absoluteFilePath() || audioInfo.fileName() != audioName) {
        error = QStringLiteral("The event metadata or audio is unavailable or symbolic.");
        return false;
    }
    QFile metadata(event.metadataPath);
    if (!metadata.open(QIODevice::ReadOnly) || metadata.size() > MaximumMetadataBytes) {
        error = QStringLiteral("Cannot read event metadata: %1").arg(metadata.errorString());
        return false;
    }
    const auto metadataBytes = metadata.readAll();
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(metadataBytes, &parseError);
    if (metadata.error() != QFileDevice::NoError || parseError.error != QJsonParseError::NoError ||
        !document.isObject() || document.object() != event.metadata ||
        QCryptographicHash::hash(metadataBytes, QCryptographicHash::Sha256) != event.metadataDigest) {
        error = QStringLiteral("Event metadata changed before copying.");
        return false;
    }
    const auto outputAudioPath = QDir(directory).filePath(audioName);
    const auto outputMetadataPath = QDir(directory).filePath(metadataName);
    const quint64 expectedBytes = quint64(WavFile::Float32MonoHeaderBytes) + (end - first) * sizeof(float);
    QFile input(event.audioPath);
    if (!input.open(QIODevice::ReadOnly) || input.size() < 0 || quint64(input.size()) != expectedBytes) {
        error = QStringLiteral("Cannot read the complete event audio: %1").arg(input.errorString());
        return false;
    }
    QFile output(outputAudioPath);
    if (!output.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        error = QStringLiteral("Cannot create the event-audio copy: %1").arg(output.errorString());
        return false;
    }
    QCryptographicHash audioHash(QCryptographicHash::Sha256);
    std::array<char, 65536> buffer;
    quint64 copied = 0;
    while (copied < expectedBytes) {
        const auto amount = qint64(std::min<quint64>(buffer.size(), expectedBytes - copied));
        const auto read = input.read(buffer.data(), amount);
        if (read <= 0 || output.write(buffer.data(), read) != read) {
            error = QStringLiteral("Cannot copy complete event audio: %1 / %2")
                        .arg(input.errorString(), output.errorString());
            return false;
        }
        audioHash.addData(QByteArrayView(buffer.data(), read));
        copied += quint64(read);
    }
    if (input.read(buffer.data(), 1) != 0 || input.error() != QFileDevice::NoError || !output.flush()) {
        error = QStringLiteral("Cannot finish copying event audio: %1 / %2")
                    .arg(input.errorString(), output.errorString());
        return false;
    }
    output.close();
    QFile metadataCopy(outputMetadataPath);
    if (!metadataCopy.open(QIODevice::WriteOnly | QIODevice::NewOnly) ||
        metadataCopy.write(metadataBytes) != metadataBytes.size() || !metadataCopy.flush()) {
        error = QStringLiteral("Cannot copy event metadata: %1").arg(metadataCopy.errorString());
        return false;
    }
    metadataCopy.close();
    EventAudioEvidence copy = event;
    copy.audioPath = outputAudioPath;
    copy.metadataPath = outputMetadataPath;
    copy.integrity = QStringLiteral("unverified");
    if (!verifyClip(copy, error))
        return false;
    metadata.close();
    if (!metadata.open(QIODevice::ReadOnly) || metadata.size() > MaximumMetadataBytes ||
        QCryptographicHash::hash(metadata.readAll(), QCryptographicHash::Sha256) != event.metadataDigest ||
        metadata.error() != QFileDevice::NoError) {
        error = QStringLiteral("Event metadata changed while copying.");
        return false;
    }
    files.append(QJsonObject{{"path", metadataName}, {"bytes", QString::number(metadataBytes.size())},
                             {"sha256", QString::fromLatin1(event.metadataDigest.toHex())}});
    files.append(QJsonObject{{"path", audioName}, {"bytes", QString::number(expectedBytes)},
                             {"sha256", QString::fromLatin1(audioHash.result().toHex())}});
    return true;
}

QJsonArray EventAudioArchive::describe(const QVector<EventAudioEvidence> &events)
{
    QJsonArray result;
    for (const auto &event : events) {
        auto item = event.metadata;
        item["metadataSha256"] = QString::fromLatin1(event.metadataDigest.toHex());
        item["integrity"] = event.integrity;
        item["linkProblem"] = event.linkProblem;
        result.append(item);
    }
    return result;
}

} // namespace soundlevel
