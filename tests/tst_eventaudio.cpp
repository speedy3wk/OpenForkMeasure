#include <QtTest>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QTemporaryDir>

#include "common/wavfile.h"
#include "audio/capture/eventaudiorecorder.h"
#include "storage/eventaudioarchive.h"

#include <algorithm>
#include <vector>


namespace
{

constexpr quint32 Rate = 10;
constexpr qint64 Epoch = 1735689600000;

QJsonObject profile(const QJsonArray& rules)
{
    return {{"id", "custom"}, {"revision", 2}, {"source", "test thresholds"}, {"assessmentRules", rules}};
}

QJsonObject rule(const QString& id, const QString& metric, double limit, const QString& comparison = "less-or-equal")
{
    return {{"id", id}, {"metric", metric}, {"limitDb", limit}, {"comparison", comparison}};
}

audio::EventAudioConfiguration configuration(const QString& directory, const QJsonArray& rules)
{
    return {directory, {QUuid::createUuid(), QUuid::createUuid(), Rate, 2.0}, QUuid::createUuid(), 0, profile(rules),
            {}};
}

storage::EventAudioIdentity identity(const audio::EventAudioConfiguration& config)
{
    return {config.format.measurementId,
            config.format.measurementPointId,
            config.sourceId,
            config.channel,
            config.format.sampleRate,
            config.format.pascalsPerFullScale,
            storage::EventAudioArchive::profileDigest(config.profile)};
}

bool block(audio::EventAudioRecorder& recorder, quint64& frame, quint32 count, float sample)
{
    std::vector<float> samples(count, sample);
    math::EnergyInterval interval;
    interval.firstSample = frame;
    interval.sampleCount = count;
    interval.utcStartMs = Epoch + qint64(frame * 1000 / Rate);
    interval.clippedSampleCount = std::abs(sample) >= 1.0f ? count : 0;
    interval.c.available = true;
    interval.c.peakFullScale = std::abs(sample);
    interval.c.interpolatedPeakAvailable = true;
    interval.c.interpolatedPeakFullScale = std::abs(sample);
    frame += count;
    return recorder.consume(interval, samples.data());
}

bool second(audio::EventAudioRecorder& recorder, quint64& frame, float sample)
{
    return block(recorder, frame, Rate, sample);
}

QVector<QJsonObject> clips(const QString& directory)
{
    QVector<QJsonObject> result;
    const QDir root(directory);
    for (const auto& name : root.entryList({"event-*.ofmea"}, QDir::Files, QDir::Name)) {
        QFile file(root.filePath(name));
        if (file.open(QIODevice::ReadOnly))
            result.append(QJsonDocument::fromJson(file.readAll()).object());
    }
    std::sort(result.begin(), result.end(), [](const auto& left, const auto& right) {
        return left.value("firstSample").toString().toULongLong() < right.value("firstSample").toString().toULongLong();
    });
    return result;
}

QByteArray audioBytes(const QString& directory, const QJsonObject& clip)
{
    QFile file(QDir(directory).filePath(clip.value("audioFile").toString()));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

} // namespace

class EventAudioTest : public QObject
{
    Q_OBJECT

private slots:
    void overlappingRulesAndRetriggersShareOneRawClip()
    {
        QTemporaryDir directory;
        const auto config = configuration(directory.path(), {rule("sampled", "sampledPeakCDb", 90),
                                                             rule("interpolated", "lcpeakInterpolatedEstimateDb", 90)});
        auto budget = std::make_shared<audio::EventAudioBudget>(1024 * 1024);
        audio::EventAudioRecorder recorder(config, budget);
        QVERIFY2(recorder.prepare(), qPrintable(recorder.lastError()));
        quint64 frame = 0;
        for (int i = 0; i < 20; ++i)
            QVERIFY(second(recorder, frame, 0.1f));
        QVERIFY(second(recorder, frame, 0.5f));
        for (int i = 0; i < 6; ++i)
            QVERIFY(second(recorder, frame, 0.1f));
        QVERIFY(second(recorder, frame, 0.5f));
        for (int i = 0; i < 11; ++i)
            QVERIFY(second(recorder, frame, 0.1f));
        QVERIFY(recorder.finish());

        const auto saved = clips(directory.path());
        QCOMPARE(saved.size(), 1);
        const auto clip = saved.first();
        QCOMPARE(clip.value("state").toString(), "complete");
        QCOMPARE(clip.value("firstSample").toString(), "110");
        QCOMPARE(clip.value("triggerSample").toString(), "210");
        QCOMPARE(clip.value("endSample").toString(), "390");
        QCOMPARE(clip.value("actualPreRollFrames").toString(), "100");
        QCOMPARE(clip.value("encoding").toString(), "mono-float32le-raw");
        QCOMPARE(clip.value("pascalsPerFullScale").toDouble(), 2.0);
        QCOMPARE(clip.value("measurementId").toString(), config.format.measurementId.toString(QUuid::WithoutBraces));
        const auto references = clip.value("triggerReferences").toArray();
        QCOMPARE(references.size(), 2);
        for (const auto& value : references) {
            QCOMPARE(value.toObject().value("crossings").toInt(), 2);
            QVERIFY(value.toObject().value("decisionWithinAudio").toBool());
        }
        const auto bytes = audioBytes(directory.path(), clip);
        QCOMPARE(bytes.size(), qsizetype(44 + 280 * sizeof(float)));
        QCOMPARE(clip.value("samplesSha256").toString(),
                 QString::fromLatin1(QCryptographicHash::hash(bytes.mid(44), QCryptographicHash::Sha256).toHex()));
        WavFile reader;
        QVERIFY(reader.load(QDir(directory.path()).filePath(clip.value("audioFile").toString())));
        for (quint64 i = 110; i < 390; ++i)
            QCOMPARE(reader.nextSample(false), (i >= 200 && i < 210) || (i >= 270 && i < 280) ? 0.5f : 0.1f);
    }

    void frequentRetriggersRemainBoundedAcrossLinkedClips()
    {
        QTemporaryDir directory;
        const auto config = configuration(directory.path(), {rule("peak", "sampledPeakCDb", 90)});
        audio::EventAudioRecorder recorder(config, std::make_shared<audio::EventAudioBudget>(1024 * 1024));
        QVERIFY2(recorder.prepare(), qPrintable(recorder.lastError()));
        quint64 frame = 0;
        for (int index = 0; index < 2400; ++index)
            QVERIFY2(block(recorder, frame, 1, index % 2 == 0 ? 0.5f : 0.1f), qPrintable(recorder.lastError()));
        QVERIFY2(recorder.finish(), qPrintable(recorder.lastError()));

        const auto saved = clips(directory.path());
        QCOMPARE(saved.size(), 4);
        quint64 expectedFirst = 0;
        for (const auto& clip : saved) {
            const auto first = clip.value("firstSample").toString().toULongLong();
            const auto end = clip.value("endSample").toString().toULongLong();
            QCOMPARE(first, expectedFirst);
            QVERIFY(end > first);
            QCOMPARE(clip.value("triggerReferences").toArray().size(), 1);
            WavFile reader;
            QVERIFY(reader.load(QDir(directory.path()).filePath(clip.value("audioFile").toString())));
            for (auto sample = first; sample < end; ++sample)
                QCOMPARE(reader.nextSample(false), sample % 2 == 0 ? 0.5f : 0.1f);
            expectedFirst = end;
        }
        QCOMPARE(expectedFirst, frame);
        QCOMPARE(saved.last().value("triggerReferences").toArray().first().toObject().value("crossings").toInt(), 1200);
        QVector<storage::EventAudioEvidence> evidence;
        QString error;
        QVERIFY2(storage::EventAudioArchive::inspect(QFileInfo(directory.path()).canonicalFilePath(), identity(config),
                                                     evidence, error),
                 qPrintable(error));
        QCOMPARE(evidence.size(), saved.size());
        for (const auto& event : evidence) {
            QCOMPARE(event.integrity, "verified");
            QVERIFY(event.linkProblem.isEmpty());
        }
    }

    void sustainedEventCreatesLinkedContiguousClips()
    {
        QTemporaryDir directory;
        const auto config = configuration(directory.path(), {rule("peak", "sampledPeakCDb", 90)});
        auto budget = std::make_shared<audio::EventAudioBudget>(1024 * 1024);
        audio::EventAudioRecorder recorder(config, budget);
        QVERIFY(recorder.prepare());
        quint64 frame = 0;
        for (int i = 0; i < 130; ++i)
            QVERIFY(second(recorder, frame, 0.5f));
        QVERIFY(recorder.finish());
        const auto saved = clips(directory.path());
        QCOMPARE(saved.size(), 3);
        QCOMPARE(saved.at(0).value("firstSample").toString(), "0");
        QCOMPARE(saved.at(0).value("actualPreRollFrames").toString(), "10");
        QCOMPARE(saved.at(0).value("endSample").toString(), "600");
        QCOMPARE(saved.at(1).value("firstSample").toString(), "600");
        QCOMPARE(saved.at(1).value("endSample").toString(), "1200");
        QCOMPARE(saved.at(2).value("firstSample").toString(), "1200");
        QCOMPARE(saved.at(2).value("endSample").toString(), "1300");
        QCOMPARE(saved.at(0).value("nextClipId"), saved.at(1).value("id"));
        QCOMPARE(saved.at(1).value("previousClipId"), saved.at(0).value("id"));
        QCOMPARE(saved.at(1).value("nextClipId"), saved.at(2).value("id"));
        QCOMPARE(saved.at(2).value("previousClipId"), saved.at(1).value("id"));
        QCOMPARE(saved.at(2).value("state").toString(), "partial");
        for (const auto& clip : saved) {
            const auto bytes = audioBytes(directory.path(), clip);
            const auto frames =
                clip.value("endSample").toString().toULongLong() - clip.value("firstSample").toString().toULongLong();
            QCOMPARE(bytes.size(), qsizetype(44 + frames * sizeof(float)));
        }
        quint64 metadataBytes = 0;
        for (const auto& entry : QDir(directory.path()).entryInfoList({"event-*.ofmea"}, QDir::Files))
            metadataBytes += quint64(entry.size());
        QCOMPARE(budget->metadataUsed(), metadataBytes);
    }

    void laterOverlappingPreRollLinksWithoutDuplicatingSamples()
    {
        QTemporaryDir directory;
        const auto config = configuration(directory.path(), {rule("peak", "sampledPeakCDb", 90)});
        audio::EventAudioRecorder recorder(config, std::make_shared<audio::EventAudioBudget>(1024 * 1024));
        QVERIFY(recorder.prepare());
        quint64 frame = 0;
        for (int i = 0; i < 20; ++i)
            QVERIFY(second(recorder, frame, 0.1f));
        QVERIFY(second(recorder, frame, 0.5f));
        for (int i = 0; i < 15; ++i)
            QVERIFY(second(recorder, frame, 0.1f));
        QVERIFY(second(recorder, frame, 0.5f));
        for (int i = 0; i < 11; ++i)
            QVERIFY(second(recorder, frame, 0.1f));
        QVERIFY(recorder.finish());
        const auto saved = clips(directory.path());
        QCOMPARE(saved.size(), 2);
        QCOMPARE(saved.at(0).value("endSample"), saved.at(1).value("firstSample"));
        QCOMPARE(saved.at(0).value("nextClipId"), saved.at(1).value("id"));
        QCOMPARE(saved.at(1).value("previousClipId"), saved.at(0).value("id"));
        QCOMPARE(saved.at(1).value("triggerSample").toString(), "370");
        const auto firstEnd = saved.at(0).value("endSample").toString().toULongLong();
        const auto secondEnd = saved.at(1).value("endSample").toString().toULongLong();
        QVERIFY(firstEnd > 270 && firstEnd < 370);
        WavFile reader;
        QVERIFY(reader.load(QDir(directory.path()).filePath(saved.at(1).value("audioFile").toString())));
        for (auto i = firstEnd; i < secondEnd; ++i)
            QCOMPARE(reader.nextSample(false), i >= 360 && i < 370 ? 0.5f : 0.1f);
        QVector<storage::EventAudioEvidence> evidence;
        QString error;
        QVERIFY2(storage::EventAudioArchive::inspect(QFileInfo(directory.path()).canonicalFilePath(), identity(config),
                                                     evidence, error),
                 qPrintable(error));
        QCOMPARE(evidence.size(), 2);
        for (const auto& event : evidence) {
            QCOMPARE(event.integrity, "verified");
            QVERIFY(event.linkProblem.isEmpty());
            QCOMPARE(event.metadataDigest.size(), 32);
        }
    }

    void delayedClockDecisionInClosedClipKeepsOneCopyOfAudio()
    {
        QTemporaryDir directory;
        const auto config = configuration(
            directory.path(), {rule("peak", "sampledPeakCDb", 90), rule("clock", "clock30mA", 95, "less-than")});
        audio::EventAudioRecorder recorder(config, std::make_shared<audio::EventAudioBudget>(1024 * 1024));
        QVERIFY(recorder.prepare());
        quint64 frame = 0;
        for (int i = 0; i < 1788; ++i)
            QVERIFY(second(recorder, frame, 0.1f));
        QVERIFY(block(recorder, frame, 5, 0.1f));
        QVERIFY(second(recorder, frame, 0.5f));
        QVERIFY(second(recorder, frame, 0.1f));
        for (int i = 0; i < 9; ++i)
            QVERIFY(second(recorder, frame, 0.1f));
        QVERIFY(block(recorder, frame, 5, 0.1f));
        QCOMPARE(frame, quint64(18000));
        QVERIFY(block(recorder, frame, 5, 0.1f));
        QVERIFY(recorder.completedClockWindow({Epoch, 0, 18000, 95.0, std::nullopt}));
        for (int i = 0; i < 10; ++i)
            QVERIFY(second(recorder, frame, 0.1f));
        QVERIFY(recorder.finish());

        const auto saved = clips(directory.path());
        QCOMPARE(saved.size(), 2);
        QCOMPARE(saved.at(0).value("endSample").toString(), "18005");
        QCOMPARE(saved.at(1).value("firstSample"), saved.at(0).value("endSample"));
        QCOMPARE(saved.at(1).value("endSample").toString(), "18100");
        QCOMPARE(saved.at(0).value("nextClipId"), saved.at(1).value("id"));
        const auto previousReferences = saved.at(0).value("triggerReferences").toArray();
        QCOMPARE(previousReferences.size(), 2);
        QCOMPARE(previousReferences.last().toObject().value("ruleId").toString(), "clock");
        QVERIFY(previousReferences.last().toObject().value("decisionWithinAudio").toBool());
        QVERIFY(
            !saved.at(1).value("triggerReferences").toArray().first().toObject().value("decisionWithinAudio").toBool());
        QVector<storage::EventAudioEvidence> evidence;
        QString error;
        QVERIFY2(storage::EventAudioArchive::inspect(QFileInfo(directory.path()).canonicalFilePath(), identity(config),
                                                     evidence, error),
                 qPrintable(error));
        QCOMPARE(evidence.size(), 2);
        for (const auto& event : evidence)
            QVERIFY(event.linkProblem.isEmpty());
    }

    void delayedClockDecisionInEarlierLinkedClip_data()
    {
        QTest::addColumn<bool>("successorClosed");
        QTest::newRow("closed-successor") << true;
        QTest::newRow("active-successor") << false;
    }

    void delayedClockDecisionInEarlierLinkedClip()
    {
        QFETCH(bool, successorClosed);
        QTemporaryDir directory;
        const auto config = configuration(
            directory.path(), {rule("peak", "sampledPeakCDb", 90), rule("clock", "clock30mA", 95, "less-than")});
        audio::EventAudioRecorder recorder(config, std::make_shared<audio::EventAudioBudget>(1024 * 1024));
        QVERIFY(recorder.prepare());
        quint64 frame = 0;
        for (int i = 0; i < 1749; ++i)
            QVERIFY(second(recorder, frame, 0.1f));
        QVERIFY(block(recorder, frame, 5, 0.1f));
        QVERIFY(second(recorder, frame, 0.5f));
        for (int i = 0; i < 39; ++i)
            QVERIFY(second(recorder, frame, 0.5f));
        QVERIFY(block(recorder, frame, successorClosed ? 1 : 2, 0.5f));
        QVERIFY(second(recorder, frame, 0.1f));
        for (int i = 0; i < 9; ++i)
            QVERIFY(second(recorder, frame, 0.1f));
        QVERIFY(block(recorder, frame, successorClosed ? 4 : 3, 0.1f));
        QCOMPARE(frame, quint64(18000));
        QVERIFY(block(recorder, frame, 6, 0.1f));
        QVERIFY(recorder.completedClockWindow({Epoch, 0, 18000, 95.0, std::nullopt}));
        for (int i = 0; i < 10; ++i)
            QVERIFY(second(recorder, frame, 0.1f));
        QVERIFY(recorder.finish());

        const auto saved = clips(directory.path());
        QCOMPARE(saved.size(), successorClosed ? 3 : 2);
        QCOMPARE(saved.first().value("endSample").toString(), "18005");
        QCOMPARE(saved.last().value("endSample").toString(), "18100");
        const auto firstReferences = saved.first().value("triggerReferences").toArray();
        QCOMPARE(firstReferences.last().toObject().value("ruleId").toString(), "clock");
        QVERIFY(firstReferences.last().toObject().value("decisionWithinAudio").toBool());
        for (qsizetype i = 1; i < saved.size(); ++i) {
            QCOMPARE(saved.at(i - 1).value("endSample"), saved.at(i).value("firstSample"));
            QCOMPARE(saved.at(i - 1).value("nextClipId"), saved.at(i).value("id"));
            QCOMPARE(saved.at(i).value("previousClipId"), saved.at(i - 1).value("id"));
        }
        QVector<storage::EventAudioEvidence> evidence;
        QString error;
        QVERIFY2(storage::EventAudioArchive::inspect(QFileInfo(directory.path()).canonicalFilePath(), identity(config),
                                                     evidence, error),
                 qPrintable(error));
        QCOMPARE(evidence.size(), saved.size());
        for (const auto& event : evidence)
            QVERIFY(event.linkProblem.isEmpty());
    }

    void archiveRejectsTamperedOrUnownedAudioAndPreservesIt()
    {
        QTemporaryDir directory;
        const auto config = configuration(directory.path(), {rule("peak", "sampledPeakCDb", 90)});
        audio::EventAudioRecorder recorder(config, std::make_shared<audio::EventAudioBudget>(1024 * 1024));
        QVERIFY(recorder.prepare());
        quint64 frame = 0;
        QVERIFY(second(recorder, frame, 0.5f));
        QVector<storage::EventAudioEvidence> evidence;
        QString error;
        const auto root = QFileInfo(directory.path()).canonicalFilePath();
        QVERIFY2(storage::EventAudioArchive::inspect(root, identity(config), evidence, error), qPrintable(error));
        QCOMPARE(evidence.size(), 1);
        QCOMPARE(evidence.first().integrity, "writing");
        QVERIFY(recorder.finish());
        QVERIFY2(storage::EventAudioArchive::inspect(root, identity(config), evidence, error), qPrintable(error));
        QCOMPARE(evidence.first().integrity, "verified");
        const auto audioPath = evidence.first().audioPath;
        QFile audio(audioPath);
        QVERIFY(audio.open(QIODevice::ReadWrite));
        const auto original = audio.readAll();
        QVERIFY(audio.seek(44));
        QCOMPARE(audio.write("x", 1), qint64(1));
        audio.close();
        QVERIFY(!storage::EventAudioArchive::inspect(root, identity(config), evidence, error));
        QVERIFY(error.contains("SHA-256"));
        QVERIFY(QFileInfo::exists(audioPath));
        QVERIFY(audio.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(audio.write(original), qint64(original.size()));
        audio.close();
        const auto metadataPath = clips(root).first().value("id").toString();
        QFile metadata(QDir(root).filePath("event-" + metadataPath + ".ofmea"));
        QVERIFY(metadata.open(QIODevice::ReadOnly));
        const auto originalMetadata = metadata.readAll();
        metadata.close();
        auto modified = QJsonDocument::fromJson(originalMetadata).object();
        auto references = modified.value("triggerReferences").toArray();
        auto reference = references.first().toObject();
        reference["resolutionFrames"] = "0";
        references[0] = reference;
        modified["triggerReferences"] = references;
        QVERIFY(metadata.open(QIODevice::WriteOnly | QIODevice::Truncate));
        const auto damagedMetadata = QJsonDocument(modified).toJson(QJsonDocument::Compact);
        QCOMPARE(metadata.write(damagedMetadata), qint64(damagedMetadata.size()));
        metadata.close();
        QVERIFY(!storage::EventAudioArchive::inspect(root, identity(config), evidence, error,
                                                     storage::EventAudioArchive::Verification::MetadataOnly));
        QVERIFY(error.contains("metadata"));
        QVERIFY(metadata.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(metadata.write(originalMetadata), qint64(originalMetadata.size()));
        metadata.close();
        auto wrong = identity(config);
        wrong.measurementPointId = QUuid::createUuid();
        QVERIFY(!storage::EventAudioArchive::inspect(root, wrong, evidence, error));
        QVERIFY(error.contains("measurement"));
        const auto unknown =
            QDir(root).filePath("event-" + QUuid::createUuid().toString(QUuid::WithoutBraces) + ".wav");
        QFile orphan(unknown);
        QVERIFY(orphan.open(QIODevice::WriteOnly | QIODevice::NewOnly));
        orphan.close();
        QVERIFY(!storage::EventAudioArchive::inspect(root, identity(config), evidence, error));
        QVERIFY(error.contains("Unidentified"));
        QVERIFY(QFileInfo::exists(unknown));
    }

    void selectedClipVerificationDoesNotReadOtherAudio()
    {
        QTemporaryDir directory;
        const auto config = configuration(directory.path(), {rule("peak", "sampledPeakCDb", 90)});
        audio::EventAudioRecorder recorder(config, std::make_shared<audio::EventAudioBudget>(1024 * 1024));
        QVERIFY(recorder.prepare());
        quint64 frame = 0;
        QVERIFY(second(recorder, frame, 0.5f));
        for (int i = 0; i < 15; ++i)
            QVERIFY(second(recorder, frame, 0.1f));
        QVERIFY(second(recorder, frame, 0.5f));
        for (int i = 0; i < 11; ++i)
            QVERIFY(second(recorder, frame, 0.1f));
        QVERIFY(recorder.finish());
        const auto root = QFileInfo(directory.path()).canonicalFilePath();
        QVector<storage::EventAudioEvidence> evidence;
        QString error;
        QVERIFY2(storage::EventAudioArchive::inspect(root, identity(config), evidence, error,
                                                     storage::EventAudioArchive::Verification::MetadataOnly),
                 qPrintable(error));
        QCOMPARE(evidence.size(), 2);
        QFile other(evidence.at(1).audioPath);
        QVERIFY(other.open(QIODevice::ReadWrite));
        QVERIFY(other.seek(44));
        QCOMPARE(other.write("x", 1), qint64(1));
        other.close();
        QVERIFY2(storage::EventAudioArchive::verifyClip(evidence[0], error), qPrintable(error));
        QCOMPARE(evidence[0].integrity, "verified");
        QVERIFY(!storage::EventAudioArchive::verifyClip(evidence[1], error));
        QVERIFY(error.contains("SHA-256"));
        QFile metadata(evidence[0].metadataPath);
        QVERIFY(metadata.open(QIODevice::Append));
        QCOMPARE(metadata.write("\n"), qint64(1));
        metadata.close();
        QVERIFY(!storage::EventAudioArchive::verifyClip(evidence[0], error));
        QCOMPARE(evidence[0].integrity, "unverified");
        QVERIFY(error.contains("metadata"));
    }

    void changedClockIsMarkedInClipAndTriggerMetadata()
    {
        QTemporaryDir directory;
        const auto config = configuration(directory.path(), {rule("peak", "sampledPeakCDb", 90)});
        audio::EventAudioRecorder recorder(config, std::make_shared<audio::EventAudioBudget>(1024 * 1024));
        QVERIFY(recorder.prepare());
        quint64 frame = 0;
        for (int i = 0; i < 20; ++i)
            QVERIFY(second(recorder, frame, 0.1f));
        math::EnergyInterval interval;
        interval.firstSample = frame;
        interval.sampleCount = Rate;
        interval.utcStartMs = Epoch + qint64(frame * 1000 / Rate) + 5000;
        interval.c.available = true;
        interval.c.peakFullScale = 0.5;
        const std::vector<float> samples(Rate, 0.5f);
        QVERIFY(recorder.consume(interval, samples.data()));
        frame += Rate;
        for (int i = 0; i < 11; ++i)
            QVERIFY(second(recorder, frame, 0.1f));
        QVERIFY(recorder.finish());
        const auto saved = clips(directory.path());
        QCOMPARE(saved.size(), 1);
        QVERIFY(saved.first().value("clockUncertain").toBool());
        QVERIFY(saved.first().value("triggerReferences").toArray().first().toObject().value("clockUncertain").toBool());
    }

    void budgetExhaustionKeepsPartialEvidenceAndIsExplicit()
    {
        QTemporaryDir directory;
        const auto config = configuration(directory.path(), {rule("peak", "sampledPeakCDb", 90)});
        const quint64 limit = 44 + 80 * sizeof(float);
        auto budget = std::make_shared<audio::EventAudioBudget>(limit);
        audio::EventAudioRecorder recorder(config, budget);
        QVERIFY(recorder.prepare());
        quint64 frame = 0;
        for (int i = 0; i < 8; ++i)
            QVERIFY(second(recorder, frame, 0.5f));
        QVERIFY(!second(recorder, frame, 0.5f));
        QCOMPARE(recorder.status().value("state").toString(), "budget-exhausted");
        QVERIFY(!recorder.lastError().isEmpty());
        QCOMPARE(budget->audioUsed(), limit);
        const auto saved = clips(directory.path());
        QCOMPARE(saved.size(), 1);
        QCOMPARE(saved.first().value("state").toString(), "partial");
        QCOMPARE(saved.first().value("endSample").toString(), "80");
        QCOMPARE(audioBytes(directory.path(), saved.first()).size(), qsizetype(limit));
    }

    void metadataBudgetReservesFinalizationSpace()
    {
        QTemporaryDir directory;
        const auto config = configuration(directory.path(), {rule("peak", "sampledPeakCDb", 90)});
        auto budget = std::make_shared<audio::EventAudioBudget>(1024 * 1024);
        audio::EventAudioRecorder recorder(config, budget);
        QVERIFY(recorder.prepare());
        quint64 frame = 0;
        QVERIFY(second(recorder, frame, 0.5f));
        QCOMPARE(budget->metadataUsed(), quint64(storage::EventAudioArchive::MaximumMetadataBytes));
        QVERIFY(recorder.finish());
        const auto entries = QDir(directory.path()).entryInfoList({"event-*.ofmea"}, QDir::Files);
        QCOMPARE(entries.size(), 1);
        QCOMPARE(budget->metadataUsed(), quint64(entries.first().size()));
        QVERIFY(budget->metadataUsed() < quint64(storage::EventAudioArchive::MaximumMetadataBytes));
    }

    void metadataBudgetExhaustionDoesNotCreateAnUnownedClip()
    {
        QTemporaryDir directory;
        const auto config = configuration(directory.path(), {rule("peak", "sampledPeakCDb", 90)});
        auto budget = std::make_shared<audio::EventAudioBudget>(1024 * 1024);
        QVERIFY(budget->reserveMetadata(audio::EventAudioBudget::MaximumMetadataBudgetBytes -
                                        quint64(storage::EventAudioArchive::MaximumMetadataBytes) + 1));
        audio::EventAudioRecorder recorder(config, budget);
        QVERIFY(recorder.prepare());
        quint64 frame = 0;
        QVERIFY(!second(recorder, frame, 0.5f));
        QCOMPARE(recorder.status().value("state").toString(), "budget-exhausted");
        QVERIFY(recorder.lastError().contains("metadata"));
        QCOMPARE(budget->audioUsed(), quint64(0));
        QVERIFY(clips(directory.path()).isEmpty());
        QVERIFY(QDir(directory.path()).entryList({"event-*.wav"}, QDir::Files).isEmpty());
    }

    void exhaustedBudgetDoesNotLinkAMissingSuccessor_data()
    {
        QTest::addColumn<bool>("sustained");
        QTest::newRow("duration-limit") << true;
        QTest::newRow("overlapping-preroll") << false;
    }

    void exhaustedBudgetDoesNotLinkAMissingSuccessor()
    {
        QFETCH(bool, sustained);
        QTemporaryDir directory;
        const auto config = configuration(directory.path(), {rule("peak", "sampledPeakCDb", 90)});
        const auto frames = sustained ? quint64(600) : quint64(120);
        auto budget = std::make_shared<audio::EventAudioBudget>(44 + frames * sizeof(float));
        audio::EventAudioRecorder recorder(config, budget);
        QVERIFY(recorder.prepare());
        quint64 frame = 0;
        QVERIFY(second(recorder, frame, 0.5f));
        if (sustained) {
            for (int i = 1; i < 60; ++i)
                QVERIFY(second(recorder, frame, 0.5f));
            QVERIFY(!second(recorder, frame, 0.5f));
        } else {
            for (int i = 0; i < 13; ++i)
                QVERIFY(second(recorder, frame, 0.1f));
            QVERIFY(!second(recorder, frame, 0.5f));
        }
        QCOMPARE(recorder.status().value("state").toString(), "budget-exhausted");
        const auto saved = clips(directory.path());
        QCOMPARE(saved.size(), 1);
        QVERIFY(saved.first().value("nextClipId").toString().isEmpty());
        QCOMPARE(saved.first().value("state").toString(), sustained ? "partial" : "complete");
        QVector<storage::EventAudioEvidence> evidence;
        QString error;
        QVERIFY2(storage::EventAudioArchive::inspect(QFileInfo(directory.path()).canonicalFilePath(), identity(config),
                                                     evidence, error),
                 qPrintable(error));
        QCOMPARE(evidence.size(), 1);
        QVERIFY(evidence.first().linkProblem.isEmpty());
    }

    void clippingDoesNotClearAnActiveRuleAndGapStopsTheClip()
    {
        QTemporaryDir directory;
        const auto config = configuration(directory.path(), {rule("peak", "sampledPeakCDb", 90)});
        auto budget = std::make_shared<audio::EventAudioBudget>(1024 * 1024);
        audio::EventAudioRecorder recorder(config, budget);
        QVERIFY(recorder.prepare());
        quint64 frame = 0;
        QVERIFY(second(recorder, frame, 0.5f));
        QVERIFY(second(recorder, frame, 1.0f));
        QVERIFY(second(recorder, frame, 1.0f));
        math::EnergyInterval gap;
        gap.firstSample = frame + 5;
        gap.sampleCount = Rate;
        gap.quality = math::EnergyInterval::GapBefore;
        const std::vector<float> samples(Rate, 0.1f);
        QVERIFY(!recorder.consume(gap, samples.data()));
        QCOMPARE(recorder.status().value("state").toString(), "incomplete");
        const auto saved = clips(directory.path());
        QCOMPARE(saved.size(), 1);
        QCOMPARE(saved.first().value("state").toString(), "partial");
        QCOMPARE(saved.first().value("endSample").toString(), "30");
        QCOMPARE(saved.first().value("clippedSamples").toString(), "20");
        QVERIFY(saved.first().value("reason").toString().contains("continuity"));
    }

    void completedClockWindowIsAnInstantaneousTrigger()
    {
        QTemporaryDir directory;
        const auto config = configuration(directory.path(), {rule("clock", "clock30mA", 95, "less-than")});
        auto budget = std::make_shared<audio::EventAudioBudget>(1024 * 1024);
        audio::EventAudioRecorder recorder(config, budget);
        QVERIFY(recorder.prepare());
        quint64 frame = 0;
        for (int i = 0; i < 1800; ++i)
            QVERIFY(second(recorder, frame, 0.1f));
        const auto boundary = frame;
        // A committed clock result can arrive after the rest of the input block.
        QVERIFY(second(recorder, frame, 0.1f));
        QVERIFY(recorder.completedClockWindow({Epoch, 0, boundary, 95.0, std::nullopt}));
        for (int i = 0; i < 9; ++i)
            QVERIFY(second(recorder, frame, 0.1f));
        QVERIFY(recorder.finish());
        const auto saved = clips(directory.path());
        QCOMPARE(saved.size(), 1);
        QCOMPARE(saved.first().value("firstSample").toString(), "17900");
        QCOMPARE(saved.first().value("triggerSample").toString(), "18000");
        QCOMPARE(saved.first().value("endSample").toString(), "18100");
        QCOMPARE(saved.first().value("state").toString(), "complete");
        QCOMPARE(
            saved.first().value("triggerReferences").toArray().first().toObject().value("clockFirstSample").toString(),
            "0");
    }
};

QTEST_MAIN(EventAudioTest)
#include "tst_eventaudio.moc"
