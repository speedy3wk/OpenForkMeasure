#include <QtTest>
#include <QTemporaryDir>
#include <QDir>
#include <QElapsedTimer>
#include <QCryptographicHash>
#include <QJsonDocument>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <limits>
#include <stdexcept>
#include <thread>

#include "inputdevice.h"
#include "common/wavfile.h"
#include "audio/inputstreamregistry.h"
#include "audio/stream.h"
#include "measurement/capture/sourcecapture.h"
#include "measurement/capture/blockenergywriter.h"
#include "measurement/capture/sourcearchiveconsumer.h"
#include "audio/plugins/wasapiinputtiming.h"
#include "audio/plugins/alsainputtiming.h"
#include "audio/plugins/androidinputtiming.h"
#include "audio/plugins/asiosampleformat.h"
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

QJsonObject eventProfile(const QString &metric, double limit)
{
    return {{"id", "custom"}, {"revision", 2}, {"source", "test threshold"},
            {"assessmentRules", QJsonArray{QJsonObject{{"id", "event-rule"}, {"metric", metric},
                {"limitDb", limit}, {"comparison", "less-or-equal"}}}}};
}

QVector<QJsonObject> eventClips(const QString &directory)
{
    QVector<QJsonObject> result;
    const QDir root(directory);
    for (const auto &name : root.entryList({"event-*.ofmea"}, QDir::Files, QDir::Name)) {
        QFile file(root.filePath(name));
        if (file.open(QIODevice::ReadOnly))
            result.append(QJsonDocument::fromJson(file.readAll()).object());
    }
    std::sort(result.begin(), result.end(), [](const auto &left, const auto &right) {
        return left.value("firstSample").toString().toULongLong() <
               right.value("firstSample").toString().toULongLong();
    });
    return result;
}

SampleTiming eventTiming(quint64 frame, unsigned int rate)
{
    SampleTiming timing;
    timing.flags = SampleTiming::DevicePositionValid | SampleTiming::MonotonicTimeValid | SampleTiming::UtcTimeValid;
    timing.devicePosition = frame;
    timing.monotonicStartNs = 1000000000 + qint64(frame * 1000000000ULL / rate);
    timing.utcStartMs = 1735689600000 + qint64(frame * 1000ULL / rate);
    return timing;
}

} // namespace

class SourceCaptureTest : public QObject
{
    Q_OBJECT

private slots:
    void eventAudioUsesTheExistingSelectedInputAndRawSamples()
    {
        QTemporaryDir directory;
        auto format = inputFormat();
        format.sampleRate = 8000;
        auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), format, 1, 4000, 4);
        TimeSeriesArchive archive(directory.path(), {QUuid::createUuid(), QUuid::createUuid(), 8000, 2.0});
        QVERIFY(archive.open());
        const SourceEventAudioRequest event{eventProfile("sampledPeakCDb", 90), {},
                                            std::make_shared<EventAudioBudget>(1024 * 1024)};
        SourceArchiveConsumer consumer(capture, archive, 128, std::nullopt, 1, true, QTimeZone::UTC, event);
        std::vector<float> selected;
        quint64 frame = 0;
        for (int block = 0; block < 52; ++block) {
            std::vector<float> samples(4000 * 2);
            for (std::size_t i = 0; i < 4000; ++i) {
                const auto amplitude = block >= 24 && block < 26 ? 0.8 : 0.1;
                const auto value = float(amplitude * std::sin(2 * std::acos(-1.0) * (frame + i) / 8));
                samples[2 * i] = 0.95f;
                samples[2 * i + 1] = value;
                selected.push_back(value);
            }
            capture->accept(reinterpret_cast<const char *>(samples.data()),
                            qint64(samples.size() * sizeof(float)), eventTiming(frame, format.sampleRate));
            frame += 4000;
            QVERIFY2(consumer.drain(), qPrintable(consumer.lastError()));
        }
        capture->finish(SourceCapture::State::Stopped);
        QVERIFY2(consumer.drain(), qPrintable(consumer.lastError()));
        QVERIFY(consumer.status().inputComplete);
        QCOMPARE(consumer.status().eventAudio.value("state").toString(), "stopped");
        const auto saved = eventClips(directory.path());
        QCOMPARE(saved.size(), 1);
        const auto clip = saved.first();
        QCOMPARE(clip.value("state").toString(), "complete");
        QCOMPARE(clip.value("sourceId").toString(), capture->sourceId().toString(QUuid::WithoutBraces));
        QCOMPARE(clip.value("channel").toInt(), 1);
        const auto first = clip.value("firstSample").toString().toULongLong();
        const auto end = clip.value("endSample").toString().toULongLong();
        QVERIFY(first < end && end <= selected.size());
        WavFile reader;
        QVERIFY(reader.load(QDir(directory.path()).filePath(clip.value("audioFile").toString())));
        QCOMPARE(reader.sampleRate(), 8000);
        for (quint64 i = first; i < end; ++i)
            QCOMPARE(reader.nextSample(false), selected[i]);
    }

    void eventSlidingLeqSeesEverySecondInsideOneInputBlock()
    {
        QTemporaryDir directory;
        auto format = inputFormat();
        format.sampleRate = 8000;
        const auto count = quint64(format.sampleRate) * 61;
        std::vector<float> mono(count);
        std::vector<float> interleaved(count * 2);
        for (quint64 i = 0; i < count; ++i) {
            mono[i] = i < quint64(format.sampleRate) * 60 ?
                float(0.8 * std::sin(2 * std::acos(-1.0) * i / 8)) : 0.0f;
            interleaved[i * 2 + 1] = mono[i];
        }
        LevelDetector reference(format.sampleRate, 2.0, Weighting::A);
        QVERIFY(reference.setShortLeqWindowMinutes(1));
        reference.addSamples(mono.data(), format.sampleRate * 60);
        const auto atSixty = reference.shortLeqDb();
        reference.addSamples(mono.data() + format.sampleRate * 60, format.sampleRate);
        const auto atSixtyOne = reference.shortLeqDb();
        QVERIFY(atSixty > atSixtyOne);
        const auto threshold = (atSixty + atSixtyOne) / 2;
        auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), format, 1, count, 2);
        TimeSeriesArchive archive(directory.path(), {QUuid::createUuid(), QUuid::createUuid(), 8000, 2.0});
        QVERIFY(archive.open());
        const SourceEventAudioRequest event{eventProfile("shortLeqADb", threshold), {},
                                            std::make_shared<EventAudioBudget>(1024 * 1024)};
        SourceArchiveConsumer consumer(capture, archive, 128, std::nullopt, 1, true, QTimeZone::UTC, event);
        capture->accept(reinterpret_cast<const char *>(interleaved.data()),
                        qint64(interleaved.size() * sizeof(float)), eventTiming(0, format.sampleRate));
        capture->finish(SourceCapture::State::Stopped);
        QVERIFY2(consumer.drain(), qPrintable(consumer.lastError()));
        QVERIFY(consumer.status().inputComplete);
        const auto saved = eventClips(directory.path());
        QCOMPARE(saved.size(), 1);
        QCOMPARE(saved.first().value("triggerSample").toString(), QString::number(quint64(format.sampleRate) * 60));
        QCOMPARE(saved.first().value("state").toString(), "partial");
    }

    void eventClockTriggersEachCompletedWindowInsideOneInputBlock()
    {
        QTemporaryDir directory;
        auto format = inputFormat();
        format.sampleRate = 8;
        const auto count = quint64(format.sampleRate) * 3610;
        std::vector<float> samples(count * 2);
        for (quint64 i = 0; i < count; ++i)
            samples[i * 2 + 1] = i % 2 ? 0.5f : -0.5f;
        auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), format, 1, count, 2);
        TimeSeriesArchive archive(directory.path(), {QUuid::createUuid(), QUuid::createUuid(), 8, 2.0});
        QVERIFY(archive.open());
        const SourceEventAudioRequest event{eventProfile("clock30mA", -200), {},
                                            std::make_shared<EventAudioBudget>(1024 * 1024)};
        SourceArchiveConsumer consumer(capture, archive, 128, std::nullopt, 1, true, QTimeZone::UTC, event);
        capture->accept(reinterpret_cast<const char *>(samples.data()),
                        qint64(samples.size() * sizeof(float)), eventTiming(0, format.sampleRate));
        capture->finish(SourceCapture::State::Stopped);
        QVERIFY2(consumer.drain(), qPrintable(consumer.lastError()));
        QVERIFY(consumer.status().inputComplete);
        QCOMPARE(consumer.status().eventAudio.value("state").toString(), "stopped");
        const auto saved = eventClips(directory.path());
        QCOMPARE(saved.size(), 2);
        QCOMPARE(saved.at(0).value("firstSample").toString(), "14320");
        QCOMPARE(saved.at(0).value("triggerSample").toString(), "14400");
        QCOMPARE(saved.at(0).value("endSample").toString(), "14480");
        QCOMPARE(saved.at(1).value("firstSample").toString(), "28720");
        QCOMPARE(saved.at(1).value("triggerSample").toString(), "28800");
        QCOMPARE(saved.at(1).value("endSample").toString(), "28880");
    }

    void delayedClockDecisionSharesTheClosedPeakClip()
    {
        QTemporaryDir directory;
        auto format = inputFormat();
        format.sampleRate = 8;
        const quint64 count = quint64(format.sampleRate) * 3612;
        std::vector<float> mono(count);
        std::vector<float> interleaved(count * 2);
        for (quint64 i = 0; i < count; ++i) {
            const auto amplitude = i >= 28704 && i < 28712 ? 0.8f : 0.1f;
            mono[i] = i % 2 ? amplitude : -amplitude;
            interleaved[i * 2 + 1] = mono[i];
        }
        LevelDetector detector(format.sampleRate, 2.0, Weighting::C);
        double high = 0, after = 0;
        for (quint64 frame = 0; frame < 28720; frame += format.sampleRate) {
            EnergyAccumulator block(format.sampleRate, 2.0);
            detector.addSamples(mono.data() + frame, format.sampleRate, &block);
            if (frame == 28704)
                high = block.result().peakFullScale;
            if (frame == 28712)
                after = block.result().peakFullScale;
        }
        QVERIFY(high > after);
        const auto threshold = EnergyAccumulator::levelFromMeanSquare(
            (high * high + after * after) / 2, 2.0);
        auto profile = eventProfile("sampledPeakCDb", threshold);
        auto rules = profile.value("assessmentRules").toArray();
        rules.append(QJsonObject{{"id", "clock"}, {"metric", "clock30mA"},
                                 {"limitDb", -200}, {"comparison", "less-or-equal"}});
        profile["assessmentRules"] = rules;
        auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), format, 1, count, 2);
        TimeSeriesArchive archive(directory.path(), {QUuid::createUuid(), QUuid::createUuid(), 8, 2.0});
        QVERIFY(archive.open());
        const SourceEventAudioRequest event{profile, {}, std::make_shared<EventAudioBudget>(1024 * 1024)};
        SourceArchiveConsumer consumer(capture, archive, 128, std::nullopt, 1, true, QTimeZone::UTC, event);
        auto timing = eventTiming(0, format.sampleRate);
        timing.utcStartMs += 125;
        capture->accept(reinterpret_cast<const char *>(interleaved.data()),
                        qint64(interleaved.size() * sizeof(float)), timing);
        capture->finish(SourceCapture::State::Stopped);
        QVERIFY2(consumer.drain(), qPrintable(consumer.lastError()));
        QVERIFY(consumer.status().inputComplete);
        QCOMPARE(consumer.status().eventAudio.value("state").toString(), "stopped");
        const auto saved = eventClips(directory.path());
        QCOMPARE(saved.size(), 2);
        QCOMPARE(saved.at(0).value("endSample").toString(), "28800");
        QCOMPARE(saved.at(1).value("firstSample"), saved.at(0).value("endSample"));
        QCOMPARE(saved.at(1).value("triggerSample").toString(), "28799");
        QCOMPARE(saved.at(0).value("nextClipId"), saved.at(1).value("id"));
        const auto references = saved.first().value("triggerReferences").toArray();
        QCOMPARE(references.size(), 2);
        QCOMPARE(references.last().toObject().value("ruleId").toString(), "clock");
        QVERIFY(references.last().toObject().value("decisionWithinAudio").toBool());
    }

    void eventAudioReportsTrailingQueueLossAndSourceChanges_data()
    {
        QTest::addColumn<int>("state");
        QTest::addColumn<bool>("overflow");
        QTest::newRow("trailing-overflow") << int(SourceCapture::State::Stopped) << true;
        QTest::newRow("source-changed") << int(SourceCapture::State::SourceChanged) << false;
        QTest::newRow("invalid-input") << int(SourceCapture::State::InvalidInput) << false;
    }

    void eventAudioReportsTrailingQueueLossAndSourceChanges()
    {
        QFETCH(int, state);
        QFETCH(bool, overflow);
        QTemporaryDir directory;
        auto format = inputFormat();
        format.sampleRate = 8000;
        auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), format, 1, 8000, 2);
        TimeSeriesArchive archive(directory.path(), {QUuid::createUuid(), QUuid::createUuid(), 8000, 2.0});
        QVERIFY(archive.open());
        const SourceEventAudioRequest event{eventProfile("sampledPeakCDb", -100), {},
                                            std::make_shared<EventAudioBudget>(1024 * 1024)};
        SourceArchiveConsumer consumer(capture, archive, 128, std::nullopt, 1, true, QTimeZone::UTC, event);
        std::vector<float> samples(16000);
        for (std::size_t i = 0; i < 8000; ++i)
            samples[2 * i + 1] = float(0.5 * std::sin(2 * std::acos(-1.0) * i / 8));
        for (int i = 0; i < (overflow ? 3 : 1); ++i)
            capture->accept(reinterpret_cast<const char *>(samples.data()),
                            qint64(samples.size() * sizeof(float)), eventTiming(quint64(i) * 8000, 8000));
        capture->finish(static_cast<SourceCapture::State>(state));
        QVERIFY2(consumer.drain(), qPrintable(consumer.lastError()));
        QVERIFY(!consumer.status().inputComplete);
        QCOMPARE(consumer.status().eventAudio.value("state").toString(), "incomplete");
        QVERIFY(!consumer.status().eventAudio.value("error").toString().isEmpty());
        const auto saved = eventClips(directory.path());
        QCOMPARE(saved.size(), 1);
        QCOMPARE(saved.first().value("state").toString(), "partial");
    }

    void eventAudioBudgetFailureDoesNotDiscardLevelData()
    {
        QTemporaryDir directory;
        auto format = inputFormat();
        format.sampleRate = 8000;
        auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), format, 1, 8000, 2);
        TimeSeriesArchive archive(directory.path(), {QUuid::createUuid(), QUuid::createUuid(), 8000, 2.0});
        QVERIFY(archive.open());
        const SourceEventAudioRequest event{eventProfile("sampledPeakCDb", -100), {},
                                            std::make_shared<EventAudioBudget>(44 + 100 * sizeof(float))};
        SourceArchiveConsumer consumer(capture, archive, 128, std::nullopt, 1, true, QTimeZone::UTC, event);
        std::vector<float> samples(16000);
        for (std::size_t i = 0; i < 8000; ++i)
            samples[2 * i + 1] = float(0.5 * std::sin(2 * std::acos(-1.0) * i / 8));
        capture->accept(reinterpret_cast<const char *>(samples.data()),
                        qint64(samples.size() * sizeof(float)), eventTiming(0, 8000));
        capture->finish(SourceCapture::State::Stopped);
        QVERIFY2(consumer.drain(), qPrintable(consumer.lastError()));
        QVERIFY(consumer.status().inputComplete);
        QCOMPARE(consumer.status().committedNextFrame, quint64(8000));
        QCOMPARE(consumer.status().eventAudio.value("state").toString(), "budget-exhausted");
        const auto saved = eventClips(directory.path());
        QCOMPARE(saved.size(), 1);
        QCOMPARE(saved.first().value("state").toString(), "partial");
        QCOMPARE(saved.first().value("endSample").toString(), "100");
    }

    void eventAudioIsNotDuplicatedAfterArchiveFlushRetry()
    {
        QTemporaryDir directory;
        auto format = inputFormat();
        format.sampleRate = 8000;
        auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), format, 1, 1000, 4);
        TimeSeriesArchive archive(directory.path(), {QUuid::createUuid(), QUuid::createUuid(), 8000, 2.0});
        QVERIFY(archive.open());
        const SourceEventAudioRequest event{eventProfile("sampledPeakCDb", -100), {},
                                            std::make_shared<EventAudioBudget>(1024 * 1024)};
        SourceArchiveConsumer consumer(capture, archive, 1, std::nullopt, 1, true, QTimeZone::UTC, event);
        std::vector<float> samples(2000);
        for (std::size_t i = 0; i < 1000; ++i)
            samples[2 * i + 1] = float(0.5 * std::sin(2 * std::acos(-1.0) * i / 8));
        for (int i = 0; i < 2; ++i)
            capture->accept(reinterpret_cast<const char *>(samples.data()),
                            qint64(samples.size() * sizeof(float)), eventTiming(quint64(i) * 1000, 8000));
        capture->finish(SourceCapture::State::Stopped);
        const auto blocked = directory.filePath("00000000000000000000.ofmts");
        QVERIFY(QDir().mkdir(blocked));
        QVERIFY(!consumer.drain());
        QVERIFY(!consumer.status().finished);
        QVERIFY(QDir().rmdir(blocked));
        QVERIFY2(consumer.drain(), qPrintable(consumer.lastError()));
        QVERIFY(consumer.status().inputComplete);
        const auto saved = eventClips(directory.path());
        QCOMPARE(saved.size(), 1);
        QCOMPARE(saved.first().value("firstSample").toString(), "0");
        QCOMPARE(saved.first().value("endSample").toString(), "2000");
        QCOMPARE(saved.first().value("triggerReferences").toArray().first().toObject().value("crossings").toInt(), 1);
        WavFile reader;
        QVERIFY(reader.load(QDir(directory.path()).filePath(saved.first().value("audioFile").toString())));
        for (int i = 0; i < 2000; ++i)
            QCOMPARE(reader.nextSample(false), samples[2 * (i % 1000) + 1]);
    }

    void sustainedEightPointCapture_data()
    {
        QTest::addColumn<bool>("eventEnabled");
        QTest::newRow("level-only") << false;
        QTest::newRow("with-event-audio") << true;
    }

    void sustainedEightPointCapture()
    {
        QFETCH(bool, eventEnabled);
        QTemporaryDir directory;
        struct Pipeline {
            std::shared_ptr<SourceCapture> capture;
            std::unique_ptr<TimeSeriesArchive> archive;
            std::unique_ptr<SourceArchiveConsumer> consumer;
        };
        std::vector<std::unique_ptr<Pipeline>> pipelines;
        const auto sessionId = QUuid::createUuid();
        const auto budget = std::make_shared<EventAudioBudget>(1024ULL * 1024 * 1024);
        auto format = inputFormat();
        const SourceEventAudioRequest event{eventProfile("sampledPeakCDb", 90), {}, budget};
        for (int i = 0; i < 8; ++i) {
            auto pipeline = std::make_unique<Pipeline>();
            pipeline->capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), format, 1, 480, 2);
            pipeline->archive = std::make_unique<TimeSeriesArchive>(directory.filePath(QString::number(i)),
                TimeSeriesFormat{sessionId, QUuid::createUuid(), format.sampleRate, 2.0});
            QVERIFY(pipeline->archive->open());
            pipeline->consumer = std::make_unique<SourceArchiveConsumer>(pipeline->capture, *pipeline->archive,
                128, std::nullopt, 1, true, QTimeZone::UTC,
                eventEnabled ? std::optional<SourceEventAudioRequest>(event) : std::nullopt);
            pipelines.push_back(std::move(pipeline));
        }
        std::vector<float> samples(960);
        for (int i = 0; i < 480; ++i)
            samples[2 * i + 1] = float(0.5 * std::sin(2 * std::acos(-1.0) * i / 48));
        constexpr quint64 blocks = 7000;
        constexpr quint64 frames = blocks * 480;
        QElapsedTimer timer;
        timer.start();
        for (quint64 block = 0; block < blocks; ++block) {
            const auto timing = eventTiming(block * 480, format.sampleRate);
            for (const auto &pipeline : pipelines) {
                pipeline->capture->accept(reinterpret_cast<const char *>(samples.data()),
                                          qint64(samples.size() * sizeof(float)), timing);
                QVERIFY2(pipeline->consumer->drain(1), qPrintable(pipeline->consumer->lastError()));
            }
        }
        for (const auto &pipeline : pipelines) {
            pipeline->capture->finish(SourceCapture::State::Stopped);
            QVERIFY2(pipeline->consumer->drain(), qPrintable(pipeline->consumer->lastError()));
            QVERIFY(pipeline->consumer->status().inputComplete);
            QCOMPARE(pipeline->consumer->status().committedNextFrame, frames);
            if (eventEnabled) {
                QCOMPARE(pipeline->consumer->status().eventAudio.value("state").toString(), "stopped");
                QCOMPARE(pipeline->consumer->status().eventAudio.value("completedClips").toString(), "2");
            }
        }
        qInfo() << "Eight points, 48 kHz, 70 seconds:" << timer.elapsed() << "ms; event audio:" << eventEnabled;
        if (eventEnabled)
            QCOMPARE(budget->audioUsed(), quint64(8) * (2 * 44 + frames * sizeof(float)));
    }

    void completeHalfHourTriggersWithTenSecondsOfContext()
    {
        QTemporaryDir directory;
        auto format = inputFormat();
        format.sampleRate = 4000;
        const auto sourceId = QUuid::createUuid();
        auto capture = std::make_shared<SourceCapture>(sourceId, snapshot(), format, 1, 400, 2);
        TimeSeriesArchive archive(directory.path(), {QUuid::createUuid(), QUuid::createUuid(), 4000, 2.0});
        QVERIFY(archive.open());
        const SourceEventAudioRequest event{eventProfile("clock30mA", 90), {},
                                            std::make_shared<EventAudioBudget>(1024 * 1024)};
        SourceArchiveConsumer consumer(capture, archive, 128, std::nullopt, 1, true, QTimeZone::UTC, event);
        std::vector<float> samples(800);
        for (int i = 0; i < 400; ++i)
            samples[2 * i + 1] = float(0.5 * std::sin(2 * std::acos(-1.0) * i / 4));

        constexpr quint64 frames = 4000 * 1800;
        for (quint64 first = 0; first < frames; first += 400) {
            capture->accept(reinterpret_cast<const char *>(samples.data()),
                            qint64(samples.size() * sizeof(float)), eventTiming(first, format.sampleRate));
            QVERIFY2(consumer.drain(1), qPrintable(consumer.lastError()));
        }
        capture->finish(SourceCapture::State::Stopped);
        QVERIFY2(consumer.drain(), qPrintable(consumer.lastError()));
        QVERIFY(consumer.status().inputComplete);
        QCOMPARE(consumer.status().committedNextFrame, frames);
        QCOMPARE(consumer.status().eventAudio.value("state").toString(), "stopped");

        QJsonObject levels;
        QString error;
        QVERIFY2(archive.profileLevels(QTimeZone::UTC, levels, error), qPrintable(error));
        const auto clock = levels.value("clock30mA").toObject();
        QVERIFY(clock.value("valid").toBool());
        QVERIFY(clock.value("complete").toBool());
        QCOMPARE(clock.value("currentObservedSeconds").toDouble(), 1800.0);
        const auto expectedDb = 20 * std::log10((0.5 * 2.0 / std::sqrt(2.0)) / 20e-6);
        QVERIFY(std::abs(clock.value("currentDb").toDouble() - expectedDb) < 0.02);

        const auto saved = eventClips(directory.path());
        QCOMPARE(saved.size(), 1);
        const auto clip = saved.first();
        QCOMPARE(clip.value("state").toString(), "partial");
        QCOMPARE(clip.value("firstSample").toString(), QString::number(frames - 40000));
        QCOMPARE(clip.value("triggerSample").toString(), QString::number(frames));
        QCOMPARE(clip.value("endSample").toString(), QString::number(frames));
        QCOMPARE(clip.value("actualPreRollFrames").toString(), "40000");
        const auto reference = clip.value("triggerReferences").toArray().first().toObject();
        QCOMPARE(reference.value("metric").toString(), "clock30mA");
        QCOMPARE(reference.value("clockFirstSample").toString(), "0");
    }

    void distinctMeasurementSourcesArchiveTheSameNativeInput()
    {
        QTemporaryDir directory;
        InputDevice firstInput(nullptr), secondInput(nullptr);
        SourceCaptureGroup firstGroup, secondGroup;
        InputDevice *nativeInput = nullptr;
        int opens = 0, closes = 0;
        audio::InputStreamRegistry registry;
        const auto open = [&](InputDevice *endpoint, const audio::Format &format) {
            ++opens;
            nativeInput = endpoint;
            endpoint->open(QIODevice::WriteOnly);
            auto *stream = new audio::Stream(format);
            connect(stream, &audio::Stream::closeMe, stream, [&, endpoint, stream]() {
                ++closes;
                endpoint->close();
                delete stream;
            });
            return stream;
        };
        auto *firstStream = registry.open("same-device", &firstInput, inputFormat(), open);
        auto *secondStream = registry.open("same-device", &secondInput, inputFormat(), open);
        QVERIFY(firstStream);
        QVERIFY(secondStream);
        QCOMPARE(opens, 1);
        const auto firstId = QUuid::createUuid(), secondId = QUuid::createUuid();
        const QJsonObject firstSnapshot{{"gain", 12}, {"dataChanel", 0}, {"deviceId", "same-device"}};
        const QJsonObject secondSnapshot{{"gain", -6}, {"dataChanel", 1}, {"deviceId", "same-device"}};
        auto firstCapture = firstGroup.begin(firstId, firstSnapshot, firstStream->format(), 0, 2, 4);
        auto secondCapture = secondGroup.begin(secondId, secondSnapshot, secondStream->format(), 1, 2, 4);
        firstInput.setPacketCallback([&](const char *bytes, qint64 count, const audio::InputTiming &timing) {
            firstGroup.accept(bytes, count, timing);
        });
        secondInput.setPacketCallback([&](const char *bytes, qint64 count, const audio::InputTiming &timing) {
            secondGroup.accept(bytes, count, timing);
        });
        QByteArray firstAnalysis, secondAnalysis;
        firstInput.setCallback([&](const char *bytes, qint64 count) { firstAnalysis.append(bytes, count); });
        secondInput.setCallback([&](const char *bytes, qint64 count) { secondAnalysis.append(bytes, count); });
        TimeSeriesArchive firstArchive(directory.filePath("first"), {QUuid::createUuid(), QUuid::createUuid(), 48000, 2.0});
        TimeSeriesArchive secondArchive(directory.filePath("second"), {QUuid::createUuid(), QUuid::createUuid(), 48000, 2.0});
        QVERIFY(firstArchive.open());
        QVERIFY(secondArchive.open());
        SourceArchiveConsumer firstConsumer(firstCapture, firstArchive);
        SourceArchiveConsumer secondConsumer(secondCapture, secondArchive);
        const float samples[] = {0.25f, 0.5f, -0.5f, -0.25f};
        const QByteArray bytes(reinterpret_cast<const char *>(samples), sizeof(samples));
        auto timing = audio::wasapiInputTiming(100, 1000000, false, false);
        QCOMPARE(nativeInput->writePacket(bytes.constData(), bytes.size(), timing), qint64(bytes.size()));
        QVERIFY(firstGroup.end(firstCapture));
        firstStream->close();
        QVERIFY(firstConsumer.drain());
        QVERIFY(firstConsumer.status().inputComplete);
        timing.devicePosition += 2;
        QCOMPARE(nativeInput->writePacket(bytes.constData(), bytes.size(), timing), qint64(bytes.size()));
        QVERIFY(secondGroup.end(secondCapture));
        QVERIFY(secondConsumer.drain());
        QVERIFY(secondConsumer.status().inputComplete);
        QCOMPARE(firstAnalysis, bytes);
        QCOMPARE(secondAnalysis, bytes + bytes);
        QCOMPARE(firstArchive.sourceStart()->sourceId, firstId);
        QCOMPARE(secondArchive.sourceStart()->sourceId, secondId);
        QCOMPARE(firstArchive.sourceStart()->sourceSnapshot, firstSnapshot);
        QCOMPARE(secondArchive.sourceStart()->sourceSnapshot, secondSnapshot);
        QCOMPARE(firstConsumer.status().committedLevels.levels.energy.sumSquaredFullScale, 0.3125);
        QCOMPARE(secondConsumer.status().committedLevels.levels.energy.sumSquaredFullScale, 0.625);
        QCOMPARE(firstArchive.recovery().nextSample, quint64(2));
        QCOMPARE(secondArchive.recovery().nextSample, quint64(4));
        TimeSeriesChunk firstChunk, secondChunk;
        QString error;
        QVERIFY(TimeSeriesArchive::readChunk(directory.filePath("first/00000000000000000000.ofmts"), firstChunk, error));
        QVERIFY(TimeSeriesArchive::readChunk(directory.filePath("second/00000000000000000000.ofmts"), secondChunk, error));
        QCOMPARE(firstChunk.intervals.first().monotonicStartNs, timing.monotonicStartNs);
        QCOMPARE(secondChunk.intervals.first().monotonicStartNs, timing.monotonicStartNs);
        QCOMPARE(closes, 0);
        secondStream->close();
        QTRY_COMPARE(closes, 1);
        QCOMPARE(opens, 1);
    }

    void parallelSourceAttachmentsKeepAnalysisAndArchiveJobsIndependent()
    {
        QTemporaryDir directory;
        const auto sourceId = QUuid::createUuid();
        SourceCaptureGroup group;
        auto first = group.begin(sourceId, snapshot(), inputFormat(), 1, 2, 4);
        auto second = group.begin(sourceId, snapshot(), inputFormat(), 1, 2, 4);
        QVERIFY(first != second);
        TimeSeriesArchive firstArchive(directory.filePath("first"), {QUuid::createUuid(), QUuid::createUuid(), 48000, 2.0});
        TimeSeriesArchive secondArchive(directory.filePath("second"), {QUuid::createUuid(), QUuid::createUuid(), 48000, 4.0});
        QVERIFY(firstArchive.open());
        QVERIFY(secondArchive.open());
        SourceArchiveConsumer firstConsumer(first, firstArchive, 2, FieldCheckConfiguration{});
        SourceArchiveConsumer secondConsumer(second, secondArchive);
        InputDevice input(nullptr);
        QByteArray analysis;
        input.setPacketCallback([&](const char *bytes, qint64 count, const audio::InputTiming &timing) {
            group.accept(bytes, count, timing);
        });
        input.setCallback([&](const char *bytes, qint64 count) { analysis.append(bytes, count); });
        QVERIFY(input.open(QIODevice::WriteOnly | QIODevice::Unbuffered));
        const float samples[] = {0, 0.25f, 0, -0.5f};
        auto timing = audio::wasapiInputTiming(100, 1000000, false, false);
        QCOMPARE(input.writePacket(reinterpret_cast<const char *>(samples), sizeof(samples), timing), qint64(sizeof(samples)));
        QVERIFY(group.end(first));
        QVERIFY(group.end(first));
        timing.devicePosition += 2;
        QCOMPARE(input.writePacket(reinterpret_cast<const char *>(samples), sizeof(samples), timing), qint64(sizeof(samples)));
        QVERIFY(firstConsumer.drain());
        QVERIFY(firstConsumer.status().finished);
        QVERIFY(firstConsumer.status().inputComplete);
        QCOMPARE(second->state(), SourceCapture::State::Running);
        group.finishAll(SourceCapture::State::Stopped);
        QVERIFY(secondConsumer.drain());
        QVERIFY(secondConsumer.status().inputComplete);
        QCOMPARE(analysis, QByteArray(reinterpret_cast<const char *>(samples), sizeof(samples)).repeated(2));
        QCOMPARE(firstArchive.closure()->observedFrames, quint64(2));
        QCOMPARE(secondArchive.closure()->observedFrames, quint64(4));
        QCOMPARE(firstConsumer.status().committedLevels.levels.energy.sumSquaredFullScale, 0.3125);
        QCOMPARE(secondConsumer.status().committedLevels.levels.energy.sumSquaredFullScale, 0.625);
        QCOMPARE(firstArchive.sourceStart()->sourceId, sourceId);
        QCOMPARE(secondArchive.sourceStart()->sourceId, sourceId);
        QVERIFY(firstArchive.format().sessionId != secondArchive.format().sessionId);
        QVERIFY(firstArchive.fieldCheck());
        QVERIFY(!secondArchive.fieldCheck());
        QVERIFY(firstConsumer.status().fieldCheck->persisted);
    }

    void aSlowParallelConsumerCannotHideItsLossInAnotherJob()
    {
        SourceCaptureGroup group;
        const auto id = QUuid::createUuid();
        auto slow = group.begin(id, snapshot(), inputFormat(), 1, 1, 2);
        auto fast = group.begin(id, snapshot(), inputFormat(), 1, 1, 2);
        const float samples[] = {0, 0.25f};
        SampleBlock block;
        for (quint64 frame = 0; frame < 5; ++frame) {
            group.accept(reinterpret_cast<const char *>(samples), sizeof(samples));
            QVERIFY(fast->tryPop(block));
            QCOMPARE(block.firstFrame, frame);
            QCOMPARE(block.interleaved[1], 0.25f);
        }
        QCOMPARE(slow->statistics().droppedFrames, quint64(3));
        QCOMPARE(fast->statistics().droppedFrames, quint64(0));
        QVERIFY(slow->tryPop(block));
        QVERIFY(slow->tryPop(block));
        QVERIFY(!slow->tryPop(block));
        group.accept(reinterpret_cast<const char *>(samples), sizeof(samples));
        QVERIFY(slow->tryPop(block));
        QCOMPARE(block.firstFrame, quint64(5));
        QVERIFY(block.timing.flags & SampleTiming::InputRejectedBefore);
        QVERIFY(fast->tryPop(block));
        QVERIFY(!(block.timing.flags & SampleTiming::InputRejectedBefore));
        group.finishAll(SourceCapture::State::Stopped);
    }

    void sourceChangeEndsEveryAttachmentWithoutDiscardingQueuedOriginals()
    {
        SourceCaptureGroup group;
        const auto id = QUuid::createUuid();
        auto first = group.begin(id, snapshot(), inputFormat(), 1, 1, 2);
        auto second = group.begin(id, snapshot(), inputFormat(), 1, 1, 2);
        const float samples[] = {0, 0.25f};
        group.accept(reinterpret_cast<const char *>(samples), sizeof(samples));
        group.finishAll(SourceCapture::State::SourceChanged);
        for (const auto &capture : {first, second}) {
            QCOMPARE(capture->state(), SourceCapture::State::SourceChanged);
            SampleBlock block;
            QVERIFY(capture->tryPop(block));
            QCOMPARE(block.interleaved[1], 0.25f);
        }
        auto changed = snapshot();
        changed.insert("gain", 24);
        auto third = group.begin(id, changed, inputFormat(), 1, 1, 2);
        group.accept(reinterpret_cast<const char *>(samples), sizeof(samples));
        QCOMPARE(first->statistics().nextFrame, quint64(1));
        QCOMPARE(second->statistics().nextFrame, quint64(1));
        QCOMPARE(third->statistics().nextFrame, quint64(1));
        QCOMPARE(third->sourceSnapshot(), changed);
        QCOMPARE(first->sourceSnapshot(), snapshot());
        group.finishAll(SourceCapture::State::Stopped);
        QCOMPARE(first->state(), SourceCapture::State::SourceChanged);
        QCOMPARE(third->state(), SourceCapture::State::Stopped);
    }

    void captureGroupsDoNotOwnAbandonedHandlesOrStopForeignSources()
    {
        SourceCaptureGroup firstGroup, secondGroup;
        auto first = firstGroup.begin(QUuid::createUuid(), snapshot(), inputFormat(), 1, 1, 2);
        auto second = secondGroup.begin(QUuid::createUuid(), snapshot(), inputFormat(), 1, 1, 2);
        QVERIFY(!firstGroup.end(second));
        QVERIFY(!firstGroup.end({}));
        QCOMPARE(second->state(), SourceCapture::State::Running);
        std::weak_ptr<SourceCapture> abandoned = first;
        first.reset();
        QVERIFY(abandoned.expired());
        const float samples[] = {0, 0.25f};
        firstGroup.accept(reinterpret_cast<const char *>(samples), sizeof(samples));
        auto replacement = firstGroup.begin(QUuid::createUuid(), snapshot(), inputFormat(), 1, 1, 2);
        QVERIFY(firstGroup.end(replacement));
        QCOMPARE(replacement->state(), SourceCapture::State::Stopped);
        secondGroup.finishAll(SourceCapture::State::Stopped);
    }

    void groupDestructionEndsRetainedHandlesExplicitly()
    {
        std::shared_ptr<SourceCapture> capture;
        {
            SourceCaptureGroup group;
            capture = group.begin(QUuid::createUuid(), snapshot(), inputFormat(), 1, 1, 2);
        }
        QCOMPARE(capture->state(), SourceCapture::State::SourceChanged);
    }

    void lateAttachmentGetsItsOwnSampleOriginAndCannotRestartEndedHandles()
    {
        SourceCaptureGroup group;
        const auto id = QUuid::createUuid();
        auto first = group.begin(id, snapshot(), inputFormat(), 1, 1, 2);
        const float samples[] = {0, 0.25f};
        auto timing = audio::wasapiInputTiming(100, 1000000, false, false);
        group.accept(reinterpret_cast<const char *>(samples), sizeof(samples), timing);
        auto late = group.begin(id, snapshot(), inputFormat(), 1, 1, 2);
        timing.devicePosition = 101;
        group.accept(reinterpret_cast<const char *>(samples), sizeof(samples), timing);
        SampleBlock block;
        QVERIFY(first->tryPop(block));
        QCOMPARE(block.firstFrame, quint64(0));
        QCOMPARE(block.timing.devicePosition, quint64(100));
        QVERIFY(first->tryPop(block));
        QCOMPARE(block.firstFrame, quint64(1));
        QCOMPARE(block.timing.devicePosition, quint64(101));
        QVERIFY(late->tryPop(block));
        QCOMPARE(block.firstFrame, quint64(0));
        QCOMPARE(block.timing.devicePosition, quint64(101));
        QVERIFY(group.end(first));
        timing.devicePosition = 102;
        group.accept(reinterpret_cast<const char *>(samples), sizeof(samples), timing);
        QCOMPARE(first->statistics().nextFrame, quint64(2));
        QCOMPARE(late->statistics().nextFrame, quint64(2));
        group.finishAll(SourceCapture::State::Stopped);
    }

    void invalidQueueConfigurationDoesNotTerminateOtherAttachments()
    {
        SourceCaptureGroup group;
        const auto id = QUuid::createUuid();
        auto small = group.begin(id, snapshot(), inputFormat(), 1, 1, 2);
        auto large = group.begin(id, snapshot(), inputFormat(), 1, 2, 2);
        const float samples[] = {0, 0.25f, 0, -0.5f};
        group.accept(reinterpret_cast<const char *>(samples), sizeof(samples));
        QCOMPARE(small->state(), SourceCapture::State::InvalidInput);
        QCOMPARE(large->state(), SourceCapture::State::Running);
        QCOMPARE(small->statistics().droppedFrames, quint64(2));
        QCOMPARE(large->statistics().droppedFrames, quint64(0));
        SampleBlock block;
        QVERIFY(large->tryPop(block));
        QCOMPARE(block.frameCount, std::size_t(2));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, group.begin(id, snapshot(), inputFormat(), 1, 0, 2));
        QCOMPARE(large->state(), SourceCapture::State::Running);
        group.finishAll(SourceCapture::State::Stopped);
    }

    void eightConsumersReceiveTheSameUnchangedSourcePacketsConcurrently()
    {
        SourceCaptureGroup group;
        std::vector<std::shared_ptr<SourceCapture>> captures;
        const auto id = QUuid::createUuid();
        for (int i = 0; i < 8; ++i)
            captures.push_back(group.begin(id, snapshot(), inputFormat(), 1, 1, 1024));
        std::array<std::size_t, 8> counts{};
        std::atomic<bool> valid{true};
        std::vector<std::thread> consumers;
        for (std::size_t index = 0; index < captures.size(); ++index) {
            consumers.emplace_back([&, index]() {
                SampleBlock block;
                while (true) {
                    const auto state = captures[index]->state();
                    if (captures[index]->tryPop(block)) {
                        if (block.firstFrame != counts[index] || block.frameCount != 1 ||
                            block.timing.devicePosition != 100 + counts[index] ||
                            block.interleaved != std::vector<float>({0, 0.25f}))
                            valid.store(false);
                        ++counts[index];
                    } else if (state != SourceCapture::State::Running) {
                        break;
                    } else {
                        std::this_thread::yield();
                    }
                }
            });
        }
        const float samples[] = {0, 0.25f};
        for (quint64 frame = 0; frame < 1000; ++frame) {
            const auto timing = audio::wasapiInputTiming(100 + frame, 1000000 + frame * 209, false, false);
            group.accept(reinterpret_cast<const char *>(samples), sizeof(samples), timing);
        }
        group.finishAll(SourceCapture::State::Stopped);
        for (auto &consumer : consumers)
            consumer.join();
        QVERIFY(valid.load());
        for (std::size_t index = 0; index < captures.size(); ++index) {
            QCOMPARE(counts[index], std::size_t(1000));
            QCOMPARE(captures[index]->statistics().droppedFrames, quint64(0));
        }
    }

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
        QCOMPARE(archive.fieldCheckState(), TimeSeriesArchive::FieldCheckState::Pending);
        QVERIFY(archive.sourceStart()->fieldCheck);
        QCOMPARE(archive.sourceStart()->fieldCheck->phase, settings.phase);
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
        QVERIFY(check->persisted);
        QCOMPARE(archive.fieldCheckState(), TimeSeriesArchive::FieldCheckState::Recorded);
        QVERIFY(check->source.fieldCheck);
        QCOMPARE(check->source.fieldCheck->phase, settings.phase);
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
        QVERIFY(consumer.status().fieldCheck->persisted);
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
        QVERIFY(consumer.status().fieldCheck->persisted);
    }

    void capturedFieldCheckSurvivesRecoveryAndCannotBeReplaced()
    {
        QTemporaryDir directory;
        const TimeSeriesFormat archiveFormat{QUuid::createUuid(), QUuid::createUuid(), 8, 2.0};
        const auto sourceId = QUuid::createUuid();
        {
            auto format = inputFormat();
            format.sampleRate = archiveFormat.sampleRate;
            auto capture = std::make_shared<SourceCapture>(sourceId, snapshot(), format, 1, 16, 2);
            TimeSeriesArchive archive(directory.path(), archiveFormat);
            QVERIFY(archive.open());
            SourceArchiveConsumer consumer(capture, archive, 2,
                                          FieldCheckConfiguration{FieldCheckConfiguration::Phase::Pre, 94.0, 1.0});
            const std::vector<float> samples(32, 0.25f);
            capture->accept(reinterpret_cast<const char *>(samples.data()), qint64(samples.size() * sizeof(float)));
            capture->finish(SourceCapture::State::Stopped);
            QVERIFY(consumer.drain());
            QVERIFY(consumer.status().fieldCheck->persisted);
        }
        TimeSeriesArchive recovered(directory.path(), archiveFormat);
        QVERIFY(recovered.open());
        QVERIFY(recovered.fieldCheck());
        QCOMPARE(recovered.fieldCheckState(), TimeSeriesArchive::FieldCheckState::Recorded);
        QVERIFY(recovered.inputComplete());
        QCOMPARE(recovered.sourceStart()->sourceId, sourceId);
        const auto result = *recovered.fieldCheck();
        QCOMPARE(result.energy.sampleCount, std::size_t(16));
        QCOMPARE(result.energy.sumSquaredFullScale, 1.0);
        QCOMPARE(result.completeWindows, std::size_t(2));
        QCOMPARE(result.stabilityRangeDb, 0.0);
        QCOMPARE(result.configuration.phase, FieldCheckConfiguration::Phase::Pre);
        QVERIFY(recovered.recordFieldCheck(result));
        auto changed = result;
        changed.configuration.phase = FieldCheckConfiguration::Phase::Post;
        QVERIFY(!recovered.recordFieldCheck(changed));
        QVERIFY(recovered.lastError().contains("change"));
    }

    void capturedFieldCheckWithRealisticToneAndUnevenPacketsIsRecoverable()
    {
        QTemporaryDir directory;
        const TimeSeriesFormat archiveFormat{QUuid::createUuid(), QUuid::createUuid(), 48000, 2.0};
        {
            auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), inputFormat(), 1, 1024, 2);
            TimeSeriesArchive archive(directory.path(), archiveFormat);
            QVERIFY(archive.open());
            SourceArchiveConsumer consumer(capture, archive, 32, FieldCheckConfiguration{});
            const std::size_t packetLengths[] = {511, 1024, 23};
            std::vector<float> packet(2048);
            std::size_t frame = 0, packetIndex = 0;
            while (frame < 96000) {
                const auto count = std::min(packetLengths[packetIndex++ % 3], std::size_t(96000) - frame);
                for (std::size_t i = 0; i < count; ++i) {
                    packet[2 * i] = 1.0f;
                    packet[2 * i + 1] = static_cast<float>(0.25 * std::sin(2 * M_PI * 1000 * (frame + i) / 48000));
                }
                capture->accept(reinterpret_cast<const char *>(packet.data()), qint64(count * 2 * sizeof(float)));
                QVERIFY(consumer.drain());
                frame += count;
            }
            capture->finish(SourceCapture::State::Stopped);
            QVERIFY(consumer.drain());
            QVERIFY(consumer.status().fieldCheck->archiveComplete);
            QVERIFY(consumer.status().fieldCheck->persisted);
        }
        TimeSeriesArchive recovered(directory.path(), archiveFormat);
        QVERIFY(recovered.open());
        const auto result = recovered.fieldCheck();
        QVERIFY(result);
        QCOMPARE(result->completeWindows, std::size_t(2));
        QCOMPARE(result->partialWindowSamples, std::size_t(0));
        QCOMPARE(result->energy.sampleCount, std::size_t(96000));
        QVERIFY(result->stabilityRangeDb < 1e-10);
        const auto expected = 20 * std::log10(0.5 / std::sqrt(2.0) / EnergyAccumulator::referencePressurePa);
        QVERIFY(std::abs(result->energy.leqDb - expected) < 1e-5);
        QCOMPARE(result->energy.clippedSampleCount, std::size_t(0));
    }

    void fieldCheckCommitFailureCannotClaimFinishedOrIntegrateAgain()
    {
        QTemporaryDir directory;
        auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), inputFormat(), 1, 1, 2);
        TimeSeriesArchive archive(directory.path(), {QUuid::createUuid(), QUuid::createUuid(), 48000, 2.0});
        QVERIFY(archive.open());
        SourceArchiveConsumer consumer(capture, archive, 2, FieldCheckConfiguration{});
        const float samples[] = {0, 0.25f};
        capture->accept(reinterpret_cast<const char *>(samples), sizeof(samples));
        capture->finish(SourceCapture::State::Stopped);
        const auto blockedPath = directory.filePath("field-check.ofmfc");
        QVERIFY(QDir().mkdir(blockedPath));
        for (int attempt = 0; attempt < 2; ++attempt) {
            QVERIFY(!consumer.drain());
            QVERIFY(archive.closure());
            QVERIFY(!archive.fieldCheck());
            QCOMPARE(archive.fieldCheckState(), TimeSeriesArchive::FieldCheckState::Pending);
            QVERIFY(!consumer.status().finished);
            QVERIFY(!consumer.status().fieldCheck->archiveComplete);
            QVERIFY(!consumer.status().fieldCheck->persisted);
            QCOMPARE(consumer.status().fieldCheck->result.energy.sampleCount, std::size_t(1));
            QCOMPARE(archive.recovery().chunkCount, quint64(1));
        }
        QVERIFY(QDir().rmdir(blockedPath));
        QVERIFY(consumer.drain());
        QVERIFY(consumer.status().finished);
        QVERIFY(consumer.status().fieldCheck->archiveComplete);
        QVERIFY(consumer.status().fieldCheck->persisted);
        QCOMPARE(archive.fieldCheck()->energy.sampleCount, std::size_t(1));
        QCOMPARE(archive.recovery().chunkCount, quint64(1));
    }

    void interruptedFieldCheckResultCommitRemainsPendingAfterRecovery()
    {
        QTemporaryDir directory;
        const TimeSeriesFormat archiveFormat{QUuid::createUuid(), QUuid::createUuid(), 48000, 2.0};
        {
            auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), inputFormat(), 1, 1, 2);
            TimeSeriesArchive archive(directory.path(), archiveFormat);
            QVERIFY(archive.open());
            SourceArchiveConsumer consumer(capture, archive, 2, FieldCheckConfiguration{});
            const float samples[] = {0, 0.25f};
            capture->accept(reinterpret_cast<const char *>(samples), sizeof(samples));
            capture->finish(SourceCapture::State::Stopped);
            const auto blockedPath = directory.filePath("field-check.ofmfc");
            QVERIFY(QDir().mkdir(blockedPath));
            QVERIFY(!consumer.drain());
            QVERIFY(archive.closure());
            QVERIFY(QDir().rmdir(blockedPath));
        }
        TimeSeriesArchive recovered(directory.path(), archiveFormat);
        QVERIFY(recovered.open());
        QVERIFY(recovered.inputComplete());
        QCOMPARE(recovered.fieldCheckState(), TimeSeriesArchive::FieldCheckState::Pending);
        QVERIFY(!recovered.fieldCheck());
        QVERIFY(recovered.sourceStart()->fieldCheck);
        QCOMPARE(recovered.sourceStart()->fieldCheck->phase, FieldCheckConfiguration::Phase::Pre);
        QCOMPARE(recovered.recovery().nextSample, quint64(1));
    }

    void deletedRequestedResultCannotLookLikeAnOrdinaryMeasurement()
    {
        QTemporaryDir directory;
        const TimeSeriesFormat archiveFormat{QUuid::createUuid(), QUuid::createUuid(), 48000, 2.0};
        {
            auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), inputFormat(), 1, 1, 2);
            TimeSeriesArchive archive(directory.path(), archiveFormat);
            QVERIFY(archive.open());
            SourceArchiveConsumer consumer(capture, archive, 2, FieldCheckConfiguration{});
            capture->finish(SourceCapture::State::Stopped);
            QVERIFY(consumer.drain());
            QCOMPARE(archive.fieldCheckState(), TimeSeriesArchive::FieldCheckState::Recorded);
        }
        QVERIFY(QFile::remove(directory.filePath("field-check.ofmfc")));
        TimeSeriesArchive recovered(directory.path(), archiveFormat);
        QVERIFY(recovered.open());
        QCOMPARE(recovered.fieldCheckState(), TimeSeriesArchive::FieldCheckState::Pending);
        QVERIFY(!recovered.fieldCheck());
    }

    void damagedCapturedFieldCheckIsRejected_data()
    {
        QTest::addColumn<QString>("damage");
        for (const auto *name : {"checksum", "session", "startDigest", "closureDigest", "sampleCount",
                                 "nominalFrequencyHz", "phase", "stabilityRangeDb", "levelsAvailable",
                                 "energy", "extra", "missing", "oversized", "missing-start", "missing-closure",
                                 "different-phase", "different-reference", "different-frequency"})
            QTest::newRow(name) << QString::fromLatin1(name);
    }

    void damagedCapturedFieldCheckIsRejected()
    {
        QFETCH(QString, damage);
        QTemporaryDir directory;
        const TimeSeriesFormat archiveFormat{QUuid::createUuid(), QUuid::createUuid(), 8, 2.0};
        {
            auto format = inputFormat();
            format.sampleRate = archiveFormat.sampleRate;
            auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), format, 1, 16, 2);
            TimeSeriesArchive archive(directory.path(), archiveFormat);
            QVERIFY(archive.open());
            SourceArchiveConsumer consumer(capture, archive, 2,
                                          FieldCheckConfiguration{FieldCheckConfiguration::Phase::Pre, 94.0, 1.0});
            const std::vector<float> samples(32, 0.25f);
            capture->accept(reinterpret_cast<const char *>(samples.data()), qint64(samples.size() * sizeof(float)));
            capture->finish(SourceCapture::State::Stopped);
            QVERIFY(consumer.drain());
        }
        if (damage == "missing-start" || damage == "missing-closure") {
            QVERIFY(QFile::remove(directory.filePath(damage == "missing-start" ?
                                                   "source-start.ofmss" : "source-closure.ofmsc")));
        } else {
            QFile file(directory.filePath("field-check.ofmfc"));
            QVERIFY(file.open(QIODevice::ReadWrite));
            auto bytes = file.readAll();
            if (damage == "checksum") {
                bytes[bytes.size() - 1] = char(bytes.back() ^ 1);
            } else if (damage == "oversized") {
                bytes = QByteArray(1024 * 1024 + 33, 'x');
            } else {
                auto object = QJsonDocument::fromJson(bytes.first(bytes.size() - 32)).object();
                if (damage == "extra")
                    object.insert("extra", true);
                else if (damage == "missing")
                    object.remove("levelsAvailable");
                else if (damage == "levelsAvailable")
                    object.insert(damage, false);
                else if (damage == "nominalFrequencyHz")
                    object.insert(damage, 4.0);
                else if (damage == "stabilityRangeDb")
                    object.insert(damage, 3.0);
                else if (damage == "different-phase")
                    object.insert("phase", "post");
                else if (damage == "different-reference") {
                    object.insert("referenceDb", 114.0);
                    object.insert("deviationDb", object.value("deviationDb").toDouble() - 20);
                } else if (damage == "different-frequency")
                    object.insert("nominalFrequencyHz", 2.0);
                else if (damage == "energy") {
                    object.insert("sumSquaredFullScale", 0.5);
                    const auto level = 10 * std::log10(0.5 / 16) +
                                       20 * (std::log10(2.0) - std::log10(EnergyAccumulator::referencePressurePa));
                    object.insert("leqDb", level);
                    object.insert("deviationDb", level - 94.0);
                }
                else
                    object.insert(damage, QStringLiteral("invalid"));
                bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);
                bytes.append(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256));
            }
            QVERIFY(file.resize(0));
            QVERIFY(file.seek(0));
            QCOMPARE(file.write(bytes), qint64(bytes.size()));
            file.close();
        }
        TimeSeriesArchive recovered(directory.path(), archiveFormat);
        QVERIFY(!recovered.open());
        QVERIFY(!recovered.lastError().isEmpty());
        QVERIFY(!recovered.fieldCheck());
    }

    void invalidCapturedFieldChecksRemainRecordedButUnassessed_data()
    {
        QTest::addColumn<float>("value");
        QTest::addColumn<bool>("empty");
        QTest::newRow("empty") << 0.0f << true;
        QTest::newRow("silence") << 0.0f << false;
        QTest::newRow("nan") << std::numeric_limits<float>::quiet_NaN() << false;
        QTest::newRow("clipping") << 1.0f << false;
    }

    void invalidCapturedFieldChecksRemainRecordedButUnassessed()
    {
        QFETCH(float, value);
        QFETCH(bool, empty);
        QTemporaryDir directory;
        const TimeSeriesFormat archiveFormat{QUuid::createUuid(), QUuid::createUuid(), 8, 2.0};
        {
            auto format = inputFormat();
            format.sampleRate = archiveFormat.sampleRate;
            auto capture = std::make_shared<SourceCapture>(QUuid::createUuid(), snapshot(), format, 1, 16, 2);
            TimeSeriesArchive archive(directory.path(), archiveFormat);
            QVERIFY(archive.open());
            SourceArchiveConsumer consumer(capture, archive, 2,
                                          FieldCheckConfiguration{FieldCheckConfiguration::Phase::Pre, 94.0, 1.0});
            const std::vector<float> samples(32, value);
            if (!empty)
                capture->accept(reinterpret_cast<const char *>(samples.data()), qint64(samples.size() * sizeof(float)));
            capture->finish(SourceCapture::State::Stopped);
            QVERIFY(consumer.drain());
            QVERIFY(consumer.status().fieldCheck->persisted);
        }
        TimeSeriesArchive recovered(directory.path(), archiveFormat);
        QVERIFY(recovered.open());
        QVERIFY(recovered.fieldCheck());
        QVERIFY(!recovered.fieldCheck()->levelsAvailable);
        QVERIFY(!recovered.fieldCheck()->stabilityAvailable);
        QVERIFY(std::isnan(recovered.fieldCheck()->deviationDb));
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

    void alsaTimingDatesFirstFrameFromHtimestampBacklog()
    {
        // 480 frames read + 960 still buffered at 48 kHz: the first frame is 30 ms older than the timestamp.
        const auto timing = audio::alsaInputTiming(96000, 480, 960, 48000, std::int64_t(5000000000), false, false);
        QCOMPARE(timing.devicePosition, quint64(96000));
        QCOMPARE(timing.monotonicStartNs, qint64(4970000000));
        QCOMPARE(timing.flags, quint32(audio::InputTiming::DevicePositionValid | audio::InputTiming::MonotonicTimeValid));

        const auto recovered = audio::alsaInputTiming(96000, 480, 0, 48000, std::nullopt, false, true);
        QCOMPARE(recovered.flags, quint32(audio::InputTiming::DevicePositionValid | audio::InputTiming::DeviceDiscontinuity));

        const auto failed = audio::alsaInputTiming(96000, 480, 0, 48000, std::int64_t(5000000000), true, false);
        QVERIFY(failed.flags & audio::InputTiming::TimestampError);
        QVERIFY(!(failed.flags & audio::InputTiming::MonotonicTimeValid));
    }

    void alsaTimingRejectsTimestampsOlderThanTheBacklog()
    {
        // A timestamp earlier than the buffered audio (e.g. tstamp not yet running) must not underflow.
        const auto early = audio::alsaInputTiming(0, 480, 480, 48000, std::int64_t(1000), false, false);
        QVERIFY(early.flags & audio::InputTiming::TimestampError);
        QCOMPARE(early.monotonicStartNs, qint64(0));
        const auto overflow = audio::alsaInputTiming(0, std::numeric_limits<std::uint64_t>::max(), 1, 48000,
                                                     std::int64_t(5000000000), false, false);
        QVERIFY(overflow.flags & audio::InputTiming::TimestampError);
        QVERIFY(overflow.flags & audio::InputTiming::DevicePositionValid);
    }

    void androidTimingMapsTheFirstFrameAndDetectsWallClockSteps()
    {
        audio::AndroidInputClock clock;
        const audio::AndroidClockObservation observation{5000000000, 1735689605000000000, 5000000000};
        const auto first = clock.map(96000, 48000, audio::AndroidFrameTimestamp{96480, 5000000000},
                                     observation, false);
        QCOMPARE(first.devicePosition, quint64(96000));
        QCOMPARE(first.monotonicStartNs, qint64(4990000000));
        QCOMPARE(first.utcStartMs, qint64(1735689604990));
        QCOMPARE(first.flags, quint32(audio::InputTiming::DevicePositionValid |
                                      audio::InputTiming::MonotonicTimeValid |
                                      audio::InputTiming::UtcTimeValid | audio::InputTiming::UtcFromHostClock));

        const audio::AndroidClockObservation stepped{6000000000, 1735689609000000000, 6000000000};
        const auto second = clock.map(144000, 48000, audio::AndroidFrameTimestamp{144000, 6000000000},
                                      stepped, true);
        QVERIFY(second.flags & audio::InputTiming::DeviceDiscontinuity);
        QVERIFY(second.flags & audio::InputTiming::TimestampError);
        QVERIFY(!(second.flags & audio::InputTiming::UtcTimeValid));

        const audio::AndroidClockObservation restored{7000000000, 1735689607000000000, 7000000000};
        const auto third = clock.map(192000, 48000, audio::AndroidFrameTimestamp{192000, 7000000000},
                                     restored, false);
        QVERIFY(third.flags & audio::InputTiming::TimestampError);
        QVERIFY(!(third.flags & audio::InputTiming::UtcTimeValid));
    }

    void androidTimingRejectsMissingAndImpossibleTimestamps()
    {
        audio::AndroidInputClock clock;
        const audio::AndroidClockObservation observation{5000000000, 1735689605000000000, 5000000000};
        const auto missing = clock.map(480, 48000, std::nullopt, observation, true);
        QVERIFY(missing.flags & audio::InputTiming::DevicePositionValid);
        QVERIFY(missing.flags & audio::InputTiming::DeviceDiscontinuity);
        QVERIFY(missing.flags & audio::InputTiming::TimestampError);
        QVERIFY(!(missing.flags & audio::InputTiming::MonotonicTimeValid));

        const auto underflow = clock.map(0, 48000, audio::AndroidFrameTimestamp{48000, 1000},
                                         observation, false);
        QVERIFY(underflow.flags & audio::InputTiming::TimestampError);
        QVERIFY(!(underflow.flags & audio::InputTiming::MonotonicTimeValid));

        const auto future = clock.map(48000, 48000, audio::AndroidFrameTimestamp{0, 5000000000},
                                      observation, false);
        QVERIFY(future.flags & audio::InputTiming::TimestampError);
        QVERIFY(!(future.flags & audio::InputTiming::UtcTimeValid));
    }

    void asioIntegerFormatsSignExtendFromValidBits()
    {
        float out[2] = {};
        // ASIOSTInt24LSB negative full scale and +0.5.
        const unsigned char int24[] = {0x00, 0x00, 0x80, 0x00, 0x00, 0x40};
        audio::readAsioChannel(int24, audio::asioSampleFormat(17), 2, out, 1);
        QCOMPARE(out[0], -1.f);
        QCOMPARE(out[1], 0.5f);

        // ASIOSTInt32LSB16: drivers may leave the upper container bits unextended.
        const unsigned char lsb16[] = {0x00, 0x80, 0x00, 0x00, 0x00, 0x80, 0xff, 0xff};
        audio::readAsioChannel(lsb16, audio::asioSampleFormat(24), 2, out, 1);
        QCOMPARE(out[0], -1.f);
        QCOMPARE(out[1], -1.f);

        // ASIOSTInt16MSB.
        const unsigned char msb16[] = {0x40, 0x00, 0xc0, 0x00};
        audio::readAsioChannel(msb16, audio::asioSampleFormat(0), 2, out, 1);
        QCOMPARE(out[0], 0.5f);
        QCOMPARE(out[1], -0.5f);
    }

    void asioWriteUsesContainerSizeAndClipsIntegers()
    {
        // ASIOSTFloat64LSB writes 8-byte doubles and leaves the following memory untouched.
        unsigned char float64[24];
        std::memset(float64, 0xaa, sizeof(float64));
        const float source[] = {0.25f, -0.75f};
        audio::writeAsioChannel(float64, audio::asioSampleFormat(20), 2, source, 1);
        double first = 0, second = 0;
        std::memcpy(&first, float64, sizeof(double));
        std::memcpy(&second, float64 + sizeof(double), sizeof(double));
        QCOMPARE(first, 0.25);
        QCOMPARE(second, -0.75);
        for (std::size_t i = 2 * sizeof(double); i < sizeof(float64); ++i)
            QCOMPARE(float64[i], static_cast<unsigned char>(0xaa));

        // ASIOSTInt32LSB24: clipped to full scale and sign-extended into the 32-bit container.
        std::int32_t int24[3] = {};
        const float loud[] = {2.f, -2.f, std::numeric_limits<float>::quiet_NaN()};
        audio::writeAsioChannel(int24, audio::asioSampleFormat(27), 3, loud, 1);
        QCOMPARE(int24[0], 0x7fffff);
        QCOMPARE(int24[1], -0x800000);
        QCOMPARE(int24[2], 0);

        QVERIFY(!audio::asioSampleFormat(32).supported()); // ASIOSTDSDInt8LSB1
        QVERIFY(!audio::asioSampleFormat(5).supported());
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
    void coreAudioUtcMappingUsesSampleHostTimeNotCallbackArrival()
    {
        audio::CoreAudioUtcClock clock;
        const qint64 utc = 1735689605000000000;
        AudioTimeStamp timestamp{};
        timestamp.mFlags = kAudioTimeStampSampleTimeValid | kAudioTimeStampHostTimeValid;
        timestamp.mSampleTime = 48000;
        timestamp.mHostTime = AudioConvertNanosToHostTime(9000000000);
        const audio::CoreAudioUtcClock::Observation observation{9999999900, utc, 10000000100};
        const auto timing = clock.map(&timestamp, observation);
        const auto nativeHost = qint64(AudioConvertHostTimeToNanos(timestamp.mHostTime));
        QCOMPARE(timing.monotonicStartNs, nativeHost);
        QCOMPARE(timing.utcStartMs, (utc + nativeHost - 10000000000) / 1000000);
        QCOMPARE(timing.devicePosition, quint64(48000));
        QCOMPARE(timing.flags, quint32(audio::InputTiming::DevicePositionValid |
            audio::InputTiming::MonotonicTimeValid | audio::InputTiming::UtcTimeValid |
            audio::InputTiming::UtcFromHostClock));
        // Callback scheduling changes; the native sample time remains authoritative.
        timestamp.mHostTime = AudioConvertNanosToHostTime(9005000000);
        const auto second = clock.map(&timestamp, {10010000000, utc + 10000000, 10010000000});
        QCOMPARE(second.monotonicStartNs, qint64(AudioConvertHostTimeToNanos(timestamp.mHostTime)));
        QCOMPARE(second.utcStartMs - timing.utcStartMs, qint64(5));
        QVERIFY(!(second.flags & audio::InputTiming::TimestampError));
    }

    void coreAudioUtcMappingMissingNativeTimestamps()
    {
        const audio::CoreAudioUtcClock::Observation observation{
            10000000000, 1735689605000000000, 10000000000};
        AudioTimeStamp timestamp{};
        timestamp.mSampleTime = 0;
        timestamp.mHostTime = AudioConvertNanosToHostTime(9000000000);
        audio::CoreAudioUtcClock withoutHost;
        timestamp.mFlags = kAudioTimeStampSampleTimeValid;
        auto timing = withoutHost.map(&timestamp, observation);
        QVERIFY(timing.flags & audio::InputTiming::DevicePositionValid);
        QVERIFY(timing.flags & audio::InputTiming::TimestampError);
        QVERIFY(!(timing.flags & audio::InputTiming::UtcTimeValid));
        QCOMPARE(timing.utcStartMs, qint64(0));
        audio::CoreAudioUtcClock withoutDevice;
        timestamp.mFlags = kAudioTimeStampHostTimeValid;
        timing = withoutDevice.map(&timestamp, observation);
        QVERIFY(!(timing.flags & audio::InputTiming::DevicePositionValid));
        QVERIFY(timing.flags & audio::InputTiming::UtcTimeValid);
        QCOMPARE(timing.utcStartMs, qint64(1735689604000));
        audio::CoreAudioUtcClock absent;
        timing = absent.map(nullptr, observation);
        QVERIFY(timing.flags & audio::InputTiming::TimestampError);
        QVERIFY(!(timing.flags & audio::InputTiming::UtcTimeValid));
    }

    void coreAudioUtcMappingLatchesClockDiscontinuities_data()
    {
        QTest::addColumn<qint64>("step");
        QTest::newRow("forward") << qint64(1000000000);
        QTest::newRow("backward") << qint64(-1000000000);
    }

    void coreAudioUtcMappingLatchesClockDiscontinuities()
    {
        QFETCH(qint64, step);
        audio::CoreAudioUtcClock clock;
        const qint64 utc = 1735689605000000000;
        AudioTimeStamp timestamp{};
        timestamp.mFlags = kAudioTimeStampHostTimeValid | kAudioTimeStampSampleTimeValid;
        timestamp.mHostTime = AudioConvertNanosToHostTime(9000000000);
        QVERIFY(clock.map(&timestamp, {10000000000, utc, 10000000000}).flags &
                audio::InputTiming::UtcTimeValid);
        timestamp.mHostTime = AudioConvertNanosToHostTime(10000000000);
        const auto jumped = clock.map(&timestamp, {11000000000, utc + 1000000000 + step, 11000000000});
        QVERIFY(jumped.flags & audio::InputTiming::TimestampError);
        QVERIFY(jumped.flags & audio::InputTiming::MonotonicTimeValid);
        QVERIFY(jumped.flags & audio::InputTiming::UtcFromHostClock);
        QVERIFY(!(jumped.flags & audio::InputTiming::UtcTimeValid));
        QCOMPARE(jumped.utcStartMs, qint64(0));
        // Even a later restored wall clock must not hide the discontinuity.
        timestamp.mHostTime = AudioConvertNanosToHostTime(11000000000);
        const auto restored = clock.map(&timestamp, {12000000000, utc + 2000000000, 12000000000});
        QVERIFY(restored.flags & audio::InputTiming::TimestampError);
        QVERIFY(!(restored.flags & audio::InputTiming::UtcTimeValid));
    }

    void coreAudioUtcMappingToleratesClockRateDriftButLatchesLaterSteps()
    {
        audio::CoreAudioUtcClock clock;
        const qint64 utc = 1735689605000000000;
        AudioTimeStamp timestamp{};
        timestamp.mFlags = kAudioTimeStampHostTimeValid | kAudioTimeStampSampleTimeValid;
        qint64 host = 10000000000;
        // A typical host/wall-clock rate difference of 20 ppm must not expire UTC after minutes.
        for (int second = 0; second <= 3600; second += 10) {
            host = 10000000000 + qint64(second) * 1000000000;
            timestamp.mHostTime = AudioConvertNanosToHostTime(host - 1000000);
            const auto drifted = utc + qint64(second) * 1000000000 - qint64(second) * 20000;
            const auto timing = clock.map(&timestamp, {host, drifted, host});
            QVERIFY2(timing.flags & audio::InputTiming::UtcTimeValid, qPrintable(QString::number(second)));
        }
        host += 10000000000;
        timestamp.mHostTime = AudioConvertNanosToHostTime(host - 1000000);
        const auto stepped = clock.map(&timestamp, {host, utc + 3610000000000 - 72200000 + 20000000, host});
        QVERIFY(stepped.flags & audio::InputTiming::TimestampError);
        QVERIFY(!(stepped.flags & audio::InputTiming::UtcTimeValid));
    }

    void coreAudioUtcMappingRejectsUnboundedCorrelationAndHostRegression()
    {
        audio::CoreAudioUtcClock clock;
        const qint64 utc = 1735689605000000000;
        AudioTimeStamp timestamp{};
        timestamp.mFlags = kAudioTimeStampHostTimeValid | kAudioTimeStampSampleTimeValid;
        timestamp.mHostTime = AudioConvertNanosToHostTime(9000000000);
        auto timing = clock.map(&timestamp, {10000000000, utc, 10002000000});
        QVERIFY(timing.flags & audio::InputTiming::TimestampError);
        QVERIFY(!(timing.flags & audio::InputTiming::UtcTimeValid));
        timing = clock.map(&timestamp, {10000000000, utc, 10000000000});
        QVERIFY(timing.flags & audio::InputTiming::UtcTimeValid);
        timing = clock.map(&timestamp, {9999000000, utc - 1000000, 9999000000});
        QVERIFY(timing.flags & audio::InputTiming::TimestampError);
        QVERIFY(!(timing.flags & audio::InputTiming::UtcTimeValid));
    }

    void coreAudioMappedTimingReachesArchiveWithProvenanceAndRejectsWallJump()
    {
        QTemporaryDir directory;
        const TimeSeriesFormat configuration{QUuid::createUuid(), QUuid::createUuid(), 48000, 1};
        TimeSeriesArchive archive(directory.path(), configuration);
        QVERIFY(archive.open());
        BlockEnergyWriter writer(archive, 0, 2, 128, std::nullopt, 0, true, QTimeZone::UTC);
        audio::CoreAudioUtcClock clock;
        const qint64 utc = 1735689605000000000;
        for (quint64 packet = 0; packet < 3; ++packet) {
            AudioTimeStamp native{};
            native.mFlags = kAudioTimeStampHostTimeValid | kAudioTimeStampSampleTimeValid;
            native.mHostTime = AudioConvertNanosToHostTime(9000000000 + packet * 5000000);
            native.mSampleTime = packet * 240;
            SampleBlock block;
            block.firstFrame = packet * 240;
            block.frameCount = 240;
            block.channelCount = 2;
            block.timing = clock.map(&native, {qint64(10000000000 + packet * 5000000),
                qint64(utc + packet * 5000000), qint64(10000000000 + packet * 5000000)});
            block.interleaved.resize(480);
            for (size_t sample = 0; sample < block.interleaved.size(); ++sample)
                block.interleaved[sample] = 0.1f * std::sin(sample * 0.13);
            QVERIFY2(writer.bufferBlock(block), qPrintable(writer.lastError()));
        }
        QVERIFY(writer.flush());
        QJsonObject profiles;
        QString error;
        QVERIFY(archive.profileLevels(QTimeZone::UTC, profiles, error));
        for (const auto key : {"clock30mA", "clock30mC"}) {
            const auto clockLevel = profiles.value(key).toObject();
            QVERIFY(clockLevel.value("valid").toBool());
            QVERIFY(clockLevel.value("currentDb").isDouble());
            QCOMPARE(clockLevel.value("currentObservedSeconds").toDouble(), 0.015);
        }
        QCOMPARE(profiles.value("utcProvenance").toString(), "host-clock-mapped-system-utc");
        TimeSeriesChunk chunk;
        QVERIFY(TimeSeriesArchive::readChunk(directory.filePath("00000000000000000000.ofmts"), chunk, error));
        QCOMPARE(chunk.schemaVersion, quint16(10));
        for (const auto &interval : chunk.intervals)
            QCOMPARE(interval.quality, quint32(EnergyInterval::UtcFromHostClock));
        AudioTimeStamp native{};
        native.mFlags = kAudioTimeStampHostTimeValid | kAudioTimeStampSampleTimeValid;
        native.mHostTime = AudioConvertNanosToHostTime(9015000000);
        native.mSampleTime = 720;
        SampleBlock jumped;
        jumped.firstFrame = 720;
        jumped.frameCount = 240;
        jumped.channelCount = 2;
        jumped.interleaved.resize(480, 0.1f);
        jumped.timing = clock.map(&native, {10015000000, utc + 1015000000, 10015000000});
        QVERIFY(writer.bufferBlock(jumped));
        QVERIFY(writer.flush());
        QVERIFY(archive.profileLevels(QTimeZone::UTC, profiles, error));
        QVERIFY(!profiles.value("clock30mA").toObject().value("valid").toBool());
        QVERIFY(!profiles.value("clock30mC").toObject().value("valid").toBool());
        QVERIFY(archive.recovery().uncertainIntervals > 0);
    }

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
