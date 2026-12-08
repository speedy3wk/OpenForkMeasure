#include <QtTest>
#include <memory>
#include <QDir>
#include <QJsonArray>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include "audio/client.h"
#include "audio/devicemodel.h"
#include "common/appearance.h"
#include "common/appfonts.h"
#include "common/qmlservices.h"
#include "common/settings.h"
#include "common/shortcutregistry.h"
#include "generator/autoshotstatemachine.h"
#include "generator/generator.h"
#include "remote/remoteclient.h"
#include "source/equalizer.h"
#include "source/filtersource.h"
#include "source/inputsource.h"
#include "source/sourcelist.h"
#include "source/stored.h"
#include "source/union.h"
#include "autoshottestsupport.h"
#include "testisolation.h"
#include "testqmlservices.h"

static void provideTestAppearance(bool darkMode)
{
    static auto* settings = new Settings("qmlTest/appearance");
    static auto* appearance = new Appearance(settings);
    appearance->setDarkMode(darkMode);
    qmlservices::provide(appearance);
}

class AutoShotTest : public QObject
{
    Q_OBJECT
    std::shared_ptr<Generator> m_generatorHolder;

    Generator& autoShotGenerator() { return AutoShotTestSupport::generator(m_generatorHolder); }

    static std::shared_ptr<InputSource> autoShotSource(SourceList& list, audio::Stream& stream,
                                                       Meta::Input::Mode mode = Meta::Input::FFT10)
    {
        return AutoShotTestSupport::source(list, stream, mode);
    }

    static void feedAutoShot(InputSource& source, int blocks, float amplitude = 0.1f, float micScale = 1.f,
                             bool sine = false)
    {
        AutoShotTestSupport::feed(source, blocks, amplitude, micScale, sine);
    }

    static bool finishRamp(AutoShotStateMachine& shot, Generator& generator)
    {
        shot.m_timer.stop();
        if (shot.state() != AutoShotStateMachine::Ramping)
            return false;
        if (!QTest::qWaitFor([&] {
                return generator.getEnabled() && shot.m_pendingEnabled.empty() && shot.m_pendingTypes.empty() &&
                       shot.m_pendingGains.empty();
            }))
            return false;
        shot.tick();
        if (shot.state() != AutoShotStateMachine::Running && shot.state() != AutoShotStateMachine::LevelSetup)
            return false;
        return QTest::qWaitFor([&] { return shot.m_pendingGains.empty(); });
    }

    // Drives Listening → Ramping → Running/LevelSetup with the timer stopped.
    static bool startNoise(AutoShotStateMachine& shot, Generator& generator)
    {
        shot.m_timer.stop();
        if (shot.state() != AutoShotStateMachine::Listening)
            return false;
        if (auto* source = shot.inputSource())
            feedAutoShot(*source, 4, 0.01f);
        shot.tick();
        return finishRamp(shot, generator);
    }

    static void emitDelayFinder(InputSource& source, long estimated, int count)
    {
        source.m_estimatedDelay = estimated;
        for (int i = 0; i < count; ++i) {
            emit source.analysisUpdated(InputSource::DELAY_FINDER_SIZE, true, source.estimated(),
                                        source.estimatedDelta(), source.sampleRate());
            QCoreApplication::processEvents();
        }
    }

    static void queueDelayFinder(InputSource& source, const std::vector<long>& estimates)
    {
        for (const auto estimated : estimates) {
            source.m_estimatedDelay = estimated;
            emit source.analysisUpdated(InputSource::DELAY_FINDER_SIZE, true, source.estimated(),
                                        source.estimatedDelta(), source.sampleRate());
        }
        QCoreApplication::processEvents();
    }

private slots:
    void initTestCase()
    {
        QVERIFY(appfonts::install());
        testisolation::isolateAppData(testisolation::uniqueName("AutoShotTests"));
        QVERIFY(audio::Client::getInstance()->setInputOpener(
            [](const QString&, InputDevice* endpoint, const audio::Format& format) {
                endpoint->open(QIODevice::WriteOnly);
                auto* stream = new audio::Stream(format);
                connect(stream, &audio::Stream::closeMe, stream, [stream, endpoint]() {
                    endpoint->close();
                    delete stream;
                });
                return stream;
            }));
        static ShortcutRegistry shortcutRegistry(nullptr);
        ShortcutRegistry::setInstance(&shortcutRegistry);
    }

    void autoShotRequiresSessionLevelAndRestoresAfterStop()
    {
        auto& generator = autoShotGenerator();
        auto* shot = generator.autoShot();
        QTRY_VERIFY(generator.getAvailableTypes().contains("Pink"));
        QCOMPARE(shot->thread(), QCoreApplication::instance()->thread());
        SourceList list(nullptr, false);
        shot->setWorkflow(AutoShotStateMachine::Transfer);
        shot->start(&list);
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Failed));
        QVERIFY(!shot->error().isEmpty());

        audio::Stream stream({48000, 2});
        auto source = autoShotSource(list, stream);
        const auto stopRun = qScopeGuard([shot] { shot->stop(); });
        shot->m_hasSessionLevel = false;
        shot->start(&list);
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Failed));
        QVERIFY(shot->error().contains("level check"));

        shot->m_hasSessionLevel = true;
        shot->setUseRecommended(true);
        const auto originalType = generator.getType();
        const auto originalGain = generator.gain();
        shot->start(&list);
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Listening));
        QCOMPARE(source->mode(), Meta::Input::LFT);
        QCOMPARE(source->windowFunctionType(), WindowFunction::Hann);
        QCOMPARE(source->averageType(), Meta::Input::FIFO);
        QCOMPARE(source->average(), 8u);
        QCOMPARE(shot->lockedSource(), source->uuid().toString());
        shot->setUseRecommended(false);
        QVERIFY(shot->useRecommended());
        QVERIFY(startNoise(*shot, generator));
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Running));
        QTRY_COMPARE(generator.getType(), shot->m_pinkType);
        QCOMPARE(generator.gain(), float(-24));
        shot->stop();
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Idle));
        QVERIFY(shot->lockedSource().isEmpty());
        QCOMPARE(source->mode(), Meta::Input::FFT10);
        QCOMPARE(source->averageType(), Meta::Input::Off);
        QTRY_VERIFY(!generator.getEnabled());
        QTRY_COMPARE(generator.getType(), originalType);
        QTRY_COMPARE(generator.gain(), originalGain);
        QCOMPARE(list.count(), 1);
        shot->m_useRecommended = false;
    }

    void autoShotLevelCheckStoresSessionLevelAndBacksOffOnClipping()
    {
        auto& generator = autoShotGenerator();
        auto* shot = generator.autoShot();
        QTRY_VERIFY(generator.getAvailableTypes().contains("Pink"));
        shot->m_hasSessionLevel = false;
        SourceList list(nullptr, false);
        audio::Stream stream({48000, 2});
        auto source = autoShotSource(list, stream);
        const auto stopRun = qScopeGuard([shot] { shot->stop(); });
        shot->setWorkflow(AutoShotStateMachine::LevelCheck);
        shot->start(&list);
        QVERIFY(startNoise(*shot, generator));
        QCOMPARE(shot->state(), int(AutoShotStateMachine::LevelSetup));
        QCOMPARE(shot->outputLevel(), -30.0);
        QTRY_COMPARE(generator.gain(), float(-30));
        shot->primary();
        QCOMPARE(shot->state(), int(AutoShotStateMachine::LevelSetup));

        // The ramp must not exceed the target, and lowering applies immediately.
        shot->adjustLevel(-6);
        QCOMPARE(shot->outputLevel(), -36.0);
        QTRY_COMPARE(generator.gain(), float(-36));
        QTest::qWait(1050);
        feedAutoShot(*source, 24, 0.1f);
        shot->tick();
        QCOMPARE(shot->levelStatus(), int(AutoShotStateMachine::LevelGood));
        QVERIFY(shot->guidance().isEmpty());

        // A low microphone level is valid while SNR suffices; inputs need not match in dBFS.
        shot->m_noiseFloor = -75;
        feedAutoShot(*source, 48, 0.01f, 0.25f);
        shot->tick();
        QCOMPARE(shot->levelStatus(), int(AutoShotStateMachine::LevelGood));
        QVERIFY(shot->guidance().isEmpty());
        QVERIFY(shot->micRms() < -50);
        QVERIFY(shot->referenceRms() - shot->micRms() > 10);
        shot->m_noiseFloor = shot->micRms() - 5;
        shot->tick();
        QCOMPARE(shot->levelStatus(), int(AutoShotStateMachine::LevelBad));
        QVERIFY(shot->guidance().first().contains("Signal-to-noise ratio"));
        shot->m_noiseFloor = -75;

        feedAutoShot(*source, 2, 1.f, 1.f);
        shot->tick();
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Prompt));
        QCOMPARE(shot->m_targetLevel, -42.0);
        QTRY_VERIFY(!generator.getEnabled());
        QCOMPARE(shot->primaryAction(), QString("Resume"));
        QVERIFY(!shot->hasSessionLevel());

        // Silence lets the clipped peak decay and keeps the next noise-floor reading clean.
        feedAutoShot(*source, 96, 0.f);
        shot->primary();
        QVERIFY(startNoise(*shot, generator));
        QCOMPARE(shot->state(), int(AutoShotStateMachine::LevelSetup));
        QTest::qWait(1050);
        feedAutoShot(*source, 48, 0.1f);
        shot->tick();
        QCOMPARE(shot->levelStatus(), int(AutoShotStateMachine::LevelGood));
        shot->primary();
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Complete));
        QVERIFY(shot->hasSessionLevel());
        QCOMPARE(shot->sessionLevel(), -42.0);
        QTRY_VERIFY(!generator.getEnabled());
    }

    void autoShotSnrSubtractsBackgroundEnergy()
    {
        auto& generator = autoShotGenerator();
        auto* shot = generator.autoShot();
        shot->m_micRms = -20;
        shot->m_noiseFloor = -30;
        QVERIFY(std::abs(shot->snr() - 10 * std::log10(9.0)) < 1e-6);
        shot->m_micRms = -40;
        QVERIFY(std::isinf(shot->snr()) && shot->snr() < 0);
    }

    void autoShotRejectsBackgroundCheckWithoutFreshInput()
    {
        auto& generator = autoShotGenerator();
        auto* shot = generator.autoShot();
        SourceList list(nullptr, false);
        audio::Stream stream({48000, 2});
        auto source = autoShotSource(list, stream);
        shot->m_listenMs = 0;
        shot->setWorkflow(AutoShotStateMachine::LevelCheck);
        shot->start(&list);
        shot->m_timer.stop();

        shot->tick();
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Failed));
        QVERIFY(shot->error().contains("fresh input data"));
    }

    void autoShotRechecksNoiseFloorMuted()
    {
        auto& generator = autoShotGenerator();
        auto* shot = generator.autoShot();
        SourceList list(nullptr, false);
        audio::Stream stream({48000, 2});
        auto source = autoShotSource(list, stream);
        const auto stopRun = qScopeGuard([shot] { shot->stop(); });
        shot->m_listenMs = 0;
        shot->m_noiseFloorStartMs = 0;
        shot->setWorkflow(AutoShotStateMachine::LevelCheck);
        shot->start(&list);
        QVERIFY(startNoise(*shot, generator));

        feedAutoShot(*source, 48, 0.1f, 0.25f);
        shot->tick();
        const auto signalLevel = shot->micRms();
        shot->secondary();
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Listening));
        QVERIFY(!shot->noiseActive());
        shot->m_timer.stop();
        feedAutoShot(*source, 48, 0.01f, 0.25f);
        shot->tick();
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Ramping));
        QVERIFY(shot->noiseActive());
        QVERIFY(shot->noiseFloor() > -140);
        QVERIFY(shot->micRms() < signalLevel);
        QVERIFY(finishRamp(*shot, generator));
        QCOMPARE(shot->state(), int(AutoShotStateMachine::LevelSetup));
        QCOMPARE(shot->m_levelFreshSamples, quint64(0));
        feedAutoShot(*source, 24, 0.1f, 0.25f);
        QCOMPARE(shot->m_levelStatus, int(AutoShotStateMachine::LevelUnknown));
        QTest::qWait(1050);
        feedAutoShot(*source, 24, 0.1f, 0.25f);
        shot->tick();
        QVERIFY(shot->m_levelFreshSamples >= source->sampleRate());
        QVERIFY(generator.getEnabled());
        shot->stop();
        QTRY_VERIFY(!generator.getEnabled());
    }

    void autoShotRecheckWaitsForTheMeterTailOfLoudNoise()
    {
        auto& generator = autoShotGenerator();
        auto* shot = generator.autoShot();
        SourceList list(nullptr, false);
        audio::Stream stream({48000, 2});
        auto source = autoShotSource(list, stream);
        const auto stopRun = qScopeGuard([shot] { shot->stop(); });
        shot->setWorkflow(AutoShotStateMachine::LevelCheck);
        shot->start(&list);
        QVERIFY(startNoise(*shot, generator));
        QCOMPARE(shot->state(), int(AutoShotStateMachine::LevelSetup));

        shot->m_noiseFloorStartMs = 1000;
        shot->m_noiseTailMs = 1000;
        shot->m_listenMs = 1500;
        shot->secondary();
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Listening));
        // The floor is read only after the fast meter has decayed from the test noise, still for 500 ms.
        QVERIFY(shot->m_noiseSkipMs > 1900 && shot->m_noiseSkipMs <= 2000);
        QCOMPARE(shot->m_noiseListenMs, shot->m_noiseSkipMs + 500);
    }

    void autoShotStopRestoresTheDelayItApplied()
    {
        auto& generator = autoShotGenerator();
        auto* shot = generator.autoShot();
        QTRY_VERIFY(generator.getAvailableTypes().contains("Pink"));
        SourceList list(nullptr, false);
        audio::Stream stream({48000, 2});
        auto source = autoShotSource(list, stream, Meta::Input::FFT14);
        const auto stopRun = qScopeGuard([shot] { shot->stop(); });
        shot->setWorkflow(AutoShotStateMachine::TopSub);
        shot->start(&list);
        shot->primary();
        QVERIFY(startNoise(*shot, generator));
        emitDelayFinder(*source, 480, 3);
        QCOMPARE(source->delay(), 480);
        shot->stop();
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Idle));
        QCOMPARE(source->delay(), 0);
        QVERIFY(shot->message().contains("previous input delay was restored"));
    }

    void autoShotCapturesTransferAndAbortsOnExternalChanges()
    {
        auto& generator = autoShotGenerator();
        auto* shot = generator.autoShot();
        QTRY_VERIFY(generator.getAvailableTypes().contains("Pink"));
        SourceList list(nullptr, false);
        audio::Stream stream({48000, 2});
        auto source = autoShotSource(list, stream);
        const auto stopRun = qScopeGuard([shot] { shot->stop(); });
        shot->setWorkflow(AutoShotStateMachine::Transfer);
        shot->start(&list);
        QVERIFY(startNoise(*shot, generator));
        feedAutoShot(*source, 4);
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Complete));
        QCOMPARE(list.count(), 2);
        auto stored = list.get(1);
        QCOMPARE(stored->objectName(), QString("Stored"));
        QVERIFY(stored->frequencyDomainSize() > 0);
        QVERIFY(stored->name().contains("Transfer"));
        QTRY_VERIFY(!generator.getEnabled());
        // Updates arriving after the run must not create late captures.
        feedAutoShot(*source, 4);
        QCOMPARE(list.count(), 2);

        list.setSelected(0);
        shot->start(&list);
        QVERIFY(startNoise(*shot, generator));
        source->setDelay(source->delay() + 1);
        shot->tick();
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Failed));
        QVERIFY(shot->error().contains("settings"));
        QTRY_VERIFY(!generator.getEnabled());

        shot->start(&list);
        QVERIFY(startNoise(*shot, generator));
        generator.setGain(-3);
        QTRY_COMPARE(shot->state(), int(AutoShotStateMachine::Failed));
        QVERIFY(shot->error().contains("level"));
        QTRY_VERIFY(!generator.getEnabled());

        shot->start(&list);
        QVERIFY(startNoise(*shot, generator));
        // A device error stops the generator through Generator::setEnabled(false).
        generator.setEnabled(false);
        QTRY_COMPARE(shot->state(), int(AutoShotStateMachine::Failed));
        QVERIFY(!shot->busy());

        shot->start(&list);
        QVERIFY(startNoise(*shot, generator));
        feedAutoShot(*source, 2, 1.f);
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Failed));
        QVERIFY(shot->error().contains("clipped"));
        QCOMPARE(list.count(), 2);
    }

    void autoShotAbortsOnSampleRateChange()
    {
        auto& generator = autoShotGenerator();
        auto* shot = generator.autoShot();
        SourceList list(nullptr, false);
        audio::Stream stream({48000, 2});
        auto source = autoShotSource(list, stream);
        const auto stopRun = qScopeGuard([shot] { shot->stop(); });
        shot->setWorkflow(AutoShotStateMachine::Transfer);
        shot->start(&list);
        QVERIFY(startNoise(*shot, generator));

        source->setSampleRate(96000);
        shot->tick();
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Failed));
        QVERIFY(shot->error().contains("settings"));
        QTRY_VERIFY(!generator.getEnabled());
    }

    void autoShotFindsAppliesAndVerifiesDelay()
    {
        auto& generator = autoShotGenerator();
        auto* shot = generator.autoShot();
        QTRY_VERIFY(generator.getAvailableTypes().contains("Pink"));
        SourceList list(nullptr, false);
        audio::Stream stream({48000, 2});
        auto source = autoShotSource(list, stream);
        const auto stopRun = qScopeGuard([shot] { shot->stop(); });
        feedAutoShot(*source, 2);
        shot->setWorkflow(AutoShotStateMachine::DelayFind);
        shot->start(&list);
        QVERIFY(startNoise(*shot, generator));
        QCOMPARE(shot->m_phase, AutoShotStateMachine::Phase::Find);
        queueDelayFinder(*source, {480, 500, 520});
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Running));
        QCOMPARE(shot->m_readings.size(), std::size_t(3));
        // Readings beyond a third of the finder length are rejected, unstable ones are not accepted.
        emitDelayFinder(*source, long(InputSource::DELAY_FINDER_SIZE / 2 - 1), 3);
        emitDelayFinder(*source, 470, 1);
        emitDelayFinder(*source, 480, 2);
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Running));
        emitDelayFinder(*source, 481, 1);
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Decision));
        QCOMPARE(shot->m_foundDelay, 480L);
        QCOMPARE(source->delay(), 0);
        QTRY_VERIFY(!generator.getEnabled());
        QCOMPARE(shot->primaryAction(), QString("Apply delay"));

        shot->primary();
        QCOMPARE(source->delay(), 480);
        QVERIFY(startNoise(*shot, generator));
        QCOMPARE(shot->m_phase, AutoShotStateMachine::Phase::Verify);
        // estimatedDelta is relative to the applied delay.
        emitDelayFinder(*source, 1, 2);
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Complete));
        QVERIFY(shot->result().contains("Verified"));
        QCOMPARE(source->delay(), 480);
        QTRY_VERIFY(!generator.getEnabled());

        source->setDelay(0);
        shot->start(&list);
        QVERIFY(startNoise(*shot, generator));
        emitDelayFinder(*source, 480, 3);
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Decision));
        shot->secondary();
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Complete));
        QCOMPARE(source->delay(), 0);
    }

    void delaySpeakerUsesStoredSampleRate()
    {
        SourceList list(nullptr, false);
        audio::Stream stream({96000, 2});
        auto source = autoShotSource(list, stream);
        const auto stored = source->store();
        QVERIFY(stored);
        QCOMPARE(stored->sampleRate(), 96000u);

        const auto outcome = AutoShotAnalysis::delayChange(stored, stored, 960, 1440);
        QVERIFY(outcome.ok);
        QVERIFY(outcome.text.contains("10.00 ms"));
        QVERIFY(outcome.text.contains("5.00 ms"));
        QVERIFY(outcome.text.contains("applied to the input"));

        auto other = std::make_shared<Stored>();
        other->setSampleRate(48000);
        QVERIFY(!AutoShotAnalysis::delayChange(stored, Shared::Source(other), 960, 1440).ok);
    }

    void autoShotAlignsTopAndSubAndAverages()
    {
        auto& generator = autoShotGenerator();
        auto* shot = generator.autoShot();
        QTRY_VERIFY(generator.getAvailableTypes().contains("Pink"));
        SourceList list(nullptr, false);
        audio::Stream stream({48000, 2});
        auto source = autoShotSource(list, stream, Meta::Input::FFT14);
        const auto stopRun = qScopeGuard([shot] { shot->stop(); });
        shot->setWorkflow(AutoShotStateMachine::TopSub);
        shot->start(&list);
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Prompt));
        QVERIFY(!shot->noiseActive());
        shot->primary();
        QVERIFY(startNoise(*shot, generator));
        emitDelayFinder(*source, 0, 3);
        QCOMPARE(shot->m_phase, AutoShotStateMachine::Phase::Settle);
        feedAutoShot(*source, 24);
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Prompt));
        QCOMPARE(list.count(), 2);
        shot->primary();
        QVERIFY(startNoise(*shot, generator));
        // The sub arrives with inverted polarity.
        feedAutoShot(*source, 24, 0.1f, -1.f);
        QVERIFY2(shot->state() == AutoShotStateMachine::Decision, qPrintable(shot->error()));
        QVERIFY2(shot->result().contains("Invert the sub polarity"), qPrintable(shot->result()));
        bool suggested = false, predicted = false;
        for (int i = 0; i < list.count(); ++i) {
            suggested |= list.get(i)->name() == "Sub (suggested)";
            if (auto sum = std::dynamic_pointer_cast<Union>(list.get(i)))
                predicted |= sum->name() == "Top + sub (predicted)";
        }
        QVERIFY(suggested && predicted);
        shot->secondary();
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Complete));
        QTRY_VERIFY(!generator.getEnabled());
        QCOMPARE(source->mode(), Meta::Input::FFT14);

        source->setMode(Meta::Input::FFT10);
        list.setSelected(0);
        shot->setWorkflow(AutoShotStateMachine::SpatialAverage);
        shot->setPositions(2);
        const auto before = list.count();
        shot->start(&list);
        for (int position = 0; position < 2; ++position) {
            QCOMPARE(shot->state(), int(AutoShotStateMachine::Prompt));
            shot->primary();
            QVERIFY(startNoise(*shot, generator));
            feedAutoShot(*source, 4);
        }
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Complete));
        QCOMPARE(list.count(), before + 3);
        auto average = std::dynamic_pointer_cast<Union>(list.get(list.count() - 1));
        QVERIFY(average);
        QCOMPARE(average->operation(), Union::Avg);
        QCOMPARE(average->type(), Union::Power);
        QCOMPARE(average->count(), 2);
    }

    void negativeAlignmentDelaysTopInPrediction()
    {
        SourceList list(nullptr, false);
        auto makeTrace = [](const QString& name, bool delayed) {
            auto source = std::make_shared<Stored>();
            QJsonArray rows;
            for (int frequency = 60; frequency <= 150; ++frequency) {
                const double phase = delayed ? -2 * M_PI * frequency * 0.001 : 0;
                rows.append(QJsonArray{frequency, 1.0, 1.0, phase, 0.95});
            }
            source->fromJSON(
                QJsonObject{{"name", name}, {"sampleRate", 48000}, {"ftdata", rows}, {"impulse", QJsonArray{}}});
            source->setActive(true);
            return source;
        };
        auto top = makeTrace("Top", false);
        auto sub = makeTrace("Sub", true);
        list.appendItem(Shared::Source(top), true);
        list.appendItem(Shared::Source(sub), true);
        const auto outcome = AutoShotAnalysis::alignTopSub(list, Shared::Source(top), Shared::Source(sub), 60, 150);

        QVERIFY2(outcome.ok && outcome.text.contains("Delay the top"), qPrintable(outcome.text));
        std::shared_ptr<Stored> suggestedTop;
        std::shared_ptr<Stored> suggestedSub;
        std::shared_ptr<Union> predicted;
        for (int i = 0; i < list.count(); ++i) {
            if (list.get(i)->name() == "Top (suggested)")
                suggestedTop = std::dynamic_pointer_cast<Stored>(list.get(i));
            else if (list.get(i)->name() == "Sub (suggested)")
                suggestedSub = std::dynamic_pointer_cast<Stored>(list.get(i));
            else if (list.get(i)->name() == "Top + sub (predicted)")
                predicted = std::dynamic_pointer_cast<Union>(list.get(i));
        }
        QVERIFY(suggestedTop);
        QVERIFY(suggestedSub);
        QVERIFY(predicted);
        QVERIFY(std::abs(suggestedTop->delay() - 1.f) <= 0.02f);
        QCOMPARE(suggestedSub->delay(), sub->delay());
        QCOMPARE(predicted->getSource(0), Shared::Source(suggestedTop));
        QCOMPARE(predicted->getSource(1), Shared::Source(suggestedSub));
    }

    void autoShotProposesEqForStoredTrace()
    {
        auto& generator = autoShotGenerator();
        auto* shot = generator.autoShot();
        SourceList list(nullptr, false);
        audio::Stream stream({48000, 2});
        auto source = autoShotSource(list, stream, Meta::Input::FFT14);
        const auto stopRun = qScopeGuard([shot] { shot->stop(); });
        source->setAverageType(Meta::Input::FIFO);
        source->setAverage(16);
        feedAutoShot(*source, 64);
        auto flat = source->store();
        flat->setName("Flat");
        list.appendItem(flat, true);
        list.setSelected(list.count() - 1);
        auto* target = TargetTrace::getInstance();
        const auto targetShown = target->show();
        target->setShow(false);
        const auto restoreTarget = qScopeGuard([target, targetShown] { target->setShow(targetShown); });
        shot->setWorkflow(AutoShotStateMachine::EqProposal);
        shot->start(&list);
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Complete));
        QVERIFY2(shot->result().contains("No filters are needed"), qPrintable(shot->message()));
        QVERIFY(shot->result().contains("smoothed response shape"));
        QVERIFY(shot->result().contains("broadband level offset"));
        QVERIFY(!generator.getEnabled());
        QCOMPARE(list.count(), 2);

        // A +6 dB microphone gain is a broadband offset, not an EQ target.
        source->resetAverage();
        feedAutoShot(*source, 64, 0.1f, 2.f);
        auto louder = source->store();
        list.appendItem(louder, true);
        list.setSelected(list.count() - 1);
        shot->start(&list);
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Complete));
        QVERIFY2(shot->result().contains("No filters are needed"), qPrintable(shot->message()));

        // A visible target trace becomes the reference and the proposal is created as an Equalizer.
        target->setShow(true);
        target->setActive(true);
        list.setSelected(1);
        const auto count = list.count();
        shot->start(&list);
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Complete));
        QVERIFY2(shot->result().contains("against the target trace"), qPrintable(shot->message()));
        QCOMPARE(list.count(), count + 1);
        auto equalizer = std::dynamic_pointer_cast<Source::Equalizer>(list.get(count));
        QVERIFY(equalizer);
        QCOMPARE(equalizer->name(), QString("EQ proposal for Flat"));
        QVERIFY(equalizer->sourceList()->count() > 0);
        auto filter = std::dynamic_pointer_cast<FilterSource>(equalizer->sourceList()->get(0));
        QVERIFY(filter);
        QCOMPARE(filter->type(), Meta::Filter::Type::Peak);
        QVERIFY(!generator.getEnabled());
    }

    void autoShotPanelIsCompactAndSelectable()
    {
        auto& generator = autoShotGenerator();
        auto* shot = generator.autoShot();
        shot->m_hasSessionLevel = false;
        shot->setWorkflow(AutoShotStateMachine::LevelCheck);
        SourceList list(nullptr, false);
        QQuickWindow window;
        window.resize(900, 600);
        Settings settings("autoshot-ui");
        remote::Client remoteClient(settings.getGroup("apiClient"));
        provideTestQmlServices();
        QQmlEngine engine;
        qmlservices::provide(&list);
        qmlservices::provide(&generator);
        qmlservices::provide(&remoteClient);
        provideTestAppearance(false);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine, "OpenForkMeasure.Generator", "GeneratorProperties");
        QTRY_VERIFY(!component.isLoading());
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        auto* panel = qobject_cast<QQuickItem*>(object.get());
        QVERIFY(panel);
        auto* outputDevices = panel->findChild<audio::DeviceModel*>();
        QVERIFY(outputDevices);
        QCOMPARE(outputDevices->scope(), audio::DeviceModel::OutputOnly);
        auto* outputPicker = panel->findChild<QQuickItem*>("generatorOutputDevice");
        QVERIFY(outputPicker);
        QTRY_COMPARE(outputPicker->property("currentIndex").toInt(), -1);
        QCOMPARE(outputPicker->property("displayText").toString(), outputPicker->property("count").toInt() > 0
                                                                       ? QString("Select output device")
                                                                       : QString("No output devices"));
        panel->setParentItem(window.contentItem());
        panel->setSize(QSizeF(900, 600));
        window.show();
        auto* outputSettings = panel->findChild<QQuickItem*>("generatorOutputSettings");
        auto* autoShotSettings = panel->findChild<QQuickItem*>("analysisAutoShotSettings");
        QVERIFY(outputSettings && autoShotSettings);
        QTRY_VERIFY(autoShotSettings->mapToItem(panel, QPointF()).y() >=
                    outputSettings->mapToItem(panel, QPointF(0, outputSettings->height())).y());
        auto* dropdown = panel->findChild<QQuickItem*>("autoShotWorkflow");
        QVERIFY(dropdown);
        QTRY_VERIFY(dropdown->width() > 0 && dropdown->isVisible());
        QCOMPARE(dropdown->property("currentText").toString(), QString("Level check"));
        auto* start = panel->findChild<QQuickItem*>("autoShotStart");
        auto* details = panel->findChild<QQuickItem*>("autoShotDetails");
        auto* description = panel->findChild<QQuickItem*>("autoShotDescription");
        QVERIFY(start && details && description);
        QVERIFY(start->property("enabled").toBool());
        // Start, preset and details share the first row.
        QCOMPARE(start->mapToScene(QPointF()).y(), dropdown->mapToScene(QPointF()).y());
        QVERIFY(!description->isVisible());
        const auto center = dropdown->mapToScene(QPointF(dropdown->width() / 2, dropdown->height() / 2)).toPoint();
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, center);
        auto* popup = dropdown->property("popup").value<QObject*>();
        QVERIFY(popup);
        QTRY_VERIFY(popup->property("opened").toBool());
        const auto transferIndex = int(AutoShotStateMachine::Transfer);
        for (int step = 0; step < dropdown->property("count").toInt(); ++step) {
            const auto highlighted = dropdown->property("highlightedIndex").toInt();
            if (highlighted == transferIndex)
                break;
            QTest::keyClick(&window, highlighted < transferIndex ? Qt::Key_Down : Qt::Key_Up);
        }
        QCOMPARE(dropdown->property("highlightedIndex").toInt(), transferIndex);
        QTest::keyClick(&window, Qt::Key_Return);
        QTRY_COMPARE(shot->workflow(), int(AutoShotStateMachine::Transfer));
        QVERIFY(!start->property("enabled").toBool());
        auto* recommended = panel->findChild<QQuickItem*>("autoShotRecommended");
        QVERIFY(recommended && recommended->isVisible());
        QCOMPARE(recommended->mapToScene(QPointF()).y(), dropdown->mapToScene(QPointF()).y());
        auto* sessionLevel = panel->findChild<QQuickItem*>("autoShotSessionLevel");
        QVERIFY(sessionLevel && sessionLevel->isVisible());
        QVERIFY(QMetaObject::invokeMethod(details, "toggle"));
        QTRY_VERIFY(description->isVisible());
        const auto screenshots = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
        if (!screenshots.isEmpty())
            QVERIFY(window.grabWindow().save(QDir(screenshots).filePath("auto-shot-panel.png")));
        QSignalSpy narrowFrames(&window, &QQuickWindow::frameSwapped);
        window.resize(340, 600);
        panel->setSize(QSizeF(340, 600));
        QTRY_COMPARE(window.width(), 340);
        QTRY_VERIFY(start->mapToScene(QPointF(start->width(), 0)).x() <= 340);
        if (!screenshots.isEmpty()) {
            QTRY_VERIFY(!narrowFrames.isEmpty());
            QVERIFY(window.grabWindow().save(QDir(screenshots).filePath("auto-shot-panel-narrow.png")));
        }

        // Automation output gains are fractional; the integer UI control must not write
        // its rounded display value back when the model updates it.
        shot->setWorkflow(AutoShotStateMachine::LevelCheck);
        audio::Stream stream({48000, 2});
        auto source = autoShotSource(list, stream);
        shot->start(&list);
        shot->m_timer.stop();
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Listening));
        feedAutoShot(*source, 1, 0.01f);
        shot->tick();
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Ramping));
        QVERIFY(QTest::qWaitFor([&] {
            return generator.getEnabled() && shot->m_pendingEnabled.empty() && shot->m_pendingTypes.empty() &&
                   shot->m_pendingGains.empty();
        }));
        shot->tick();
        QCOMPARE(shot->state(), int(AutoShotStateMachine::LevelSetup));
        shot->requestGain(-19.25f);
        QTRY_COMPARE(generator.gain(), -19.25f);
        QTRY_VERIFY(shot->m_pendingGains.empty());
        QCOMPARE(shot->state(), int(AutoShotStateMachine::LevelSetup));
        auto* assistant = panel->findChild<QObject*>("autoShotAssistant");
        QVERIFY(assistant);
        QTRY_VERIFY(assistant->property("visible").toBool());
        QVERIFY(assistant->property("modal").toBool());
        auto* assistantStop = panel->findChild<QQuickItem*>("autoShotAssistantStop");
        auto* primary = panel->findChild<QQuickItem*>("autoShotPrimary");
        QVERIFY(assistantStop && primary);
        window.resize(360, 480);
        QTest::qWait(100);
        QVERIFY(assistantStop->mapToScene(QPointF()).y() >= 0);
        QVERIFY(assistantStop->mapToScene(QPointF(assistantStop->width(), assistantStop->height())).x() <= 360);
        QVERIFY(primary->mapToScene(QPointF(0, primary->height())).y() <= 480);
        if (!screenshots.isEmpty())
            QVERIFY(window.grabWindow().save(QDir(screenshots).filePath("auto-shot-assistant.png")));
        QTest::keyClick(&window, Qt::Key_Escape);
        QTRY_VERIFY(!assistant->property("visible").toBool());
        QCOMPARE(shot->state(), int(AutoShotStateMachine::Idle));
        QTRY_VERIFY(!generator.getEnabled());

        auto stored = source->store();
        QVERIFY(stored);
        list.appendItem(stored, true);
        list.setSelected(list.count() - 1);
        shot->m_hasSessionLevel = false;
        shot->setWorkflow(AutoShotStateMachine::EqProposal);
        QTRY_VERIFY(start->property("enabled").toBool());
        QCOMPARE(start->property("text").toString(), QString("Analyse selected trace"));
        QVERIFY2(warnings.isEmpty(), "Auto-shot panel emitted QML warnings");
    }
};

QTEST_MAIN(AutoShotTest)
#include "tst_autoshot.moc"
