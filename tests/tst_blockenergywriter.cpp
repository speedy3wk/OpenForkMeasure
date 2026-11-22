#include <QtTest>
#include <QDateTime>
#include <QDir>
#include <QTemporaryDir>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>

#include "audio/capture/blockenergywriter.h"



namespace {

storage::TimeSeriesFormat format()
{
    return {QUuid::createUuid(), QUuid::createUuid(), 48000, 2.0};
}

audio::SampleBlock block(quint64 firstFrame)
{
    audio::SampleBlock value;
    value.firstFrame = firstFrame;
    value.frameCount = 2;
    value.channelCount = 2;
    value.interleaved = {0.25f, 0.5f, 0.25f, 0.5f};
    value.timing.devicePosition = firstFrame;
    value.timing.utcStartMs = 1700000000000;
    value.timing.monotonicStartNs = 1000000000;
    value.timing.flags = audio::SampleTiming::DevicePositionValid | audio::SampleTiming::UtcTimeValid |
                         audio::SampleTiming::MonotonicTimeValid;
    return value;
}

storage::TimeSeriesChunk readChunk(const QString &directory, quint64 index = 0)
{
    storage::TimeSeriesChunk read;
    QString error;
    const auto path = QDir(directory).filePath(QString("%1.ofmts").arg(index, 20, 10, QLatin1Char('0')));
    if (!storage::TimeSeriesArchive::readChunk(path, read, error))
        qFatal("%s", qPrintable(error));
    return read;
}

} // namespace

class BlockEnergyWriterTest : public QObject
{
    Q_OBJECT

private slots:
    void rollingMaximumSurvivesRecovery()
    {
        QTemporaryDir directory;
        auto configuration = format();
        configuration.sampleRate = 1000;
        QJsonObject expected;
        QJsonObject expectedLevels;
        QString error;
        {
            storage::TimeSeriesArchive archive(directory.path(), configuration);
            QVERIFY(archive.open());
            audio::BlockEnergyWriter writer(archive, 0, 1);
            // One second per block: a loud minute followed by a quiet minute.
            for (quint64 second = 0; second < 120; ++second) {
                audio::SampleBlock samples;
                samples.firstFrame = second * configuration.sampleRate;
                samples.channelCount = 1;
                samples.frameCount = configuration.sampleRate;
                samples.interleaved.resize(samples.frameCount);
                samples.timing.devicePosition = samples.firstFrame;
                samples.timing.utcStartMs = 1700000000000 + qint64(second) * 1000;
                samples.timing.monotonicStartNs = 1000000000 + qint64(second) * 1000000000;
                samples.timing.flags = audio::SampleTiming::DevicePositionValid | audio::SampleTiming::UtcTimeValid |
                                       audio::SampleTiming::MonotonicTimeValid;
                const double amplitude = second < 60 ? 0.7 : 0.05;
                for (std::size_t i = 0; i < samples.frameCount; ++i)
                    samples.interleaved[i] = float(amplitude * std::sin(
                        2.0 * M_PI * 100.0 * (samples.firstFrame + i) / configuration.sampleRate));
                QVERIFY(writer.bufferBlock(samples));
            }
            QVERIFY2(writer.flush(), qPrintable(writer.lastError()));
            expected = archive.levelMetrics();
            QVERIFY2(archive.profileLevels(QTimeZone::UTC, expectedLevels, error, true), qPrintable(error));
            const auto minuteA = expectedLevels.value("rolling1mA").toObject();
            QVERIFY(minuteA.value("fullWindow").toBool());
            QVERIFY(minuteA.value("maximumFullDb").toDouble() > minuteA.value("currentDb").toDouble() + 15.0);
            QVERIFY(minuteA.value("maximumFullWindowExact").toBool());
            QVERIFY(expectedLevels.value("rolling1mC").toObject().value("maximumFullDb").isDouble());
            const auto saved = readChunk(directory.path()).intervals.first();
            QVERIFY(saved.doseAvailable);
            QCOMPARE(saved.dosePercent[0], 0.0);
            QCOMPARE(expected.value("noiseDosePercent").toObject().value("niosh").toDouble(),
                     saved.dosePercent[0]);
        }
        storage::TimeSeriesArchive recovered(directory.path(), configuration);
        QVERIFY2(recovered.open(), qPrintable(recovered.lastError()));
        QCOMPARE(recovered.levelMetrics(), expected);
        QJsonObject recoveredLevels;
        QVERIFY2(recovered.profileLevels(QTimeZone::UTC, recoveredLevels, error, true), qPrintable(error));
        QCOMPARE(recoveredLevels, expectedLevels);
    }

    void intervalsEndOnWholeSecondSampleBoundaries()
    {
        QTemporaryDir directory;
        const auto configuration = format();
        storage::TimeSeriesArchive archive(directory.path(), configuration);
        QVERIFY(archive.open());
        audio::BlockEnergyWriter writer(archive, 0, 2);
        // One block of 2.5 s starting half a second into the stream.
        auto large = block(configuration.sampleRate / 2);
        large.frameCount = configuration.sampleRate * 5 / 2;
        large.interleaved.assign(large.frameCount * 2, 0.25f);
        QVERIFY(writer.bufferBlock(large));
        QVERIFY2(writer.flush(), qPrintable(writer.lastError()));
        const auto intervals = readChunk(directory.path()).intervals;
        QCOMPARE(intervals.size(), 3);
        quint64 end = 0;
        for (const auto &interval : intervals) {
            end = interval.firstSample + interval.sampleCount;
            QVERIFY(end % configuration.sampleRate == 0 || &interval == &intervals.last());
        }
        QCOMPARE(intervals[0].sampleCount, quint64(configuration.sampleRate / 2));
        QCOMPARE(intervals[1].sampleCount, quint64(configuration.sampleRate));
        QCOMPARE(end, quint64(configuration.sampleRate * 3));
    }

    void timelineUsesIntervalPeaksWithoutRepeatingEarlierMaxima()
    {
        QTemporaryDir directory;
        const auto configuration = format();
        storage::TimeSeriesArchive archive(directory.path(), configuration);
        QVERIFY(archive.open());
        audio::BlockEnergyWriter writer(archive, 0, 2);
        auto loud = block(0);
        loud.frameCount = configuration.sampleRate;
        loud.interleaved.assign(loud.frameCount * 2, 0.0f);
        loud.interleaved[0] = 0.8f;
        auto quiet = block(configuration.sampleRate);
        quiet.frameCount = configuration.sampleRate;
        quiet.interleaved.assign(quiet.frameCount * 2, 0.0f);
        quiet.timing.utcStartMs += 1000;
        quiet.timing.monotonicStartNs += 1000000000;
        QVERIFY(writer.bufferBlock(loud));
        QVERIFY(writer.bufferBlock(quiet));
        QVERIFY2(writer.flush(), qPrintable(writer.lastError()));
        const auto intervals = readChunk(directory.path()).intervals;
        QCOMPARE(intervals.size(), 2);
        QVERIFY(intervals.first().c.interpolatedPeakFullScale >
                intervals.last().c.interpolatedPeakFullScale * 10);

        const auto maximum = archive.levelMetrics().value("lcpeakInterpolatedEstimateDb").toDouble();
        storage::SourceArchiveClosure closure;
        closure.sourceId = QUuid::createUuid();
        closure.sourceSnapshot = {{"name", "Interval peaks"}};
        closure.channelCount = 2;
        closure.observedFrames = 2 * configuration.sampleRate;
        QVERIFY2(archive.finalize(closure), qPrintable(archive.lastError()));
        QJsonArray rows;
        QString error;
        QVERIFY2(storage::TimeSeriesArchive::timeline(directory.path(), 0, 2, 2, rows, error), qPrintable(error));
        QCOMPARE(rows.size(), 2);
        const auto first = rows.first().toObject();
        const auto second = rows.last().toObject();
        QCOMPARE(first.value("interpolatedPeakTimeBasis").toString(), "decision-sample");
        QCOMPARE(first.value("interpolatedPeakMaxLookBehindSamples").toDouble(), 1.5);
        QVERIFY(first.value("lcpeakInterpolatedEstimateDb").toDouble() >
                second.value("lcpeakInterpolatedEstimateDb").toDouble());
        QVERIFY(std::abs(first.value("lcpeakInterpolatedEstimateDb").toDouble() - maximum) < 1e-10);
    }

    void peakAtBlockBoundaryUsesTheDecisionSample()
    {
        QTemporaryDir directory;
        const auto configuration = format();
        storage::TimeSeriesArchive archive(directory.path(), configuration);
        QVERIFY(archive.open());
        audio::BlockEnergyWriter writer(archive, 0, 2);

        std::vector<float> samples(64);
        for (std::size_t i = 0; i < samples.size(); ++i)
            samples[i] = float(0.8 * std::exp(-0.5 * std::pow((double(i) - 20.3) / 3.0, 2)));
        Weighting filter(Weighting::C, configuration.sampleRate);
        std::vector<float> weighted;
        for (const auto sample : samples)
            weighted.push_back(filter(sample));
        const auto maximum = std::max_element(weighted.begin(), weighted.end(),
            [](float left, float right) { return std::abs(left) < std::abs(right); });
        const auto centerIndex = std::size_t(std::distance(weighted.begin(), maximum));
        QVERIFY(centerIndex > 0 && centerIndex + 1 < samples.size());
        const double direction = *maximum < 0 ? -1.0 : 1.0;
        const double previous = direction * weighted[centerIndex - 1];
        const double center = direction * weighted[centerIndex];
        const double next = direction * weighted[centerIndex + 1];
        QVERIFY(center > previous && center > next);
        const double offset = 0.5 * (previous - next) / (previous - 2 * center + next);
        const double expected = center - 0.25 * (previous - next) * offset;
        QVERIFY(expected > center);

        auto first = block(0);
        first.frameCount = centerIndex + 1;
        first.interleaved.assign(first.frameCount * 2, 0.0f);
        for (std::size_t i = 0; i < first.frameCount; ++i)
            first.interleaved[i * 2] = samples[i];
        auto second = block(first.frameCount);
        second.frameCount = 1;
        second.interleaved = {samples[centerIndex + 1], 0.0f};
        QVERIFY(writer.bufferBlock(first));
        QVERIFY(writer.bufferBlock(second));
        QVERIFY(writer.flush());
        const auto intervals = readChunk(directory.path()).intervals;
        QCOMPARE(intervals.size(), 2);
        QVERIFY(intervals.first().c.interpolatedPeakFullScale < expected);
        QVERIFY(std::abs(intervals.last().c.interpolatedPeakFullScale - expected) < 1e-12);
    }

    void halfHourBoundariesSplitInputBlocksAtSamplePositions()
    {
        QTemporaryDir directory;
        const auto configuration = format();
        storage::TimeSeriesArchive archive(directory.path(), configuration);
        QVERIFY(archive.open());
        audio::BlockEnergyWriter writer(archive, 0, 2, 128, std::nullopt, true, QTimeZone::UTC);
        auto value = block(0);
        value.frameCount = 64;
        value.interleaved.resize(128, 0.25f);
        value.timing.utcStartMs = QDateTime(QDate(2025, 1, 1), QTime(11, 59, 59, 999),
                                            QTimeZone::UTC).toMSecsSinceEpoch();
        QVERIFY(writer.bufferBlock(value));
        QVERIFY(writer.flush());
        const auto intervals = readChunk(directory.path()).intervals;
        QCOMPARE(intervals.size(), 2);
        QCOMPARE(intervals.at(0).sampleCount, quint64(48));
        QCOMPARE(intervals.at(1).sampleCount, quint64(16));
        QCOMPARE(intervals.at(1).firstSample, quint64(48));
        QCOMPARE(intervals.at(1).utcStartMs, value.timing.utcStartMs + 1);
        QJsonArray windows;
        QString error;
        QVERIFY2(archive.halfHourLeqA(QTimeZone::UTC, windows, error), qPrintable(error));
        QCOMPARE(windows.size(), 2);
        QVERIFY(!windows.at(0).toObject().value("complete").toBool());
        QVERIFY(!windows.at(1).toObject().value("complete").toBool());
    }

    void splitBlockIsNotPartiallyConsumedWhenFlushFails()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("archive");
        const auto blockedChunk = QDir(path).filePath("00000000000000000000.ofmts");
        storage::TimeSeriesArchive archive(path, format());
        QVERIFY(archive.open());
        audio::BlockEnergyWriter writer(archive, 0, 2, 2, std::nullopt, true, QTimeZone::UTC);
        auto first = block(0);
        first.timing.utcStartMs = QDateTime(QDate(2025, 1, 1), QTime(11, 59, 59, 998),
                                            QTimeZone::UTC).toMSecsSinceEpoch();
        QVERIFY(writer.bufferBlock(first));
        auto split = block(2);
        split.frameCount = 64;
        split.interleaved.resize(128, 0.25f);
        split.timing.utcStartMs = first.timing.utcStartMs + 1;
        const auto before = writer.bufferedInputLevels();
        QVERIFY(QDir().mkdir(blockedChunk));
        QVERIFY(!writer.bufferBlock(split));
        QCOMPARE(writer.bufferedIntervals(), 1);
        QCOMPARE(writer.bufferedInputLevels().nextFrame, before.nextFrame);
        QCOMPARE(writer.bufferedInputLevels().levels.energy.sampleCount, before.levels.energy.sampleCount);
        QVERIFY(QDir().rmdir(blockedChunk));
        QVERIFY(writer.bufferBlock(split));
        QCOMPARE(writer.bufferedIntervals(), 2);
        QVERIFY(writer.flush());
        QCOMPARE(archive.recovery().nextSample, quint64(66));
        QCOMPARE(readChunk(path, 0).intervals.size(), 1);
        QCOMPARE(readChunk(path, 1).intervals.size(), 2);
    }

    void splitBlockRequiresEnoughIntervalCapacity()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        audio::BlockEnergyWriter writer(archive, 0, 2, 1, std::nullopt, true, QTimeZone::UTC);
        auto split = block(0);
        split.frameCount = 64;
        split.interleaved.resize(128, 0.25f);
        split.timing.utcStartMs = QDateTime(QDate(2025, 1, 1), QTime(11, 59, 59, 999),
                                            QTimeZone::UTC).toMSecsSinceEpoch();
        QVERIFY(!writer.bufferBlock(split));
        QVERIFY(!writer.lastError().isEmpty());
        QCOMPARE(writer.bufferedIntervals(), 0);
        QCOMPARE(writer.bufferedInputLevels().nextFrame, quint64(0));
    }

    void continuousLevelsMatchDirectDspAcrossChannelsAndArchiveFlushes()
    {
        QTemporaryDir directory;
        const auto configuration = format();
        storage::TimeSeriesArchive archive(directory.path(), configuration);
        QVERIFY(archive.open());
        audio::BlockEnergyWriter writer(archive, 1, 2, 3);
        math::ZLevelDetector expected(configuration.sampleRate, configuration.pascalsPerFullScale);
        std::vector<float> selected;
        quint64 nextFrame = 0;
        for (std::size_t part = 0; part < 23; ++part) {
            audio::SampleBlock value = block(nextFrame);
            value.frameCount = 101 + part * 31;
            value.interleaved.resize(value.frameCount * 2);
            for (std::size_t frame = 0; frame < value.frameCount; ++frame) {
                const auto sample = static_cast<float>(0.5 * std::sin((nextFrame + frame) * 0.13));
                value.interleaved[frame * 2] = std::numeric_limits<float>::quiet_NaN();
                value.interleaved[frame * 2 + 1] = sample;
                selected.push_back(sample);
            }
            QVERIFY(writer.bufferBlock(value));
            nextFrame += value.frameCount;
            const auto live = writer.bufferedInputLevels();
            QCOMPARE(live.nextFrame, nextFrame);
            QCOMPARE(live.levels.energy.sampleCount, selected.size());
            QVERIFY(live.levels.valid);
            if (part % 5 == 0) {
                QVERIFY(writer.flush());
                QCOMPARE(writer.committedInputLevels().nextFrame, nextFrame);
                QCOMPARE(writer.committedInputLevels().levels.fastDb, live.levels.fastDb);
            }
        }
        expected.addSamples(selected.data(), selected.size());
        QVERIFY(writer.flush());
        const auto actual = writer.committedInputLevels().levels;
        const auto direct = expected.result();
        QCOMPARE(actual.fastDb, direct.fastDb);
        QCOMPARE(actual.slowDb, direct.slowDb);
        QCOMPARE(actual.fastMaximumDb, direct.fastMaximumDb);
        QCOMPARE(actual.slowMaximumDb, direct.slowMaximumDb);
        QCOMPARE(actual.energy.leqDb, direct.energy.leqDb);
        QCOMPARE(actual.energy.invalidSampleCount, std::size_t(0));
        for (const auto curve : {Weighting::A, Weighting::C}) {
            math::ZLevelDetector reference(configuration.sampleRate, configuration.pascalsPerFullScale, curve);
            reference.addSamples(selected.data(), selected.size());
            const auto weighted = reference.result();
            const auto metrics = archive.levelMetrics();
            const auto name = curve == Weighting::A ? QString("A") : QString("C");
            QVERIFY(metrics.value("weighted" + name + "Available").toBool());
            QVERIFY(std::abs(metrics.value("leq" + name + "Db").toDouble() - weighted.energy.leqDb) < 1e-12);
            QCOMPARE(metrics.value("fastMaximum" + name + "Db").toDouble(), weighted.fastMaximumDb);
            QCOMPARE(metrics.value("sampledPeak" + name + "Db").toDouble(), weighted.energy.peakDb);
        }
        QCOMPARE(writer.committedInputLevels().nextFrame, archive.recovery().nextSample);
        double storedEnergy = 0.0;
        quint64 storedSamples = 0;
        for (quint64 index = 0; index < archive.recovery().chunkCount; ++index) {
            for (const auto &interval : readChunk(directory.path(), index).intervals) {
                QVERIFY(interval.zTimeResponseAvailable);
                storedEnergy += interval.sumSquaredFullScale;
                storedSamples += interval.sampleCount;
            }
        }
        QCOMPARE(storedSamples, quint64(selected.size()));
        QVERIFY(std::abs(storedEnergy - actual.energy.sumSquaredFullScale) <
                1.0e-12 * actual.energy.sumSquaredFullScale);
        const auto finalInterval = readChunk(directory.path(), archive.recovery().chunkCount - 1).intervals.last();
        QCOMPARE(finalInterval.zFastSquaredFullScale, actual.fastSquaredFullScale);
        QCOMPARE(finalInterval.zSlowSquaredFullScale, actual.slowSquaredFullScale);
        QCOMPARE(finalInterval.zFastMaximumSquaredFullScale, actual.fastMaximumSquaredFullScale);
        QCOMPARE(finalInterval.zSlowMaximumSquaredFullScale, actual.slowMaximumSquaredFullScale);
        const double calibrationDb = 20 * std::log10(configuration.pascalsPerFullScale / 20e-6);
        QVERIFY(std::abs(10 * std::log10(finalInterval.zFastSquaredFullScale) + calibrationDb - direct.fastDb) < 1e-12);
    }

    void timingUncertaintyAloneDoesNotInventMissingSampleEnergy()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        audio::BlockEnergyWriter writer(archive, 0, 2);
        auto value = block(0);
        value.timing.flags = audio::SampleTiming::TimestampError;
        QVERIFY(writer.bufferBlock(value));
        QVERIFY(writer.bufferedInputLevels().levels.valid);
        QVERIFY(writer.flush());
        QCOMPARE(readChunk(directory.path()).intervals.first().quality, quint32(math::EnergyInterval::ClockUncertain));
        QCOMPARE(writer.committedInputLevels().levels.energy.sampleCount, std::size_t(2));
    }

    void callbackQueueToChannelEnergyToVerifiedArchive()
    {
        QTemporaryDir directory;
        const auto configuration = format();
        storage::TimeSeriesArchive archive(directory.path(), configuration);
        QVERIFY(archive.open());
        audio::BlockEnergyWriter writer(archive, 1, 2);
        audio::SampleBlockQueue queue(2, 2, 2);
        const auto input = block(0);
        QCOMPARE(queue.push(input.interleaved.data(), 2, input.timing), audio::SampleBlockQueue::PushResult::Accepted);
        QCOMPARE(queue.push(input.interleaved.data(), 2, block(2).timing), audio::SampleBlockQueue::PushResult::Accepted);
        QCOMPARE(queue.push(input.interleaved.data(), 2, block(4).timing), audio::SampleBlockQueue::PushResult::Full);
        audio::SampleBlock samples;
        while (queue.tryPop(samples))
            QVERIFY(writer.bufferBlock(samples));
        QCOMPARE(queue.push(input.interleaved.data(), 2, block(6).timing), audio::SampleBlockQueue::PushResult::Accepted);
        QVERIFY(queue.tryPop(samples));
        QVERIFY(writer.bufferBlock(samples));
        QCOMPARE(writer.bufferedIntervals(), 3);
        QCOMPARE(archive.recovery().chunkCount, 0);
        QCOMPARE(writer.bufferedInputLevels().nextFrame, quint64(8));
        QVERIFY(!writer.bufferedInputLevels().levels.valid);
        QVERIFY(std::isnan(writer.bufferedInputLevels().levels.fastDb));
        QCOMPARE(writer.committedInputLevels().nextFrame, quint64(0));
        QVERIFY(!writer.committedInputLevels().levels.valid);
        QVERIFY(writer.flush());
        QCOMPARE(writer.bufferedIntervals(), 0);
        QCOMPARE(archive.recovery().nextSample, 8);
        QCOMPARE(archive.recovery().missingSamples, 2);
        QCOMPARE(writer.committedInputLevels().nextFrame, quint64(8));
        QVERIFY(!writer.committedInputLevels().levels.valid);
        const auto chunk = readChunk(directory.path());
        double energy = 0;
        quint64 frames = 0;
        for (const auto &interval : chunk.intervals) {
            QCOMPARE(interval.peakFullScale, 0.5);
            QCOMPARE(interval.sumSquaredFullScale, 0.5);
            QCOMPARE(interval.invalidSampleCount, 0);
            energy += interval.sumSquaredFullScale;
            frames += interval.sampleCount;
        }
        QCOMPARE(frames + queue.statistics().droppedFrames, queue.statistics().nextFrame);
        const auto leq = 10.0 * std::log10(energy / frames) +
                         20.0 * std::log10(configuration.pascalsPerFullScale / 20e-6);
        QVERIFY(std::abs(leq - 93.97940008672037) < 1e-10);
        QVERIFY(chunk.intervals.last().quality & math::EnergyInterval::GapBefore);
        QVERIFY(chunk.intervals.last().quality & math::EnergyInterval::DeviceDiscontinuity);
        QVERIFY(chunk.intervals.first().zTimeResponseAvailable);
        QVERIFY(!chunk.intervals.last().zTimeResponseAvailable);
        QCOMPARE(chunk.intervals.last().zFastSquaredFullScale, 0.0);
    }

    void bufferedAndCommittedFrontiersAreSeparateAndBounded()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        audio::BlockEnergyWriter writer(archive, 0, 2, 2);
        QVERIFY(writer.bufferBlock(block(0)));
        QVERIFY(writer.bufferBlock(block(2)));
        QCOMPARE(writer.bufferedInputLevels().nextFrame, quint64(4));
        QVERIFY(writer.bufferedInputLevels().levels.valid);
        QCOMPARE(writer.committedInputLevels().nextFrame, quint64(0));
        QCOMPARE(writer.bufferedIntervals(), 2);
        QCOMPARE(archive.recovery().nextSample, 0);
        QVERIFY(writer.bufferBlock(block(4)));
        QCOMPARE(writer.bufferedIntervals(), 1);
        QCOMPARE(archive.recovery().nextSample, 4);
        QCOMPARE(writer.committedInputLevels().nextFrame, quint64(4));
        QCOMPARE(writer.committedInputLevels().levels.energy.sampleCount, std::size_t(4));
        QCOMPARE(writer.bufferedInputLevels().nextFrame, quint64(6));
        QCOMPARE(writer.bufferedInputLevels().levels.energy.sampleCount, std::size_t(6));
        QCOMPARE(readChunk(directory.path()).intervals.size(), 2);
        QVERIFY(writer.flush());
        QCOMPARE(archive.recovery().nextSample, 6);
        QCOMPARE(writer.committedInputLevels().nextFrame, quint64(6));
        QCOMPARE(writer.committedInputLevels().levels.fastDb, writer.bufferedInputLevels().levels.fastDb);
        QCOMPARE(readChunk(directory.path(), 1).intervals.size(), 1);
        QCOMPARE(readChunk(directory.path()).intervals.first().sumSquaredFullScale, 0.125);
    }

    void invalidInputDoesNotConsumeNewBlocks()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        audio::BlockEnergyWriter writer(archive, 0, 2);
        auto invalid = block(0);
        invalid.channelCount = 1;
        QVERIFY(!writer.bufferBlock(invalid));
        invalid = block(0); invalid.frameCount = 3;
        QVERIFY(!writer.bufferBlock(invalid));
        invalid = block(0); invalid.frameCount = 0;
        QVERIFY(!writer.bufferBlock(invalid));
        invalid = block(0); invalid.timing.flags = 0x80000000;
        QVERIFY(!writer.bufferBlock(invalid));
        invalid = block(0); invalid.timing.monotonicStartNs = -1;
        QVERIFY(!writer.bufferBlock(invalid));
        invalid = block(0); invalid.firstFrame = std::numeric_limits<quint64>::max();
        QVERIFY(!writer.bufferBlock(invalid));
        QCOMPARE(writer.bufferedIntervals(), 0);
        QVERIFY(writer.bufferBlock(block(0)));
        QVERIFY(!writer.bufferBlock(block(0)));
        QVERIFY(writer.flush());
    }

    void invalidSamplesAndSampledClippingArePreservedWithoutValidZeroSubstitution()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        audio::BlockEnergyWriter writer(archive, 0, 2);
        auto value = block(0);
        value.frameCount = 4;
        value.interleaved = {1, 0, std::numeric_limits<float>::quiet_NaN(), 0,
                             std::numeric_limits<float>::infinity(), 0, 0.5f, 0};
        QVERIFY(writer.bufferBlock(value));
        QVERIFY(writer.flush());
        const auto interval = readChunk(directory.path()).intervals.first();
        QCOMPARE(interval.sampleCount, 4);
        QCOMPARE(interval.invalidSampleCount, 2);
        QCOMPARE(interval.clippedSampleCount, 1);
        QCOMPARE(interval.sumSquaredFullScale, 1.25);
        QCOMPARE(interval.peakFullScale, 1.0);
        QVERIFY(!interval.zTimeResponseAvailable);
        QVERIFY(!writer.committedInputLevels().levels.valid);
        QVERIFY(std::isnan(writer.committedInputLevels().levels.fastDb));
        QCOMPARE(writer.committedInputLevels().levels.energy.invalidSampleCount, std::size_t(2));
    }

    void missingTimingAndNativePositionJumpsAreNeverPresentedAsContinuous()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        audio::BlockEnergyWriter writer(archive, 0, 2);
        QVERIFY(writer.bufferBlock(block(0)));
        auto jump = block(2);
        jump.timing.devicePosition = 200;
        QVERIFY(writer.bufferBlock(jump));
        QVERIFY(!writer.bufferedInputLevels().levels.valid);
        auto unknown = block(4);
        unknown.timing = {};
        QVERIFY(writer.bufferBlock(unknown));
        QVERIFY(writer.flush());
        const auto intervals = readChunk(directory.path()).intervals;
        QVERIFY(intervals[1].quality & math::EnergyInterval::DeviceDiscontinuity);
        QVERIFY(intervals[1].quality & math::EnergyInterval::ClockUncertain);
        QVERIFY(intervals[2].quality & math::EnergyInterval::ClockUncertain);
        QCOMPARE(intervals[2].utcStartMs, 0);
        QCOMPARE(archive.recovery().missingSamples, 0);
        QCOMPARE(archive.recovery().uncertainIntervals, 2);
    }

    void failedFlushRetainsBufferAndDoesNotConsumeNewBlock()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("archive");
        const auto blockedChunk = QDir(path).filePath("00000000000000000000.ofmts");
        storage::TimeSeriesArchive archive(path, format());
        QVERIFY(archive.open());
        audio::BlockEnergyWriter writer(archive, 0, 2, 1);
        QVERIFY(writer.bufferBlock(block(0)));
        const auto firstLevels = writer.bufferedInputLevels();
        QVERIFY(QDir().mkdir(blockedChunk));
        QVERIFY(!writer.bufferBlock(block(2)));
        QVERIFY(!writer.lastError().isEmpty());
        QCOMPARE(writer.bufferedIntervals(), 1);
        QCOMPARE(archive.recovery().chunkCount, 0);
        QCOMPARE(writer.committedInputLevels().nextFrame, quint64(0));
        QCOMPARE(writer.bufferedInputLevels().nextFrame, firstLevels.nextFrame);
        QCOMPARE(writer.bufferedInputLevels().levels.fastDb, firstLevels.levels.fastDb);
        QVERIFY(QDir().rmdir(blockedChunk));
        QVERIFY(writer.bufferBlock(block(2)));
        QCOMPARE(archive.recovery().nextSample, 2);
        QCOMPARE(writer.committedInputLevels().nextFrame, quint64(2));
        QCOMPARE(writer.committedInputLevels().levels.fastDb, firstLevels.levels.fastDb);
        QCOMPARE(writer.bufferedInputLevels().levels.energy.sampleCount, std::size_t(4));
        QVERIFY(writer.flush());
        QCOMPARE(archive.recovery().nextSample, 4);
        math::ZLevelDetector expected(48000, 2.0);
        const float samples[] = {0.25f, 0.25f, 0.25f, 0.25f};
        expected.addSamples(samples, 4);
        QCOMPARE(writer.committedInputLevels().levels.fastDb, expected.result().fastDb);
    }

    void recoveredArchiveCannotImplyUnprovenRuntimeContinuity()
    {
        QTemporaryDir directory;
        const auto configuration = format();
        {
            storage::TimeSeriesArchive archive(directory.path(), configuration);
            QVERIFY(archive.open());
            audio::BlockEnergyWriter writer(archive, 0, 2);
            QVERIFY(writer.bufferBlock(block(0)));
            QVERIFY(writer.flush());
        }
        storage::TimeSeriesArchive reopened(directory.path(), configuration);
        QVERIFY(reopened.open());
        audio::BlockEnergyWriter writer(reopened, 0, 2);
        QCOMPARE(writer.committedInputLevels().nextFrame, quint64(2));
        QVERIFY(!writer.committedInputLevels().levels.valid);
        QVERIFY(std::isnan(writer.committedInputLevels().levels.fastDb));
        QVERIFY(!writer.bufferBlock(block(0)));
        QVERIFY(writer.bufferBlock(block(2)));
        QVERIFY(writer.flush());
        const auto interval = readChunk(directory.path(), 1).intervals.first();
        QVERIFY(interval.quality & math::EnergyInterval::ClockUncertain);
        QVERIFY(interval.quality & math::EnergyInterval::DeviceDiscontinuity);
        QVERIFY(!interval.zTimeResponseAvailable);
        QVERIFY(!writer.committedInputLevels().levels.valid);
        QCOMPARE(writer.committedInputLevels().levels.energy.sampleCount, std::size_t(2));
    }

    void requiresAnOpenedArchiveAndValidChannelConfiguration()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, audio::BlockEnergyWriter(archive, 0, 2));
        QVERIFY(archive.open());
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, audio::BlockEnergyWriter(archive, 0, 0));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, audio::BlockEnergyWriter(archive, 2, 2));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, audio::BlockEnergyWriter(archive, 0, 2, 0));
    }

    void destroyingABufferedWriterCannotPretendItsDataWasCommitted()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        {
            audio::BlockEnergyWriter writer(archive, 0, 2);
            QVERIFY(writer.bufferBlock(block(0)));
            QTest::ignoreMessage(QtWarningMsg,
                                 QRegularExpression(".*uncommitted intervals.*NOT recorded.*"));
        }
        QCOMPARE(archive.recovery().chunkCount, 0);
        QCOMPARE(archive.recovery().nextSample, 0);
        QVERIFY(QDir(directory.path()).entryList({"*.ofmts"}, QDir::Files).isEmpty());
    }
};

QTEST_GUILESS_MAIN(BlockEnergyWriterTest)
#include "tst_blockenergywriter.moc"
