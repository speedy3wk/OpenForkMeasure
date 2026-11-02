#include <QtTest>
#include <QTemporaryDir>
#include <QDir>

#include <cstring>
#include <memory>
#include <limits>
#include <stdexcept>
#include <thread>

#include "inputdevice.h"
#include "measurement/capture/sourcecapture.h"
#include "measurement/capture/blockenergywriter.h"
#include "measurement/capture/sourcearchiveconsumer.h"
#include "audio/plugins/wasapiinputtiming.h"
#ifdef Q_OS_MACOS
#include "audio/plugins/coreaudiotiming.h"
#endif

using namespace soundlevel;

namespace {

audio::Format inputFormat()
{
    audio::Format value;
    value.sampleRate = 48000;
    value.channelCount = 2;
    return value;
}

QJsonObject snapshot()
{
    return {{"gain", 12.0}, {"dataChanel", 1}, {"deviceId", "existing-device"}};
}

} // namespace

class SourceCaptureTest : public QObject
{
    Q_OBJECT

private slots:
    void fieldCheckUsesTheSameSelectedRawChannelAndSession()
    {
        QTemporaryDir directory;
        auto format = inputFormat();
        format.sampleRate = 8;
        auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), format, 1, 3, 8);
        TimeSeriesArchive archive(directory.path(), {QUuid::createUuid(), QUuid::createUuid(), 8, 2.0});
        QVERIFY(archive.open());
        const FieldCheckConfiguration settings{FieldCheckConfiguration::Phase::Post, 94.0, 1.0};
        SourceArchiveConsumer consumer(capture, archive, 2, settings);
        const float samples[] = {1, 0.25f, 1, -0.25f, 1, 0.25f};
        for (int i = 0; i < 6; ++i)
            capture->accept(reinterpret_cast<const char *>(samples), sizeof(samples));
        QVERIFY(consumer.drain(2));
        auto check = consumer.status().fieldCheck;
        QVERIFY(check);
        QVERIFY(!check->archiveComplete);
        QCOMPARE(check->result.energy.sampleCount, std::size_t(6));
        capture->finish(SourceCapture::State::Stopped);
        QVERIFY(consumer.drain());
        check = consumer.status().fieldCheck;
        QVERIFY(check->archiveComplete);
        QCOMPARE(check->source.sourceId, capture->sourceId());
        QCOMPARE(check->source.sourceSnapshot, snapshot());
        QCOMPARE(check->source.channel, quint32(1));
        QCOMPARE(check->format.sessionId, archive.format().sessionId);
        QCOMPARE(check->format.sessionPointId, archive.format().sessionPointId);
        QCOMPARE(check->format.pascalsPerFullScale, 2.0);
        QCOMPARE(check->result.energy.sampleCount, std::size_t(18));
        QCOMPARE(check->result.energy.clippedSampleCount, std::size_t(0));
        QCOMPARE(check->result.completeWindows, std::size_t(2));
        QCOMPARE(check->result.partialWindowSamples, std::size_t(2));
        QCOMPARE(check->result.stabilityRangeDb, 0.0);
        QCOMPARE(check->result.configuration.phase, FieldCheckConfiguration::Phase::Post);
        QCOMPARE(check->result.energy.sumSquaredFullScale,
                 consumer.status().committedLevels.levels.energy.sumSquaredFullScale);
    }

    void fieldCheckCannotHideATrailingQueueLoss()
    {
        QTemporaryDir directory;
        auto format = inputFormat();
        format.sampleRate = 8;
        auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), format, 1, 16, 2);
        TimeSeriesArchive archive(directory.path(), {QUuid::createUuid(), QUuid::createUuid(), 8, 2.0});
        QVERIFY(archive.open());
        SourceArchiveConsumer consumer(capture, archive, 2,
                                      FieldCheckConfiguration{FieldCheckConfiguration::Phase::Pre, 94.0, 1.0});
        std::vector<float> samples(32, 0.25f);
        for (int i = 0; i < 3; ++i)
            capture->accept(reinterpret_cast<const char *>(samples.data()), qint64(samples.size() * sizeof(float)));
        capture->finish(SourceCapture::State::Stopped);
        QVERIFY(consumer.drain());
        QVERIFY(consumer.status().finished);
        QVERIFY(consumer.status().fieldCheck->result.stabilityAvailable);
        QVERIFY(!consumer.status().fieldCheck->archiveComplete);
        QCOMPARE(consumer.status().trailingMissingFrames, quint64(16));
    }

    void fieldCheckInvalidConfigurationDoesNotClaimOrConsumeTheSource()
    {
        QTemporaryDir directory;
        auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), inputFormat(), 1, 1, 2);
        TimeSeriesArchive archive(directory.path(), {QUuid::createUuid(), QUuid::createUuid(), 48000, 2.0});
        QVERIFY(archive.open());
        FieldCheckConfiguration bad;
        bad.referenceDb = std::numeric_limits<double>::quiet_NaN();
        const float samples[] = {0, 0.25f};
        capture->accept(reinterpret_cast<const char *>(samples), sizeof(samples));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, SourceArchiveConsumer(capture, archive, 1, bad));
        QVERIFY(!archive.sourceStart());
        SourceArchiveConsumer consumer(capture, archive);
        capture->finish(SourceCapture::State::Stopped);
        QVERIFY(consumer.drain());
        QVERIFY(consumer.status().inputComplete);
        QVERIFY(!consumer.status().fieldCheck);
        QCOMPARE(consumer.status().committedLevels.levels.energy.sampleCount, std::size_t(1));
    }

    void fieldCheckNativePositionJumpInvalidatesAnOtherwiseStableObservation()
    {
        QTemporaryDir directory;
        auto format = inputFormat();
        format.sampleRate = 8;
        auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), format, 1, 8, 2);
        TimeSeriesArchive archive(directory.path(), {QUuid::createUuid(), QUuid::createUuid(), 8, 2.0});
        QVERIFY(archive.open());
        SourceArchiveConsumer consumer(capture, archive, 2,
                                      FieldCheckConfiguration{FieldCheckConfiguration::Phase::Pre, 94.0, 1.0});
        const std::vector<float> samples(16, 0.25f);
        SampleTiming timing;
        timing.flags = SampleTiming::DevicePositionValid;
        timing.devicePosition = 100;
        capture->accept(reinterpret_cast<const char *>(samples.data()), qint64(samples.size() * sizeof(float)), timing);
        timing.devicePosition += 9;
        capture->accept(reinterpret_cast<const char *>(samples.data()), qint64(samples.size() * sizeof(float)), timing);
        capture->finish(SourceCapture::State::Stopped);
        QVERIFY(consumer.drain());
        const auto result = consumer.status().fieldCheck->result;
        QCOMPARE(result.completeWindows, std::size_t(2));
        QVERIFY(!result.continuous);
        QVERIFY(!result.stabilityAvailable);
        QVERIFY(!result.levelsAvailable);
        QVERIFY(!consumer.status().fieldCheck->archiveComplete);
    }

    void wasapiTimingConvertsDocumented100nsUnitsWithoutInventingUtc()
    {
        const auto timing = audio::wasapiInputTiming(48000, 123456789, false, false);
        QCOMPARE(timing.devicePosition, quint64(48000));
        QCOMPARE(timing.monotonicStartNs, qint64(12345678900));
        QCOMPARE(timing.flags, quint32(audio::InputTiming::DevicePositionValid | audio::InputTiming::MonotonicTimeValid));
        QCOMPARE(timing.utcStartMs, qint64(0));
        const auto discontinuous = audio::wasapiInputTiming(48000, 123456789, true, false);
        QVERIFY(discontinuous.flags & audio::InputTiming::DeviceDiscontinuity);
        QCOMPARE(discontinuous.devicePosition, quint64(48000));
        const auto unreliable = audio::wasapiInputTiming(48000, 123456789, true, true);
        QCOMPARE(unreliable.flags, quint32(audio::InputTiming::DeviceDiscontinuity | audio::InputTiming::TimestampError));
        QCOMPARE(unreliable.devicePosition, quint64(0));
        QCOMPARE(unreliable.monotonicStartNs, qint64(0));
    }

    void wasapiMonotonicConversionChecksExactOverflowBoundary()
    {
        const auto maximum = std::uint64_t(std::numeric_limits<qint64>::max()) / 100;
        const auto valid = audio::wasapiInputTiming(1, maximum, false, false);
        QVERIFY(valid.flags & audio::InputTiming::MonotonicTimeValid);
        QCOMPARE(valid.monotonicStartNs, qint64(maximum * 100));
        for (const auto value : {maximum + 1, std::numeric_limits<std::uint64_t>::max()}) {
            const auto overflow = audio::wasapiInputTiming(1, value, false, false);
            QVERIFY(overflow.flags & audio::InputTiming::TimestampError);
            QVERIFY(!(overflow.flags & audio::InputTiming::MonotonicTimeValid));
            QVERIFY(overflow.flags & audio::InputTiming::DevicePositionValid);
            QCOMPARE(overflow.monotonicStartNs, qint64(0));
        }
    }

    void timedSilencePreservesDurationBetweenNonSilentPackets()
    {
        QTemporaryDir directory;
        auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), inputFormat(), 1, 2, 4);
        TimeSeriesArchive archive(directory.path(), {QUuid::createUuid(), QUuid::createUuid(), 48000, 2.0});
        QVERIFY(archive.open());
        SourceArchiveConsumer consumer(capture, archive);
        InputDevice input(nullptr);
        int analysisFrames = 0;
        input.setPacketCallback([&](const char *bytes, qint64 count, const audio::InputTiming &timing) {
            capture->accept(bytes, count, timing);
        });
        input.setCallback([&](const char *, qint64 count) { analysisFrames += count / (2 * sizeof(float)); });
        QVERIFY(input.open(QIODevice::WriteOnly | QIODevice::Unbuffered));
        const float samples[] = {0, 0.25f, 0, -0.5f};
        const float silence[] = {0, 0, 0, 0};
        for (quint64 index = 0; index < 3; ++index) {
            const auto timing = audio::wasapiInputTiming(2 * index, 1000000 + index * 417, false, false);
            const auto *bytes = reinterpret_cast<const char *>(index == 1 ? silence : samples);
            QCOMPARE(input.writePacket(bytes, sizeof(samples), timing), qint64(sizeof(samples)));
        }
        capture->finish(SourceCapture::State::Stopped);
        QVERIFY(consumer.drain());
        QVERIFY(consumer.status().inputComplete);
        QCOMPARE(analysisFrames, 6);
        QCOMPARE(consumer.status().committedLevels.levels.energy.sampleCount, std::size_t(6));
        QCOMPARE(consumer.status().committedLevels.levels.energy.sumSquaredFullScale, 0.625);
        TimeSeriesChunk read;
        QString error;
        QVERIFY(TimeSeriesArchive::readChunk(directory.filePath("00000000000000000000.ofmts"), read, error));
        QCOMPARE(read.intervals.size(), 3);
        QCOMPARE(read.intervals[1].firstSample, quint64(2));
        QCOMPARE(read.intervals[1].sampleCount, quint64(2));
        QCOMPARE(read.intervals[1].sumSquaredFullScale, 0.0);
        QVERIFY(read.intervals[1].zTimeResponseAvailable);
        QVERIFY(read.intervals.last().zTimeResponseAvailable);
    }

    void packetTimingAndLegacyAnalysisShareTheSameUnchangedBytes()
    {
        QTemporaryDir directory;
        auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), inputFormat(), 1, 2, 4);
        TimeSeriesArchive archive(directory.path(), {QUuid::createUuid(), QUuid::createUuid(), 48000, 2.0});
        QVERIFY(archive.open());
        SourceArchiveConsumer consumer(capture, archive);
        InputDevice input(nullptr);
        QByteArray analysis;
        QStringList callOrder;
        int packetCalls = 0;
        input.setPacketCallback([&](const char *bytes, qint64 count, const audio::InputTiming &timing) {
            callOrder.append("capture");
            ++packetCalls;
            capture->accept(bytes, count, timing);
        });
        input.setCallback([&](const char *bytes, qint64 count) {
            callOrder.append("analysis");
            analysis.append(bytes, count);
        });
        QVERIFY(input.open(QIODevice::WriteOnly | QIODevice::Unbuffered));
        const float samples[] = {0, 0.25f, 0, -0.5f};
        audio::InputTiming timing;
        timing.flags = audio::InputTiming::DevicePositionValid | audio::InputTiming::MonotonicTimeValid;
        timing.devicePosition = 123456;
        timing.monotonicStartNs = 9000000;
        QCOMPARE(input.writePacket(reinterpret_cast<const char *>(samples), sizeof(samples), timing),
                 qint64(sizeof(samples)));
        timing.devicePosition += 2;
        timing.monotonicStartNs += 41667;
        QCOMPARE(input.writePacket(reinterpret_cast<const char *>(samples), sizeof(samples), timing),
                 qint64(sizeof(samples)));
        capture->finish(SourceCapture::State::Stopped);
        QVERIFY(consumer.drain());
        QVERIFY(consumer.status().inputComplete);
        QCOMPARE(packetCalls, 2);
        QCOMPARE(callOrder, QStringList({"capture", "analysis", "capture", "analysis"}));
        QCOMPARE(analysis, QByteArray(reinterpret_cast<const char *>(samples), sizeof(samples)).repeated(2));
        TimeSeriesChunk read;
        QString error;
        QVERIFY(TimeSeriesArchive::readChunk(directory.filePath("00000000000000000000.ofmts"), read, error));
        QCOMPARE(read.intervals.size(), 2);
        QCOMPARE(read.intervals.first().monotonicStartNs, qint64(9000000));
        QCOMPARE(read.intervals.last().monotonicStartNs, qint64(9041667));
        QCOMPARE(read.intervals.first().utcStartMs, qint64(0));
        QVERIFY(read.intervals.last().quality & EnergyInterval::ClockUncertain);
        QVERIFY(!(read.intervals.last().quality & EnergyInterval::DeviceDiscontinuity));
        QVERIFY(read.intervals.last().zTimeResponseAvailable);
        input.close();
        QCOMPARE(input.writePacket(reinterpret_cast<const char *>(samples), sizeof(samples), timing), qint64(-1));
        QCOMPARE(packetCalls, 2);
    }

    void nativePositionJumpInvalidatesContinuousResponseEvenWithoutQueueLoss()
    {
        QTemporaryDir directory;
        auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), inputFormat(), 1, 1, 4);
        TimeSeriesArchive archive(directory.path(), {QUuid::createUuid(), QUuid::createUuid(), 48000, 2.0});
        QVERIFY(archive.open());
        SourceArchiveConsumer consumer(capture, archive);
        const float samples[] = {0, 0.25f};
        audio::InputTiming timing;
        timing.flags = audio::InputTiming::DevicePositionValid | audio::InputTiming::MonotonicTimeValid;
        timing.monotonicStartNs = 1000000000;
        timing.devicePosition = 0;
        capture->accept(reinterpret_cast<const char *>(samples), sizeof(samples), timing);
        timing.devicePosition = 10;
        capture->accept(reinterpret_cast<const char *>(samples), sizeof(samples), timing);
        capture->finish(SourceCapture::State::Stopped);
        QVERIFY(consumer.drain());
        QVERIFY(!consumer.status().inputComplete);
        QCOMPARE(consumer.status().input.droppedFrames, quint64(0));
        QCOMPARE(archive.recovery().missingSamples, quint64(0));
        QVERIFY(archive.recovery().zTimeResponseInterrupted);
        TimeSeriesChunk read;
        QString error;
        QVERIFY(TimeSeriesArchive::readChunk(directory.filePath("00000000000000000000.ofmts"), read, error));
        QVERIFY(read.intervals.first().zTimeResponseAvailable);
        QVERIFY(!read.intervals.last().zTimeResponseAvailable);
        QVERIFY(read.intervals.last().quality & EnergyInterval::DeviceDiscontinuity);
        QVERIFY(!(read.intervals.last().quality & EnergyInterval::GapBefore));
    }

    void byteOnlyWritesCannotReusePreviousPacketTiming()
    {
        InputDevice input(nullptr);
        audio::InputTiming observed;
        int calls = 0;
        input.setPacketCallback([&](const char *, qint64, const audio::InputTiming &timing) {
            observed = timing;
            ++calls;
        });
        QVERIFY(input.open(QIODevice::WriteOnly | QIODevice::Unbuffered));
        audio::InputTiming timing;
        timing.flags = audio::InputTiming::DevicePositionValid;
        timing.devicePosition = 500;
        const float sample = 0.5f;
        QCOMPARE(input.writePacket(reinterpret_cast<const char *>(&sample), sizeof(sample), timing), qint64(sizeof(sample)));
        QCOMPARE(observed.devicePosition, quint64(500));
        QCOMPARE(input.write(reinterpret_cast<const char *>(&sample), sizeof(sample)), qint64(sizeof(sample)));
        QCOMPARE(observed.flags, quint32(0));
        QCOMPARE(observed.devicePosition, quint64(0));
        QCOMPARE(calls, 2);
    }

    void sourceQueuePreservesNativeTimingAndAddsLossWithoutInventingPositions()
    {
        SourceCapture capture(QUuid::createUuid(), snapshot(), inputFormat(), 1, 1, 2);
        const float samples[] = {0, 0.25f};
        audio::InputTiming timing;
        timing.flags = audio::InputTiming::DevicePositionValid | audio::InputTiming::MonotonicTimeValid;
        timing.devicePosition = 100;
        timing.monotonicStartNs = 1000000;
        capture.accept(reinterpret_cast<const char *>(samples), sizeof(samples), timing);
        timing.devicePosition = 101;
        capture.accept(reinterpret_cast<const char *>(samples), sizeof(samples), timing);
        timing.devicePosition = 102;
        capture.accept(reinterpret_cast<const char *>(samples), sizeof(samples), timing);
        SampleBlock block;
        QVERIFY(capture.tryPop(block));
        QCOMPARE(block.firstFrame, quint64(0));
        QCOMPARE(block.timing.devicePosition, quint64(100));
        QCOMPARE(block.timing.monotonicStartNs, qint64(1000000));
        QCOMPARE(block.timing.flags, timing.flags);
        timing.devicePosition = 103;
        timing.monotonicStartNs = 1062500;
        capture.accept(reinterpret_cast<const char *>(samples), sizeof(samples), timing);
        QVERIFY(capture.tryPop(block));
        QCOMPARE(block.timing.devicePosition, quint64(101));
        QVERIFY(capture.tryPop(block));
        QCOMPARE(block.firstFrame, quint64(3));
        QCOMPARE(block.timing.devicePosition, quint64(103));
        QCOMPARE(block.timing.monotonicStartNs, qint64(1062500));
        QCOMPARE(block.timing.flags, timing.flags | audio::InputTiming::InputRejectedBefore);
        QCOMPARE(capture.statistics().droppedFrames, quint64(1));
        capture.finish(SourceCapture::State::Stopped);
    }

#ifdef Q_OS_MACOS
    void coreAudioAdapterHonorsNativeValidityFlagsAndMonotonicDomain()
    {
        AudioTimeStamp timestamp{};
        timestamp.mSampleTime = 48000;
        timestamp.mHostTime = AudioGetCurrentHostTime();
        auto timing = audio::coreAudioInputTiming(&timestamp);
        QCOMPARE(timing.flags, quint32(0));
        timestamp.mFlags = kAudioTimeStampSampleTimeValid | kAudioTimeStampHostTimeValid;
        timing = audio::coreAudioInputTiming(&timestamp);
        QCOMPARE(timing.flags, quint32(audio::InputTiming::DevicePositionValid | audio::InputTiming::MonotonicTimeValid));
        QCOMPARE(timing.devicePosition, quint64(48000));
        QCOMPARE(timing.monotonicStartNs, qint64(AudioConvertHostTimeToNanos(timestamp.mHostTime)));
        QCOMPARE(timing.utcStartMs, qint64(0));
        timing = audio::coreAudioInputTiming(nullptr);
        QCOMPARE(timing.flags, quint32(audio::InputTiming::TimestampError));
    }

    void coreAudioAdapterRejectsInvalidSamplePositions_data()
    {
        QTest::addColumn<double>("position");
        QTest::newRow("negative") << -1.0;
        QTest::newRow("fraction") << 0.5;
        QTest::newRow("nan") << std::numeric_limits<double>::quiet_NaN();
        QTest::newRow("infinity") << std::numeric_limits<double>::infinity();
        QTest::newRow("precision-bound") << 9007199254740992.0;
        QTest::newRow("integer-overflow") << 18446744073709551616.0;
    }

    void coreAudioAdapterRejectsInvalidSamplePositions()
    {
        QFETCH(double, position);
        AudioTimeStamp timestamp{};
        timestamp.mFlags = kAudioTimeStampSampleTimeValid | kAudioTimeStampHostTimeValid;
        timestamp.mSampleTime = position;
        timestamp.mHostTime = AudioGetCurrentHostTime();
        const auto timing = audio::coreAudioInputTiming(&timestamp);
        QVERIFY(timing.flags & audio::InputTiming::TimestampError);
        QVERIFY(timing.flags & audio::InputTiming::MonotonicTimeValid);
        QVERIFY(!(timing.flags & audio::InputTiming::DevicePositionValid));
        QCOMPARE(timing.devicePosition, quint64(0));
    }

    void coreAudioAdapterKeepsValidSamplePositionBoundaries()
    {
        for (const double position : {0.0, 1.0, 9007199254740991.0}) {
            AudioTimeStamp timestamp{};
            timestamp.mFlags = kAudioTimeStampSampleTimeValid;
            timestamp.mSampleTime = position;
            const auto timing = audio::coreAudioInputTiming(&timestamp);
            QCOMPARE(timing.flags, quint32(audio::InputTiming::DevicePositionValid));
            QCOMPARE(timing.devicePosition, static_cast<quint64>(position));
            QCOMPARE(timing.monotonicStartNs, qint64(0));
        }
    }
#endif

    void failedStartDoesNotConsumeInputOrKeepTheConsumerClaim()
    {
        QTemporaryDir directory;
        auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), inputFormat(), 1, 1, 2);
        TimeSeriesArchive archive(directory.path(), {QUuid::createUuid(), QUuid::createUuid(), 48000, 2.0});
        QVERIFY(archive.open());
        const float samples[] = {0, 0.25f};
        capture->accept(reinterpret_cast<const char *>(samples), sizeof(samples));
        const auto path = directory.filePath("source-start.ofmss");
        QVERIFY(QDir().mkdir(path));
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, SourceArchiveConsumer(capture, archive));
        QVERIFY(!archive.sourceStart());
        QCOMPARE(archive.recovery().chunkCount, quint64(0));
        QVERIFY(capture->claimConsumer());
        capture->releaseConsumer();
        QVERIFY(QDir().rmdir(path));
        SourceArchiveConsumer consumer(capture, archive);
        QVERIFY(archive.sourceStart());
        QCOMPARE(archive.sourceStart()->sourceId, capture->sourceId());
        QCOMPARE(archive.sourceStart()->sourceSnapshot, snapshot());
        QCOMPARE(archive.recovery().chunkCount, quint64(0));
        capture->finish(SourceCapture::State::Stopped);
        QVERIFY(consumer.drain());
        QVERIFY(consumer.status().inputComplete);
        QCOMPARE(consumer.status().committedLevels.levels.energy.sampleCount, std::size_t(1));
    }

    void interruptedConsumerLeavesPersistedStartWithoutACompletedMeasurement()
    {
        QTemporaryDir directory;
        const TimeSeriesFormat format{QUuid::createUuid(), QUuid::createUuid(), 48000, 2.0};
        auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), inputFormat(), 1, 1, 2);
        {
            TimeSeriesArchive archive(directory.path(), format);
            QVERIFY(archive.open());
            SourceArchiveConsumer consumer(capture, archive);
            const float samples[] = {0, 0.25f};
            capture->accept(reinterpret_cast<const char *>(samples), sizeof(samples));
            QVERIFY(consumer.drain());
            QVERIFY(consumer.flush());
        }
        TimeSeriesArchive recovered(directory.path(), format);
        QVERIFY(recovered.open());
        QVERIFY(recovered.sourceStart());
        QCOMPARE(recovered.sourceStart()->sourceId, capture->sourceId());
        QCOMPARE(recovered.sourceStart()->sourceSnapshot, snapshot());
        QVERIFY(!recovered.closure());
        QVERIFY(!recovered.inputComplete());
        auto fresh = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), inputFormat(), 1, 1, 2);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, SourceArchiveConsumer(fresh, recovered));
    }

    void persistedEmptyStartCannotBeReboundToANewCapture()
    {
        QTemporaryDir directory;
        const TimeSeriesFormat format{QUuid::createUuid(), QUuid::createUuid(), 48000, 2.0};
        auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), inputFormat(), 1, 1, 2);
        {
            TimeSeriesArchive archive(directory.path(), format);
            QVERIFY(archive.open());
            SourceArchiveConsumer consumer(capture, archive);
            QVERIFY(archive.sourceStart());
        }
        TimeSeriesArchive recovered(directory.path(), format);
        QVERIFY(recovered.open());
        QVERIFY(recovered.sourceStart());
        QCOMPARE(recovered.recovery().chunkCount, quint64(0));
        auto fresh = std::make_shared<SourceCapture>(capture->sourceId(), snapshot(), inputFormat(), 1, 1, 2);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, SourceArchiveConsumer(fresh, recovered));
        QVERIFY(!recovered.inputComplete());
    }

    void boundedConsumerFinalizesExistingInputWithoutStoppingAnalysis()
    {
        QTemporaryDir directory;
        auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), inputFormat(), 1, 2, 4);
        TimeSeriesArchive archive(directory.path(), {QUuid::createUuid(), QUuid::createUuid(), 48000, 2.0});
        QVERIFY(archive.open());
        SourceArchiveConsumer consumer(capture, archive, 2);
        InputDevice input(nullptr);
        int analysisCalls = 0;
        input.setCallback([&](const char *bytes, qint64 count) {
            capture->accept(bytes, count);
            ++analysisCalls;
        });
        QVERIFY(input.open(QIODevice::WriteOnly | QIODevice::Unbuffered));
        const float samples[] = {0, 0.25f, 0, -0.5f};
        for (int index = 0; index < 3; ++index)
            QCOMPARE(input.write(reinterpret_cast<const char *>(samples), sizeof(samples)), qint64(sizeof(samples)));
        QVERIFY(consumer.drain(1));
        QVERIFY(!consumer.status().finished);
        QCOMPARE(consumer.status().committedNextFrame, quint64(0));
        QVERIFY(consumer.flush());
        QCOMPARE(consumer.status().committedNextFrame, quint64(2));
        capture->finish(SourceCapture::State::Stopped);
        QVERIFY(consumer.drain(1));
        QVERIFY(!consumer.status().finished);
        QVERIFY(consumer.drain());
        const auto status = consumer.status();
        QVERIFY(status.finished);
        QVERIFY(status.inputComplete);
        QCOMPARE(status.input.nextFrame, quint64(6));
        QCOMPARE(status.committedNextFrame, quint64(6));
        QCOMPARE(status.trailingMissingFrames, quint64(0));
        QCOMPARE(status.committedLevels.levels.energy.sumSquaredFullScale, 0.9375);
        QCOMPARE(archive.recovery().uncertainIntervals, quint64(3));
        TimeSeriesChunk read;
        QString error;
        QVERIFY(TimeSeriesArchive::readChunk(directory.filePath("00000000000000000001.ofmts"), read, error));
        QCOMPARE(read.intervals.size(), 2);
        QCOMPARE(read.intervals.first().firstSample, quint64(2));
        QCOMPARE(read.intervals.last().firstSample, quint64(4));
        QCOMPARE(read.intervals.first().sumSquaredFullScale, 0.3125);
        QVERIFY(read.intervals.last().zTimeResponseAvailable);
        QVERIFY(consumer.drain());
        QCOMPARE(input.write(reinterpret_cast<const char *>(samples), sizeof(samples)), qint64(sizeof(samples)));
        QCOMPARE(analysisCalls, 4);
        QVERIFY(input.isOpen());
        QCOMPARE(capture->statistics().nextFrame, quint64(6));
    }

    void trailingOverflowCannotDisappearAtFinalFlush()
    {
        QTemporaryDir directory;
        auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), inputFormat(), 1, 1, 2);
        TimeSeriesArchive archive(directory.path(), {QUuid::createUuid(), QUuid::createUuid(), 48000, 2.0});
        QVERIFY(archive.open());
        SourceArchiveConsumer consumer(capture, archive);
        const float samples[] = {0, 0.25f};
        for (int index = 0; index < 3; ++index)
            capture->accept(reinterpret_cast<const char *>(samples), sizeof(samples));
        capture->finish(SourceCapture::State::Stopped);
        QVERIFY(consumer.drain());
        const auto status = consumer.status();
        QVERIFY(status.finished);
        QVERIFY(!status.inputComplete);
        QCOMPARE(status.input.nextFrame, quint64(3));
        QCOMPARE(status.input.droppedFrames, quint64(1));
        QCOMPARE(status.trailingMissingFrames, quint64(1));
        QCOMPARE(status.committedNextFrame, quint64(2));
        // No subsequent interval exists to carry a GapBefore flag.
        QCOMPARE(archive.recovery().missingSamples, quint64(0));
    }

    void failedAutomaticFlushRetainsThePoppedBlockForExactlyOnceRetry()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("archive");
        const auto blockedChunk = QDir(path).filePath("00000000000000000000.ofmts");
        auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), inputFormat(), 1, 1, 4);
        TimeSeriesArchive archive(path, {QUuid::createUuid(), QUuid::createUuid(), 48000, 2.0});
        QVERIFY(archive.open());
        SourceArchiveConsumer consumer(capture, archive, 1, FieldCheckConfiguration{});
        const float samples[] = {0, 0.25f};
        capture->accept(reinterpret_cast<const char *>(samples), sizeof(samples));
        capture->accept(reinterpret_cast<const char *>(samples), sizeof(samples));
        capture->finish(SourceCapture::State::Stopped);
        QVERIFY(QDir().mkdir(blockedChunk));
        QVERIFY(!consumer.drain());
        QVERIFY(!consumer.lastError().isEmpty());
        QVERIFY(!consumer.status().finished);
        QCOMPARE(consumer.status().committedNextFrame, quint64(0));
        QCOMPARE(consumer.status().fieldCheck->result.energy.sampleCount, std::size_t(1));
        QVERIFY(QDir().rmdir(blockedChunk));
        QVERIFY(consumer.drain());
        QVERIFY(consumer.lastError().isEmpty());
        QVERIFY(consumer.status().inputComplete);
        QCOMPARE(consumer.status().committedLevels.levels.energy.sampleCount, std::size_t(2));
        QCOMPARE(consumer.status().committedLevels.levels.energy.sumSquaredFullScale, 0.125);
        QCOMPARE(archive.recovery().chunkCount, quint64(2));
        QCOMPARE(consumer.status().fieldCheck->result.energy.sampleCount, std::size_t(2));
        QVERIFY(consumer.status().fieldCheck->archiveComplete);
    }

    void failedFinalFlushMustNotClaimFinished()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("archive");
        const auto blockedChunk = QDir(path).filePath("00000000000000000000.ofmts");
        auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), inputFormat(), 1, 1, 2);
        TimeSeriesArchive archive(path, {QUuid::createUuid(), QUuid::createUuid(), 48000, 2.0});
        QVERIFY(archive.open());
        SourceArchiveConsumer consumer(capture, archive);
        const float samples[] = {0, 0.25f};
        capture->accept(reinterpret_cast<const char *>(samples), sizeof(samples));
        capture->finish(SourceCapture::State::Stopped);
        QVERIFY(QDir().mkdir(blockedChunk));
        QVERIFY(!consumer.drain());
        QVERIFY(!consumer.status().finished);
        QVERIFY(!consumer.status().inputComplete);
        QVERIFY(QDir().rmdir(blockedChunk));
        QVERIFY(consumer.drain());
        QVERIFY(consumer.status().finished);
        QVERIFY(consumer.status().inputComplete);
    }

    void failedClosureCommitCanRetryWithoutRewritingCommittedSamples()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("archive");
        auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), inputFormat(), 1, 1, 2);
        TimeSeriesArchive archive(path, {QUuid::createUuid(), QUuid::createUuid(), 48000, 2.0});
        QVERIFY(archive.open());
        SourceArchiveConsumer consumer(capture, archive);
        const float samples[] = {0, 0.25f};
        capture->accept(reinterpret_cast<const char *>(samples), sizeof(samples));
        capture->finish(SourceCapture::State::Stopped);
        const auto closurePath = QDir(path).filePath("source-closure.ofmsc");
        QVERIFY(consumer.drain(1));
        QVERIFY(consumer.flush());
        QVERIFY(QDir().mkdir(closurePath));
        QVERIFY(!consumer.drain());
        QVERIFY(!consumer.lastError().isEmpty());
        QVERIFY(!consumer.status().finished);
        QVERIFY(!consumer.status().inputComplete);
        QCOMPARE(consumer.status().committedNextFrame, quint64(1));
        QCOMPARE(archive.recovery().chunkCount, quint64(1));
        QVERIFY(!archive.closure());
        QVERIFY(!consumer.drain());
        QVERIFY(!consumer.status().finished);
        QVERIFY(!consumer.lastError().isEmpty());
        QCOMPARE(archive.recovery().chunkCount, quint64(1));
        QVERIFY(QDir().rmdir(closurePath));
        QVERIFY(consumer.drain());
        QVERIFY(consumer.status().finished);
        QVERIFY(consumer.status().inputComplete);
        QVERIFY(archive.closure());
        QCOMPARE(archive.recovery().chunkCount, quint64(1));
        QCOMPARE(archive.closure()->sourceId, capture->sourceId());
        QCOMPARE(archive.closure()->sourceSnapshot, snapshot());
        QCOMPARE(archive.closure()->channelCount, quint32(2));
        QCOMPARE(archive.closure()->channel, quint32(1));
    }

    void terminalSourceReasonsNeverLookLikeNormalCompletion_data()
    {
        QTest::addColumn<int>("reason");
        QTest::newRow("changed") << int(SourceCapture::State::SourceChanged);
        QTest::newRow("invalid") << int(SourceCapture::State::InvalidInput);
        QTest::newRow("overflow") << int(SourceCapture::State::CounterOverflow);
    }

    void terminalSourceReasonsNeverLookLikeNormalCompletion()
    {
        QFETCH(int, reason);
        QTemporaryDir directory;
        auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), inputFormat(), 1, 1, 2);
        TimeSeriesArchive archive(directory.path(), {QUuid::createUuid(), QUuid::createUuid(), 48000, 2.0});
        QVERIFY(archive.open());
        SourceArchiveConsumer consumer(capture, archive);
        const float samples[] = {0, 0.25f};
        capture->accept(reinterpret_cast<const char *>(samples), sizeof(samples));
        capture->finish(static_cast<SourceCapture::State>(reason));
        QVERIFY(consumer.drain());
        QVERIFY(consumer.status().finished);
        QVERIFY(!consumer.status().inputComplete);
        QCOMPARE(int(consumer.status().sourceState), reason);
        QCOMPARE(consumer.status().committedNextFrame, quint64(1));
    }

    void consumerRejectsDuplicateOwnershipAndIncompatibleArchives()
    {
        QTemporaryDir directory;
        auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), inputFormat(), 1, 1, 2);
        TimeSeriesArchive archive(directory.path(), {QUuid::createUuid(), QUuid::createUuid(), 48000, 2.0});
        QVERIFY(archive.open());
        SourceArchiveConsumer consumer(capture, archive);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, SourceArchiveConsumer(capture, archive));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, SourceArchiveConsumer({}, archive));
        QVERIFY(!consumer.drain(0));
        QVERIFY(!consumer.drain(65537));
        capture->finish(SourceCapture::State::Stopped);
        QVERIFY(consumer.drain());
        QVERIFY(!consumer.status().inputComplete);
        QTemporaryDir other;
        TimeSeriesArchive mismatched(other.path(), {QUuid::createUuid(), QUuid::createUuid(), 44100, 2.0});
        QVERIFY(mismatched.open());
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, SourceArchiveConsumer(capture, mismatched));
    }

    void nonFiniteSamplesAreStoredButNeverDeclaredComplete()
    {
        QTemporaryDir directory;
        auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), inputFormat(), 1, 1, 2);
        TimeSeriesArchive archive(directory.path(), {QUuid::createUuid(), QUuid::createUuid(), 48000, 2.0});
        QVERIFY(archive.open());
        SourceArchiveConsumer consumer(capture, archive);
        const float samples[] = {0, std::numeric_limits<float>::quiet_NaN()};
        capture->accept(reinterpret_cast<const char *>(samples), sizeof(samples));
        capture->finish(SourceCapture::State::Stopped);
        QVERIFY(consumer.drain());
        QVERIFY(consumer.status().finished);
        QVERIFY(!consumer.status().inputComplete);
        QCOMPARE(consumer.status().committedLevels.levels.energy.invalidSampleCount, std::size_t(1));
        QCOMPARE(consumer.status().committedNextFrame, quint64(1));
        TimeSeriesChunk read;
        QString error;
        QVERIFY(TimeSeriesArchive::readChunk(directory.filePath("00000000000000000000.ofmts"), read, error));
        QCOMPARE(read.intervals.first().invalidSampleCount, quint64(1));
        QVERIFY(!read.intervals.first().zTimeResponseAvailable);
    }

    void reopenedArchivesCannotBeUsedWithAFreshZeroBasedSource()
    {
        QTemporaryDir directory;
        const TimeSeriesFormat format{QUuid::createUuid(), QUuid::createUuid(), 48000, 2.0};
        {
            auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), inputFormat(), 1, 1, 2);
            TimeSeriesArchive archive(directory.path(), format);
            QVERIFY(archive.open());
            SourceArchiveConsumer consumer(capture, archive);
            const float samples[] = {0, 0.25f};
            capture->accept(reinterpret_cast<const char *>(samples), sizeof(samples));
            capture->finish(SourceCapture::State::Stopped);
            QVERIFY(consumer.drain());
        }
        TimeSeriesArchive recovered(directory.path(), format);
        QVERIFY(recovered.open());
        auto fresh = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), inputFormat(), 1, 1, 2);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, SourceArchiveConsumer(fresh, recovered));
        QCOMPARE(recovered.recovery().nextSample, quint64(1));
        // A failed consumer construction must not leave the source claimed.
        QVERIFY(fresh->claimConsumer());
        fresh->releaseConsumer();
    }

    void concurrentSourceClosureIsObservedOnlyAfterDrainingAllPublishedBlocks()
    {
        QTemporaryDir directory;
        auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), inputFormat(), 1, 1, 64);
        TimeSeriesArchive archive(directory.path(), {QUuid::createUuid(), QUuid::createUuid(), 48000, 2.0});
        QVERIFY(archive.open());
        SourceArchiveConsumer consumer(capture, archive);
        std::thread producer([&]() {
            const float samples[] = {0, 0.25f};
            for (int index = 0; index < 10000; ++index)
                capture->accept(reinterpret_cast<const char *>(samples), sizeof(samples));
            capture->finish(SourceCapture::State::Stopped);
        });
        bool success = true;
        while (capture->state() == SourceCapture::State::Running && success)
            success = consumer.drain(7);
        producer.join();
        QVERIFY(success);
        while (!consumer.status().finished)
            QVERIFY(consumer.drain(7));
        const auto status = consumer.status();
        QCOMPARE(status.input.nextFrame, quint64(10000));
        QCOMPARE(quint64(status.committedLevels.levels.energy.sampleCount) + status.input.droppedFrames,
                 quint64(10000));
        QCOMPARE(status.trailingMissingFrames, status.input.nextFrame - status.committedNextFrame);
        QCOMPARE(status.inputComplete, status.input.droppedFrames == 0);
    }

    void existingInputDeviceFeedsTheSameRawSamplesToAnalysisAndArchive()
    {
        QTemporaryDir directory;
        const auto id = QUuid::createUuid();
        SourceCapture capture(id, snapshot(), inputFormat(), 1, 4, 4);
        InputDevice existingInput(nullptr);
        QByteArray analysisBytes;
        existingInput.setCallback([&](const char *bytes, qint64 count) {
            capture.accept(bytes, count);
            analysisBytes.append(bytes, count);
        });
        QVERIFY(existingInput.open(QIODevice::WriteOnly | QIODevice::Unbuffered));
        const float samples[] = {0.1f, 0.25f, -0.1f, -0.5f, 0.2f, 0.25f, -0.2f, -0.5f};
        const QByteArray original(reinterpret_cast<const char *>(samples), sizeof(samples));
        QCOMPARE(existingInput.write(original), qint64(original.size()));
        QCOMPARE(analysisBytes, original);
        QCOMPARE(capture.sourceId(), id);
        QCOMPARE(capture.sourceSnapshot(), snapshot());
        QCOMPARE(capture.channel(), 1u);
        QCOMPARE(capture.format().sampleRate, 48000u);
        TimeSeriesFormat format{QUuid::createUuid(), QUuid::createUuid(), 48000, 2.0};
        TimeSeriesArchive archive(directory.path(), format);
        QVERIFY(archive.open());
        BlockEnergyWriter writer(archive, capture.channel(), capture.format().channelCount);
        SampleBlock block;
        QVERIFY(capture.tryPop(block));
        QCOMPARE(block.firstFrame, quint64(0));
        QCOMPARE(block.frameCount, std::size_t(4));
        QCOMPARE(block.timing.flags, quint32(0));
        QVERIFY(writer.bufferBlock(block));
        QVERIFY(writer.flush());
        QCOMPARE(writer.committedInputLevels().levels.energy.sumSquaredFullScale, 0.625);
        QCOMPARE(writer.committedInputLevels().levels.energy.peakFullScale, 0.5);
        QCOMPARE(archive.recovery().uncertainIntervals, quint64(1));
        capture.finish(SourceCapture::State::Stopped);
        QCOMPARE(capture.state(), SourceCapture::State::Stopped);
        // The logger detaches without closing the existing analysis input.
        QCOMPARE(existingInput.write(original), qint64(original.size()));
        QCOMPARE(analysisBytes.size(), original.size() * 2);
        QVERIFY(existingInput.isOpen());
        QVERIFY(!capture.tryPop(block));
        QCOMPARE(capture.statistics().nextFrame, quint64(4));
    }

    void unalignedNativeBytesAreCopiedWithoutApplyingGain()
    {
        SourceCapture capture(QUuid::createUuid(), snapshot(), inputFormat(), 0, 2, 2);
        const float values[] = {0.125f, -0.25f, 0.5f, -1.0f};
        QByteArray bytes(1 + sizeof(values), '\0');
        std::memcpy(bytes.data() + 1, values, sizeof(values));
        capture.accept(bytes.constData() + 1, sizeof(values));
        SampleBlock read;
        QVERIFY(capture.tryPop(read));
        QCOMPARE(read.interleaved, (std::vector<float>{0.125f, -0.25f, 0.5f, -1.0f}));
        QCOMPARE(capture.state(), SourceCapture::State::Running);
    }

    void overflowRemainsVisibleWithoutStoppingTheExistingInput()
    {
        SourceCapture capture(QUuid::createUuid(), snapshot(), inputFormat(), 0, 1, 2);
        const float values[] = {0.25f, -0.5f};
        const auto *bytes = reinterpret_cast<const char *>(values);
        capture.accept(bytes, sizeof(values));
        capture.accept(bytes, sizeof(values));
        capture.accept(bytes, sizeof(values));
        QCOMPARE(capture.state(), SourceCapture::State::Running);
        QCOMPARE(capture.statistics().droppedFrames, quint64(1));
        SampleBlock read;
        QVERIFY(capture.tryPop(read));
        capture.accept(bytes, sizeof(values));
        QVERIFY(capture.tryPop(read));
        QVERIFY(capture.tryPop(read));
        QCOMPARE(read.firstFrame, quint64(3));
        QVERIFY(read.timing.flags & SampleTiming::InputRejectedBefore);
    }

    void sourceChangePreservesQueuedOriginalsAndCannotResume()
    {
        SourceCapture capture(QUuid::createUuid(), snapshot(), inputFormat(), 0, 1, 2);
        const float values[] = {0.25f, -0.5f};
        capture.accept(reinterpret_cast<const char *>(values), sizeof(values));
        capture.finish(SourceCapture::State::SourceChanged);
        capture.finish(SourceCapture::State::Stopped);
        capture.finish(SourceCapture::State::Running);
        capture.accept(reinterpret_cast<const char *>(values), sizeof(values));
        QCOMPARE(capture.state(), SourceCapture::State::SourceChanged);
        SampleBlock read;
        QVERIFY(capture.tryPop(read));
        QCOMPARE(read.frameCount, std::size_t(1));
        QVERIFY(!capture.tryPop(read));
        QCOMPARE(capture.statistics().nextFrame, quint64(1));
    }

    void malformedPacketsStopCapture_data()
    {
        QTest::addColumn<qint64>("count");
        QTest::newRow("negative") << qint64(-1);
        QTest::newRow("empty") << qint64(0);
        QTest::newRow("partial-frame") << qint64(9);
        QTest::newRow("oversized") << qint64(24);
        QTest::newRow("null-data") << qint64(8);
    }

    void malformedPacketsStopCapture()
    {
        QFETCH(qint64, count);
        SourceCapture capture(QUuid::createUuid(), snapshot(), inputFormat(), 0, 2, 2);
        char bytes[24]{};
        capture.accept(count == 8 ? nullptr : bytes, count);
        QCOMPARE(capture.state(), SourceCapture::State::InvalidInput);
        SampleBlock read;
        QVERIFY(!capture.tryPop(read));
        capture.accept(bytes, 8);
        QVERIFY(!capture.tryPop(read));
    }

    void configurationMustIdentifyAnExistingPhysicalSource()
    {
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, SourceCapture({}, snapshot(), inputFormat(), 0, 2, 2));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 SourceCapture(QUuid::createUuid(), {}, inputFormat(), 0, 2, 2));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 SourceCapture(QUuid::createUuid(), snapshot(), inputFormat(), 2, 2, 2));
        auto invalid = inputFormat();
        invalid.sampleRate = 0;
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 SourceCapture(QUuid::createUuid(), snapshot(), invalid, 0, 2, 2));
    }

    void consumerCanDrainWhileExistingInputContinues()
    {
        SourceCapture capture(QUuid::createUuid(), snapshot(), inputFormat(), 0, 1, 64);
        std::atomic<bool> done{false};
        std::thread producer([&]() {
            const float values[] = {0.25f, -0.5f};
            for (int index = 0; index < 10000; ++index)
                capture.accept(reinterpret_cast<const char *>(values), sizeof(values));
            capture.finish(SourceCapture::State::Stopped);
            done.store(true, std::memory_order_release);
        });
        std::size_t count = 0;
        quint64 previousEnd = 0;
        bool ordered = true;
        bool original = true;
        SampleBlock block;
        const auto consume = [&]() {
            ordered &= block.firstFrame >= previousEnd;
            original &= block.interleaved == std::vector<float>{0.25f, -0.5f};
            previousEnd = block.firstFrame + block.frameCount;
            ++count;
        };
        while (!done.load(std::memory_order_acquire)) {
            if (capture.tryPop(block))
                consume();
            else
                std::this_thread::yield();
        }
        producer.join();
        while (capture.tryPop(block))
            consume();
        QVERIFY(ordered);
        QVERIFY(original);
        QCOMPARE(capture.state(), SourceCapture::State::Stopped);
        QCOMPARE(capture.statistics().nextFrame, quint64(10000));
        QCOMPARE(quint64(count) + capture.statistics().droppedFrames, quint64(10000));
    }
};

QTEST_GUILESS_MAIN(SourceCaptureTest)
#include "tst_sourcecapture.moc"
