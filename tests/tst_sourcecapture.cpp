#include <QtTest>
#include <QTemporaryDir>

#include <cstring>
#include <memory>
#include <stdexcept>
#include <thread>

#include "inputdevice.h"
#include "measurement/capture/sourcecapture.h"
#include "measurement/capture/blockenergywriter.h"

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
