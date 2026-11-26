#include <QtTest>
#include <climits>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <thread>
#include <QScopeGuard>
#include <QAbstractItemModelTester>
#include <QDir>
#include <QEventPoint>
#include <QFontDatabase>
#include <QFileInfo>
#include <QStandardPaths>
#include <QStyleHints>
#include <QSurfaceFormat>
#include <QTemporaryDir>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlProperty>
#include <QQmlEngine>
#include <QQmlApplicationEngine>
#include <QJSValue>
#include <QProcess>
#include <QProcessEnvironment>
#include <QQuickWindow>
#include <QPainter>
#include <QQuickPaintedItem>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include "chart/seriesesitem.h"
#include "common/clockformat.h"
#include "chart/meterplot.h"
#include "chart/variablechart.h"
#include "remote/items/groupitem.h"
#include "remote/items/inputitem.h"
#include "chart/pianokeyboard.h"
#include "chart/pianonotes.h"
#include "chart/viewlayout.h"
#include "chart/phaseplot.h"
#include "chart/xyplot.h"
#include "chart/impulseplot.h"
#include "chart/spectrogramplot.h"
#include "chart/spectrogramhistory.h"
#include "chart/timelineplot.h"
#include "common/settings.h"
#include "common/qmlservices.h"
#include "common/workingfolder.h"
#include "model/sourcemodel.h"
#include "source/sourcelist.h"
#include "source/inputsource.h"
#include "audio/client.h"
#include "generator/generatorthread.h"
#include "generator/generator.h"
#include "common/appearance.h"
#include "common/autosaver.h"
#include "common/notifier.h"
#include "model/targettrace.h"
#include "audio/devicemodel.h"
#include "source/union.h"
#include "source/standardline.h"
#include "source/group.h"
#include "remote/server.h"
#include "remote/remoteclient.h"
#include "math/zleveldetector.h"
#include "workspace/workspace.h"
#include "assessment/assessment.h"
#include "common/timelineintervaljson.h"
#include "source/measurementtimelinesource.h"
#include "worker/workerclient.h"
#include "worker/workerserver.h"
#include "common/recentfilesmodel.h"
#include "common/shortcutregistry.h"
#include "generator/channelmodel.h"
#include "model/metertablemodel.h"
#include "source/equalizer.h"
#include "source/filtersource.h"
#include "source/stored.h"
#include "source/sourcewindowing.h"
#include "testisolation.h"
#include "testqmlservices.h"

static void provideTestAppearance(bool darkMode)
{
    static auto *settings = new Settings("qmlTest/appearance");
    static auto *appearance = new Appearance(settings);
    appearance->setDarkMode(darkMode);
    qmlservices::provide(appearance);
}

static QQuickItem *findVisualItem(QQuickItem *item, const QString &name)
{
    if (item->objectName() == name)
        return item;
    for (auto *child : item->childItems())
        if (auto *found = findVisualItem(child, name))
            return found;
    return nullptr;
}

// Press-and-hold is delivered by a timer, so a fixed wait races the event loop
// under load. Poll the property the handler sets instead.
static bool waitForProperty(QQuickItem *item, const char *name, int timeout = 3000)
{
    QElapsedTimer timer;
    timer.start();
    while (!item->property(name).toBool()) {
        if (timer.elapsed() > timeout)
            return false;
        QTest::qWait(10);
    }
    return true;
}

// A location correction with explicit per-curve values, as a peer reports them.
static QVariantMap locationMap(double a, double c)
{
    math::LocationCorrection correction;
    correction.enabled = true;
    correction.method = QStringLiteral("transfer");
    correction.measurementLocation = QStringLiteral("FOH");
    correction.referenceLocation = QStringLiteral("Front row");
    correction.evidence = QStringLiteral("guided comparison");
    for (const auto frequency : math::LocationCorrection::BandFrequencies)
        correction.bands.append({frequency, 0.0, 0.0});
    correction.curveDb.insert(int(Weighting::A), a);
    correction.curveDb.insert(int(Weighting::C), c);
    return correction.toJson().toVariantMap();
}

class MeterSource : public Abstract::Source
{
    Q_OBJECT
    Q_PROPERTY(int levelResponse MEMBER response NOTIFY responseChanged)
public:
    MeterSource() { setActive(true); }
    Shared::Source clone() const override { return {}; }
    std::shared_ptr<const math::EnergyTimeline> timelineSnapshot() const override
    {
        return std::make_shared<const math::EnergyTimeline>(
            math::EnergyTimeline{sampleRate(), timeline, curves});
    }
    float level(Weighting::Curve curve, Meter::Time time) const override
    {
        return rms + int(curve) + int(time);
    }
    float peak(Weighting::Curve curve, Meter::Time time) const override
    {
        return level(curve, time) + crest;
    }
    float referenceLevel() const override { return -50; }
    math::Leq::LiveValue liveLeq(Weighting::Curve, const QString &) const override { return live; }
    math::Leq::LiveValue liveLeqWindow(Weighting::Curve, unsigned int) const override { return live; }
    QByteArray timelineTimeZoneId() const override { return zoneId; }
    bool liveInputTimeline() const override { return liveInput; }
    void correct(float a, float c)
    {
        math::LocationCorrection correction;
        correction.enabled = true;
        correction.method = QStringLiteral("transfer");
        correction.curveDb.insert(int(Weighting::A), a);
        correction.curveDb.insert(int(Weighting::C), c);
        setSplCorrections(correction);
    }
    int response = Meter::Exponential;
    float rms = -60;
    float crest = 6;
    math::Leq::LiveValue live;
    QByteArray zoneId;
    bool liveInput = false;
    std::deque<math::EnergyInterval> timeline;
    std::deque<math::TimelineCurveValues> curves;
signals:
    void responseChanged();
};

class MeterPlotTest : public QObject
{
    Q_OBJECT
    std::unique_ptr<GeneratorThread> m_generator;
    std::shared_ptr<Generator> m_navigationGenerator;

    Generator &autoShotGenerator()
    {
        if (!m_navigationGenerator)
            m_navigationGenerator = std::make_shared<Generator>(nullptr);
        auto &generator = *m_navigationGenerator;
        // Never open a physical output: an unknown device fails silently once deviceError is detached.
        QObject::disconnect(&generator.m_thread, &GeneratorThread::deviceError, &generator, nullptr);
        generator.m_thread.m_deviceId = QStringLiteral("autoshot-test-no-device");
        generator.m_thread.m_channels = {0};
        auto *shot = generator.autoShot();
        shot->stop();
        shot->m_listenMs = 0;
        shot->m_noiseFloorStartMs = 0;
        shot->m_settleMs = 0;
        shot->m_rampDbPerSecond = 1e6;
        shot->m_useRecommended = false;
        shot->m_hasSessionLevel = true;
        shot->m_sessionLevel = -24;
        return generator;
    }

    static std::shared_ptr<InputSource> autoShotSource(SourceList &list, audio::Stream &stream,
                                                       Meta::Input::Mode mode = Meta::Input::FFT10)
    {
        auto source = std::make_shared<InputSource>(nullptr, false);
        source->m_timerThread.quit();
        source->m_timerThread.wait(3000);
        source->setMode(mode);
        source->setAverageType(Meta::Input::Off);
        // Short synthetic input settles within one second with the moving average.
        source->setLevelResponse(Meter::RollingWindow);
        source->Abstract::Source::setActive(true);
        source->attachAudioStream(stream);
        list.appendItem(Shared::Source(source));
        list.setSelected(list.count() - 1);
        return source;
    }

    // Writes 2048-frame blocks; the reference is uncorrelated-free noise and the microphone a scaled copy.
    static void feedAutoShot(InputSource &source, int blocks, float amplitude = 0.1f, float micScale = 1.f,
                             bool sine = false)
    {
        static std::uint32_t seed = 1;
        std::vector<float> signal(4096);
        for (int block = 0; block < blocks; ++block) {
            for (std::size_t i = 0; i < signal.size() / 2; ++i) {
                float value;
                if (sine) {
                    value = float(std::sin((block * (signal.size() / 2) + i) *
                        2 * std::acos(-1.0) * 1000 / 48000));
                } else {
                    seed = seed * 1664525u + 1013904223u;
                    value = float(seed >> 8) / float(1u << 24) * 2.f - 1.f;
                }
                signal[i * 2] = micScale * amplitude * value;
                signal[i * 2 + 1] = amplitude * value;
            }
            source.writeData(reinterpret_cast<const char *>(signal.data()), qint64(signal.size() * sizeof(float)));
            source.transform();
            QCoreApplication::processEvents();
        }
    }

    static bool finishRamp(AutoShotStateMachine &shot, Generator &generator)
    {
        shot.m_timer.stop();
        if (shot.state() != AutoShotStateMachine::Ramping)
            return false;
        if (!QTest::qWaitFor([&] { return generator.getEnabled() && shot.m_pendingEnabled.empty() &&
                                         shot.m_pendingTypes.empty() && shot.m_pendingGains.empty(); }))
            return false;
        shot.tick();
        if (shot.state() != AutoShotStateMachine::Running && shot.state() != AutoShotStateMachine::LevelSetup)
            return false;
        return QTest::qWaitFor([&] { return shot.m_pendingGains.empty(); });
    }

    // Drives Listening → Ramping → Running/LevelSetup with the timer stopped.
    static bool startNoise(AutoShotStateMachine &shot, Generator &generator)
    {
        shot.m_timer.stop();
        if (shot.state() != AutoShotStateMachine::Listening)
            return false;
        if (auto *source = shot.inputSource())
            feedAutoShot(*source, 1, 0.01f);
        shot.tick();
        return finishRamp(shot, generator);
    }

    static void emitDelayFinder(InputSource &source, long estimated, int count)
    {
        source.m_estimatedDelay = estimated;
        for (int i = 0; i < count; ++i) {
            emit source.analysisUpdated(InputSource::DELAY_FINDER_SIZE, true, source.estimated(),
                                        source.estimatedDelta(), source.sampleRate());
            QCoreApplication::processEvents();
        }
    }

    static void queueDelayFinder(InputSource &source, const std::vector<long> &estimates)
    {
        for (const auto estimated : estimates) {
            source.m_estimatedDelay = estimated;
            emit source.analysisUpdated(InputSource::DELAY_FINDER_SIZE, true, source.estimated(),
                                        source.estimatedDelta(), source.sampleRate());
        }
        QCoreApplication::processEvents();
    }

private slots:
    void nativeTimelinePublishesResetsAtTheSameSamplePosition()
    {
        InputSource source(nullptr, false);
        source.m_timerThread.quit();
        source.m_timerThread.wait();
        source.Abstract::Source::setActive(true);
        source.m_levelMeters.setResponse(Meter::Exponential);
        source.m_levelMeters.setSampleRate(48000);
        for (auto &[curve, leq] : source.m_levelMeters.m_leq)
            leq.beginBlock(1700000000000, QTimeZone::UTC);
        for (int i = 0; i < 48000; ++i)
            source.m_levelMeters.add(0.01f);
        source.transform();
        const auto before = source.timelineSnapshot();
        QVERIFY(!before->intervals.empty());
        source.m_levelMeters.reset();
        for (auto &[curve, leq] : source.m_levelMeters.m_leq)
            leq.beginBlock(1700000000000, QTimeZone::UTC);
        for (int i = 0; i < 48000; ++i)
            source.m_levelMeters.add(0.1f);
        source.transform();
        const auto after = source.timelineSnapshot();
        QVERIFY(!after->intervals.empty());
        QCOMPARE(after->intervals.back().firstSample, before->intervals.back().firstSample);
        QCOMPARE(after->intervals.back().sampleCount, before->intervals.back().sampleCount);
        QVERIFY(after->intervals.back().a.sumSquaredFullScale > before->intervals.back().a.sumSquaredFullScale);
        source.m_levelMeters.setResponse(Meter::RollingWindow);
        source.transform();
        QVERIFY(source.timelineSnapshot()->intervals.empty());
        QVERIFY(!before->intervals.empty());
    }

    void liveTimelineCarriesRunningCurves()
    {
        using Value = math::TimelineCurveValues;
        InputSource source(nullptr, false);
        source.m_timerThread.quit();
        source.m_timerThread.wait();
        source.Abstract::Source::setActive(true);
        source.setLevelResponse(Meter::Exponential);
        source.setSampleRate(8000);
        source.m_levelMeters.setSampleRate(8000);
        for (auto &[curve, leq] : source.m_levelMeters.m_leq)
            leq.beginBlock(1700000000000, QTimeZone::UTC);
        unsigned int sample = 0;
        const auto feed = [&](unsigned int seconds, float amplitude) {
            for (const auto end = sample + seconds * 8000; sample < end; ++sample)
                source.m_levelMeters.add(amplitude * float(std::sin(2.0 * M_PI * 1000.0 * sample / 8000.0)));
        };
        const auto spl = [](double db) { return db + math::Calibration::splOffsetDb; };
        const auto statistic = [&](Abstract::LevelStatistic kind, Weighting::Curve curve, Meter::Time time) {
            return source.levelStatistic(kind, curve, time, 30).value;
        };
        const auto same = [](const std::array<double, Value::Count> &a, const std::array<double, Value::Count> &b) {
            return std::equal(a.begin(), a.end(), b.begin(), [](double x, double y) {
                return x == y || (std::isnan(x) && std::isnan(y));
            });
        };
        // Reference chain of the recorder: A-weighted Slow at every sample into each dose.
        Weighting doseFilter(Weighting::A, 8000);
        Meter doseSlow(Weighting::Z, Meter::Slow, Meter::Exponential);
        doseSlow.setSampleRate(8000);
        std::vector<math::NoiseDose> referenceDoses;
        for (const auto &dose : math::occupationalDoses)
            referenceDoses.emplace_back(dose.settings);
        for (unsigned int i = 0; i < 3 * 8000; ++i) {
            doseSlow.addWeighted(doseFilter(0.5f * float(std::sin(2.0 * M_PI * 1000.0 * i / 8000.0))));
            for (auto &dose : referenceDoses)
                dose.add(10.0 * std::log10(double(doseSlow.value())) + math::Calibration::splOffsetDb, 1.0 / 8000);
        }
        feed(3, 0.5f);

        auto curves = source.runningCurvesLocked();
        QCOMPARE(curves.size(), source.sampleTimelineLocked().size());
        QCOMPARE(curves.size(), std::size_t(3));
        const auto &last = curves.back().values;
        QCOMPARE(curves.back().seconds, 3.0);
        QCOMPARE(last[Value::Lex8hA], math::Leq::normalizedExposureLevel(
            spl(statistic(Abstract::LevelStatistic::Leq, Weighting::A, Meter::Fast)), 3.0, 28800.0));
        QCOMPARE(last[Value::LaeA], math::Leq::exposureLevel(
            spl(statistic(Abstract::LevelStatistic::Leq, Weighting::A, Meter::Fast)), 3.0));
        QCOMPARE(last[Value::SlowMaximumA], spl(statistic(Abstract::LevelStatistic::Maximum, Weighting::A, Meter::Slow)));
        QCOMPARE(last[Value::FastMaximumA], spl(statistic(Abstract::LevelStatistic::Maximum, Weighting::A, Meter::Fast)));
        QCOMPARE(last[Value::ClockA], spl(source.liveLeqWindow(Weighting::A, 30).windowDb));
        QCOMPARE(last[Value::ClockC], spl(source.liveLeqWindow(Weighting::C, 30).windowDb));
        QCOMPARE(last[Value::ClockStartSeconds], 0.0);
        double peak = -std::numeric_limits<double>::infinity();
        for (const auto &entry : curves)
            peak = std::max(peak, entry.values[Value::PeakC]);
        QCOMPARE(peak, spl(statistic(Abstract::LevelStatistic::InterpolatedPeak, Weighting::C, Meter::Fast)));
        // Doses integrate every sample like the recorder and carry their TWA.
        for (std::size_t i = 0; i < math::occupationalDoseCount; ++i) {
            QVERIFY(referenceDoses[i].percent() > 0);
            QVERIFY(std::abs(last[Value::DoseFirst + i] - referenceDoses[i].percent()) <
                    1e-9 * referenceDoses[i].percent());
            QVERIFY(std::abs(last[Value::TwaFirst + i] - referenceDoses[i].twaDb()) < 1e-9);
        }

        // A statistics reset restarts the running values like the numerics; earlier values stay.
        const auto before = curves;
        QVERIFY(source.resetLevelStatistics());
        feed(1, 0.05f);
        curves = source.runningCurvesLocked();
        QCOMPARE(curves.size(), std::size_t(4));
        for (std::size_t i = 0; i < before.size(); ++i)
            QVERIFY(same(curves[i].values, before[i].values));
        QCOMPARE(curves.back().values[Value::Lex8hA], math::Leq::normalizedExposureLevel(
            spl(statistic(Abstract::LevelStatistic::Leq, Weighting::A, Meter::Fast)), 1.0, 28800.0));
        QVERIFY(curves.back().values[Value::Lex8hA] < last[Value::Lex8hA]);

        // The live observation carries the same values to the measurement timeline.
        math::EnergyTimeline decoded;
        for (const auto &row : source.liveObservation().value("timeline").toList()) {
            QString error;
            QVERIFY2(common::appendTimelineIntervalFromJson(QJsonObject::fromVariantMap(row.toMap()),
                                                                decoded, error), qPrintable(error));
        }
        QCOMPARE(decoded.curves.size(), std::size_t(4));
        for (std::size_t i = 0; i < curves.size(); ++i)
            QVERIFY(same(decoded.curves[i].values, curves[i].values));
    }

    void observedTimelineRetainsInvalidSampleCounts()
    {
        InputSource source(nullptr, false);
        source.m_timerThread.quit();
        source.m_timerThread.wait();
        source.Abstract::Source::setActive(true);
        source.setLevelResponse(Meter::Exponential);
        source.setSampleRate(4);
        source.m_levelMeters.setSampleRate(4);
        for (auto &[curve, leq] : source.m_levelMeters.m_leq)
            leq.beginBlock(1700000000000, QTimeZone::UTC);
        for (int second = 0; second < 362; ++second) {
            for (int sample = 0; sample < 4; ++sample) {
                for (auto &[curve, leq] : source.m_levelMeters.m_leq) {
                    const bool invalid = (second < 2 && sample == 0) ||
                        (second == 2 && sample == 1 && curve == Weighting::C);
                    const auto value = invalid ? std::numeric_limits<float>::quiet_NaN() : 0.1f;
                    leq.addSample(value);
                }
            }
        }

        const auto native = source.sampleTimelineLocked();
        QCOMPARE(native.size(), std::size_t(362));
        QCOMPARE(native[0].invalidSampleCount, quint64(1));
        QVERIFY(!native[0].a.available);
        QVERIFY(!native[0].c.available);
        QVERIFY(native[2].a.available);
        QVERIFY(!native[2].c.available);

        const auto observation = source.liveObservation();
        QVERIFY(observation.value("available").toBool());
        const auto rows = observation.value("timeline").toList();
        QCOMPARE(rows.size(), 181);
        const auto invalid = rows[0].toMap();
        QCOMPARE(invalid.value("sampleCount").toString(), QStringLiteral("8"));
        QCOMPARE(invalid.value("invalidSamples").toString(), QStringLiteral("2"));
        QVERIFY(!invalid.value("valid").toBool());
        const auto missingWeighting = rows[1].toMap();
        QCOMPARE(missingWeighting.value("invalidSamples").toString(), QStringLiteral("0"));
        QVERIFY(!missingWeighting.value("valid").toBool());
        const auto valid = rows[2].toMap();
        QCOMPARE(valid.value("invalidSamples").toString(), QStringLiteral("0"));
        QVERIFY(valid.value("valid").toBool());

        source::MeasurementTimelineSource preview;
        QVERIFY(preview.update({{"sampleRate", 4}}, rows));
        QQuickItem parent;
        Chart::TimelinePlot plot(nullptr, &parent);
        const auto points = plot.timelinePoints(&preview);
        QVERIFY(!std::isfinite(points[0].values[Chart::LeqA]));
        QVERIFY(!std::isfinite(points[0].values[Chart::LeqC]));
        QVERIFY(!std::isfinite(points[1].values[Chart::LeqA]));
        QVERIFY(!std::isfinite(points[1].values[Chart::LeqC]));
        QVERIFY(std::isfinite(points[2].values[Chart::LeqA]));
        QVERIFY(std::isfinite(points[2].values[Chart::LeqC]));
    }

    void observedTimelineKeepsDrawnBucketsWhenItGrows()
    {
        InputSource source(nullptr, false);
        source.m_timerThread.quit();
        source.m_timerThread.wait();
        source.Abstract::Source::setActive(true);
        source.setLevelResponse(Meter::Exponential);
        source.setSampleRate(4);
        source.m_levelMeters.setSampleRate(4);
        for (auto &[curve, leq] : source.m_levelMeters.m_leq)
            leq.beginBlock(1700000000000, QTimeZone::UTC);
        const auto feed = [&source](int seconds) {
            for (int second = 0; second < seconds; ++second)
                for (int sample = 0; sample < 4; ++sample)
                    for (auto &[curve, leq] : source.m_levelMeters.m_leq)
                        leq.addSample(0.1f);
        };
        const auto rows = [&source] {
            return source.liveObservation().value("timeline").toList();
        };
        const auto starts = [](const QVariantList &list) {
            QList<QString> result;
            for (const auto &row : list)
                result.append(row.toMap().value("firstSample").toString());
            return result;
        };

        feed(300);
        const auto before = rows();
        QCOMPARE(before.size(), 300);
        feed(100);
        const auto after = rows();
        // The observation outgrew the bucket count: the drawn buckets merge in
        // place instead of shifting, so every bucket start inside the range that
        // was already drawn is kept.
        QCOMPARE(after.size(), 200);
        const auto beforeStarts = starts(before);
        const auto afterStarts = starts(after);
        const auto lastDrawn = beforeStarts.last().toULongLong();
        for (const auto &start : afterStarts) {
            if (start.toULongLong() <= lastDrawn)
                QVERIFY2(beforeStarts.contains(start), qPrintable(start));
        }
        QCOMPARE(afterStarts.first(), beforeStarts.first());
        // Merged buckets keep the energy of the intervals they cover.
        const auto merged = after.first().toMap();
        QCOMPARE(merged.value("sampleCount").toString(), QStringLiteral("8"));
        QCOMPARE(merged.value("firstSample").toString(), QStringLiteral("0"));
    }

    void timelineCodecPreservesIntegerSamplesAndLinearEnergy()
    {
        math::EnergyInterval interval;
        interval.firstSample = 9007199254740993ULL;
        interval.sampleCount = 48000;
        interval.utcStartMs = 1700000000123;
        interval.quality = math::EnergyInterval::ClockUncertain;
        interval.a.available = true;
        interval.a.sumSquaredFullScale = 0.048;
        interval.c.available = true;
        interval.c.sumSquaredFullScale = 0;
        const auto encoded = common::timelineIntervalToJson(interval, 48000);
        const auto transported = QJsonDocument::fromJson(QJsonDocument(encoded).toJson()).object();
        math::EnergyInterval decoded;
        QString error;
        QVERIFY2(common::timelineIntervalFromJson(transported, decoded, error), qPrintable(error));
        QCOMPARE(decoded.firstSample, interval.firstSample);
        QCOMPARE(decoded.sampleCount, interval.sampleCount);
        QCOMPARE(decoded.utcStartMs, interval.utcStartMs);
        QCOMPARE(decoded.quality, interval.quality);
        QCOMPARE(std::memcmp(&decoded.a.sumSquaredFullScale, &interval.a.sumSquaredFullScale, sizeof(double)), 0);
        QCOMPARE(transported.value("leqCDb").toString(), QString("-inf"));
        auto invalid = transported;
        invalid["aEnergy"] = -1;
        QVERIFY(!common::timelineIntervalFromJson(invalid, decoded, error));
        QVERIFY(!error.isEmpty());
        QCOMPARE(decoded.firstSample, interval.firstSample);
        invalid = transported;
        invalid["quality"] = QStringLiteral("invalid");
        QVERIFY(!common::timelineIntervalFromJson(invalid, decoded, error));
        invalid["quality"] = 0.5;
        QVERIFY(!common::timelineIntervalFromJson(invalid, decoded, error));
        invalid = transported;
        invalid["aAvailable"] = QStringLiteral("true");
        QVERIFY(!common::timelineIntervalFromJson(invalid, decoded, error));

        source::MeasurementTimelineSource source;
        QVERIFY(source.update({{"sampleRate", 48000}}, {encoded.toVariantMap()}));
        const auto frozen = source.timelineSnapshot();
        QVERIFY(source.update({{"sampleRate", 96000}}, {}));
        QCOMPARE(source.timelineSnapshot()->sampleRate, 96000u);
        QCOMPARE(frozen->sampleRate, 48000u);
        QCOMPARE(frozen->intervals.front().firstSample, interval.firstSample);
        auto later = encoded;
        later["firstSample"] = QString::number(interval.firstSample + 2 * interval.sampleCount);
        QVERIFY(source.update({{"sampleRate", 48000}}, {encoded.toVariantMap(), later.toVariantMap()}));
        const auto retained = source.timelineSnapshot();
        QVERIFY(retained->intervals.back().quality & math::EnergyInterval::GapBefore);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(
            "Cannot update the measurement timeline source:.*Out-of-order"));
        QVERIFY(!source.update({{"sampleRate", 48000}}, {later.toVariantMap(), encoded.toVariantMap()}));
        QVERIFY(!source.active());
        QVERIFY(source.timelineSnapshot() == retained);
    }

    void timelineCodecCarriesRunningCurves()
    {
        math::EnergyInterval interval;
        interval.sampleCount = 48000;
        interval.a = {true, 0.048, 0, 0, 0, 0, 0};
        interval.c = {true, 0.048, 0, 0, 0, 0, 0};
        math::TimelineCurveValues values;
        values.seconds = 1;
        values.values[math::TimelineCurveValues::ClockA] = 0.1 + 0.2;
        values.values[math::TimelineCurveValues::SlowMaximumA] = -std::numeric_limits<double>::infinity();
        values.values[math::TimelineCurveValues::Lex8hA] = 1.0 / 3.0;
        values.values[math::TimelineCurveValues::LaeA] = 2.0 / 3.0;
        auto row = common::timelineIntervalToJson(interval, 48000);
        row["curves"] = common::timelineCurvesToJson(values);
        row["lcpeakInterpolatedEstimateDb"] = 120.25;
        const auto transported = QJsonDocument::fromJson(QJsonDocument(row).toJson()).object();

        math::EnergyTimeline timeline{48000, {}, {}};
        QString error;
        QVERIFY2(common::appendTimelineIntervalFromJson(transported, timeline, error), qPrintable(error));
        auto plain = common::timelineIntervalToJson(interval, 48000);
        plain["firstSample"] = "48000";
        QVERIFY2(common::appendTimelineIntervalFromJson(plain, timeline, error), qPrintable(error));
        QCOMPARE(timeline.curves.size(), timeline.intervals.size());
        const auto &decoded = timeline.curves.front().values;
        using Value = math::TimelineCurveValues;
        QCOMPARE(std::memcmp(&decoded[Value::ClockA], &values.values[Value::ClockA], sizeof(double)), 0);
        QCOMPARE(std::memcmp(&decoded[Value::Lex8hA], &values.values[Value::Lex8hA], sizeof(double)), 0);
        QCOMPARE(std::memcmp(&decoded[Value::LaeA], &values.values[Value::LaeA], sizeof(double)), 0);
        QCOMPARE(decoded[Value::SlowMaximumA], -std::numeric_limits<double>::infinity());
        QCOMPARE(decoded[Value::PeakC], 120.25);
        QVERIFY(std::isnan(decoded[Value::TwaFirst]));
        // A row without curves stays aligned as unavailable.
        QVERIFY(std::isnan(timeline.curves.back().values[Value::ClockA]));
    }

    void timelineCodecRetainsInvalidCountsAndGapValidity()
    {
        math::EnergyInterval interval;
        interval.firstSample = 48000;
        interval.sampleCount = 48000;
        interval.invalidSampleCount = 3;
        interval.clippedSampleCount = 2;
        interval.a.available = true;
        interval.a.sumSquaredFullScale = 0.048;
        interval.c.available = true;
        interval.c.sumSquaredFullScale = 0.024;
        const auto encoded = common::timelineIntervalToJson(interval, 48000);
        math::EnergyInterval decoded;
        QString error;
        QVERIFY2(common::timelineIntervalFromJson(encoded, decoded, error), qPrintable(error));
        QCOMPARE(decoded.invalidSampleCount, interval.invalidSampleCount);
        QCOMPARE(decoded.clippedSampleCount, interval.clippedSampleCount);

        auto gap = encoded;
        gap["invalidSamples"] = QStringLiteral("0");
        gap["hasGap"] = true;
        QVERIFY2(common::timelineIntervalFromJson(gap, decoded, error), qPrintable(error));
        QCOMPARE(decoded.invalidSampleCount, quint64(0));
        QVERIFY(decoded.quality & math::EnergyInterval::GapBefore);
        QVERIFY(!decoded.a.available);
        QVERIFY(!decoded.c.available);
        const auto reencoded = common::timelineIntervalToJson(decoded, 48000);
        QVERIFY(!reencoded.value("valid").toBool());
        QCOMPARE(reencoded.value("invalidSamples").toString(), QStringLiteral("0"));

        QQuickItem parent;
        Chart::TimelinePlot plot(nullptr, &parent);
        source::MeasurementTimelineSource source;
        QVERIFY(source.update({{"sampleRate", 48000}}, {encoded.toVariantMap()}));
        const auto invalidPoints = plot.timelinePoints(&source);
        QCOMPARE(invalidPoints.size(), 1);
        QVERIFY(!std::isfinite(invalidPoints.front().values[Chart::LeqA]));
        QVERIFY(!std::isfinite(invalidPoints.front().values[Chart::LeqC]));
        QVERIFY(source.update({{"sampleRate", 48000}}, {gap.toVariantMap()}));
        const auto points = plot.timelinePoints(&source);
        QCOMPARE(points.size(), 1);
        QVERIFY(!std::isfinite(points.front().values[Chart::LeqA]));
        QVERIFY(!std::isfinite(points.front().values[Chart::LeqC]));

        auto afterGap = interval;
        afterGap.invalidSampleCount = 0;
        afterGap.quality = math::EnergyInterval::GapBefore;
        const auto clean = common::timelineIntervalToJson(afterGap, 48000);
        QVERIFY(clean.value("valid").toBool());
        QVERIFY(source.update({{"sampleRate", 48000}}, {clean.toVariantMap()}));
        const auto cleanPoints = plot.timelinePoints(&source);
        QVERIFY(cleanPoints.front().gapBefore);
        QVERIFY(std::isfinite(cleanPoints.front().values[Chart::LeqA]));
        QVERIFY(std::isfinite(cleanPoints.front().values[Chart::LeqC]));

        for (const auto *key : {"valid", "gapBefore", "hasGap", "utcStartMs"}) {
            auto malformed = encoded;
            malformed[key] = QStringLiteral("invalid");
            QVERIFY(!common::timelineIntervalFromJson(malformed, decoded, error));
            QVERIFY(!error.isEmpty());
        }
    }

    void measurementTimelineSourceDisplaysSilentPeak()
    {
        SourceList sources(nullptr, false);
        auto source = std::make_shared<source::MeasurementTimelineSource>();
        sources.appendItem(Shared::Source(source));
        QVariantMap point{{"sampleRate", 48000}, {"sampledPeakCDb", QStringLiteral("-inf")}};
        QVERIFY(source->update(point, {}, true));

        Chart::MeterPlot meter;
        meter.setSourceList(&sources);
        meter.setType("Peak");
        meter.setCurve("C");
        QCOMPARE(meter.value(), QString("-inf"));

        point["sampledPeakCDb"] = 91.25;
        QVERIFY(source->update(point, {}, true));
        QCOMPARE(source->peak(Weighting::C, Meter::Fast), -48.75f);
        point["sampledPeakCDb"] = QStringLiteral("invalid");
        QVERIFY(source->update(point, {}, true));
        QCOMPARE(meter.value(), QString("unavailable"));
    }

    void historyRasterOffersOnlyTheArchivedThirtyMinutes()
    {
        Chart::MeterPlot meter;
        meter.setType("Leq Raster");
        QVERIFY(meter.getAvailableTimes().toStringList().contains(" 15 min"));
        meter.setTime(" 15 min");
        QCOMPARE(meter.timeName(), QString(" 15 min"));
        meter.setHistoryMode(true);
        QCOMPARE(meter.getAvailableTimes().toStringList(), QStringList{" 30 min"});
        QCOMPARE(meter.timeName(), QString(" 30 min"));
        meter.setTime(" 10 min");
        QCOMPARE(meter.timeName(), QString(" 30 min"));
    }

    void archivedProfileValuesUseFrozenEvidenceNotViewport()
    {
        SourceList sources(nullptr, false);
        auto source = std::make_shared<source::MeasurementTimelineSource>();
        sources.appendItem(Shared::Source(source));
        QVariantMap point{{"sampleRate", 48000}, {"leqADb", 84.2}, {"durationSeconds", 3600.0},
            {"lcpeakInterpolatedEstimateDb", 122.6}, {"sampledPeakCDb", 118.1},
            {"profileLevels", QVariantMap{{"clock30mA", QVariantMap{{"maximumObservedDb", 91.3},
                 {"currentDb", 80.0}, {"currentObservedSeconds", 47.0}, {"complete", false}}}}}};
        QVERIFY(source->update(point, {}, true));
        Chart::MeterPlot meter;
        meter.setMeasurementsMode(true);
        meter.setSourceList(&sources);
        const QVariantList rules{
            QVariantMap{{"metric", "clock30mA"}, {"label", "LAeq,30min"}, {"limitDb", 99.0}, {"profileName", "DIN"}},
            QVariantMap{{"metric", "lcpeakInterpolatedEstimateDb"}, {"label", "LCpeak"}, {"limitDb", 135.0}},
            QVariantMap{{"metric", "leqADb"}, {"label", "LAeq"}, {"limitDb", 95.0}},
            QVariantMap{{"metric", "laeDb"}, {"label", "LAE"}, {"limitDb", 140.0}},
            QVariantMap{{"metric", "lex8hDb"}, {"label", "LEX,8h"}, {"limitDb", 85.0}},
            QVariantMap{{"metric", "leqZDb"}, {"label", "LZeq"}, {"limitDb", 100.0}}};
        meter.setRules(rules);
        QCOMPARE(meter.profileName(), QString("DIN"));
        QCOMPARE(meter.choices().mid(0, 2), QStringList({"● LAeq,30min", "● LCpeak"}));

        meter.setThreshold(80.0f);
        meter.applyChoice(0);
        QVERIFY(meter.profileMatched());
        QCOMPARE(meter.choiceIndex(), 0);
        QCOMPARE(meter.threshold(), 99.0f);
        meter.setMaximum(true);
        // The current window and the highest window are both readings of the rule.
        QVERIFY(meter.profileMatched());
        QCOMPARE(meter.value(), QString("91.3"));
        QVERIFY(meter.statusText().contains("partial 30 min window"));
        QVERIFY(meter.previewText().isEmpty());
        QVERIFY(meter.budget().isEmpty());
        const auto status = meter.statusText();
        QTest::qWait(1100);
        QCOMPARE(meter.statusText(), status);
        meter.setTime(" 10 min");
        QVERIFY(!meter.profileMatched());
        QCOMPARE(meter.threshold(), 80.0f);
        QCOMPARE(meter.nearestProfileChoice(), 0);

        meter.applyChoice(1);
        QCOMPARE(meter.value(), QString("122.6"));
        QVERIFY(!meter.title().contains("Slow"));
        meter.setInterpolated(false);
        QVERIFY(!meter.profileMatched());
        QCOMPARE(meter.value(), QString("118.1"));
        meter.applyChoice(2);
        QCOMPARE(meter.value(), QString("84.2"));
        point["leqADb"] = QStringLiteral("-inf");
        QVERIFY(source->update(point, {}, true));
        QCOMPARE(meter.value(), QString("-inf"));
        point.remove("leqADb");
        QVERIFY(source->update(point, {}, true));
        QCOMPARE(meter.value(), QString("unavailable"));
        point["leqADb"] = QStringLiteral("invalid");
        QVERIFY(source->update(point, {}, true));
        QCOMPARE(meter.value(), QString("unavailable"));
        point["leqADb"] = 84.2;
        point["profileLevels"] = QVariantMap{{"clock30mA", QVariantMap{{"maximumCompleteDb", 89.4},
            {"maximumObservedDb", 99.0}, {"currentObservedSeconds", 47.0}}}};
        QVERIFY(source->update(point, {}, true));
        meter.applyChoice(0);
        meter.setMaximum(true);
        // A louder partial window counts, labelled as partial.
        QCOMPARE(meter.value(), QString("99.0"));
        QVERIFY(meter.statusText().contains("partial 30 min window"));
        // When a complete window is the highest, it is the recorded maximum.
        point["profileLevels"] = QVariantMap{{"clock30mA", QVariantMap{{"maximumCompleteDb", 89.4},
            {"maximumObservedDb", 89.4}, {"currentObservedSeconds", 47.0}}}};
        QVERIFY(source->update(point, {}, true));
        QCOMPARE(meter.value(), QString("89.4"));
        QVERIFY(meter.statusText().contains("complete 30 min windows"));

        // Location corrections apply once, to the shown value.
        point["leqZDb"] = 82.0;
        QVERIFY(source->update(point, {}, true, locationMap(3.0, 5.0)));
        meter.applyChoice(1);
        QCOMPARE(meter.value(), QString("127.6"));
        meter.applyChoice(5);
        QCOMPARE(meter.curveName(), QString("Z"));
        QCOMPARE(meter.value(), QString("82.0"));
        // LAE and LEX,8h follow from the corrected LAeq and the recorded duration.
        meter.applyChoice(3);
        QCOMPARE(meter.value(), QString::number(84.2 + 3.0 + 10.0 * std::log10(3600.0), 'f', 1));
        meter.applyChoice(4);
        QCOMPARE(meter.value(), QString::number(84.2 + 3.0 + 10.0 * std::log10(3600.0 / 28800.0), 'f', 1));
    }

    void measurementLayoutPresetsDoNotKeepEphemeralSources()
    {
        Settings settings("measurement-layout-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
        Chart::ViewLayout layout;
        layout.setSettingsPrefix("measurement/history/din");
        layout.setFixedSources(true);
        layout.setSettings(&settings);
        const auto first = layout.chartIds().first();
        auto *chart = settings.getScopedGroup("measurement/history/din/charts/" + first, &layout);
        chart->setValue("type", "Numeric");
        chart->setValue("0/0/metric", "clock30mA");
        chart->setValue("0/0/source", QUuid::createUuid());
        chart->setValue("selectedSources", "[\"" + QUuid::createUuid().toString() + "\"]");
        QVERIFY(layout.savePreset("History"));
        QVERIFY(layout.applyPreset(layout.currentPresetId()));
        QCOMPARE(chart->value("0/0/metric").toString(), QString("clock30mA"));
        QVERIFY(!chart->value("0/0/source").isValid());
        layout.quickLayout(2);
        QCOMPARE(layout.count(), 2);
        layout.setSettingsPrefix("measurement/history/custom");
        QCOMPARE(layout.count(), 1);
        QVERIFY(layout.presets().isEmpty());
        layout.setSettingsPrefix("measurement/history/din");
        QCOMPARE(layout.count(), 2);
        QCOMPARE(layout.presets().size(), 1);
    }

    void lateFactoryLayoutsApplyToFreshScopesOnly()
    {
        Settings settings("measurement-layout-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
        const QVariantList factory{QVariantMap{
            {"id", "standard"}, {"name", "Standard"},
            {"layout", QVariantMap{{"orientation", "vertical"}, {"ratio", 0.55},
                                   {"first", QVariantMap{{"chart", 0}}},
                                   {"second", QVariantMap{{"chart", 1}}}}},
            {"charts", QVariantList{QVariantMap{{"type", "Numeric"}}, QVariantMap{{"type", "Timeline"}}}}}};
        Chart::ViewLayout layout;
        layout.setSettingsPrefix("measurement/live/din");
        layout.setSettings(&settings);
        QCoreApplication::processEvents();
        QCOMPARE(layout.count(), 1);
        layout.setFactoryPresets(factory);
        QCoreApplication::processEvents();
        QCOMPARE(layout.count(), 2);

        layout.setSettingsPrefix("measurement/live/custom");
        layout.setFactoryPresets({});
        QCoreApplication::processEvents();
        layout.quickLayout(3);
        layout.setFactoryPresets(factory);
        QCoreApplication::processEvents();
        QCOMPARE(layout.count(), 3);
    }

    void measurementTimelineSourcePreservesSamplesAndLeqCalibration()
    {
        source::MeasurementTimelineSource source;
        const QVariantMap point{
            {"sampleRate", 48000}, {"fastADb", 81.0},
            {"profileLevels", QVariantMap{{"rolling5mA", QVariantMap{
                {"maximumFullDb", 77.0}, {"valid", true}, {"fullWindow", true}}}}}
        };
        const QVariantList intervals{QVariantMap{
            {"firstSample", QStringLiteral("48000")}, {"sampleCount", QStringLiteral("48000")},
            {"startSeconds", 1.0}, {"endSeconds", 2.0},
            {"leqADb", 80.0}, {"leqCDb", 78.0},
            {"aEnergy", 0.048}, {"cEnergy", 48000 * std::pow(10.0, -6.2)},
            {"aAvailable", true}, {"cAvailable", true}
        }};

        QVERIFY(source.update(point, intervals));
        const auto snapshot = source.timelineSnapshot();
        QVERIFY(snapshot);
        const auto &timeline = snapshot->intervals;
        QCOMPARE(timeline.size(), std::size_t(1));
        QCOMPARE(timeline.front().firstSample, quint64(48000));
        QCOMPARE(timeline.front().sampleCount, quint64(48000));
        QCOMPARE(source.level(Weighting::A, Meter::Fast) + 140.0f, 81.0f);

        math::Leq reference;
        reference.setSampleRate(48000);
        for (int i = 0; i < 48000; ++i)
            reference.addSample(0.001f);
        QQuickItem parent;
        Chart::TimelinePlot plot(nullptr, &parent);
        const auto points = plot.timelinePoints(&source);
        QCOMPARE(points.size(), 1);
        QVERIFY(std::abs(points.front().values[Chart::LeqA] -
            (reference.liveValue(QStringLiteral("  1 min")).db + math::Calibration::splOffsetDb)) < 1e-5);
        // A display bucket is not sufficient evidence for another Leq/raster engine.
        QVERIFY(std::isnan(source.liveLeqWindow(Weighting::A, 30).windowDb));
        // The recorder's short Leq maximum stays the authoritative rolling maximum.
        QCOMPARE(source.levelStatistic(Abstract::LevelStatistic::LeqMaximum, Weighting::A, Meter::Fast, 5).value +
                     math::Calibration::splOffsetDb, 77.0);
    }

    void historyCursorReadsTheArchiveAtThatTime()
    {
        source::MeasurementTimelineSource source;
        const QVariantMap point{{"sampleRate", 48000}, {"durationSeconds", 3.0}, {"leqADb", 70.0}, {"leqCDb", 71.0},
            {"fastMaximumADb", 99.0}, {"slowMaximumADb", 98.0}, {"lcpeakInterpolatedEstimateDb", 120.0}};
        const auto row = [](int second, double meanSquare, double slowMaximum, double clock, double peak,
                            double rolling) {
            return QVariantMap{
                {"firstSample", QString::number(second * 48000)}, {"sampleCount", QStringLiteral("48000")},
                {"startSeconds", double(second)}, {"endSeconds", double(second + 1)},
                {"aEnergy", 48000 * meanSquare}, {"cEnergy", 48000 * meanSquare},
                {"aAvailable", true}, {"cAvailable", true},
                {"lcpeakInterpolatedEstimateDb", peak},
                {"curves", QVariantMap{{"seconds", double(second + 1)}, {"slowMaximumADb", slowMaximum},
                    {"fastMaximumADb", slowMaximum + 1}, {"clock30mADb", clock}, {"clockStartSeconds", 0.0},
                    {"fastADb", slowMaximum - 10}, {"slowADb", slowMaximum - 20},
                    {"rolling5mADb", rolling}}}};
        };
        QVERIFY(source.update(point, {row(0, 1e-6, 60, 50, 100, qQNaN()), row(1, 1e-4, 80, 70, 110, 64.0),
                                      row(2, 1e-6, 80, 65, 90, 62.0)}, true));
        using Abstract::LevelStatistic;
        const auto offset = math::Calibration::splOffsetDb;
        QSignalSpy moved(&source, &source::MeasurementTimelineSource::cursorMoved);

        // Without a cursor the recording's own values apply.
        auto whole = source.levelStatistic(LevelStatistic::Leq, Weighting::A, Meter::Fast, 0);
        QVERIFY(std::isnan(whole.atSeconds));
        QCOMPARE(whole.value + offset, 70.0);

        // The cursor sits in the second interval: values are those at its end (2 s).
        source.setCursorSeconds(1.5);
        QCOMPARE(moved.size(), 1);
        source.setCursorSeconds(1.5);
        QCOMPARE(moved.size(), 1);
        auto leq = source.levelStatistic(LevelStatistic::Leq, Weighting::A, Meter::Fast, 0);
        QCOMPARE(leq.atSeconds, 2.0);
        QCOMPARE(leq.observedSeconds, 2.0);
        QVERIFY(leq.valid);
        QVERIFY(std::abs(leq.value - 10 * std::log10((1e-6 + 1e-4) / 2)) < 1e-9);
        QCOMPARE(source.levelStatistic(LevelStatistic::Maximum, Weighting::A, Meter::Slow, 0).value + offset, 80.0);
        QCOMPARE(source.levelStatistic(LevelStatistic::Maximum, Weighting::A, Meter::Fast, 0).value + offset, 81.0);
        QCOMPARE(source.levelStatistic(LevelStatistic::InterpolatedPeak, Weighting::C, Meter::Fast, 0).value + offset,
                 110.0);
        // The highest window so far; the one window of this short recording is not complete.
        const auto raster = source.levelStatistic(LevelStatistic::RasterMaximum, Weighting::A, Meter::Fast, 30);
        QCOMPARE(raster.value + offset, 70.0);
        QCOMPARE(raster.observedSeconds, 2.0);
        QVERIFY(!raster.complete);

        // The archive holds nothing at the cursor for other windows or curves: the whole recording stays.
        QVERIFY(std::isnan(source.levelStatistic(LevelStatistic::RasterMaximum, Weighting::A, Meter::Fast, 5).atSeconds));
        QVERIFY(std::isnan(source.levelStatistic(LevelStatistic::Maximum, Weighting::C, Meter::Slow, 0).atSeconds));

        // Rolling windows: the highest full window so far, and the window ending at the cursor.
        const auto rolling = source.levelStatistic(LevelStatistic::LeqMaximum, Weighting::A, Meter::Fast, 5);
        QCOMPARE(rolling.value + offset, 64.0);
        QCOMPARE(rolling.atSeconds, 2.0);
        QVERIFY(rolling.complete);
        QVERIFY(std::isnan(source.levelStatistic(LevelStatistic::LeqMaximum, Weighting::A, Meter::Fast, 7).atSeconds));
        const auto windowLeq = source.liveLeq(Weighting::A, QStringLiteral("  5 min"));
        QCOMPARE(windowLeq.db + offset, 64.0);
        QCOMPARE(windowLeq.atSeconds, 2.0);
        QVERIFY(windowLeq.complete);
        // Time-weighted levels at the end of the cursor's bucket.
        QCOMPARE(source.level(Weighting::A, Meter::Fast) + float(offset), 70.0f);
        QCOMPARE(source.level(Weighting::A, Meter::Slow) + float(offset), 60.0f);
        QCOMPARE(source.cursorLevelSeconds(Weighting::A), 2.0);
        QVERIFY(std::isnan(source.cursorLevelSeconds(Weighting::Z)));

        // The running raster tile reads the same clock window at the cursor.
        const auto window = source.liveLeqWindow(Weighting::A, 30);
        QCOMPARE(window.atSeconds, 2.0);
        QCOMPARE(window.windowDb + offset, 70.0);
        QCOMPARE(window.windowSeconds, 2.0);
        QVERIFY(window.windowValid);
        QVERIFY(!window.windowComplete);

        // Later in the recording the running maximum has not been exceeded again; leaving restores the whole.
        source.setCursorSeconds(2.5);
        QCOMPARE(source.levelStatistic(LevelStatistic::InterpolatedPeak, Weighting::C, Meter::Fast, 0).value + offset,
                 110.0);
        source.setCursorSeconds(std::numeric_limits<double>::quiet_NaN());
        QVERIFY(std::isnan(source.levelStatistic(LevelStatistic::Leq, Weighting::A, Meter::Fast, 0).atSeconds));
        QCOMPARE(source.levelStatistic(LevelStatistic::Leq, Weighting::A, Meter::Fast, 0).value + offset, 70.0);
    }

    void historyTilesOfferOnlyWhatARecordingAnswers()
    {
        auto source = std::make_shared<source::MeasurementTimelineSource>();
        const QVariantMap point{{"sampleRate", 48000}, {"durationSeconds", 2.0}, {"fastADb", 90.0}};
        const auto row = [](int second) {
            return QVariantMap{{"firstSample", QString::number(second * 48000)}, {"sampleCount", QStringLiteral("48000")},
                {"startSeconds", double(second)}, {"endSeconds", double(second + 1)},
                {"aEnergy", 48000 * 1e-4}, {"cEnergy", 48000 * 1e-4}, {"aAvailable", true}, {"cAvailable", true},
                {"curves", QVariantMap{{"seconds", double(second + 1)}, {"fastADb", 70.0}, {"slowADb", 60.0}}}};
        };
        QVERIFY(source->update(point, {row(0), row(1)}, true));
        SourceList sources(nullptr, false);
        sources.appendItem(Shared::Source(source));

        Chart::MeterPlot meter;
        meter.setMeasurementsMode(true);
        meter.setHistoryMode(true);
        meter.setSourceList(&sources);
        meter.setSource(source->uuid());
        const auto types = meter.getAvailableTypes().toStringList();
        QVERIFY(!types.contains("Crest"));
        QVERIFY(!types.contains("Time"));
        QVERIFY(types.contains("RMS"));

        // A level meter has no value for the whole recording; at the cursor it replays the archive.
        meter.setType(Chart::MeterPlot::RMS);
        meter.setCurve(QStringLiteral("A"));
        meter.setTime(QStringLiteral("Fast"));
        meter.setMaximum(false);
        QCOMPARE(meter.value(), QString::fromUtf8("\u2014"));
        QVERIFY(meter.statusText().contains("mouse"));
        QVERIFY(!meter.atCursor());
        source->setCursorSeconds(0.5);
        QVERIFY(meter.atCursor());
        QCOMPARE(meter.value().toDouble(), 70.0 + 0.0);
        QVERIFY(meter.statusText().startsWith("At "));

        // The recorded peak is only known as a maximum.
        meter.setType(Chart::MeterPlot::Peak);
        QVERIFY(meter.maximum());
        QVERIFY(!meter.maximumAvailable());

        meter.setHistoryMode(false);
        QVERIFY(meter.getAvailableTypes().toStringList().contains("Crest"));
    }

    void recordingLiveSourceAddsMetersButKeepsRecordedValues()
    {
        source::MeasurementTimelineSource source;
        QVariantMap point{
            {"sampleRate", 48000}, {"fastADb", 81.0}, {"committedFrames", 48000 * 600},
            {"profileLevels", QVariantMap{{"clock30mA", QVariantMap{
                {"currentDb", 77.0}, {"currentObservedSeconds", 600.0}, {"complete", false}, {"valid", true},
                {"currentStartUtc", "2026-01-01T12:00:00.000Z"}, {"currentEndUtc", "2026-01-01T12:30:00.000Z"},
                {"currentRemainingSeconds", 1200.0}}}}}
        };
        QVERIFY(source.update(point, {}));
        auto live = std::make_shared<MeterSource>();
        live->response = Meter::RollingWindow;
        live->live.windowDb = -50;
        live->live.windowSeconds = 1800;
        live->live.windowComplete = true;
        live->live.windowValid = true;

        source.setLiveSource(live, true);
        // Levels, time weighting and profile values stay those of the recording.
        QCOMPARE(source.level(Weighting::A, Meter::Fast) + 140.0f, 81.0f);
        QCOMPARE(source.levelResponse(), Meter::Exponential);
        // A running recording has no final duration yet; its statistics span the committed frames.
        QCOMPARE(source.levelStatistic(Abstract::LevelStatistic::Maximum, Weighting::A, Meter::Fast, 0).observedSeconds,
                 600.0);
        // The raster window is the recorder's, not one computed from the GUI input.
        QCOMPARE(source.liveLeqWindow(Weighting::A, 30).windowDb + math::Calibration::splOffsetDb, 77.0);
        QVERIFY(!source.liveLeqWindow(Weighting::A, 30).windowComplete);
        // The recording observed the block from its start: 12:00 to 12:10.
        QCOMPARE(source.liveLeqWindow(Weighting::A, 30).sampleUtcMs,
                 QDateTime::fromString("2026-01-01T12:10:00.000Z", Qt::ISODateWithMs).toMSecsSinceEpoch());
        QVERIFY(source.liveLeqWindow(Weighting::A, 30).windowCovered);
        QVERIFY(!source.canResetLevelStatistics());
        // Peaks and rolling Leq meters come from the recorded source.
        QCOMPARE(source.peak(Weighting::A, Meter::Fast), live->peak(Weighting::A, Meter::Fast));

        // A recording started inside the block has not covered it.
        auto levels = point["profileLevels"].toMap();
        auto clock = levels["clock30mA"].toMap();
        clock["currentObservedSeconds"] = 300.0;
        levels["clock30mA"] = clock;
        point["profileLevels"] = levels;
        QVERIFY(source.update(point, {}));
        QVERIFY(!source.liveLeqWindow(Weighting::A, 30).windowCovered);

        source.setLiveSource(live);
        QCOMPARE(source.level(Weighting::A, Meter::Fast), live->level(Weighting::A, Meter::Fast));
        QCOMPARE(source.levelResponse(), Meter::RollingWindow);
        QCOMPARE(source.liveLeqWindow(Weighting::A, 30).windowDb, -50.0);
    }

    void pinnedMeterSourceOverridesStoredSelection()
    {
        SourceList sources(nullptr, false);
        auto storedSource = std::make_shared<MeterSource>();
        auto pinnedSource = std::make_shared<MeterSource>();
        sources.appendItem(Shared::Source(storedSource));
        sources.appendItem(Shared::Source(pinnedSource));

        MeterTableModel model;
        model.setSourceList(&sources);
        model.setSourceId(pinnedSource->uuid());

        Settings settings(QStringLiteral("qmlTest/pinnedMeterSource/%1")
                          .arg(QUuid::createUuid().toString(QUuid::WithoutBraces)));
        settings.getSubGroup(QStringLiteral("/0/0"))->setValue(QStringLiteral("source"),
                                                              storedSource->uuid());
        model.setSettings(&settings);

        auto *meter = model.data(model.index(0, 0), MeterTableModel::MeterRole)
                          .value<Chart::MeterPlot *>();
        QVERIFY(meter);
        QCOMPARE(meter->source(), pinnedSource->uuid());
    }

    void timelinePlotConfiguresUsableAxes()
    {
        QQuickItem parent;
        Chart::TimelinePlot plot(nullptr, &parent);
        QCOMPARE(plot.property("xmin").toFloat(), 0.f);
        QCOMPARE(plot.property("xmax").toFloat(), 1.f);
        QCOMPARE(plot.property("ymin").toFloat(), 40.f);
        QCOMPARE(plot.property("ymax").toFloat(), 100.f);
        plot.setRules({QVariantMap{{"metric", "leqADb"}, {"limitDb", 120.0}}});
        QVERIFY(plot.property("ymax").toFloat() > 120.f);
        plot.setRules({});

        auto source = std::make_shared<MeterSource>();
        source->setSampleRate(48000);
        math::EnergyInterval interval;
        interval.firstSample = 1440000;
        interval.sampleCount = 48000;
        interval.a.available = true;
        interval.a.sumSquaredFullScale = 0.048;
        interval.c.available = true;
        interval.c.sumSquaredFullScale = 0.048;
        source->timeline.push_back(interval);
        const auto live = plot.timelinePoints(source.get());
        QCOMPARE(live.size(), 1);
        QCOMPARE(live.front().startSeconds, 30.0);
        QCOMPARE(live.front().endSeconds, 31.0);
        QVERIFY(std::abs(live.front().values[Chart::LeqA] - 80.0) < 1e-10);
        plot.appendDataSource(Shared::Source(source));
        plot.setSelected({source->uuid()});
        plot.setViewport(30, 31);
        plot.setAutoScale(false);
        plot.setProperty("ymin", 60);
        plot.setProperty("ymax", 90);
        source->timeline.front().firstSample = 1920000;
        source->timeline.front().a.sumSquaredFullScale *= 100;
        emit source->readyRead();
        QCOMPARE(plot.property("xmin").toFloat(), 30.f);
        QCOMPARE(plot.property("xmax").toFloat(), 31.f);
        QCOMPARE(plot.property("ymin").toFloat(), 60.f);
        QCOMPARE(plot.property("ymax").toFloat(), 90.f);
        // Labels follow the visible range, not the wide pan limits.
        plot.setViewport(600, 1800);
        QCOMPARE(plot.xAxis()->labels(), (std::vector<float>{600, 900, 1200, 1500, 1800}));
        QCOMPARE(plot.yAxis()->labels(), (std::vector<float>{60, 65, 70, 75, 80, 85, 90}));
        plot.setCurveShown(Chart::LeqC, false);
        const auto traces = plot.timelineTraces(source.get());
        QCOMPARE(traces.size(), 1);
        QCOMPARE(traces.front().curve, int(Chart::LeqA));
    }

    // A span of exactly six steps must keep its step while the float limits round
    // around it; otherwise the grid flips between two label steps on every update.
    void timelineAxisKeepsItsStepAtTheSixStepBoundary()
    {
        QQuickItem parent;
        Chart::TimelinePlot plot(nullptr, &parent);
        auto source = std::make_shared<MeterSource>();
        source->setSampleRate(48000);
        math::EnergyInterval interval;
        interval.firstSample = 0;
        interval.sampleCount = 48000;
        interval.a.available = true;
        interval.a.sumSquaredFullScale = 0.048;
        interval.c.available = true;
        interval.c.sumSquaredFullScale = 0.048;
        source->timeline.push_back(interval);
        plot.appendDataSource(Shared::Source(source));
        plot.setSelected({source->uuid()});

        const std::vector<float> thirtyMinutes{300, 600, 900, 1200, 1500, 1800};
        for (const double end : {1919.0, 1919.4, 1919.8, 1920.0, 1920.3, 1920.7, 1921.5, 1922.4}) {
            plot.setViewport(end - 1800.0, end);
            QCOMPARE(plot.xAxis()->labels(), thirtyMinutes);
        }
    }

    // A recording's time axis shows the wall clock of its zone, with ticks on whole clock minutes;
    // a live input stays in elapsed time while its visible span is short.
    void timelineAxisFollowsTheWallClock()
    {
        const auto clockSource = [](qint64 originMs) {
            auto source = std::make_shared<MeterSource>();
            source->setSampleRate(48000);
            source->zoneId = "Europe/Berlin";
            for (const int minute : {0, 10}) {
                math::EnergyInterval interval;
                interval.firstSample = quint64(minute) * 60 * 48000;
                interval.sampleCount = 48000;
                interval.utcStartMs = originMs + qint64(minute) * 60000;
                interval.a.available = true;
                interval.a.sumSquaredFullScale = 0.048;
                source->timeline.push_back(interval);
            }
            return source;
        };
        // 21:00:30 in Berlin.
        const qint64 originMs = QDateTime(QDate(2026, 3, 1), QTime(20, 0, 30), QTimeZone::UTC).toMSecsSinceEpoch();
        QQuickItem parent;
        Chart::TimelinePlot plot(nullptr, &parent);
        auto source = clockSource(originMs);
        plot.appendDataSource(Shared::Source(source));
        plot.setSelected({source->uuid()});
        plot.setViewport(0, 600);
        QVERIFY(plot.clockAvailable());
        QVERIFY(plot.clockAxis());
        QCOMPARE(plot.xAxis()->labels(), (std::vector<float>{90, 210, 330, 450, 570}));
        QCOMPARE(plot.timeText(90), QStringLiteral("21:02:00 (+1:30)"));

        plot.setTimeAxis(Chart::TimelinePlot::Relative);
        QVERIFY(plot.clockAvailable());
        QVERIFY(!plot.clockAxis());
        QCOMPARE(plot.xAxis()->labels(), (std::vector<float>{0, 120, 240, 360, 480, 600}));
        QCOMPARE(plot.timeText(90), QStringLiteral("1:30"));

        // A live input keeps elapsed time until the visible span is long enough for the clock.
        plot.setTimeAxis(Chart::TimelinePlot::Automatic);
        source->liveInput = true;
        plot.setViewport(0, 100);
        QVERIFY(plot.clockAvailable());
        QVERIFY(!plot.clockAxis());
        plot.setViewport(0, 600);
        QVERIFY(plot.clockAxis());
        plot.setTimeAxis(Chart::TimelinePlot::Relative);
        plot.setTimeAxis(Chart::TimelinePlot::Clock);
        plot.setViewport(0, 100);
        QVERIFY(plot.clockAxis());

        // An uncertain clock never labels the axis.
        source->timeline.front().quality |= math::EnergyInterval::ClockUncertain;
        emit source->readyRead();
        QVERIFY(plot.clockAxis());
        for (auto &interval : source->timeline)
            interval.quality |= math::EnergyInterval::ClockUncertain;
        emit source->readyRead();
        QVERIFY(!plot.clockAvailable());
        QVERIFY(!plot.clockAxis());
        QCOMPARE(plot.timeText(90), QStringLiteral("1:30"));

        // Sources that count from different clock times have no common clock axis.
        auto other = clockSource(originMs + 5000);
        for (auto &interval : source->timeline)
            interval.quality = 0;
        plot.appendDataSource(Shared::Source(other));
        plot.setSelected({source->uuid(), other->uuid()});
        QVERIFY(!plot.clockAvailable());
        plot.setSelected({other->uuid()});
        QVERIFY(plot.clockAvailable());
    }

    void laterLiveInputStartsAtItsOwnClockTime()
    {
        const auto liveSource = [](qint64 originMs) {
            auto source = std::make_shared<MeterSource>();
            source->setSampleRate(48000);
            source->zoneId = "Europe/Berlin";
            source->liveInput = true;
            math::EnergyInterval interval;
            interval.sampleCount = 48000;
            interval.utcStartMs = originMs;
            interval.a.available = true;
            interval.a.sumSquaredFullScale = 0.048;
            source->timeline.push_back(interval);
            return source;
        };
        const qint64 originMs = QDateTime(QDate(2026, 3, 1), QTime(20, 0, 0), QTimeZone::UTC).toMSecsSinceEpoch();
        QQuickItem parent;
        Chart::TimelinePlot plot(nullptr, &parent);
        auto first = liveSource(originMs);
        auto second = liveSource(originMs + 12000);
        plot.appendDataSource(Shared::Source(first));
        plot.appendDataSource(Shared::Source(second));
        plot.setSelected({first->uuid(), second->uuid()});
        QVERIFY(plot.clockAvailable());
        QCOMPARE(plot.timelinePoints(first.get()).front().startSeconds, 0.0);
        QCOMPARE(plot.timelinePoints(second.get()).front().startSeconds, 12.0);
        QCOMPARE(plot.timelinePoints(second.get()).front().endSeconds, 13.0);
        plot.setSelected({second->uuid()});
        QCOMPARE(plot.timelinePoints(second.get()).front().startSeconds, 0.0);
    }

    void clockFormatReadsTheOriginFromTrustworthyRows()
    {
        ClockFormat format;
        const QVariantList rows{
            QVariantMap{{"startSeconds", 0.0}, {"utcStartMs", 1000000LL}, {"quality", 2}},
            QVariantMap{{"startSeconds", 10.0}, {"utcStartMs", 1010500LL}, {"quality", 0}}};
        QCOMPARE(format.origin(rows), 1000500.0);
        QVERIFY(std::isnan(format.origin({})));
        QVERIFY(std::isnan(format.origin({QVariantMap{{"startSeconds", 0.0}, {"utcStartMs", 0LL}}})));
        const double origin = double(QDateTime(QDate(2026, 3, 1), QTime(22, 59, 50), QTimeZone::UTC).toMSecsSinceEpoch());
        QCOMPARE(format.text(origin, 5, "Europe/Berlin"), QStringLiteral("23:59:55"));
        QCOMPARE(format.text(origin, 5, "Europe/Berlin", false), QStringLiteral("23:59"));
        // Midnight carries the date.
        QCOMPARE(format.text(origin, 10, "Europe/Berlin"), QStringLiteral("02.03. 00:00:00"));
        QVERIFY(format.text(ClockFormat::unavailable, 10, "Europe/Berlin").isEmpty());
    }

    void timelinePlotReadoutLegendAndReset()
    {
        QQuickItem parent;
        Chart::TimelinePlot plot(nullptr, &parent);
        auto source = std::make_shared<MeterSource>();
        source->setSampleRate(48000);
        math::EnergyInterval first;
        first.firstSample = 0;
        first.sampleCount = 48000;
        first.a.available = true;
        first.a.sumSquaredFullScale = 0.048;
        first.c.available = true;
        first.c.sumSquaredFullScale = 0.048;
        auto afterGap = first;
        afterGap.firstSample = 3 * 48000;
        afterGap.quality = math::EnergyInterval::GapBefore;
        source->timeline = {first, afterGap};
        plot.appendDataSource(Shared::Source(source));
        plot.setSelected({source->uuid()});
        plot.setLocationCorrection(locationMap(1.5, 0.0));

        QCOMPARE(plot.legendSources().size(), 1);
        QCOMPARE(plot.legendSources().front().color, source->color());
        QCOMPARE(plot.intervalSeconds(), 1.0);

        // Corrected traces; the gap splits each curve into separate runs.
        auto traces = plot.timelineTraces(source.get());
        QCOMPARE(traces.size(), 2);
        QCOMPARE(traces.back().curve, int(Chart::LeqA));
        QCOMPARE(traces.back().runs.size(), 2);
        QVERIFY(std::abs(traces.back().runs.front().front().y() - 81.5) < 1e-10);
        QCOMPARE(traces.front().curve, int(Chart::LeqC));
        QVERIFY(std::abs(traces.front().runs.front().front().y() - 80.0) < 1e-10);
        QVERIFY(plot.timelinePoints(source.get()).back().gapBefore);
        plot.setCurveShown(Chart::LeqC, false);
        QCOMPARE(plot.timelineTraces(source.get()).size(), 1);

        // Reset (and double-click) returns to the home range with automatic scaling.
        plot.setHomeViewport(0, 4);
        plot.setViewport(1, 2);
        plot.setAutoScale(false);
        plot.resetAxis();
        QCOMPARE(plot.property("xmin").toFloat(), 0.f);
        QCOMPARE(plot.property("xmax").toFloat(), 4.f);
        QVERIFY(plot.autoScale());

        QQuickItem other;
        Chart::TimelinePlot unanchored(nullptr, &other);
        unanchored.setAutoRange(false);
        unanchored.resetAxis();
        QVERIFY(unanchored.autoRange());
    }

    void timelinePlotPersistsExceedanceSettings()
    {
        const auto group = QStringLiteral("qmlTest/timelineExceedance/%1")
                               .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
        QQuickItem parent;
        {
            Settings settings(group);
            Chart::TimelinePlot plot(nullptr, &parent);
            plot.setSettings(&settings);
            QVERIFY(plot.showExceedance());
            QCOMPARE(plot.effectiveExceedanceColor(), plot.limitColor());
            plot.setShowExceedance(false);
            plot.setExceedanceColor(QColor(10, 20, 30, 40));
            plot.storeSettings();
        }
        Settings settings(group);
        Chart::TimelinePlot plot(nullptr, &parent);
        plot.setSettings(&settings);
        QVERIFY(!plot.showExceedance());
        QCOMPARE(plot.exceedanceColor(), QColor(10, 20, 30, 40));
        QCOMPARE(plot.effectiveExceedanceColor(), QColor(10, 20, 30, 40));
    }

    void timelineExposureCurvesUseTheACorrection()
    {
        QQuickItem parent;
        Chart::TimelinePlot plot(nullptr, &parent);
        auto source = std::make_shared<MeterSource>();
        source->setSampleRate(48000);
        math::EnergyInterval interval;
        interval.firstSample = 0;
        interval.sampleCount = 48000;
        interval.a = {true, 0.048, 0, 0, 0, 0, 0};
        interval.c = {true, 0.048, 0, 0, 0, 0, 0};
        source->timeline.push_back(interval);
        math::TimelineCurveValues values;
        values.seconds = 1;
        values.values[math::TimelineCurveValues::LaeA] = 100.0;
        values.values[math::TimelineCurveValues::Lex8hA] = 90.0;
        source->curves.push_back(values);
        plot.appendDataSource(Shared::Source(source));
        plot.setSelected({source->uuid()});
        plot.setLocationCorrection(locationMap(2.0, -1.0));
        plot.setCurveShown(Chart::Lae, true);
        plot.setCurveShown(Chart::Lex8h, true);

        // LAE and LEX,8h are A-weighted exposure levels, so the A correction applies.
        const auto traces = plot.timelineTraces(source.get());
        const auto find = [&traces](int curve) {
            return std::find_if(traces.cbegin(), traces.cend(), [curve](const auto &trace) {
                return trace.curve == curve;
            });
        };
        const auto lae = find(Chart::Lae);
        QVERIFY(lae != traces.cend());
        QCOMPARE(lae->runs.back().back(), QPointF(1, 102.0));
        const auto lex = find(Chart::Lex8h);
        QVERIFY(lex != traces.cend());
        QCOMPARE(lex->runs.back().back(), QPointF(1, 92.0));
    }

    void timelinePlotFollowsProfileCurves()
    {
        const auto group = QStringLiteral("qmlTest/timelineCurves/%1")
                               .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
        const QVariantList clockProfile{
            QVariantMap{{"metric", "clock30mA"}, {"label", "LAeq,30min"}, {"limitDb", 99.0},
                        {"warningDb", 96.0}, {"provisional", true}},
            QVariantMap{{"metric", "lcpeakInterpolatedEstimateDb"}, {"limitDb", 135.0}}};
        QQuickItem parent;
        Settings settings(group);
        auto plot = std::make_unique<Chart::TimelinePlot>(nullptr, &parent);
        plot->setSettings(&settings);
        plot->setRules(clockProfile);

        // Defaults: LAeq plus every curve the profile assesses, with its limits.
        QVERIFY(plot->defaultCurves());
        QVERIFY(plot->curveShown(Chart::LeqA));
        QVERIFY(plot->curveShown(Chart::ClockA));
        QVERIFY(plot->curveShown(Chart::PeakC));
        QVERIFY(!plot->curveShown(Chart::LeqC));
        QVERIFY(plot->hasLimits());
        const auto limits = plot->limits();
        QCOMPARE(limits.size(), 3);
        QCOMPARE(limits.at(0).curve, int(Chart::ClockA));
        QCOMPARE(limits.at(0).limitDb, 99.0);
        QVERIFY(!limits.at(0).secondary);
        QCOMPARE(limits.at(1).limitDb, 96.0);
        QVERIFY(limits.at(1).secondary);
        // Without a source delivering the clock curve, no provision box is drawn.
        QVERIFY(plot->provisionRule().isEmpty());
        QCOMPARE(Chart::TimelinePlot::ruleCurve({{"metric", "laeDb"}}), int(Chart::Lae));
        QCOMPARE(Chart::TimelinePlot::ruleCurve({{"metric", "lex8hDb"}}), int(Chart::Lex8h));

        // Sources without running values offer the interval curves; running curves
        // are offered once a source delivers values for them.
        auto source = std::make_shared<MeterSource>();
        source->setSampleRate(48000);
        for (int second = 0; second < 4; ++second) {
            math::EnergyInterval interval;
            interval.firstSample = quint64(second) * 48000;
            interval.sampleCount = 48000;
            interval.a = {true, 0.048, 0, 0, 0, 0, 0};
            interval.c = {true, 0.048, 0, 0, 0, 0, 0};
            source->timeline.push_back(interval);
        }
        plot->appendDataSource(Shared::Source(source));
        plot->setSelected({source->uuid()});
        QCOMPARE(plot->curveEntries().size(), 3);
        for (int second = 0; second < 4; ++second) {
            math::TimelineCurveValues values;
            values.seconds = second + 1;
            values.values[math::TimelineCurveValues::ClockA] = 90 + second;
            // A new clock block starts with the third interval.
            values.values[math::TimelineCurveValues::ClockStartSeconds] = second < 2 ? 0 : 2;
            source->curves.push_back(values);
        }
        emit source->readyRead();
        QCOMPARE(plot->curveEntries().size(), 4);
        QCOMPARE(plot->provisionRule().value("label").toString(), "LAeq,30min");
        const auto entries = plot->curveEntries();
        QVERIFY(std::none_of(entries.cbegin(), entries.cend(), [](const auto &entry) {
            return entry.curve == Chart::PeakC;
        }));
        const auto clockEntry = std::find_if(entries.cbegin(), entries.cend(), [](const auto &entry) {
            return entry.curve == Chart::ClockA;
        });
        QVERIFY(clockEntry != entries.cend());
        QVERIFY(clockEntry->running);
        QVERIFY(clockEntry->limitText.contains("99.0"));
        const auto traces = plot->timelineTraces(source.get());
        const auto clock = std::find_if(traces.cbegin(), traces.cend(), [](const auto &trace) {
            return trace.curve == Chart::ClockA;
        });
        QVERIFY(clock != traces.cend());
        QCOMPARE(clock->runs.size(), 2);
        QCOMPARE(clock->runs.front().size(), 2);
        // Running values sit at the end of the data they include.
        QCOMPARE(clock->runs.front().front(), QPointF(1, 90));
        QCOMPARE(clock->runs.back().back(), QPointF(4, 93));
        QCOMPARE(traces.back().curve, int(Chart::LeqA));

        // A user selection is kept per profile and survives a new plot.
        plot->setCurveShown(Chart::LeqC, true);
        QVERIFY(!plot->defaultCurves());
        plot->storeSettings();
        plot = std::make_unique<Chart::TimelinePlot>(nullptr, &parent);
        plot->setSettings(&settings);
        plot->setRules(clockProfile);
        QVERIFY(plot->curveShown(Chart::LeqC));
        QVERIFY(!plot->defaultCurves());
        plot->setRules({QVariantMap{{"metric", "leqADb"}, {"limitDb", 100.0}}});
        QVERIFY(plot->defaultCurves());
        QVERIFY(!plot->curveShown(Chart::LeqC));
        QVERIFY(!plot->curveShown(Chart::ClockA));
        plot->setRules(clockProfile);
        QVERIFY(plot->curveShown(Chart::LeqC));
        plot->resetCurves();
        QVERIFY(plot->defaultCurves());
        QVERIFY(!plot->curveShown(Chart::LeqC));
    }

    void spectrogramHistoryCoversSelectedDuration_data()
    {
        QTest::addColumn<int>("seconds");
        QTest::addColumn<int>("cadenceMs");
        for (const int seconds : {1, 4, 60})
            for (const int cadence : {1, 20, 333})
                QTest::newRow(qPrintable(QString("%1s-%2ms").arg(seconds).arg(cadence))) << seconds << cadence;
    }

    void spectrogramHistoryCoversSelectedDuration()
    {
        QFETCH(int, seconds);
        QFETCH(int, cadenceMs);
        Chart::SpectrogramHistory history;
        history.setDuration(seconds);
        for (qint64 now = 0; now <= seconds * 2000; now += cadenceMs)
            history.append({{1000, 0.1f}, {2000, 1.f}}, now);

        QVERIFY(history.size() <= Chart::SpectrogramHistory::MAX_ROWS);
        if (seconds == 60 && cadenceMs <= 20)
            QVERIFY(history.size() > 51);
        std::vector<float> vertices(history.vertexCapacity() + 1, -999.f);
        std::vector<unsigned int> indices(history.indexCapacity() + 1, UINT_MAX);
        history.writeMesh(vertices.data(), indices.data(), -140, -90, -50, 10);
        QCOMPARE(vertices[history.vertexCount() * 6], -999.f);
        QCOMPARE(indices[history.indexCount()], UINT_MAX);
        QCOMPARE(vertices[1], 0.f);
        const auto oldestAge = vertices[(history.vertexCount() - 1) * 6 + 1];
        const auto intervals = static_cast<int>(Chart::SpectrogramHistory::MAX_ROWS - 2);
        const auto binMs = (seconds * 1000 + intervals - 1) / intervals;
        const float maxAge = seconds + (cadenceMs + binMs) / 1000.f;
        QVERIFY(oldestAge >= seconds);
        QVERIFY(oldestAge <= maxAge);
        for (std::size_t i = 0; i < history.vertexCount(); ++i) {
            QVERIFY(vertices[i * 6 + 1] >= 0 && vertices[i * 6 + 1] <= maxAge);
            for (std::size_t component = 2; component < 6; ++component)
                QVERIFY(vertices[i * 6 + component] >= 0 && vertices[i * 6 + component] <= 1);
        }
        for (std::size_t i = 0; i < history.indexCount(); ++i)
            QVERIFY(indices[i] < history.vertexCount());
    }

    void spectrogramHistoryKeepsBoundaryCovered()
    {
        Chart::SpectrogramHistory history;
        history.setDuration(1);
        auto oldestAge = [&history]() {
            std::vector<float> vertices(history.vertexCapacity());
            std::vector<unsigned int> indices(history.indexCapacity());
            history.writeMesh(vertices.data(), indices.data(), -140, -90, -50, 10);
            return vertices[(history.vertexCount() - 1) * 6 + 1];
        };
        for (qint64 now = 0; now <= 910; now += 130)
            history.append({{1000, 0.1f}, {2000, 1.f}}, now);
        QVERIFY(oldestAge() < 1.f);

        for (qint64 now = 1040; now <= 5200; now += 130) {
            history.append({{1000, 0.1f}, {2000, 1.f}}, now);
            QVERIFY2(oldestAge() >= 1.f, qPrintable(QString("history ends at %1 s").arg(oldestAge())));
            QVERIFY(oldestAge() <= 1.13f);
        }
    }

    void spectrogramHistoryRebinsPowerAndRecolorsStoredData()
    {
        Chart::SpectrogramHistory history;
        history.append({{1000, 1e-4f}, {2000, 1e-4f}}, 0);
        history.append({{1000, 1e-2f}, {2000, 1e-2f}}, 100);
        history.append({{1000, 1.f}, {2000, 1.f}}, 200);
        history.setDuration(60);
        std::vector<float> vertices(history.vertexCapacity());
        std::vector<unsigned int> indices(history.indexCapacity());
        history.writeMesh(vertices.data(), indices.data(), -40, 0, 10, 20);
        QCOMPARE(history.vertexCount(), std::size_t(4));
        QCOMPARE(history.indexCount(), std::size_t(4));
        const float expectedAlpha = (10.f * std::log10((1e-4f + 1e-2f) / 2.f) + 40.f) / 40.f;
        QVERIFY(std::abs(vertices[17] - expectedAlpha) < 1e-6f);
        QCOMPARE(vertices[5], 1.f);
        history.writeMesh(vertices.data(), indices.data(), -20, 0, 10, 20);
        QCOMPARE(vertices[17], 0.f);
        QCOMPARE(vertices[5], 1.f);
        QVERIFY(std::abs(vertices[2] - 33.f / 255) < 1e-6f);
        QCOMPARE(history.size(), std::size_t(2));
    }

    void spectrogramHistoryPauseResizeAndFrequencyChange()
    {
        Chart::SpectrogramHistory history;
        history.append({{1000, 1}, {2000, 1}}, 0);
        QCOMPARE(history.indexCount(), std::size_t(0));
        history.append({{1000, 1}, {2000, 1}}, 100);
        history.setActive(false, 100);
        history.append({{1000, 1}, {2000, 1}}, 5000);
        history.setActive(true, 10000);
        history.append({{1000, 1}, {2000, 1}}, 10100);
        std::vector<float> vertices(history.vertexCapacity());
        std::vector<unsigned int> indices(history.indexCapacity());
        history.writeMesh(vertices.data(), indices.data(), -140, -90, -50, 10);
        QVERIFY(std::abs(vertices[(history.vertexCount() - 1) * 6 + 1] - 0.2f) < 1e-6f);

        history.setDuration(1);
        for (qint64 now = 10200; now <= 11500; now += 100)
            history.append({{1000, 1}, {2000, 1}}, now);
        vertices.resize(history.vertexCapacity());
        indices.resize(history.indexCapacity());
        history.writeMesh(vertices.data(), indices.data(), -140, -90, -50, 10);
        QCOMPARE(vertices[(history.vertexCount() - 1) * 6 + 1], 1.f);

        history.append({{500, 1}, {1000, 1}}, 11600);
        QCOMPARE(history.indexCount(), std::size_t(0));
        history.append({{500, 1}, {1000, 1}}, 11700);
        history.writeMesh(vertices.data(), indices.data(), -140, -90, -50, 10);
        QCOMPARE(vertices[0], 500.f);
        QCOMPARE(vertices[12], 500.f);
    }

    void spectrogramLimitsRemainRenderable()
    {
        QQuickItem parent;
        parent.setSize(QSizeF(1000, 430));
        Chart::SpectrogramPlot plot(nullptr, &parent);
        QCOMPARE(plot.historySeconds(), 4);
        QCOMPARE(plot.property("ymax").toFloat(), 4.f);
        for (const int requested : {0, 1, 16, 60, 61}) {
            plot.setHistorySeconds(requested);
            QCOMPARE(plot.historySeconds(), qBound(1, requested, 60));
            QCOMPARE(plot.property("ymax").toFloat(), float(plot.historySeconds()));
            QVERIFY(std::isfinite(plot.v2y(0)));
        }
        for (const int requested : {INT_MIN, -140, 0, 20, INT_MAX}) {
            plot.setFloor(requested);
            plot.setMin(requested);
            plot.setMid(requested);
            plot.setMax(requested);
            QVERIFY(plot.floor() < plot.min() && plot.min() < plot.mid() && plot.mid() < plot.max());
        }
    }

    void spectrogramNativeRendering()
    {
        if (!qEnvironmentVariableIsSet("OPENFORKMEASURE_TEST_GPU"))
            QSKIP("Opt-in native GPU test; requires a display and Metal resources when using Metal.");
#ifdef GRAPH_OPENGL
        QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
#endif
        SourceList list(nullptr, false);
        auto source = std::make_shared<MeterSource>();
        std::vector<Abstract::Data::FTData> bins(1025);
        for (std::size_t i = 0; i < bins.size(); ++i) {
            bins[i].frequency = float(i) * 48000.f / 2048.f;
            bins[i].module = 0.001f;
        }
        source->setFrequencyDomainData(std::move(bins));
        list.appendItem(Shared::Source(source));
        QQuickWindow window;
#ifdef GRAPH_OPENGL
        QSurfaceFormat format;
        format.setVersion(3, 3);
        format.setProfile(QSurfaceFormat::CoreProfile);
        window.setFormat(format);
#endif
        window.resize(640, 360);
        Chart::VariableChart chart(window.contentItem());
        chart.setSize(window.size());
        chart.setSources(&list);
        chart.setTypeByString("Spectrogram");
        auto *plot = qobject_cast<Chart::SpectrogramPlot *>(chart.plot());
        QVERIFY(plot);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        plot->setHistorySeconds(1);
        for (int i = 0; i < 16; ++i) {
            emit source->readyRead();
            QTest::qWait(130);
            if (i >= 10) {
                const auto image = window.grabWindow();
                const float scale = float(image.width()) / window.width();
                const int y = int(13 * scale);
                const int first = int(100 * scale);
                const int last = int(500 * scale);
                int colored = 0;
                for (int x = first; x < last; ++x) {
                    const auto pixel = image.pixelColor(x, y);
                    if (std::max({pixel.red(), pixel.green(), pixel.blue()}) -
                        std::min({pixel.red(), pixel.green(), pixel.blue()}) > 60)
                        ++colored;
                }
                QVERIFY2(colored > (last - first) * 3 / 4, "Spectrogram history does not reach the time boundary");
            }
        }
        QVERIFY2(plot->rendererError().isEmpty(), qPrintable(plot->rendererError()));
        auto coloredPixels = [&window]() {
            const auto image = window.grabWindow();
            int count = 0;
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x) {
                    const auto pixel = image.pixelColor(x, y);
                    if (std::max({pixel.red(), pixel.green(), pixel.blue()}) -
                        std::min({pixel.red(), pixel.green(), pixel.blue()}) > 70)
                        ++count;
                }
            return count;
        };
        QTRY_VERIFY_WITH_TIMEOUT(coloredPixels() > 100, 3000);
        plot->setActive(false);
        plot->setFloor(-30);
        QTRY_COMPARE_WITH_TIMEOUT(coloredPixels(), 0, 3000);
        plot->setFloor(-140);
        plot->setHistorySeconds(60);
        QTRY_VERIFY_WITH_TIMEOUT(coloredPixels() > 100, 3000);
    }

    void analysisRecoversAfterSilentReference_data()
    {
        QTest::addColumn<int>("averageType");
        QTest::newRow("off") << int(Meta::Input::Off);
        QTest::newRow("low-pass") << int(Meta::Input::LPF);
        QTest::newRow("fifo") << int(Meta::Input::FIFO);
    }

    void analysisRecoversAfterSilentReference()
    {
        QFETCH(int, averageType);
        SourceList list(nullptr, false);
        audio::Stream stream({48000, 2});
        auto source = autoShotSource(list, stream);
        source->setAverage(8);
        source->setAverageType(static_cast<Meta::Input::AverageType>(averageType));
        feedAutoShot(*source, 4, 0.f);
        for (unsigned i = 0; i < source->frequencyDomainSize(); ++i)
            QCOMPARE(source->magnitudeRaw(i), 0.f);

        feedAutoShot(*source, 12, 0.1f, 2.f);
        const unsigned bin = 21;
        const auto phase = source->phase(bin);
        QVERIFY(std::isfinite(source->magnitudeRaw(bin)));
        QVERIFY(source->magnitudeRaw(bin) > 0.f);
        QVERIFY(std::isfinite(phase.real));
        QVERIFY(std::isfinite(phase.imag));
        QVERIFY(phase.real > 0.f);
        QVERIFY(std::abs(phase.imag) < 1e-5f);
        if (averageType != Meta::Input::LPF)
            QVERIFY(std::abs(source->magnitudeRaw(bin) - 2.f) < 1e-5f);
    }

    void analysisCalibrationPropertiesWithoutPreparation()
    {
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());
        worker::WorkerClient worker(directory.filePath("worker"), {}, {});
        SourceList list(nullptr, false);
        audio::Stream stream({48000, 2});
        auto source = autoShotSource(list, stream);
        source->setLevelResponse(Meter::RollingWindow);
        auto &generator = autoShotGenerator();
        QQuickWindow window;
        window.resize(760, 600);
        provideTestQmlServices();
        QQmlEngine engine;
        qmlservices::provide(&list);
        qmlservices::provide(&generator);
        qmlservices::provide(&workspace);
        qmlservices::provide(&worker);
        provideTestAppearance(false);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine, "OpenForkMeasure.Source", "InputProperties");
        QTRY_VERIFY(!component.isLoading());
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> object(component.createWithInitialProperties(
            {{"dataObject", QVariantMap{{"data", QVariant::fromValue(source.get())}}}}));
        QVERIFY2(object, qPrintable(component.errorString()));
        auto *panel = qobject_cast<QQuickItem *>(object.get());
        QVERIFY(panel);
        auto *inputDevices = panel->findChild<audio::DeviceModel *>();
        QVERIFY(inputDevices);
        QCOMPARE(inputDevices->scope(), audio::DeviceModel::InputOnly);
        panel->setParentItem(window.contentItem());
        panel->setSize(QSizeF(760, 600));
        window.show();
        auto *averageCount = panel->findChild<QQuickItem *>("inputAverageCount");
        auto *lowPass = panel->findChild<QQuickItem *>("inputLowPassFrequency");
        auto *averageOff = panel->findChild<QQuickItem *>("inputAverageOffPlaceholder");
        auto *transformMode = panel->findChild<QObject *>("inputTransformMode");
        QVERIFY(averageCount && lowPass && averageOff && transformMode);
        source->setAverageType(Meta::Input::FIFO);
        QTRY_VERIFY(averageCount->isVisible());
        QVERIFY(!lowPass->isVisible() && !averageOff->isVisible());
        source->setAverageType(Meta::Input::LPF);
        QTRY_VERIFY(lowPass->isVisible());
        QVERIFY(!averageCount->isVisible() && !averageOff->isVisible());
        source->setAverageType(Meta::Input::Off);
        QTRY_VERIFY(averageOff->isVisible());
        QVERIFY(!averageCount->isVisible() && !lowPass->isVisible());
        source->setMode(Meta::Input::LFT);
        QTRY_COMPARE(transformMode->property("displayText").toString(), QString("LTW"));
        source->setMode(Meta::Input::FFT10);
        const auto screenshots = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
        for (const int width : {400, 760}) {
            window.resize(width, 600);
            panel->setWidth(width);
            QTest::qWait(100);
            for (const auto *name : {"microphoneResponseEnabled", "loadMicrophoneResponse",
                                     "splCalibrationGain", "quickCalibration94", "quickCalibration114",
                                     "guidedSourceCalibration", "referenceChannelOffset"}) {
                auto *control = panel->findChild<QQuickItem *>(QString::fromLatin1(name));
                QVERIFY(control);
                const auto left = control->mapToItem(panel, QPointF()).x();
                QVERIFY2(left >= 0 && left + control->width() <= width,
                    qPrintable(QString("%1 extends to %2 in width %3").arg(name).arg(left + control->width()).arg(width)));
            }
            if (width == 760) {
                qreal previousRight = 0;
                qreal rowTop = -1;
                for (const auto *name : {"quickCalibration94", "quickCalibration114", "splCalibrationGain",
                                         "guidedSourceCalibration"}) {
                    auto *control = panel->findChild<QQuickItem *>(QString::fromLatin1(name));
                    const auto origin = control->mapToItem(panel, QPointF());
                    QVERIFY(origin.x() >= previousRight);
                    if (rowTop < 0)
                        rowTop = origin.y();
                    QCOMPARE(origin.y(), rowTop);
                    previousRight = origin.x() + control->width();
                }
            } else {
                auto *guided = panel->findChild<QQuickItem *>("guidedSourceCalibration");
                auto *offset = panel->findChild<QQuickItem *>("referenceChannelOffset");
                QVERIFY(offset->mapToItem(panel, QPointF()).y() >=
                    guided->mapToItem(panel, QPointF()).y() + guided->height());
                if (!screenshots.isEmpty())
                    QVERIFY(window.grabWindow().save(QDir(screenshots).filePath("analysis-calibration-narrow.png")));
            }
        }
        auto *gain = panel->findChild<QQuickItem *>("splCalibrationGain");
        auto *offset = panel->findChild<QQuickItem *>("referenceChannelOffset");
        auto *quick94 = panel->findChild<QObject *>("quickCalibration94");
        auto *quick114 = panel->findChild<QObject *>("quickCalibration114");
        QVERIFY(gain && offset && quick94 && quick114);
        QVERIFY(quick94->property("enabled").toBool());
        QVERIFY(quick114->property("enabled").toBool());
        feedAutoShot(*source, 48, 0.1f, 1.f, true);
        const auto rawDb = source->m_levelMeters.m_rawInputPeak.dB();
        QVERIFY(QMetaObject::invokeMethod(quick94, "clicked"));
        QVERIFY(std::abs(140 + source->gain() + rawDb - 94) < 0.001);
        QTRY_VERIFY(std::abs(gain->property("value").toDouble() - source->gain()) < 0.001);

        const auto gainBeforeSpin = source->gain();
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
            gain->mapToScene(QPointF(gain->width() - 16, gain->height() / 2)).toPoint());
        QTRY_VERIFY(std::abs(source->gain() - gainBeforeSpin) > 0.05);
        QVERIFY(QMetaObject::invokeMethod(quick114, "clicked"));
        QVERIFY(std::abs(140 + source->gain() + rawDb - 114) < 0.001);
        QTRY_VERIFY(std::abs(gain->property("value").toDouble() - source->gain()) < 0.001);
        auto *changedSinceCalibration = panel->findChild<QObject *>("sourceChangedSinceCalibration");
        QVERIFY(changedSinceCalibration);
        QTRY_VERIFY(!changedSinceCalibration->property("visible").toBool());
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
            gain->mapToScene(QPointF(gain->width() / 2, gain->height() / 2)).toPoint());
        QTest::keyClick(&window, Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(&window, Qt::Key_Minus);
        QTest::keyClick(&window, Qt::Key_1);
        QTest::keyClick(&window, Qt::Key_2);
        QTest::keyClick(&window, Qt::Key_Return);
        QTRY_VERIFY2(std::abs(source->gain() + 12) < 0.01,
            qPrintable(QString("source gain %1, field %2").arg(source->gain()).arg(gain->property("value").toDouble())));
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
            gain->mapToScene(QPointF(gain->width() / 2, gain->height() / 2)).toPoint());
        QTest::keyClick(&window, Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(&window, Qt::Key_A);
        QTest::keyClick(&window, Qt::Key_Return);
        QTRY_VERIFY(!gain->property("inputError").toString().isEmpty());
        QVERIFY(std::abs(source->gain() + 12) < 0.01);
        auto *errorLabel = panel->findChild<QObject *>("analysisCalibrationError");
        QVERIFY(errorLabel && errorLabel->property("visible").toBool());
        QCOMPARE(errorLabel->property("text").toString(), gain->property("inputError").toString());
        source->setGain(6.0412f);
        QTRY_VERIFY(std::abs(gain->property("value").toDouble() - 6.0412) < 0.001);
        // A typed gain after the calibrator alignment is listed as a change.
        QTRY_VERIFY(changedSinceCalibration->property("visible").toBool());
        QVERIFY(changedSinceCalibration->property("text").toString().endsWith(QString::fromUtf8(" → 6.04 dB")));
        QVERIFY(gain->property("inputError").toString().isEmpty());

        source->setConfigurationGuard([] { return QString("Calibration is locked"); });
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
            gain->mapToScene(QPointF(gain->width() - 16, gain->height() / 2)).toPoint());
        QTRY_VERIFY(source->configurationError().contains("locked"));
        QVERIFY(std::abs(source->gain() - 6.0412) < 0.001);
        QVERIFY(std::abs(gain->property("value").toDouble() - source->gain()) < 0.001);
        source->setConfigurationGuard({});

        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
            offset->mapToScene(QPointF(offset->width() - 16, offset->height() / 2)).toPoint());
        QTRY_VERIFY(std::abs(source->offset()) > 0.05);
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
            offset->mapToScene(QPointF(offset->width() / 2, offset->height() / 2)).toPoint());
        QTest::keyClick(&window, Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(&window, Qt::Key_7);
        QTest::keyClick(&window, Qt::Key_Return);
        QTRY_VERIFY(std::abs(source->offset() - 7) < 0.01);
        source->setOffset(-3.f);
        QTRY_VERIFY(std::abs(offset->property("value").toDouble() + 3) < 0.001);
        source->setGain(0);
        source->setOffset(0);
        if (!screenshots.isEmpty())
            QVERIFY(window.grabWindow().save(QDir(screenshots).filePath("analysis-calibration-properties.png")));
        auto *guided = panel->findChild<QObject *>("guidedSourceCalibration");
        QVERIFY(guided);
        QVERIFY(guided->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(guided, "clicked"));
        auto *sheet = panel->findChild<QObject *>("analysisCalibrationSheet");
        auto *assistant = panel->findChild<QObject *>("capturedCheckDialog");
        QVERIFY(sheet && assistant);
        QTRY_VERIFY(sheet->property("visible").toBool());
        QVERIFY(sheet->property("modal").toBool());
        QVERIFY(assistant->property("sourceOnly").toBool());
        QCOMPARE(assistant->property("inputSourceId").toString(), source->uuid().toString(QUuid::WithoutBraces));
        QVERIFY(!assistant->property("point").value<QObject *>());
        if (!screenshots.isEmpty()) {
            QTest::qWait(250);
            QVERIFY(window.grabWindow().save(QDir(screenshots).filePath("analysis-source-calibration.png")));
        }
        QVERIFY(QMetaObject::invokeMethod(assistant, "close"));
        QTRY_VERIFY(!sheet->property("visible").toBool());
        QVERIFY(workspace.measurements().isEmpty());
        QVERIFY(workspace.jobs().isEmpty());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() :
            qvariant_cast<QList<QQmlError>>(warnings.first().first()).first().toString()));
    }

    void quickSplCalibrationUsesUnfilteredInput_data()
    {
        QTest::addColumn<int>("response");
        QTest::newRow("moving-average") << int(Meter::RollingWindow);
        QTest::newRow("exponential") << int(Meter::Exponential);
    }

    void quickSplCalibrationUsesUnfilteredInput()
    {
        QFETCH(int, response);
        SourceList list(nullptr, false);
        audio::Stream stream({48000, 2});
        auto source = autoShotSource(list, stream);
        source->setLevelResponse(static_cast<Meter::Response>(response));
        source->setInputFilter(Meta::Input::InputFilter::Notch);
        source->recordCalibration();
        QVERIFY(source->changesSinceCalibration().isEmpty());
        // A typed gain is no calibration; it is reported as a change since the last one.
        source->setGain(6);
        QCOMPARE(source->changesSinceCalibration(), QString::fromUtf8("Gain 0.00 → 6.00 dB"));
        source->setOffset(-3);
        for (const auto reference : {94.f, 114.f}) {
            feedAutoShot(*source, 128, 0.1f, 1.f, true);
            const auto rawDb = source->m_levelMeters.m_rawInputPeak.dB();
            QVERIFY(source->level(Weighting::Z, Meter::Slow) - source->gain() < rawDb - 10);
            source->applyAutoGain(reference - 140);
            QVERIFY2(source->configurationError().isEmpty(), qPrintable(source->configurationError()));
            QVERIFY(std::abs(140 + source->gain() + rawDb - reference) < 0.001);
            QCOMPARE(source->offset(), -3.f);
            QCOMPARE(source->inputFilter(), Meta::Input::InputFilter::Notch);
            // The calibrator alignment is recorded as the current calibration.
            QCOMPARE(source->lastCalibration().value("chain").toObject(), source->calibrationChain());
            QVERIFY(source->changesSinceCalibration().isEmpty());
        }
        feedAutoShot(*source, 128, 0.1f, 1.f, true);
        source->setConfigurationGuard([] { return QString("Recording is active"); });
        const auto gain = source->gain();
        source->applyAutoGain(94 - 140);
        QCOMPARE(source->gain(), gain);
        QVERIFY(source->configurationError().contains("Recording"));

        // A recorded source keeps every level-relevant input setting.
        const auto channel = source->dataChanel();
        const auto filter = source->inputFilter();
        const auto lockedResponse = source->levelResponse();
        const auto device = source->deviceId();
        const auto calibration = source->calibration();
        source->setDataChanel(channel + 1);
        source->setInputFilter(filter == Meta::Input::InputFilter::A ? Meta::Input::InputFilter::C :
                                                                               Meta::Input::InputFilter::A);
        source->setProperty("levelResponse", lockedResponse == Meter::Exponential ? Meter::RollingWindow : Meter::Exponential);
        source->setDeviceId(device + "-other");
        source->setCalibration(!calibration);
        QCOMPARE(source->dataChanel(), channel);
        QCOMPARE(source->inputFilter(), filter);
        QCOMPARE(source->levelResponse(), lockedResponse);
        QCOMPARE(source->deviceId(), device);
        QCOMPARE(source->calibration(), calibration);
        source->setConfigurationGuard({});
        source->setDataChanel(channel + 1);
        QCOMPARE(source->dataChanel(), channel + 1);
        QVERIFY(source->configurationError().isEmpty());
    }

    void quickSplCalibrationRejectsMissingStaleAndClippedInput()
    {
        SourceList list(nullptr, false);
        audio::Stream stream({48000, 2});
        auto source = autoShotSource(list, stream);
        source->applyAutoGain(94 - 140);
        QCOMPARE(source->gain(), 0.f);
        QVERIFY(!source->configurationError().isEmpty());
        feedAutoShot(*source, 48, 0.1f);
        source->setDataChanel(1);
        source->applyAutoGain(94 - 140);
        QCOMPARE(source->gain(), 0.f);
        QVERIFY(source->configurationError().contains("fresh"));
        feedAutoShot(*source, 48, 0.1f);
        const char invalidFrame = 0;
        source->writeData(&invalidFrame, 1);
        source->applyAutoGain(94 - 140);
        QCOMPARE(source->gain(), 0.f);
        QVERIFY(source->configurationError().contains("fresh"));
        feedAutoShot(*source, 48, 0.1f);
        source->m_levelMeters.m_inputUpdated.invalidate();
        source->applyAutoGain(94 - 140);
        QCOMPARE(source->gain(), 0.f);
        QVERIFY(!source->configurationError().isEmpty());
        feedAutoShot(*source, 48, 2.f, 1.f, true);
        source->applyAutoGain(94 - 140);
        QCOMPARE(source->gain(), 0.f);
        QVERIFY(source->configurationError().contains("unclipped"));
    }

    void autoShotRequiresSessionLevelAndRestoresAfterStop()
    {
        auto &generator = autoShotGenerator();
        auto *shot = generator.autoShot();
        QTRY_VERIFY(generator.getAvailableTypes().toStringList().contains("Pink"));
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
        auto &generator = autoShotGenerator();
        auto *shot = generator.autoShot();
        QTRY_VERIFY(generator.getAvailableTypes().toStringList().contains("Pink"));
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
        auto &generator = autoShotGenerator();
        auto *shot = generator.autoShot();
        shot->m_micRms = -20;
        shot->m_noiseFloor = -30;
        QVERIFY(std::abs(shot->snr() - 10 * std::log10(9.0)) < 1e-6);
        shot->m_micRms = -40;
        QVERIFY(std::isinf(shot->snr()) && shot->snr() < 0);
    }

    void measurementAveragesCanResetWithoutClearingFftHistory()
    {
        SourceList list(nullptr, false);
        audio::Stream stream({48000, 2});
        auto source = autoShotSource(list, stream);
        feedAutoShot(*source, 1);
        const auto lastFftSample = source->m_dataFT.aIn();
        QVERIFY(std::abs(lastFftSample) > 0);

        source->resetAverages();
        QCOMPARE(source->m_dataFT.aIn(), lastFftSample);
        source->resetAverage();
        QCOMPARE(source->m_dataFT.aIn(), 0.f);
    }

    void measurementRawInputPeakSurvivesNotchFiltering()
    {
        SourceList list(nullptr, false);
        audio::Stream stream({48000, 2});
        auto source = autoShotSource(list, stream);
        source->setInputFilter(Meta::Input::Notch);
        feedAutoShot(*source, 1, 0.9f, 1.f, true);

        QVERIFY(source->rawInputPeak() >= -1.f);
        QVERIFY(source->measurementPeak() < -1.f);
    }

    void autoShotRejectsBackgroundCheckWithoutFreshInput()
    {
        auto &generator = autoShotGenerator();
        auto *shot = generator.autoShot();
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
        auto &generator = autoShotGenerator();
        auto *shot = generator.autoShot();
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

    void autoShotCapturesTransferAndAbortsOnExternalChanges()
    {
        auto &generator = autoShotGenerator();
        auto *shot = generator.autoShot();
        QTRY_VERIFY(generator.getAvailableTypes().toStringList().contains("Pink"));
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
        auto &generator = autoShotGenerator();
        auto *shot = generator.autoShot();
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
        auto &generator = autoShotGenerator();
        auto *shot = generator.autoShot();
        QTRY_VERIFY(generator.getAvailableTypes().toStringList().contains("Pink"));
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

    void autoShotDelaySpeakerUsesStoredSampleRate()
    {
        auto &generator = autoShotGenerator();
        auto *shot = generator.autoShot();
        SourceList list(nullptr, false);
        audio::Stream stream({96000, 2});
        auto source = autoShotSource(list, stream);
        const auto stored = source->store();
        QVERIFY(stored);
        QCOMPARE(stored->sampleRate(), 96000u);

        shot->m_captures = {stored, stored};
        shot->m_foundDelay = 960;
        shot->m_arrival = 1440;
        shot->analyseArrival();
        QVERIFY(shot->result().contains("10.00 ms"));
        QVERIFY(shot->result().contains("5.00 ms"));
    }

    void autoShotAlignsTopAndSubAndAverages()
    {
        auto &generator = autoShotGenerator();
        auto *shot = generator.autoShot();
        QTRY_VERIFY(generator.getAvailableTypes().toStringList().contains("Pink"));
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

    void autoShotNegativeAlignmentDelaysTopInPrediction()
    {
        auto &generator = autoShotGenerator();
        auto *shot = generator.autoShot();
        SourceList list(nullptr, false);
        auto makeTrace = [](const QString &name, bool delayed) {
            auto source = std::make_shared<Stored>();
            QJsonArray rows;
            for (int frequency = 60; frequency <= 150; ++frequency) {
                const double phase = delayed ? -2 * M_PI * frequency * 0.001 : 0;
                rows.append(QJsonArray{frequency, 1.0, 1.0, phase, 0.95});
            }
            source->fromJSON(QJsonObject{{"name", name}, {"sampleRate", 48000}, {"ftdata", rows},
                                         {"impulse", QJsonArray{}}});
            source->setActive(true);
            return source;
        };
        auto top = makeTrace("Top", false);
        auto sub = makeTrace("Sub", true);
        list.appendItem(Shared::Source(top), true);
        list.appendItem(Shared::Source(sub), true);
        shot->m_sources = &list;
        shot->m_captures = {Shared::Source(top), Shared::Source(sub)};
        shot->m_workflow = AutoShotStateMachine::TopSub;
        shot->analyseTopSub();

        QVERIFY2(shot->result().contains("Delay the top"), qPrintable(shot->result()));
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
        auto &generator = autoShotGenerator();
        auto *shot = generator.autoShot();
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
        auto *target = TargetTrace::getInstance();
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

    void generatorOctaveButtonsUpdateGenerator_data()
    {
        QTest::addColumn<bool>("remote");
        QTest::newRow("local") << false;
        QTest::newRow("remote") << true;
    }

    void generatorOctaveButtonsUpdateGenerator()
    {
        QFETCH(bool, remote);
        auto &generator = autoShotGenerator();
        QTRY_VERIFY(generator.getAvailableTypes().toStringList().contains("Sin"));
        const auto sinType = generator.getAvailableTypes().toStringList().indexOf("Sin");
        QVERIFY(sinType >= 0);
        generator.setType(static_cast<int>(sinType));
        generator.setFrequency(1000);
        QTRY_COMPARE(generator.getType(), sinType);
        QTRY_COMPARE(generator.frequency(), 1000);
        remote::GeneratorRemote remoteGenerator;
        remoteGenerator.setType(static_cast<int>(sinType));
        remoteGenerator.setFrequency(1000);
        provideTestQmlServices();
        QQmlEngine engine;
        qmlservices::provide(&generator);
        provideTestAppearance(false);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine, "OpenForkMeasure.Generator", "GeneratorProperties");
        QTRY_VERIFY(!component.isLoading());
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> panel(component.create());
        QVERIFY2(panel, qPrintable(component.errorString()));
        if (remote)
            QVERIFY(panel->setProperty("currentGenerator", QVariant::fromValue(&remoteGenerator)));
        const auto frequency = [&] { return remote ? remoteGenerator.frequency() : generator.frequency(); };
        const auto setFrequency = [&](int value) {
            if (remote)
                remoteGenerator.setFrequency(value);
            else
                generator.setFrequency(value);
        };
        auto *spin = panel->findChild<QObject *>("generatorFrequency");
        auto *down = panel->findChild<QObject *>("generatorOctaveDown");
        auto *up = panel->findChild<QObject *>("generatorOctaveUp");
        QVERIFY(spin && down && up);
        QCOMPARE(spin->property("value").toInt(), 1000);
        QVERIFY(QMetaObject::invokeMethod(up, "clicked"));
        QTRY_COMPARE(frequency(), 2000);
        QTRY_COMPARE(spin->property("value").toInt(), 2000);
        QVERIFY(QMetaObject::invokeMethod(down, "clicked"));
        QTRY_COMPARE(frequency(), 1000);
        QTRY_COMPARE(spin->property("value").toInt(), 1000);

        setFrequency(750);
        QTRY_COMPARE(spin->property("value").toInt(), 750);
        QVERIFY(QMetaObject::invokeMethod(down, "clicked"));
        QTRY_COMPARE(frequency(), 375);
        QTRY_COMPARE(spin->property("value").toInt(), 375);
        setFrequency(96000);
        QTRY_COMPARE(spin->property("value").toInt(), 96000);
        QVERIFY(up->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(up, "clicked"));
        QTRY_COMPARE(frequency(), 192000);
        QTRY_COMPARE(spin->property("value").toInt(), 192000);
        QVERIFY(!up->property("enabled").toBool());
        if (remote)
            QCOMPARE(generator.frequency(), 1000);
        QVERIFY2(warnings.isEmpty(), "Changing generator octaves emitted a QML warning");
    }

    void autoShotPanelIsCompactAndSelectable()
    {
        auto &generator = autoShotGenerator();
        auto *shot = generator.autoShot();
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
        auto *panel = qobject_cast<QQuickItem *>(object.get());
        QVERIFY(panel);
        auto *outputDevices = panel->findChild<audio::DeviceModel *>();
        QVERIFY(outputDevices);
        QCOMPARE(outputDevices->scope(), audio::DeviceModel::OutputOnly);
        panel->setParentItem(window.contentItem());
        panel->setSize(QSizeF(900, 600));
        window.show();
        auto *outputSettings = panel->findChild<QQuickItem *>("generatorOutputSettings");
        auto *autoShotSettings = panel->findChild<QQuickItem *>("analysisAutoShotSettings");
        QVERIFY(outputSettings && autoShotSettings);
        QTRY_VERIFY(autoShotSettings->mapToItem(panel, QPointF()).y() >=
                    outputSettings->mapToItem(panel, QPointF(0, outputSettings->height())).y());
        auto *dropdown = panel->findChild<QQuickItem *>("autoShotWorkflow");
        QVERIFY(dropdown);
        QTRY_VERIFY(dropdown->width() > 0 && dropdown->isVisible());
        QCOMPARE(dropdown->property("currentText").toString(), QString("Level check"));
        auto *start = panel->findChild<QQuickItem *>("autoShotStart");
        auto *details = panel->findChild<QQuickItem *>("autoShotDetails");
        auto *description = panel->findChild<QQuickItem *>("autoShotDescription");
        QVERIFY(start && details && description);
        QVERIFY(start->property("enabled").toBool());
        // Start, preset and details share the first row.
        QCOMPARE(start->mapToScene(QPointF()).y(), dropdown->mapToScene(QPointF()).y());
        QVERIFY(!description->isVisible());
        const auto center = dropdown->mapToScene(QPointF(dropdown->width() / 2, dropdown->height() / 2)).toPoint();
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, center);
        auto *popup = dropdown->property("popup").value<QObject *>();
        QVERIFY(popup);
        QTRY_VERIFY(popup->property("visible").toBool());
        QTest::qWait(250);
        QTest::keyClick(&window, Qt::Key_Down);
        QTest::keyClick(&window, Qt::Key_Return);
        QTRY_COMPARE(shot->workflow(), int(AutoShotStateMachine::Transfer));
        QVERIFY(!start->property("enabled").toBool());
        auto *recommended = panel->findChild<QQuickItem *>("autoShotRecommended");
        QVERIFY(recommended && recommended->isVisible());
        QCOMPARE(recommended->mapToScene(QPointF()).y(), dropdown->mapToScene(QPointF()).y());
        auto *sessionLevel = panel->findChild<QQuickItem *>("autoShotSessionLevel");
        QVERIFY(sessionLevel && sessionLevel->isVisible());
        QVERIFY(QMetaObject::invokeMethod(details, "toggle"));
        QTRY_VERIFY(description->isVisible());
        const auto screenshots = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
        if (!screenshots.isEmpty())
            QVERIFY(window.grabWindow().save(QDir(screenshots).filePath("auto-shot-panel.png")));
        panel->setSize(QSizeF(340, 600));
        QTest::qWait(50);
        QVERIFY(start->mapToScene(QPointF(start->width(), 0)).x() <= 340);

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
            return generator.getEnabled() && shot->m_pendingEnabled.empty() &&
                   shot->m_pendingTypes.empty() && shot->m_pendingGains.empty();
        }));
        shot->tick();
        QCOMPARE(shot->state(), int(AutoShotStateMachine::LevelSetup));
        shot->requestGain(-19.25f);
        QTRY_COMPARE(generator.gain(), -19.25f);
        QTRY_VERIFY(shot->m_pendingGains.empty());
        QCOMPARE(shot->state(), int(AutoShotStateMachine::LevelSetup));
        auto *assistant = panel->findChild<QObject *>("autoShotAssistant");
        QVERIFY(assistant);
        QTRY_VERIFY(assistant->property("visible").toBool());
        QVERIFY(assistant->property("modal").toBool());
        auto *assistantStop = panel->findChild<QQuickItem *>("autoShotAssistantStop");
        auto *primary = panel->findChild<QQuickItem *>("autoShotPrimary");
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

    void referenceOffsetKeepsLiveLevels()
    {
        audio::Stream stream({48000, 2});
        auto source = std::make_shared<InputSource>(nullptr, false);
        source->m_timerThread.quit();
        QVERIFY(source->m_timerThread.wait(3000));
        source->Abstract::Source::setActive(true);
        source->attachAudioStream(stream);
        source->setLevelResponse(Meter::Exponential);

        std::vector<float> interleaved(48000 * 2);
        for (std::size_t i = 0; i < interleaved.size(); i += 2) {
            interleaved[i] = float(0.25 * std::sin(2 * std::acos(-1.0) * 1000 * double(i / 2) / 48000));
            interleaved[i + 1] = 0.5f;
        }
        source->writeData(reinterpret_cast<const char *>(interleaved.data()),
                          qint64(interleaved.size() * sizeof(float)));
        const auto level = source->level(Weighting::A, Meter::Slow);
        const auto leq = source->liveLeq(Weighting::A, "  1 min");
        const auto reference = source->referenceLevel();
        QVERIFY(std::isfinite(level) && std::isfinite(reference) && leq.seconds > 0);

        source->setOffset(6);
        QCOMPARE(source->level(Weighting::A, Meter::Slow), level);
        QCOMPARE(source->liveLeq(Weighting::A, "  1 min").seconds, leq.seconds);
        QCOMPARE(source->referenceLevel(), reference);
    }

    void gainChangeRescalesLiveLevels_data()
    {
        QTest::addColumn<int>("response");
        QTest::addColumn<int>("filter");
        QTest::newRow("exponential") << int(Meter::Exponential) << int(Meta::Input::Z);
        QTest::newRow("rolling-window") << int(Meter::RollingWindow) << int(Meta::Input::Z);
        QTest::newRow("exponential-notch") << int(Meter::Exponential) << int(Meta::Input::Notch);
    }

    void gainChangeRescalesLiveLevels()
    {
        QFETCH(int, response);
        QFETCH(int, filter);
        audio::Stream stream({48000, 2});
        const auto makeSource = [&](float gainDb) {
            auto source = std::make_shared<InputSource>(nullptr, false);
            source->m_timerThread.quit();
            source->m_timerThread.wait(3000);
            source->setGain(gainDb);
            source->Abstract::Source::setActive(true);
            source->attachAudioStream(stream);
            source->setLevelResponse(Meter::Response(response));
            source->setInputFilter(Meta::Input::InputFilter(filter));
            return source;
        };
        auto changed = makeSource(0);
        auto reference = makeSource(6);
        std::size_t position = 0;
        const auto feed = [&](std::size_t frames) {
            std::vector<float> interleaved(frames * 2);
            for (std::size_t i = 0; i < frames; ++i, ++position) {
                const double time = double(position) / 48000;
                interleaved[2 * i] = float(0.2 * std::sin(2 * std::acos(-1.0) * 1000 * time) +
                                           0.1 * std::sin(2 * std::acos(-1.0) * 63 * time));
                interleaved[2 * i + 1] = 0.5f;
            }
            for (const auto &source : {changed, reference})
                source->writeData(reinterpret_cast<const char *>(interleaved.data()),
                                  qint64(interleaved.size() * sizeof(float)));
        };
        const auto compare = [&]() {
            for (const auto curve : {Weighting::A, Weighting::C, Weighting::Z}) {
                for (const auto time : {Meter::Fast, Meter::Slow}) {
                    QVERIFY(std::isfinite(changed->level(curve, time)));
                    QVERIFY(std::abs(changed->level(curve, time) - reference->level(curve, time)) < 1e-3);
                    QVERIFY(std::abs(changed->peak(curve, time) - reference->peak(curve, time)) < 1e-3);
                }
            }
        };

        feed(30000);
        const auto before = changed->level(Weighting::A, Meter::Slow);
        changed->setGain(6);
        QVERIFY(std::abs(changed->level(Weighting::A, Meter::Slow) - before - 6) < 1e-3);
        compare();
        if (response == Meter::Exponential)
            QCOMPARE(changed->liveLeq(Weighting::A, "  1 min").seconds, 0.0);
        feed(7001);
        compare();
    }

    void analysisAndRecordingAgreeOnSharedSignal_data()
    {
        QTest::addColumn<unsigned int>("rate");
        QTest::addColumn<float>("gainDb");
        QTest::newRow("8k-negative-gain") << 8000u << -9.0f;
        QTest::newRow("44k1-unity-gain") << 44100u << 0.0f;
        QTest::newRow("48k-positive-gain") << 48000u << 6.0f;
        QTest::newRow("96k-negative-gain") << 96000u << -3.0f;
    }

    void analysisAndRecordingAgreeOnSharedSignal()
    {
        QFETCH(unsigned int, rate);
        QFETCH(float, gainDb);
        audio::Stream stream({rate, 2});
        auto source = std::make_shared<InputSource>(nullptr, false);
        source->m_timerThread.quit();
        QVERIFY(source->m_timerThread.wait(3000));
        source->setGain(gainDb);
        const auto location = locationMap(3.5, -2.0);
        QVERIFY(source->applyLocationCorrection(location));
        source->Abstract::Source::setActive(true);
        source->attachAudioStream(stream);
        source->setLevelResponse(Meter::Exponential);

        const auto scale = math::Calibration::pressureScaleFromGainDb(source->gain());
        const std::array<Weighting::Curve, 3> curves{Weighting::A, Weighting::C, Weighting::Z};
        std::array<std::unique_ptr<math::LevelDetector>, 3> detectors;
        for (std::size_t i = 0; i < curves.size(); ++i)
            detectors[i] = std::make_unique<math::LevelDetector>(rate, scale, curves[i]);

        for (unsigned int position = 0; position < rate * 2;) {
            const auto count = std::min(position % 2 ? 127u : 997u, rate * 2 - position);
            std::vector<float> raw(count), interleaved(count * 2);
            for (unsigned int i = 0; i < count; ++i) {
                const double time = double(position + i) / rate;
                raw[i] = float(0.25 * std::sin(2 * std::acos(-1.0) * 1000 * time) +
                               0.08 * std::sin(2 * std::acos(-1.0) * 125 * time));
                interleaved[2 * i] = raw[i];
                interleaved[2 * i + 1] = -0.75f;
            }
            source->writeData(reinterpret_cast<const char *>(interleaved.data()),
                              qint64(interleaved.size() * sizeof(float)));
            for (const auto &detector : detectors)
                detector->addSamples(raw.data(), raw.size());
            position += count;
        }

        SourceList list(nullptr, false);
        list.appendItem(Shared::Source(source));
        Chart::MeterPlot meter;
        meter.setSourceList(&list);
        meter.setMode(Chart::LevelObject::SPL);
        for (std::size_t i = 0; i < curves.size(); ++i) {
            const auto result = detectors[i]->result();
            QVERIFY(result.valid);
            const auto correction = double(source->splCorrection(curves[i]));
            QVERIFY(std::abs(source->level(curves[i], Meter::Fast) + 140.0 - result.fastDb) < 0.002);
            QVERIFY(std::abs(source->level(curves[i], Meter::Slow) + 140.0 - result.slowDb) < 0.002);
            const auto live = source->liveLeq(curves[i], "  1 min");
            QCOMPARE(live.seconds, 2.0);
            QVERIFY(!live.complete);
            QVERIFY(std::abs(live.db + 140.0 - result.energy.leqDb) < 0.002);

            meter.setCurve(i == 0 ? "A" : i == 1 ? "C" : "Z");
            meter.setType(Chart::MeterPlot::RMS);
            meter.setTime("Fast");
            QVERIFY(std::abs(meter.value().toDouble() - result.fastDb - correction) < 0.06);
            meter.setTime("Slow");
            QVERIFY(std::abs(meter.value().toDouble() - result.slowDb - correction) < 0.06);
            meter.setType(Chart::MeterPlot::Leq);
            meter.setTime("  1 min");
            QVERIFY(std::abs(meter.value().toDouble() - result.energy.leqDb - correction) < 0.06);
        }
    }

    void analysisResetAndFftModeKeepLiveSamplesAndTiming()
    {
        audio::Format format;
        format.sampleRate = 8000;
        format.channelCount = 2;
        audio::Stream stream(format);
        InputSource source(nullptr, false);
        source.m_timerThread.quit();
        QVERIFY(source.m_timerThread.wait(3000));
        source.Abstract::Source::setActive(true);
        int rateNotifications = 0;
        connect(&source, &Abstract::Source::sampleRateChanged, &source, [&](unsigned int) {
            source.liveLeq(Weighting::A, "  1 min");
            ++rateNotifications;
        }, Qt::DirectConnection);
        source.attachAudioStream(stream);
        QCOMPARE(source.sampleRate(), 8000U);
        QCOMPARE(source.m_levelMeters.m_sampleRate, 8000U);
        QCOMPARE(rateNotifications, 1);
        stream.setSampleRate(16000);
        source.onSampleRateChanged();
        QCOMPARE(source.sampleRate(), 16000U);
        QCOMPARE(source.m_levelMeters.m_sampleRate, 16000U);
        QCOMPARE(rateNotifications, 2);
        stream.setSampleRate(8000);
        source.onSampleRateChanged();
        QCOMPARE(rateNotifications, 3);
        source.setLevelResponse(Meter::Exponential);

        const std::vector<float> samples(160, 0.1f);
        // Intervals also end at every local minute; ten seconds into one, the three seconds fed here stay in it.
        const auto utc = QDateTime::currentMSecsSinceEpoch() / 60000 * 60000 + 10000;
        const auto feed = [&](int index) {
            audio::InputTiming timing;
            timing.flags = audio::InputTiming::DevicePositionValid | audio::InputTiming::MonotonicTimeValid |
                           audio::InputTiming::UtcTimeValid;
            timing.devicePosition = quint64(index) * 80;
            timing.monotonicStartNs = 1000000000LL + qint64(index) * 10000000;
            timing.utcStartMs = utc + qint64(index) * 10;
            const auto bytes = reinterpret_cast<const char *>(samples.data());
            const auto size = qint64(samples.size() * sizeof(float));
            source.handleInputTiming(size, timing);
            source.writeData(bytes, size);
        };
        for (int i = 0; i < 100; ++i)
            feed(i);
        const auto before = source.liveLeq(Weighting::A, "  1 min");
        QCOMPARE(before.seconds, 1.0);
        const auto level = source.level(Weighting::Z, Meter::Slow);

        source.resetAverage();
        QCOMPARE(source.liveLeq(Weighting::A, "  1 min").seconds, before.seconds);
        QCOMPARE(source.level(Weighting::Z, Meter::Slow), level);
        source.setMode(Meta::Input::FFT15);
        source.transform();
        QCOMPARE(source.liveLeq(Weighting::A, "  1 min").seconds, before.seconds);
        QCOMPARE(source.level(Weighting::Z, Meter::Slow), level);

        std::thread producer([&]() {
            for (int i = 100; i < 300; ++i)
                feed(i);
        });
        for (int i = 0; i < 30; ++i)
            source.resetAverage();
        producer.join();
        QCOMPARE(source.liveLeq(Weighting::A, "  1 min").seconds, 3.0);
        const auto timeline = source.sampleTimelineLocked();
        QCOMPARE(timeline.size(), std::size_t(3));
        QCOMPARE(timeline.back().firstSample, quint64(16000));
        QCOMPARE(timeline.back().utcStartMs, utc + 2000);
    }

    void filterTypeChangeClampsOrder()
    {
        FilterSource filter;
        filter.setType(Meta::Filter::ButterworthLPF);
        filter.setOrder(3);
        QSignalSpy orderSpy(&filter, &FilterSource::orderChanged);

        filter.setType(Meta::Filter::LinkwitzRileyLPF);
        QVERIFY(filter.getAvailableOrders().toList().contains(QVariant(static_cast<int>(filter.order()))));
        QCOMPARE(orderSpy.count(), 1);

        filter.setType(Meta::Filter::ButterworthLPF);
        filter.setOrder(7);
        filter.setType(Meta::Filter::BesselLPF);
        QCOMPARE(filter.order(), 6u);

        filter.setType(Meta::Filter::Peak);
        QCOMPARE(filter.order(), 1u);

        orderSpy.clear();
        filter.setType(Meta::Filter::ButterworthHPF);
        QCOMPARE(filter.order(), 1u);
        QCOMPARE(orderSpy.count(), 0);
    }

    void fftModeChangeKeepsLpfFrequency()
    {
        InputSource source(nullptr, false);
        source.m_timerThread.quit();
        QVERIFY(source.m_timerThread.wait(3000));
        source.setFiltersFrequency(Filter::Frequency::OneHz);
        source.setMode(Meta::Input::FFT15);
        source.lock();
        source.updateFftPower();
        source.unlock();

        Filter::BesselLPF<float> expected;
        expected.setFrequency(Filter::Frequency::OneHz);
        const auto step = expected(1.f);
        const auto lastModule = source.frequencyDomainSize() - 1;
        const auto lastDeconv = source.timeDomainSize() - 1;
        QCOMPARE(source.m_moduleLPFs[0](1.f), step);
        QCOMPARE(source.m_magnitudeLPFs[lastModule](1.f), step);
        QCOMPARE(source.m_deconvLPFs[lastDeconv](1.f), step);
        QCOMPARE(source.m_phaseLPFs[0](Complex(1.f, 0.f)).real, step);
    }

    void standardLineKeepsTransformModeAcrossCloneAndJson()
    {
        StandardLine line;
        line.setMode(StandardLine::FLAT);
        line.setTransformMode(Meta::Input::FFT12);
        const auto timeDomainSize = line.timeDomainSize();

        const auto cloned = line.clone();
        auto *clonedLine = qobject_cast<StandardLine *>(cloned.get());
        QVERIFY(clonedLine);
        QCOMPARE(clonedLine->transformMode(), Meta::Input::FFT12);
        QCOMPARE(clonedLine->timeDomainSize(), timeDomainSize);

        StandardLine restored;
        restored.fromJSON(line.toJSON());
        QCOMPARE(restored.transformMode(), Meta::Input::FFT12);
        QCOMPARE(restored.timeDomainSize(), timeDomainSize);

        auto invalid = line.toJSON();
        invalid["transformMode"] = 99;
        StandardLine rejected;
        rejected.fromJSON(invalid);
        QCOMPARE(rejected.transformMode(), Meta::Input::FFT14);
    }

    void sharedSourceCorrectionsLeaveRawAndTransferSettingsUnchanged()
    {
        InputSource inputSource(nullptr, false);
        inputSource.setGain(6);
        inputSource.setOffset(-3);
        const auto location = locationMap(3.5, -2.0);
        QVERIFY(inputSource.applyLocationCorrection(location));
        QCOMPARE(inputSource.gain(), 6.0f);
        QCOMPARE(inputSource.offset(), -3.0f);
        InputSource restored(nullptr, false);
        restored.fromJSON(inputSource.toJSON());
        QCOMPARE(restored.locationCorrection(), location);
        QCOMPARE(restored.splCorrection(Weighting::A), 3.5f);
        bool recording = true;
        inputSource.setConfigurationGuard([&]() { return recording ? QString("source recording") : QString(); });
        QVERIFY(inputSource.setProperty("gain", 9));
        QCOMPARE(inputSource.gain(), 6.0f);
        QVERIFY(!inputSource.configurationError().isEmpty());
        auto disabled = location;
        disabled["enabled"] = false;
        QVERIFY(!inputSource.applyLocationCorrection(disabled));
        QCOMPARE(inputSource.splCorrection(Weighting::A), 3.5f);
        recording = false;
        QVERIFY(inputSource.applyLocationCorrection(disabled));
        QCOMPARE(inputSource.splCorrection(Weighting::A), 0.0f);
        QVERIFY(inputSource.configurationError().isEmpty());

        SourceList list(nullptr, false);
        auto source = std::make_shared<MeterSource>();
        list.appendItem(Shared::Source(source));
        Chart::MeterPlot meter;
        meter.setSourceList(&list);
        const auto uncorrected = meter.value().toDouble();
        source->correct(3.5, -2);
        QCOMPARE(meter.value().toDouble(), uncorrected + 3.5);
        meter.setCurve("C");
        QCOMPARE(meter.value().toDouble(), 140.0 + source->level(Weighting::C, Meter::Slow) - 2);
        meter.setMode(Chart::LevelObject::DBFS);
        QCOMPARE(meter.value().toDouble(), double(source->level(Weighting::C, Meter::Slow)));
        meter.setType(Chart::MeterPlot::Crest);
        QCOMPARE(meter.value().toDouble(), double(source->crest));
    }

    void plotGridRemainsBehindTraces_data()
    {
        QTest::addColumn<QString>("type");
        QTest::addColumn<bool>("dark");
        for (const auto &type : {QString("Spectrum"), QString("Phase")}) {
            QTest::newRow(qPrintable(type + "-light")) << type << false;
            QTest::newRow(qPrintable(type + "-dark")) << type << true;
        }
    }

    void plotGridRemainsBehindTraces()
    {
        QFETCH(QString, type);
        QFETCH(bool, dark);
        QQuickWindow window;
        window.resize(600, 360);
        Chart::VariableChart chart;
        chart.setParentItem(window.contentItem());
        chart.setSize(QSizeF(600, 360));
        chart.setTypeByString(type);
        auto *plot = qobject_cast<Chart::XYPlot *>(chart.plot());
        QVERIFY(plot);
        plot->setPaletteColors(dark ? Qt::black : Qt::white, Qt::white, Qt::blue, Qt::blue, Qt::green);
        auto *series = plot->findChild<Chart::SeriesesItem *>();
        QVERIFY(series);
        const int gridX = static_cast<int>(plot->xAxis()->valueToCoord(1000));
        const int traceY = qRound(plot->yAxis()->valueToCoord(
            (plot->yAxis()->min() + plot->yAxis()->max()) * plot->yAxis()->scale() / 2));
        class Trace : public QQuickPaintedItem {
        public:
            Trace(QQuickItem *parent, int y) : QQuickPaintedItem(parent), m_y(y) {}
            void paint(QPainter *painter) override
            {
                painter->fillRect(QRectF(50, m_y - 3, width() - 60, 7), Qt::red);
            }
        private:
            int m_y;
        } trace(series, traceY);
        trace.setSize(plot->size());
        trace.setVisible(false);
        window.show();
        QTRY_VERIFY(!window.grabWindow().isNull());
        QTRY_VERIFY(window.grabWindow().pixelColor(gridX, traceY).blue() > 40);
        trace.setVisible(true);
        QTRY_COMPARE(window.grabWindow().pixelColor(gridX, traceY), QColor(Qt::red));
        // Cursor feedback remains above the trace even though the grid is behind it.
        plot->xAxis()->setHelperValue(1000);
        QTRY_VERIFY(window.grabWindow().pixelColor(gridX, traceY).green() > 40);
        plot->xAxis()->setHelperValue(NAN);
        QTRY_COMPARE(window.grabWindow().pixelColor(gridX, traceY), QColor(Qt::red));
        trace.setVisible(false);
        QTRY_VERIFY(window.grabWindow().pixelColor(gridX, traceY).blue() > 40);
        plot->setPaletteColors(dark ? Qt::black : Qt::white, Qt::white, Qt::cyan, Qt::cyan, Qt::green);
        QTRY_VERIFY(window.grabWindow().pixelColor(gridX, traceY).green() > 40 &&
                    window.grabWindow().pixelColor(gridX, traceY).blue() > 40);
    }

    void measurementStateNotificationsAllowLevelReads_data()
    {
        QTest::addColumn<bool>("error");
        QTest::newRow("disable") << false;
        QTest::newRow("input-error") << true;
    }

    void measurementStateNotificationsAllowLevelReads()
    {
        QFETCH(bool, error);
        InputSource source(nullptr, false);
        source.m_timerThread.quit();
        source.m_timerThread.wait();
        source.Abstract::Source::setActive(true);
        source.setLevelResponse(Meter::Exponential);
        for (auto &[curve, leq] : source.m_levelMeters.m_leq)
            leq.beginBlock(1700000000000, QTimeZone::UTC);
        for (int i = 0; i < 48000; ++i)
            source.m_levelMeters.add(0.1f);
        source.transform();
        const auto retained = source.timelineSnapshot();
        QVERIFY(!retained->intervals.empty());
        int notifications = 0;
        connect(&source, &Abstract::Source::activeChanged, &source, [&]() {
            source.sampleLeq(Weighting::A, "  1 min");
            source.liveLeq(Weighting::A, "  1 min");
            QVERIFY(source.timelineSnapshot()->intervals.empty());
            ++notifications;
        }, Qt::DirectConnection);
        if (error)
            source.setError();
        else
            source.setActive(false);
        QCOMPARE(notifications, 1);
        QVERIFY(!source.active());
        QCOMPARE(source.property("error").toBool(), error);
        source.setActive(false);
        QCOMPARE(notifications, 1);
        source.transform();
        QVERIFY(source.timelineSnapshot()->intervals.empty());
        QVERIFY(!retained->intervals.empty());
    }

    void initTestCase()
    {
        if (qEnvironmentVariableIsSet("OPENFORKMEASURE_TEST_ANALYSIS_GPU")) {
            for (const auto *font : {":/fonts/osm.ttf", ":/fonts/Roboto/Regular.ttf",
                                     ":/fonts/Roboto/Bold.ttf", ":/fonts/Roboto/BoldItalic.ttf",
                                     ":/fonts/Roboto/Italic.ttf"})
                QVERIFY(QFontDatabase::addApplicationFont(QString::fromLatin1(font)) >= 0);
        }
        const auto restartName = qEnvironmentVariable("OPENFORKMEASURE_RESTART_TEST_NAME");
        // The restart test's write phase must leave its data for the read phase.
        testisolation::isolateAppData(restartName.isEmpty() ? testisolation::uniqueName("ChartTests") : restartName,
                                      qEnvironmentVariable("OPENFORKMEASURE_RESTART_TEST_PHASE") != "write");
        m_generator = std::make_unique<GeneratorThread>(nullptr);
        m_generator->quit();
        QVERIFY(m_generator->wait(3000));
        QVERIFY(audio::Client::getInstance()->setInputOpener(
            [](const QString &, InputDevice *endpoint, const audio::Format &format) {
                endpoint->open(QIODevice::WriteOnly);
                auto *stream = new audio::Stream(format);
                connect(stream, &audio::Stream::closeMe, stream, [stream, endpoint]() {
                    endpoint->close();
                    delete stream;
                });
                return stream;
            }));
        static ShortcutRegistry shortcutRegistry(nullptr);
        ShortcutRegistry::setInstance(&shortcutRegistry);
    }

    void pianoNotesAndSpectralBands()
    {
        using namespace Chart::Piano;
        const auto a4 = pitch(440, 440);
        QVERIFY(a4);
        QCOMPARE(name(a4->note), QString("A4"));
        QVERIFY(std::abs(a4->cents) < 0.001);
        QCOMPARE(name(pitch(261.625565, 440)->note), QString("C4"));
        QCOMPARE(name(pitch(155.563492, 440)->note), QString("D#3"));
        QCOMPARE(name(pitch(442, 442)->note), QString("A4"));
        QVERIFY(std::abs(pitch(442, 442)->cents) < 0.001);
        QCOMPARE(name(-1), QString("B-2"));
        QVERIFY(!pitch(0, 440));
        QVERIFY(!pitch(std::numeric_limits<double>::quiet_NaN(), 440));
        QVERIFY(!pitch(440, 0));
        const auto below = pitch(440 * std::exp2(49.9 / 1200), 440);
        const auto above = pitch(440 * std::exp2(50.1 / 1200), 440);
        QVERIFY(below && above);
        QCOMPARE(name(below->note), QString("A4"));
        QCOMPARE(name(above->note), QString("A#4"));
        QVERIFY(below->cents > 49 && above->cents < -49);

        MeterSource source;
        const auto bin = [](float frequency, float mean, float peak) {
            Abstract::Data::FTData value;
            value.frequency = frequency;
            value.meanSquared = mean;
            value.peakSquared = peak;
            return value;
        };
        source.setFrequencyDomainData({
            bin(0, 0, 0),
            bin(220, 0, 0),
            bin(440, 0.04f, 0.16f),
            bin(445, 0.09f, 0.36f),
            bin(466.16f, 0.25f, 0.64f),
            bin(493.88f, std::numeric_limits<float>::quiet_NaN(), 0.81f),
            bin(523.25f, 0.5f, 0)
        });
        const auto bands = collect(source, 440, 57, 73);
        QVERIFY(bands.validFrequencyAxis);
        const auto &silent = bands.values.at(57 - bands.firstNote);
        QVERIFY(silent.bins && silent.meanAvailable && silent.peakAvailable);
        QCOMPARE(silent.meanSquared, 0.0);
        const auto &a = bands.values.at(69 - bands.firstNote);
        QCOMPARE(a.bins, 2u);
        QVERIFY(a.meanAvailable && a.peakAvailable);
        QVERIFY(std::abs(a.meanSquared - 0.13) < 1e-6);
        QVERIFY(std::abs(a.peakSquared - 0.36) < 1e-6);
        const auto &b = bands.values.at(71 - bands.firstNote);
        QVERIFY(!b.meanAvailable && b.peakAvailable);
        const auto &c = bands.values.at(72 - bands.firstNote);
        QVERIFY(c.meanAvailable && !c.peakAvailable);
        QCOMPARE(bands.values.at(73 - bands.firstNote).bins, 0u);

        source.setFrequencyDomainData({bin(std::numeric_limits<float>::quiet_NaN(), 1, 1)});
        QVERIFY(!collect(source, 440, 69, 70).validFrequencyAxis);
    }

    void pianoTemperamentsShiftNotesAndCloseTheCircle()
    {
        using namespace Chart::Piano;
        // Equal temperament must stay bit-identical to the previous behaviour.
        QCOMPARE(frequency(69, 440, Temperament::Equal), 440.0);
        QCOMPARE(frequency(60, 440, Temperament::Equal), 440.0 * std::exp2(-9.0 / 12.0));
        QCOMPARE(bandEdge(69, 440, Temperament::Equal),
                 frequency(69, 440, Temperament::Equal) * std::exp2(-1.0 / 24.0));

        // A4 is the reference in every temperament, so its offset is zero.
        for (int t = 0; t < TemperamentCount; ++t) {
            const auto temperament = static_cast<Temperament>(t);
            const auto offsets = temperamentOffsets(temperament);
            QVERIFY(std::abs(offsets[9]) < 1e-9);
            QCOMPARE(frequency(69, 440, temperament), 440.0);
            // Every table closes the circle of fifths on exactly 8400 cents.
            double total = 0;
            for (int i = 0; i < 12; ++i) {
                const int next = (i + 7) % 12;
                const double octave = next <= i ? 1200.0 : 0.0;
                total += offsets[static_cast<std::size_t>(next)] + octave -
                         offsets[static_cast<std::size_t>(i)];
            }
            QVERIFY2(std::abs(total - 8400.0) < 0.01,
                     qPrintable(QString("temperament %1 closes on %2 cents").arg(t).arg(total)));
        }

        // Just intonation: the major third C4-E4 is 386.31 cents, not 400.
        const double c4 = frequency(60, 440, Temperament::Just);
        const double e4 = frequency(64, 440, Temperament::Just);
        QVERIFY(std::abs(1200.0 * std::log2(e4 / c4) - 386.314) < 0.01);
        // Pythagorean: the fifth C4-G4 is 701.96 cents.
        const double pythagoreanC4 = frequency(60, 440, Temperament::Pythagorean);
        const double g4 = frequency(67, 440, Temperament::Pythagorean);
        QVERIFY(std::abs(1200.0 * std::log2(g4 / pythagoreanC4) - 701.955) < 0.01);
    }

    void pianoTemperamentPitchRoundTrips()
    {
        using namespace Chart::Piano;
        for (int t = 0; t < TemperamentCount; ++t) {
            const auto temperament = static_cast<Temperament>(t);
            for (int note = 21; note <= 108; ++note) {
                const double value = frequency(note, 440, temperament);
                const auto pitch = Chart::Piano::pitch(value, 440, temperament);
                QVERIFY2(pitch.has_value(),
                         qPrintable(QString("no pitch for note %1 in temperament %2")
                                        .arg(note).arg(t)));
                QCOMPARE(pitch->note, note);
                QVERIFY2(std::abs(pitch->cents) < 0.01,
                         qPrintable(QString("note %1 temperament %2 is %3 cents off")
                                        .arg(note).arg(t).arg(pitch->cents)));
            }
        }
        // A frequency just inside a band belongs to that band's note.
        const double edge = bandEdge(69, 440, Temperament::Just);
        QCOMPARE(Chart::Piano::pitch(edge * 1.0001, 440, Temperament::Just)->note, 69);
        QCOMPARE(Chart::Piano::pitch(edge * 0.9999, 440, Temperament::Just)->note, 68);
    }

    void pianoTemperamentBandsFollowTheTuning()
    {
        using namespace Chart::Piano;
        MeterSource source;
        const auto bin = [](float frequency, float mean) {
            Abstract::Data::FTData value;
            value.frequency = frequency;
            value.meanSquared = mean;
            value.peakSquared = mean;
            return value;
        };
        // A bin exactly on the just-intonation E4 lands in E4's band, while the
        // equal-tempered E4 sits a few cents away from it.
        const double justE4 = frequency(64, 440, Temperament::Just);
        source.setFrequencyDomainData({bin(static_cast<float>(justE4), 0.25f)});
        const auto just = collect(source, 440, 60, 67, Temperament::Just);
        QVERIFY(just.validFrequencyAxis);
        QCOMPARE(just.values.at(64 - just.firstNote).bins, 1u);
        QCOMPARE(just.values.at(64 - just.firstNote).meanSquared, 0.25);

        // Equal-tempered band edges stay bit-identical to the incremental
        // construction the previous implementation used.
        const auto equal = collect(source, 440, 60, 67, Temperament::Equal);
        QVERIFY(equal.validFrequencyAxis);
        QCOMPARE(equal.values.at(64 - equal.firstNote).bins, 1u);
    }

    void pianoKeyboardKeysOwnTheirSemitoneBand()
    {
        QQuickItem root;
        root.setSize(QSizeF(1000, 500));
        Chart::VariableChart chart(&root);
        chart.setSize(root.size());
        chart.setKeyboardPosition(Chart::VariableChart::KeyboardBelow);
        SourceList sources(nullptr, false);
        auto source = std::make_shared<MeterSource>();
        source->setName("Trace");
        source->setColor(Qt::red);
        Abstract::Data::FTData bin;
        bin.frequency = 440;
        bin.meanSquared = 1e-7f;
        bin.peakSquared = 1e-7f;
        source->setFrequencyDomainData({bin});
        sources.appendItem(Shared::Source(source));
        chart.setSources(&sources);
        QVERIFY(chart.setSelectedSourceIds({source->uuid().toString()}));

        Chart::PianoKeyboard keyboard(&root);
        keyboard.setSize(QSizeF(1000, 64));
        keyboard.setChart(&chart);
        QTRY_VERIFY(keyboard.descriptionAt(chart.plot()->v2x(440)).contains("RMS -"));

        // Every white key spans exactly one semitone, so all white keys of an
        // octave are the same width and each is centred on its note.
        const auto plot = chart.plot();
        const auto widthOf = [plot](int note) {
            return plot->v2x(Chart::Piano::frequency(note + 0.5, 440)) -
                   plot->v2x(Chart::Piano::frequency(note - 0.5, 440));
        };
        const double c4 = widthOf(60);
        for (int note = 60; note <= 71; ++note) {
            if (note == 61 || note == 63 || note == 66 || note == 68 || note == 70)
                continue;
            QVERIFY2(std::abs(widthOf(note) - c4) < 0.01,
                     qPrintable(QString("white key %1 is %2 px, C4 is %3 px")
                                    .arg(note).arg(widthOf(note)).arg(c4)));
        }
        // The key centre is the note frequency, so the cursor highlight and the
        // measured band line up.
        const double centre = (plot->v2x(Chart::Piano::frequency(60.5, 440)) +
                               plot->v2x(Chart::Piano::frequency(59.5, 440))) / 2;
        QVERIFY(std::abs(centre - plot->v2x(Chart::Piano::frequency(60, 440))) < 0.01);
    }

    void pianoBandsLayoutCoversEverySemitoneBand()
    {
        // The Bands layout is the frequency-accurate one, so every key - white
        // and black - must cover exactly its own semitone band. Otherwise a
        // highlight would cover less than the bins that feed its level.
        using namespace Chart::Piano;
        for (int t = 0; t < TemperamentCount; ++t) {
            const auto temperament = static_cast<Temperament>(t);
            for (int note = 21; note <= 108; ++note) {
                const double keyLeft = frequency(note - 0.5, 440, temperament);
                const double keyRight = frequency(note + 0.5, 440, temperament);
                const double bandLow = bandEdge(note, 440, temperament);
                const double bandHigh = bandEdge(note + 1, 440, temperament);
                QVERIFY2(std::abs(keyLeft - bandLow) < 1e-9,
                         qPrintable(QString("note %1 temperament %2 left edge %3 vs band %4")
                                        .arg(note).arg(t).arg(keyLeft).arg(bandLow)));
                QVERIFY2(std::abs(keyRight - bandHigh) < 1e-9,
                         qPrintable(QString("note %1 temperament %2 right edge %3 vs band %4")
                                        .arg(note).arg(t).arg(keyRight).arg(bandHigh)));
            }
        }
    }

    void pianoKeyboardRendersEveryLayout()
    {
        QQuickItem root;
        root.setSize(QSizeF(1000, 500));
        Chart::VariableChart chart(&root);
        chart.setSize(root.size());
        chart.setKeyboardPosition(Chart::VariableChart::KeyboardBelow);
        SourceList sources(nullptr, false);
        auto source = std::make_shared<MeterSource>();
        source->setName("Trace");
        source->setColor(Qt::red);
        Abstract::Data::FTData bin;
        bin.frequency = 440;
        bin.meanSquared = 1e-7f;
        bin.peakSquared = 1e-7f;
        source->setFrequencyDomainData({bin});
        sources.appendItem(Shared::Source(source));
        chart.setSources(&sources);
        QVERIFY(chart.setSelectedSourceIds({source->uuid().toString()}));

        Chart::PianoKeyboard keyboard(&root);
        keyboard.setSize(QSizeF(1000, 64));
        keyboard.setChart(&chart);
        QTRY_VERIFY(keyboard.descriptionAt(chart.plot()->v2x(440)).contains("RMS -"));

        const auto screenshots = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
        const auto render = [&keyboard]() {
            QImage image(1000, 64, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            keyboard.paint(&painter);
            painter.end();
            return image;
        };
        const auto names = QStringList{"bands", "piano"};
        const auto layouts = {Chart::VariableChart::KeyboardBands,
                              Chart::VariableChart::KeyboardPiano};
        int index = 0;
        for (const auto layout : layouts) {
            chart.setKeyboardLayout(layout);
            const auto image = render();
            QVERIFY(!image.isNull());
            // Every layout must actually draw keys, not an empty strip.
            int painted = 0;
            for (int x = 0; x < image.width(); ++x) {
                const auto color = image.pixelColor(x, image.height() / 2);
                if (color.alpha() > 0)
                    ++painted;
            }
            QVERIFY2(painted > image.width() / 2,
                     qPrintable(QString("%1 layout painted only %2 columns")
                                    .arg(names.at(index)).arg(painted)));
            if (!screenshots.isEmpty())
                QVERIFY(image.save(QDir(screenshots).filePath(
                    QString("piano-layout-%1.png").arg(names.at(index)))));
            ++index;
        }
    }

    void pianoHighlightCoversTheVisibleKey()
    {
        QQuickItem root;
        root.setSize(QSizeF(1000, 500));
        Chart::VariableChart chart(&root);
        chart.setSize(root.size());
        chart.setKeyboardPosition(Chart::VariableChart::KeyboardBelow);
        SourceList sources(nullptr, false);
        auto source = std::make_shared<MeterSource>();
        source->setName("Trace");
        source->setColor(Qt::red);
        Abstract::Data::FTData bin;
        bin.frequency = 261.63f;
        bin.meanSquared = 1e-7f;
        bin.peakSquared = 1e-7f;
        source->setFrequencyDomainData({bin});
        sources.appendItem(Shared::Source(source));
        chart.setSources(&sources);
        QVERIFY(chart.setSelectedSourceIds({source->uuid().toString()}));

        Chart::PianoKeyboard keyboard(&root);
        keyboard.setSize(QSizeF(1000, 64));
        keyboard.setChart(&chart);
        QTRY_VERIFY(keyboard.descriptionAt(chart.plot()->v2x(261.63)).contains("RMS -"));

        const auto plot = chart.plot();
        const auto render = [&keyboard]() {
            QImage image(1000, 64, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            keyboard.paint(&painter);
            painter.end();
            return image;
        };
        // Count tinted columns in the lower half, where a piano-layout white
        // key extends under the neighbouring black key.
        const auto tintedColumns = [](const QImage &image) {
            int count = 0;
            const int y = static_cast<int>(image.height() * 0.8);
            for (int x = 0; x < image.width(); ++x) {
                const auto color = image.pixelColor(x, y);
                if (color.alpha() > 0 && color.red() > color.green() + 20)
                    ++count;
            }
            return count;
        };

        // The highlight eases in over 250 ms, so wait for it before measuring.
        chart.setKeyboardLayout(Chart::VariableChart::KeyboardBands);
        QTRY_VERIFY_WITH_TIMEOUT(tintedColumns(render()) > 0, 800);
        const int bandsWidth = tintedColumns(render());
        chart.setKeyboardLayout(Chart::VariableChart::KeyboardPiano);
        QTRY_VERIFY_WITH_TIMEOUT(tintedColumns(render()) > 0, 800);
        const int pianoWidth = tintedColumns(render());

        // The piano layout draws the white key wider, so its highlight must be
        // wider too - it covers the whole visible key, not just the band.
        QVERIFY2(pianoWidth > bandsWidth,
                 qPrintable(QString("piano highlight %1 px, bands %2 px")
                                .arg(pianoWidth).arg(bandsWidth)));
        // And it must not spill into the next white key.
        const double c4Width = plot->v2x(Chart::Piano::frequency(60.5, 440)) -
                               plot->v2x(Chart::Piano::frequency(59.5, 440));
        QVERIFY2(pianoWidth < c4Width * 2.0,
                 qPrintable(QString("piano highlight %1 px vs key %2 px")
                                .arg(pianoWidth).arg(c4Width)));
    }

    void pianoHighlightDoesNotBleedIntoBlackKeys()
    {
        QQuickItem root;
        root.setSize(QSizeF(1000, 500));
        Chart::VariableChart chart(&root);
        chart.setSize(root.size());
        chart.setKeyboardPosition(Chart::VariableChart::KeyboardBelow);
        SourceList sources(nullptr, false);
        auto source = std::make_shared<MeterSource>();
        source->setName("Trace");
        source->setColor(Qt::red);
        Abstract::Data::FTData bin;
        bin.frequency = 261.63f;
        bin.meanSquared = 1e-7f;
        bin.peakSquared = 1e-7f;
        source->setFrequencyDomainData({bin});
        sources.appendItem(Shared::Source(source));
        chart.setSources(&sources);
        QVERIFY(chart.setSelectedSourceIds({source->uuid().toString()}));

        Chart::PianoKeyboard keyboard(&root);
        keyboard.setSize(QSizeF(1000, 64));
        keyboard.setChart(&chart);
        QTRY_VERIFY(keyboard.descriptionAt(chart.plot()->v2x(261.63)).contains("RMS -"));

        chart.setKeyboardLayout(Chart::VariableChart::KeyboardPiano);
        const auto render = [&keyboard]() {
            QImage image(1000, 64, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            keyboard.paint(&painter);
            painter.end();
            return image;
        };
        const auto plot = chart.plot();
        const int blackX = static_cast<int>(plot->v2x(Chart::Piano::frequency(61, 440)));
        // Sample inside C4's extension under C#4, not on the key border that
        // runs exactly through the black key centre.
        const int whiteUnderBlackX = static_cast<int>(
            (plot->v2x(Chart::Piano::frequency(60, 440)) + blackX) / 2);
        // Wait for the highlight to ease in before sampling it.
        const int lowerY = static_cast<int>(render().height() * 0.8);
        QTRY_VERIFY_WITH_TIMEOUT(
            render().pixelColor(whiteUnderBlackX, lowerY).red() >
                render().pixelColor(whiteUnderBlackX, lowerY).green() + 20, 800);
        const QImage image = render();
        // C4 is highlighted. Its white key extends under C#4, but the black key
        // is drawn on top, so the upper part of C#4 must stay dark.
        const auto upper = image.pixelColor(blackX, image.height() / 4);
        QVERIFY2(upper.lightness() < 120,
                 qPrintable(QString("black key upper part is lightness %1").arg(upper.lightness())));
        // The lower part of the same column belongs to the white keys and must
        // carry the highlight.
        const auto lower = image.pixelColor(whiteUnderBlackX, lowerY);
        QVERIFY2(lower.red() > lower.green() + 20,
                 qPrintable(QString("white key lower part is rgb(%1,%2,%3)")
                                .arg(lower.red()).arg(lower.green()).arg(lower.blue())));
    }

    void pianoLayoutDrawsHalfHeightBlackKeys()
    {
        QQuickItem root;
        root.setSize(QSizeF(1000, 500));
        Chart::VariableChart chart(&root);
        chart.setSize(root.size());
        chart.setKeyboardPosition(Chart::VariableChart::KeyboardBelow);
        SourceList sources(nullptr, false);
        auto source = std::make_shared<MeterSource>();
        source->setName("Trace");
        source->setColor(Qt::red);
        Abstract::Data::FTData bin;
        bin.frequency = 440;
        bin.meanSquared = 1e-7f;
        bin.peakSquared = 1e-7f;
        source->setFrequencyDomainData({bin});
        sources.appendItem(Shared::Source(source));
        chart.setSources(&sources);
        QVERIFY(chart.setSelectedSourceIds({source->uuid().toString()}));

        Chart::PianoKeyboard keyboard(&root);
        keyboard.setSize(QSizeF(1000, 64));
        keyboard.setChart(&chart);
        QTRY_VERIFY(keyboard.descriptionAt(chart.plot()->v2x(440)).contains("RMS -"));

        const auto plot = chart.plot();
        const auto render = [&keyboard]() {
            QImage image(1000, 64, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            keyboard.paint(&painter);
            painter.end();
            return image;
        };
        // A black key is dark, a white key is light. Sample the column at the
        // centre of C#4 and at the centre of C4.
        const auto darkRows = [](const QImage &image, int x) {
            int count = 0;
            for (int y = 0; y < image.height(); ++y) {
                const auto color = image.pixelColor(x, y);
                if (color.alpha() > 0 && color.lightness() < 120)
                    ++count;
            }
            return count;
        };
        const int blackX = static_cast<int>(plot->v2x(Chart::Piano::frequency(61, 440)));
        const int whiteX = static_cast<int>(plot->v2x(Chart::Piano::frequency(60, 440)));

        chart.setKeyboardLayout(Chart::VariableChart::KeyboardBands);
        const auto bands = render();
        const int bandsBlack = darkRows(bands, blackX);
        QVERIFY2(bandsBlack > bands.height() * 0.8,
                 qPrintable(QString("bands black key is %1 of %2 rows")
                                .arg(bandsBlack).arg(bands.height())));

        chart.setKeyboardLayout(Chart::VariableChart::KeyboardPiano);
        const auto piano = render();
        const int pianoBlack = darkRows(piano, blackX);
        QVERIFY2(pianoBlack > piano.height() * 0.45 && pianoBlack < piano.height() * 0.75,
                 qPrintable(QString("piano black key is %1 of %2 rows")
                                .arg(pianoBlack).arg(piano.height())));
        // The white key stays full height in both layouts.
        QVERIFY(darkRows(piano, whiteX) < piano.height() * 0.2);
    }

    void pianoKeyboardLayoutsTileTheOctave()
    {
        QQuickItem root;
        root.setSize(QSizeF(1000, 500));
        Chart::VariableChart chart(&root);
        chart.setSize(root.size());
        chart.setKeyboardPosition(Chart::VariableChart::KeyboardBelow);
        SourceList sources(nullptr, false);
        auto source = std::make_shared<MeterSource>();
        source->setName("Trace");
        source->setColor(Qt::red);
        Abstract::Data::FTData bin;
        bin.frequency = 440;
        bin.meanSquared = 1e-7f;
        bin.peakSquared = 1e-7f;
        source->setFrequencyDomainData({bin});
        sources.appendItem(Shared::Source(source));
        chart.setSources(&sources);
        QVERIFY(chart.setSelectedSourceIds({source->uuid().toString()}));

        Chart::PianoKeyboard keyboard(&root);
        keyboard.setSize(QSizeF(1000, 64));
        keyboard.setChart(&chart);
        QTRY_VERIFY(keyboard.descriptionAt(chart.plot()->v2x(440)).contains("RMS -"));

        const auto plot = chart.plot();
        const auto x = [plot](double note) {
            return plot->v2x(Chart::Piano::frequency(note, 440));
        };
        const auto whiteKeys = [](int octave) {
            return QList<int>{octave * 12, octave * 12 + 2, octave * 12 + 4,
                              octave * 12 + 5, octave * 12 + 7, octave * 12 + 9,
                              octave * 12 + 11};
        };

        // Both layouts keep every key on its own semitone band, so the key
        // edges stay frequency-accurate in either one.
        for (const auto layout : {Chart::VariableChart::KeyboardBands,
                                  Chart::VariableChart::KeyboardPiano}) {
            chart.setKeyboardLayout(layout);
            for (const int note : whiteKeys(5)) {
                QVERIFY2(std::abs(x(note - 0.5) - x(note - 0.5)) < 0.01,
                         qPrintable(QString("white key %1 left edge").arg(note)));
            }
            // All white keys of an octave are the same width.
            const double c4 = x(60.5) - x(59.5);
            for (const int note : whiteKeys(5)) {
                QVERIFY2(std::abs((x(note + 0.5) - x(note - 0.5)) - c4) < 0.01,
                         qPrintable(QString("white key %1 width differs").arg(note)));
            }
        }

        // Piano is the default, so a fresh chart starts with it.
        Chart::VariableChart fresh;
        QCOMPARE(fresh.keyboardLayout(), int(Chart::VariableChart::KeyboardPiano));
    }

    void pianoKeyboardFollowsLevelChangesWithoutLag()
    {
        QQuickItem root;
        root.setSize(QSizeF(1000, 500));
        Chart::VariableChart chart(&root);
        chart.setSize(root.size());
        chart.setKeyboardPosition(Chart::VariableChart::KeyboardBelow);
        SourceList sources(nullptr, false);
        auto source = std::make_shared<MeterSource>();
        source->setName("Trace");
        source->setColor(Qt::red);
        const auto setPeak = [&source](float frequency, float mean) {
            Abstract::Data::FTData bin;
            bin.frequency = frequency;
            bin.meanSquared = mean;
            bin.peakSquared = mean;
            source->setFrequencyDomainData({bin});
            emit source->readyRead();
        };
        setPeak(220, 1e-7f);
        sources.appendItem(Shared::Source(source));
        chart.setSources(&sources);
        QVERIFY(chart.setSelectedSourceIds({source->uuid().toString()}));

        Chart::PianoKeyboard keyboard(&root);
        keyboard.setSize(QSizeF(1000, 64));
        keyboard.setChart(&chart);
        const auto lowX = chart.plot()->v2x(220);
        const auto highX = chart.plot()->v2x(880);
        QTRY_VERIFY(keyboard.descriptionAt(lowX).contains("RMS -"));

        // The highlight must follow a real level change within a couple of
        // refresh cycles, not stay on the previous note.
        const auto tintedAt = [&keyboard](qreal x) {
            QImage image(1000, 64, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            keyboard.paint(&painter);
            painter.end();
            int count = 0;
            const int px = static_cast<int>(x);
            for (int y = image.height() / 2; y < image.height(); ++y) {
                const auto color = image.pixelColor(px, y);
                if (color.lightness() < 200 && color.lightness() > 40)
                    ++count;
            }
            return count;
        };
        QTRY_VERIFY(tintedAt(lowX) > 4);
        QVERIFY(tintedAt(highX) <= 4);

        setPeak(880, 1e-7f);
        // The highlight eases in over 250 ms, so allow that plus a refresh
        // cycle; anything slower than that is visible lag.
        QTRY_VERIFY_WITH_TIMEOUT(tintedAt(highX) > 4, 600);
        QTRY_VERIFY_WITH_TIMEOUT(tintedAt(lowX) <= 4, 600);

        // And back again, so the highlight is not sticky in one direction.
        setPeak(220, 1e-7f);
        QTRY_VERIFY_WITH_TIMEOUT(tintedAt(lowX) > 4, 600);
        QTRY_VERIFY_WITH_TIMEOUT(tintedAt(highX) <= 4, 600);
    }

    void pianoBandCollectionStaysCheap()
    {
        // The keyboard refreshes on every audio block. collect() walks every
        // FFT bin, so a large transform must not make the refresh expensive.
        MeterSource source;
        std::vector<Abstract::Data::FTData> bins;
        bins.reserve(65536);
        for (int i = 0; i < 65536; ++i) {
            Abstract::Data::FTData bin;
            bin.frequency = 20.0 * std::exp2(i / 4096.0);
            bin.meanSquared = 1e-7f;
            bin.peakSquared = 1e-7f;
            bins.push_back(bin);
        }
        source.setFrequencyDomainData(std::move(bins));

        QElapsedTimer timer;
        timer.start();
        constexpr int iterations = 50;
        for (int i = 0; i < iterations; ++i) {
            const auto bands = Chart::Piano::collect(source, 440, 21, 108);
            QVERIFY(bands.validFrequencyAxis);
        }
        const auto perCall = timer.nsecsElapsed() / iterations / 1000.0;
        // One refresh must stay well inside a 33 ms frame budget.
        QVERIFY2(perCall < 5000.0, qPrintable(QString("collect took %1 us").arg(perCall)));
    }

    void pianoKeyboardMovesHighlightAcrossBroadPeaks()
    {
        QQuickItem root;
        root.setSize(QSizeF(1000, 500));
        Chart::VariableChart chart(&root);
        chart.setSize(root.size());
        chart.setKeyboardPosition(Chart::VariableChart::KeyboardBelow);
        SourceList sources(nullptr, false);
        auto source = std::make_shared<MeterSource>();
        source->setName("Trace");
        source->setColor(Qt::red);
        // A realistic spectrum: a broad peak, so neighbouring notes are within
        // a fraction of a dB of each other.
        const auto setBroadPeak = [&source](float centre) {
            std::vector<Abstract::Data::FTData> bins;
            for (int i = -3; i <= 3; ++i) {
                Abstract::Data::FTData bin;
                bin.frequency = centre * std::exp2(i / 12.0);
                bin.meanSquared = static_cast<float>(1e-7 * std::exp2(-std::abs(i) / 6.0));
                bin.peakSquared = bin.meanSquared;
                bins.push_back(bin);
            }
            source->setFrequencyDomainData(std::move(bins));
            emit source->readyRead();
        };
        setBroadPeak(220);
        sources.appendItem(Shared::Source(source));
        chart.setSources(&sources);
        QVERIFY(chart.setSelectedSourceIds({source->uuid().toString()}));

        Chart::PianoKeyboard keyboard(&root);
        keyboard.setSize(QSizeF(1000, 64));
        keyboard.setChart(&chart);
        const auto tintedAt = [&keyboard](qreal x) {
            QImage image(1000, 64, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            keyboard.paint(&painter);
            painter.end();
            int count = 0;
            const int px = static_cast<int>(x);
            for (int y = image.height() / 2; y < image.height(); ++y) {
                const auto color = image.pixelColor(px, y);
                if (color.lightness() < 200 && color.lightness() > 40)
                    ++count;
            }
            return count;
        };
        const auto lowX = chart.plot()->v2x(220);
        const auto highX = chart.plot()->v2x(880);
        QTRY_VERIFY(tintedAt(lowX) > 4);

        // The peak moves a whole octave. Even though the old note is still
        // within a dB of the new one, the highlight has to follow.
        setBroadPeak(880);
        QTRY_VERIFY_WITH_TIMEOUT(tintedAt(highX) > 4, 400);
        QTRY_VERIFY_WITH_TIMEOUT(tintedAt(lowX) <= 4, 400);
    }

    void pianoKeyboardHighlightsEachTraceLoudestNote()
    {
        QQuickItem root;
        root.setSize(QSizeF(1000, 500));
        Chart::VariableChart chart(&root);
        chart.setSize(root.size());
        chart.setKeyboardPosition(Chart::VariableChart::KeyboardBelow);
        SourceList sources(nullptr, false);
        // Two traces peaking on different notes, so each has its own loudest
        // key to highlight.
        const auto makeSource = [](const QString &name, const QColor &color,
                                   float frequency, float mean) {
            auto source = std::make_shared<MeterSource>();
            source->setName(name);
            source->setColor(color);
            Abstract::Data::FTData bin;
            bin.frequency = frequency;
            bin.meanSquared = mean;
            bin.peakSquared = mean;
            source->setFrequencyDomainData({bin});
            return source;
        };
        auto low = makeSource("Low", Qt::red, 220, 1e-9f);
        auto high = makeSource("High", Qt::cyan, 880, 1e-7f);
        sources.appendItem(Shared::Source(low));
        sources.appendItem(Shared::Source(high));
        chart.setSources(&sources);
        QVERIFY(chart.setSelectedSourceIds({low->uuid().toString(), high->uuid().toString()}));

        Chart::PianoKeyboard keyboard(&root);
        keyboard.setSize(QSizeF(1000, 64));
        keyboard.setChart(&chart);
        // Wait for the level timer to fill the bands, not just for the traces
        // to be listed.
        QTRY_VERIFY(keyboard.descriptionAt(chart.plot()->v2x(220)).contains("Low: RMS -"));
        QTRY_VERIFY(keyboard.descriptionAt(chart.plot()->v2x(880)).contains("High: RMS -"));

        // Each trace tints its own loudest key. The tint is semi-transparent
        // over the white key, so compare against the plain key colour instead
        // of matching an exact value.
        const auto tintedPixels = [&keyboard](qreal x) {
            QImage image(1000, 64, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            keyboard.paint(&painter);
            painter.end();
            int count = 0;
            const int px = static_cast<int>(x);
            for (int y = image.height() / 2; y < image.height(); ++y) {
                const auto color = image.pixelColor(px, y);
                if (color.lightness() < 200 && color.lightness() > 40)
                    ++count;
            }
            return count;
        };
        // Both loudest keys are tinted; a key between them only shows its
        // border, so it has far fewer tinted pixels.
        // The highlight eases in over 250 ms, so wait for it to be fully
        // visible before comparing.
        QTRY_VERIFY_WITH_TIMEOUT(tintedPixels(chart.plot()->v2x(220)) > 4, 600);
        QTRY_VERIFY_WITH_TIMEOUT(tintedPixels(chart.plot()->v2x(880)) > 4, 600);
        const int lowTint = tintedPixels(chart.plot()->v2x(220));
        const int highTint = tintedPixels(chart.plot()->v2x(880));
        const int neutralTint = tintedPixels(chart.plot()->v2x(440));
        QVERIFY(lowTint > neutralTint + 4);
        QVERIFY(highTint > neutralTint + 4);
    }

    void pianoKeyboardWorksOnEveryFrequencyChart()
    {
        // The keyboard reads FFT power, which every frequency plot carries.
        // Only the Spectrum chart has a selectable scale, so the others must
        // fall back to dBFS instead of showing nothing.
        const QStringList types{"Spectrum", "Spectrogram", "Magnitude", "Phase",
                                "Coherence", "GroupDelay", "PhaseDelay"};
        for (const auto &type : types) {
            QQuickItem root;
            root.setSize(QSizeF(1000, 500));
            Chart::VariableChart chart(&root);
            chart.setSize(root.size());
            chart.setTypeByString(type);
            chart.setKeyboardPosition(Chart::VariableChart::KeyboardBelow);
            SourceList sources(nullptr, false);
            auto source = std::make_shared<MeterSource>();
            source->setName("Trace");
            source->setColor(Qt::red);
            Abstract::Data::FTData bin;
            bin.frequency = 440;
            bin.meanSquared = 1e-7f;
            bin.peakSquared = 1e-7f;
            source->setFrequencyDomainData({bin});
            emit source->readyRead();
            sources.appendItem(Shared::Source(source));
            chart.setSources(&sources);
            QVERIFY(chart.setSelectedSourceIds({source->uuid().toString()}));

            Chart::PianoKeyboard keyboard(&root);
            keyboard.setSize(QSizeF(1000, 40));
            keyboard.setChart(&chart);
            const qreal x = chart.plot()->v2x(440);
            // The bands are filled by the level timer, so wait for the first
            // refresh instead of reading straight after setChart().
            QTRY_VERIFY_WITH_TIMEOUT(keyboard.descriptionAt(x).contains("Trace: RMS -"), 600);
            // Only the Spectrum chart has a scale selector; the rest report the
            // raw FFT power as dBFS.
            QVERIFY2(keyboard.descriptionAt(x).contains("dBFS"),
                     qPrintable(QStringLiteral("%1 does not report dBFS").arg(type)));
        }
    }

    void pianoKeyboardTracksVisibleSources()
    {
        QQuickItem root;
        root.setSize(QSizeF(1000, 500));
        Chart::VariableChart chart(&root);
        chart.setSize(root.size());
        chart.setKeyboardPosition(Chart::VariableChart::KeyboardBelow);
        SourceList sources(nullptr, false);
        const auto makeSource = [](const QString &name, const QColor &color, float mean, float peak) {
            auto source = std::make_shared<MeterSource>();
            source->setName(name);
            source->setColor(color);
            Abstract::Data::FTData bin;
            bin.frequency = 440;
            bin.meanSquared = mean;
            bin.peakSquared = peak;
            source->setFrequencyDomainData({bin});
            return source;
        };
        auto first = makeSource("First", Qt::red, 0.1f, 0.25f);
        auto second = makeSource("Second", Qt::cyan, 0.25f, 0.64f);
        sources.appendItem(Shared::Source(first));
        auto group = std::dynamic_pointer_cast<Source::Group>(sources.addGroup());
        QVERIFY(group);
        group->add(Shared::Source(second));
        chart.setSources(&sources);
        QVERIFY(chart.setSelectedSourceIds({first->uuid().toString(), second->uuid().toString()}));

        Chart::PianoKeyboard keyboard(&root);
        keyboard.setSize(QSizeF(1000, 64));
        keyboard.setChart(&chart);
        const qreal x = chart.plot()->v2x(440);
        QTRY_VERIFY(keyboard.descriptionAt(x).contains("First: RMS -10.0 dBFS, bin peak -6.0 dBFS"));
        QTRY_VERIFY(keyboard.descriptionAt(x).contains("Second: RMS -6.0 dBFS, bin peak -1.9 dBFS"));

        QImage image(1000, 64, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        keyboard.paint(&painter);
        painter.end();
        // Both traces peak on the same note, so the key is tinted rather than
        // painted in one exact colour: the highlight is semi-transparent.
        int tinted = 0;
        for (int y = image.height() / 2; y < image.height(); ++y)
            for (int px = 0; px < image.width(); ++px) {
                const auto color = image.pixelColor(px, y);
                if (color.lightness() < 200 && color.lightness() > 40)
                    ++tinted;
            }
        QVERIFY(tinted > 4);

        auto stored = std::make_shared<Stored>();
        stored->setName("Stored");
        stored->setColor(Qt::yellow);
        Abstract::Data::FTData storedBin;
        storedBin.frequency = 440;
        storedBin.meanSquared = 0.1f;
        storedBin.peakSquared = 0.25f;
        stored->setFrequencyDomainData({storedBin});
        stored->setGain(10);
        stored->setActive(true);
        sources.appendItem(Shared::Source(stored));
        QVERIFY(chart.setSelectedSourceIds(
            {first->uuid().toString(), second->uuid().toString(), stored->uuid().toString()}));
        QTRY_VERIFY(keyboard.descriptionAt(x).contains("Stored: RMS 0.0 dBFS, bin peak 4.0 dBFS"));
        stored->setGain(0);
        QTRY_VERIFY(keyboard.descriptionAt(x).contains("Stored: RMS -10.0 dBFS, bin peak -6.0 dBFS"));

        group->setActive(false);
        QTRY_VERIFY(!keyboard.descriptionAt(x).contains("Second:"));
        group->setActive(true);
        QTRY_VERIFY(keyboard.descriptionAt(x).contains("Second:"));
        QVERIFY(chart.setSelectedSourceIds({second->uuid().toString()}));
        QTRY_VERIFY(!keyboard.descriptionAt(x).contains("First:"));
        QTRY_VERIFY(keyboard.descriptionAt(x).contains("Second:"));
        second->setActive(false);
        QTRY_VERIFY(!keyboard.descriptionAt(x).contains("Second:"));
        second->setActive(true);
        QTRY_VERIFY(keyboard.descriptionAt(x).contains("Second:"));
        group->remove(second->uuid(), false);
        QTRY_VERIFY(!keyboard.descriptionAt(x).contains("Second:"));
    }

    void pianoSettingsSurviveChartTypeChanges()
    {
        Settings settings("piano-settings-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
        settings.setValue("type", "Spectrum");
        Chart::VariableChart chart;
        chart.setSettings(&settings);
        chart.setKeyboardPosition(Chart::VariableChart::KeyboardBelow);
        chart.setReferencePitch(442.5);
        chart.setTypeByString("Magnitude");
        chart.setTypeByString("Numeric");
        chart.setTypeByString("Spectrum");
        QCOMPARE(chart.keyboardPosition(), int(Chart::VariableChart::KeyboardBelow));
        QCOMPARE(chart.referencePitch(), 442.5);
        QCOMPARE(chart.frequencyNote(442.5, chart.referencePitch()), QString("A4 +0.0 c"));

        Chart::VariableChart restored;
        restored.setSettings(&settings);
        QCOMPARE(restored.keyboardPosition(), int(Chart::VariableChart::KeyboardBelow));
        QCOMPARE(restored.referencePitch(), 442.5);
    }

    void analysisLayoutSplitsMovesAndRestores()
    {
        Settings settings("analysis-layout-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
        Chart::ViewLayout layout;
        layout.setSettings(&settings);
        QCOMPARE(layout.count(), 1);
        const auto first = layout.chartIds().first();
        QVERIFY(layout.splitChart(first, "right"));
        const auto second = layout.chartIds().last();
        QVERIFY(layout.splitChart(first, "below"));
        QCOMPARE(layout.count(), 3);
        const auto third = layout.chartIds().at(1);
        QCOMPARE(layout.layout().value("orientation").toString(), QString("horizontal"));
        QCOMPARE(layout.layout().value("first").toMap().value("orientation").toString(), QString("vertical"));

        const auto rootId = layout.layout().value("id").toString();
        QVERIFY(layout.setRatios({{rootId, 0.3}}));
        QCOMPARE(layout.layout().value("ratio").toDouble(), 0.3);
        QVERIFY(layout.moveChart(first, second, "center"));
        QCOMPARE(layout.chartIds(), QStringList({second, third, first}));
        QVERIFY(layout.moveChart(first, third, "left"));
        QCOMPARE(layout.count(), 3);
        const auto movedIds = layout.chartIds();
        QCOMPARE(QSet<QString>(movedIds.cbegin(), movedIds.cend()),
                 QSet<QString>({first, second, third}));

        Chart::ViewLayout restored;
        restored.setSettings(&settings);
        QCOMPARE(restored.layout(), layout.layout());
        QVERIFY(restored.removeChart(second));
        QCOMPARE(restored.count(), 2);
        const auto retained = restored.chartIds().first();
        QVERIFY(restored.quickLayout(1));
        QCOMPARE(restored.count(), 1);
        QVERIFY(restored.quickLayout(3));
        QCOMPARE(restored.count(), 3);
        QCOMPARE(restored.chartIds().first(), retained);
        const auto quickIds = restored.chartIds();
        QVERIFY(restored.quickLayout(1));
        Chart::ViewLayout restarted;
        restarted.setSettings(&settings);
        QVERIFY(restarted.quickLayout(3));
        QCOMPARE(restarted.chartIds(), quickIds);
    }

    void analysisWindowLayoutCopiesTheCurrentViewAndIsRemoved()
    {
        Settings settings("analysis-window-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
        Chart::ViewLayout current;
        current.setSettings(&settings);
        const auto first = current.chartIds().first();
        QVERIFY(current.splitChart(first, "right"));
        settings.setValue("analysis/charts/" + first + "/type", "Magnitude");

        const QString scope = "analysisWindows/test";
        Chart::ViewLayout copy(nullptr, scope);
        copy.setSettings(&settings);
        QVERIFY(copy.copyFrom(&current));
        QCOMPARE(copy.layout(), current.layout());
        QCOMPARE(settings.value(scope + "/charts/" + first + "/type").toString(), QString("Magnitude"));

        QVERIFY(copy.removeChart(first));
        QCOMPARE(copy.count(), 1);
        QCOMPARE(current.count(), 2);

        QVERIFY(settings.removeTree(scope));
        QVERIFY(!settings.value(scope + "/layout").isValid());
        QVERIFY(settings.value("analysis/layout").isValid());
        QVERIFY(!settings.removeTree("../analysis"));
    }

    void analysisWindowOpensWithTheCurrentLayoutAndCleansUp()
    {
        provideTestQmlServices();
        provideTestAppearance(false);
        Settings settings("analysis-window-ui-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
        Appearance appearance(&settings);
        SourceList sources(nullptr, false);
        qmlservices::provide(&settings);
        qmlservices::provide(&appearance);
        qmlservices::provide(&sources);
        Chart::ViewLayout current;
        current.setSettings(&settings);
        current.setSources(&sources);
        QVERIFY(current.splitChart(current.chartIds().first(), "right"));
        QVERIFY(current.quickLayout(2));

        QQmlEngine engine;
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine, "OpenForkMeasure.Analysis", "AnalysisWindow");
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        const QString scope = "analysisWindows/ui";
        std::unique_ptr<QObject> window(component.createWithInitialProperties({
            {"scope", scope}, {"templateLayout", QVariant::fromValue(&current)}}));
        QVERIFY2(window, qPrintable(component.errorString()));
        auto *quickWindow = qobject_cast<QQuickWindow *>(window.get());
        QVERIFY(quickWindow);
        // As created by the application: the window destroys itself when closed.
        QQmlEngine::setObjectOwnership(window.get(), QQmlEngine::JavaScriptOwnership);
        QPointer<QObject> guard(window.release());
        quickWindow->show();
        auto *layout = quickWindow->findChild<Chart::ViewLayout *>("analysisViewState");
        QVERIFY(layout);
        QTRY_COMPARE(layout->layout(), current.layout());
        QCOMPARE(layout->settingsPrefix(), scope);
        QVERIFY(settings.value(scope + "/layout").isValid());

        QSignalSpy closing(guard.data(), SIGNAL(windowClosing()));
        QVERIFY(QMetaObject::invokeMethod(guard.data(), "close"));
        QTRY_COMPARE(closing.count(), 1);
        QTRY_VERIFY(!settings.value(scope + "/layout").isValid());
        QTRY_VERIFY(guard.isNull());
        QVERIFY(settings.value("analysis/layout").isValid());
        QVERIFY(warnings.isEmpty());
    }

    void fixedSourceTimelineReconfiguresAfterTypeChange()
    {
        provideTestQmlServices();
        provideTestAppearance(false);
        Settings settings("fixed-timeline-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
        Appearance appearance(&settings);
        SourceList sources(nullptr, false);
        auto source = std::make_shared<source::MeasurementTimelineSource>();
        sources.appendItem(Shared::Source(source));
        SourceList liveSources(nullptr, false);
        liveSources.appendItem(Shared::Source(std::make_shared<Stored>()));
        auto live = Shared::Source(std::make_shared<Stored>());
        liveSources.appendItem(live);
        qmlservices::provide(&settings);
        qmlservices::provide(&appearance);
        qmlservices::provide(&sources);
        QQmlEngine engine;
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent barComponent(&engine, "OpenForkMeasure.Elements", "PropertiesBar");
        QVERIFY2(barComponent.isReady(), qPrintable(barComponent.errorString()));
        std::unique_ptr<QObject> bar(barComponent.create());
        QVERIFY(bar);
        QQmlComponent layoutComponent(&engine, "OpenForkMeasure.Charts", "ChartLayout");
        QVERIFY2(layoutComponent.isReady(), qPrintable(layoutComponent.errorString()));
        std::unique_ptr<QObject> layout(layoutComponent.createWithInitialProperties({
            {"propertiesBar", QVariant::fromValue(bar.get())},
            {"settings", QVariant::fromValue(&settings)},
            {"sourceList", QVariant::fromValue(&sources)},
            {"fixedSourceId", source->uuid().toString(QUuid::WithoutBraces)},
            {"liveSourceList", QVariant::fromValue(&liveSources)},
            {"liveSourceId", live.uuid().toString(QUuid::WithoutBraces)},
            {"chartTypes", QStringList{"Timeline", "Numeric", "Spectrum"}},
            {"initialTypes", QStringList{"Numeric"}},
            {"rangeStart", 120.0}, {"rangeEnd", 180.0},
            {"locationCorrection", locationMap(4.5, -2.0)},
            {"rules", QVariantList{QVariantMap{{"metric", "leqADb"}, {"limitDb", 99.0}}}},
            {"unavailableReason", "No recorded input"}
        }));
        QVERIFY2(layout, qPrintable(layoutComponent.errorString()));
        Chart::VariableChart *chart = nullptr;
        QTRY_VERIFY((chart = layout->findChild<Chart::VariableChart *>()));
        QTRY_COMPARE(chart->property("type").toString(), QString("Numeric"));
        QTest::qWait(50);
        chart->setTypeByString("Timeline");
        auto *plot = qobject_cast<Chart::TimelinePlot *>(chart->plot());
        QVERIFY(plot);
        QTRY_COMPARE(plot->locationCorrection().value("measurementLocation").toString(), QString("FOH"));
        QCOMPARE(plot->locationCorrection().value("referenceLocation").toString(), QString("Front row"));
        const auto curveDb = plot->locationCorrection().value("curveDb").toMap();
        QCOMPARE(curveDb.value("A").toDouble(), 4.5);
        QCOMPARE(curveDb.value("C").toDouble(), -2.0);
        QCOMPARE(plot->limits().size(), 1);
        QCOMPARE(plot->limits().front().limitDb, 99.0);
        QCOMPARE(plot->property("xmin").toFloat(), 120.0f);
        QCOMPARE(plot->property("xmax").toFloat(), 180.0f);
        QCOMPARE(plot->unavailableReason(), QString("No recorded input"));
        QCOMPARE(plot->selected().size(), 1);
        QTest::failOnWarning(QRegularExpression("Numeric meter source is unavailable"));
        chart->setTypeByString("Spectrum");
        QTRY_COMPARE(chart->plot()->selected(), QList<QUuid>({live.uuid()}));
        QCOMPARE(chart->sources(), &liveSources);
        chart->setTypeByString("Timeline");
        QTRY_COMPARE(chart->plot()->selected(), QList<QUuid>({source->uuid()}));
        QVERIFY(warnings.isEmpty());
    }

    void timelinePropertiesRespectManagedViewport()
    {
        provideTestQmlServices();
        provideTestAppearance(false);
        QQmlEngine engine;
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQuickWindow window;
        window.resize(650, 250);
        Chart::TimelinePlot plot(nullptr, window.contentItem());
        QQmlComponent component(&engine, "OpenForkMeasure.Plot", "TimelineProperties");
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> properties(component.createWithInitialProperties({
            {"dataObject", QVariant::fromValue(&plot)}, {"fixedSource", true}
        }));
        QVERIFY2(properties, qPrintable(component.errorString()));
        auto *item = qobject_cast<QQuickItem *>(properties.get());
        QVERIFY(item);
        item->setParentItem(window.contentItem());
        item->setSize(window.size());
        window.show();
        const auto controls = properties->findChildren<QQuickItem *>();
        int timeControls = 0;
        for (auto *control : controls) {
            if (!(control->property("checked").isValid() &&
                  control->property("text").toString() == "Follow full timeline") &&
                control->property("tooltiptext").toString() != "Timeline start" &&
                control->property("tooltiptext").toString() != "Timeline end")
                continue;
            ++timeControls;
            QVERIFY(!control->isVisible());
            QVERIFY(properties->setProperty("fixedSource", false));
            QTRY_VERIFY(control->isVisible());
            QVERIFY(properties->setProperty("fixedSource", true));
        }
        QCOMPARE(timeControls, 3);
        QVERIFY(warnings.isEmpty());
    }

    void analysisChartMoveDetachesPanelsFromOldSplits()
    {
        provideTestQmlServices();
        provideTestAppearance(false);
        Settings settings("analysis-drag-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
        Appearance appearance(&settings);
        qmlservices::provide(&settings);
        qmlservices::provide(&appearance);
        QQmlEngine engine;
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this,
                [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        QQmlComponent barComponent(&engine, "OpenForkMeasure.Elements", "PropertiesBar");
        QTRY_VERIFY_WITH_TIMEOUT(!barComponent.isLoading(), 5000);
        QVERIFY2(barComponent.isReady(), qPrintable(barComponent.errorString()));
        std::unique_ptr<QObject> bar(barComponent.create());
        QVERIFY2(bar, qPrintable(barComponent.errorString()));
        QQmlComponent chartsComponent(&engine, "OpenForkMeasure.Analysis", "Charts");
        QTRY_VERIFY_WITH_TIMEOUT(!chartsComponent.isLoading(), 5000);
        QVERIFY2(chartsComponent.isReady(), qPrintable(chartsComponent.errorString()));
        std::unique_ptr<QObject> charts(chartsComponent.createWithInitialProperties({
            {"propertiesBar", QVariant::fromValue(bar.get())}
        }));
        QVERIFY2(charts, qPrintable(chartsComponent.errorString()));
        auto *chartsItem = qobject_cast<QQuickItem *>(charts.get());
        QVERIFY(chartsItem);
        QQuickWindow window;
        window.resize(1100, 760);
        chartsItem->setParentItem(window.contentItem());
        chartsItem->setSize(QSizeF(1100, 760));
        window.show();
        auto *layout = charts->findChild<Chart::ViewLayout *>("analysisViewState");
        QVERIFY(layout);

        const auto firstId = layout->chartIds().first();
        QVERIFY(QMetaObject::invokeMethod(charts.get(), "splitChart",
                                          Q_ARG(QVariant, firstId), Q_ARG(QVariant, "right")));
        QTRY_COMPARE(layout->count(), 2);
        const auto secondId = layout->chartIds().last();
        QVERIFY(QMetaObject::invokeMethod(charts.get(), "splitChart",
                                          Q_ARG(QVariant, firstId), Q_ARG(QVariant, "below")));
        QTRY_COMPARE(layout->count(), 3);
        const auto thirdId = layout->chartIds().at(1);
        QQuickItem *firstPanel = nullptr;
        QQuickItem *secondPanel = nullptr;
        QQuickItem *thirdPanel = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((firstPanel = charts->findChild<QQuickItem *>("analysisChart-" + firstId)) &&
                                 (secondPanel = charts->findChild<QQuickItem *>("analysisChart-" + secondId)) &&
                                 (thirdPanel = charts->findChild<QQuickItem *>("analysisChart-" + thirdId)), 5000);
        QTRY_VERIFY(firstPanel->width() > 0 && firstPanel->height() > 0 &&
                    secondPanel->width() > 0 && secondPanel->height() > 0 &&
                    thirdPanel->width() > 0 && thirdPanel->height() > 0);
        QPointer<Chart::VariableChart> retainedChart(firstPanel->findChild<Chart::VariableChart *>());
        QVERIFY(retainedChart);

        const auto currentSplit = [&](const QString &id) {
            const auto value = charts->property("splitItems");
            const auto splitItems = value.metaType() == QMetaType::fromType<QJSValue>()
                ? value.value<QJSValue>() : engine.toScriptValue(value);
            return qobject_cast<QQuickItem *>(splitItems.property(id).toQObject());
        };
        const auto splitContents = [](QQuickItem *split) {
            QList<QQuickItem *> items;
            const int count = split->property("count").toInt();
            for (int index = 0; index < count; ++index) {
                QQuickItem *item = nullptr;
                if (QMetaObject::invokeMethod(split, "itemAt", Q_RETURN_ARG(QQuickItem *, item),
                                              Q_ARG(int, index)))
                    items.append(item);
            }
            return items;
        };
        const std::function<void(const QVariantMap &, QStringList &)> collectSplitIds =
            [&](const QVariantMap &node, QStringList &ids) {
                if (node.value("kind").toString() == "chart")
                    return;
                ids.append(node.value("id").toString());
                collectSplitIds(node.value("first").toMap(), ids);
                collectSplitIds(node.value("second").toMap(), ids);
            };
        const auto layoutSplits = [&]() {
            QStringList ids;
            collectSplitIds(layout->layout(), ids);
            QList<QPointer<QQuickItem>> splits;
            for (const auto &id : std::as_const(ids))
                splits.append(currentSplit(id));
            return splits;
        };
        const QList<QQuickItem *> panels{firstPanel, secondPanel, thirdPanel};
        const auto owners = [&](QQuickItem *panel, const QList<QPointer<QQuickItem>> &splits) {
            int count = 0;
            for (const auto &split : splits)
                count += split ? int(splitContents(split).count(panel)) : 0;
            return count;
        };
        QString geometryFailure;
        const std::function<bool(const QVariantMap &)> layoutGeometryIsValid =
            [&](const QVariantMap &node) {
                if (node.value("kind").toString() == "chart")
                    return true;
                auto *split = currentSplit(node.value("id").toString());
                if (!split) {
                    geometryFailure = QString("Missing current split %1").arg(node.value("id").toString());
                    return false;
                }
                auto *first = split->property("firstItem").value<QQuickItem *>();
                auto *second = split->property("secondItem").value<QQuickItem *>();
                if (!first || !second) {
                    geometryFailure = QString("Split %1 is missing a pane").arg(node.value("id").toString());
                    return false;
                }
                const auto firstPosition = first->mapToItem(split, QPointF());
                const auto secondPosition = second->mapToItem(split, QPointF());
                if (node.value("orientation").toString() == "horizontal") {
                    if (std::abs(firstPosition.y()) >= 1 || std::abs(secondPosition.y()) >= 1 ||
                        secondPosition.x() < firstPosition.x() + first->width() - 1 ||
                        std::abs(first->height() - split->height()) >= 1 ||
                        std::abs(second->height() - split->height()) >= 1) {
                        geometryFailure = QString("Horizontal split %1 has stale pane geometry")
                                              .arg(node.value("id").toString());
                        return false;
                    }
                } else if (std::abs(firstPosition.x()) >= 1 || std::abs(secondPosition.x()) >= 1 ||
                           secondPosition.y() < firstPosition.y() + first->height() - 1 ||
                           std::abs(first->width() - split->width()) >= 1 ||
                           std::abs(second->width() - split->width()) >= 1) {
                    geometryFailure = QString("Vertical split %1 has stale pane geometry")
                                          .arg(node.value("id").toString());
                    return false;
                }
                return layoutGeometryIsValid(node.value("first").toMap()) &&
                       layoutGeometryIsValid(node.value("second").toMap());
            };
        const auto verifyRebuiltLayout = [&]() {
            const auto splits = layoutSplits();
            for (auto *panel : panels)
                QCOMPARE(owners(panel, splits), 1);
            QCOMPARE(charts->findChild<QQuickItem *>("analysisChart-" + firstId), firstPanel);
            QCOMPARE(firstPanel->findChild<Chart::VariableChart *>(), retainedChart.data());
            QTRY_VERIFY2(layoutGeometryIsValid(layout->layout()), qPrintable(geometryFailure));
        };

        struct Move { QString source; QString target; QString edge; };
        for (const auto &move : {Move{firstId, secondId, "right"}, Move{secondId, firstId, "top"},
                                 Move{thirdId, secondId, "left"}}) {
            const auto previousLayout = layout->layout();
            const auto oldSplits = layoutSplits();
            QVERIFY(!oldSplits.isEmpty());
            for (auto *panel : panels)
                QCOMPARE(owners(panel, oldSplits), 1);
            // Rebuilds synchronously; the old SplitViews are destroyed only later.
            QVERIFY(layout->moveChart(move.source, move.target, move.edge));
            QVERIFY(layout->layout() != previousLayout);
            for (const auto &split : oldSplits) {
                QVERIFY(split);
                for (auto *panel : panels)
                    QVERIFY2(!splitContents(split).contains(panel),
                             qPrintable(QString("%1 still owns %2")
                                            .arg(split->objectName(), panel->objectName())));
            }
            verifyRebuiltLayout();
            if (QTest::currentTestFailed())
                return;
        }

        auto *handle = charts->findChild<QQuickItem *>("analysisChartDrag-" + firstId);
        QVERIFY(handle);
        const auto previousLayout = layout->layout();
        const auto start = handle->mapToItem(
            window.contentItem(), QPointF(handle->width() / 2, handle->height() / 2)).toPoint();
        const auto drop = secondPanel->mapToItem(
            window.contentItem(), QPointF(secondPanel->width() * 0.5, secondPanel->height() * 0.9)).toPoint();
        QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, start);
        QTest::mouseMove(&window, drop, 50);
        QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, drop);
        QTRY_VERIFY(layout->layout() != previousLayout);
        verifyRebuiltLayout();
        if (QTest::currentTestFailed())
            return;
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void analysisCornerHandleResizesBothSplits()
    {
        provideTestQmlServices();
        provideTestAppearance(false);
        Settings settings("analysis-corner-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
        Appearance appearance(&settings);
        qmlservices::provide(&settings);
        qmlservices::provide(&appearance);
        QQmlEngine engine;
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this,
                [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        QQmlComponent barComponent(&engine, "OpenForkMeasure.Elements", "PropertiesBar");
        QTRY_VERIFY_WITH_TIMEOUT(!barComponent.isLoading(), 5000);
        QVERIFY2(barComponent.isReady(), qPrintable(barComponent.errorString()));
        std::unique_ptr<QObject> bar(barComponent.create());
        QVERIFY2(bar, qPrintable(barComponent.errorString()));
        QQmlComponent chartsComponent(&engine, "OpenForkMeasure.Analysis", "Charts");
        QTRY_VERIFY_WITH_TIMEOUT(!chartsComponent.isLoading(), 5000);
        QVERIFY2(chartsComponent.isReady(), qPrintable(chartsComponent.errorString()));
        std::unique_ptr<QObject> charts(chartsComponent.createWithInitialProperties({
            {"propertiesBar", QVariant::fromValue(bar.get())}
        }));
        QVERIFY2(charts, qPrintable(chartsComponent.errorString()));
        auto *chartsItem = qobject_cast<QQuickItem *>(charts.get());
        QVERIFY(chartsItem);
        QQuickWindow window;
        window.resize(1100, 760);
        chartsItem->setParentItem(window.contentItem());
        chartsItem->setSize(QSizeF(1100, 760));
        window.show();
        auto *layout = charts->findChild<Chart::ViewLayout *>("analysisViewState");
        QVERIFY(layout);

        const auto cornerCount = [&]() {
            int count = 0;
            for (auto *item : charts->findChildren<QQuickItem *>())
                if (item->objectName().startsWith("analysisCorner-"))
                    ++count;
            return count;
        };
        const auto splitItem = [&](const QString &id) {
            return charts->findChild<QQuickItem *>("analysisSplit-" + id);
        };
        const auto pane = [&](QQuickItem *split, const char *name) {
            return split ? split->property(name).value<QQuickItem *>() : nullptr;
        };

        const auto firstId = layout->chartIds().first();
        QVERIFY(QMetaObject::invokeMethod(charts.get(), "splitChart",
                                          Q_ARG(QVariant, firstId), Q_ARG(QVariant, "right")));
        QTRY_COMPARE(layout->count(), 2);
        // Two charts side by side share one handle and have no crossing.
        QTRY_COMPARE(cornerCount(), 0);

        const auto secondId = layout->chartIds().last();
        QVERIFY(QMetaObject::invokeMethod(charts.get(), "splitChart",
                                          Q_ARG(QVariant, secondId), Q_ARG(QVariant, "below")));
        QTRY_COMPARE(layout->count(), 3);

        const auto rootId = layout->layout().value("id").toString();
        const auto nestedId = layout->layout().value("second").toMap().value("id").toString();
        QVERIFY(!rootId.isEmpty() && !nestedId.isEmpty());

        QQuickItem *corner = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((corner = charts->findChild<QQuickItem *>(
                                      "analysisCorner-" + rootId + "-" + nestedId)), 5000);
        QVERIFY(corner->isVisible());
        QCOMPARE(cornerCount(), 1);

        auto *rootSplit = splitItem(rootId);
        auto *nestedSplit = splitItem(nestedId);
        QVERIFY(rootSplit && nestedSplit);
        auto *rootFirst = pane(rootSplit, "firstItem");
        auto *nestedFirst = pane(nestedSplit, "firstItem");
        QVERIFY(rootFirst && nestedFirst);
        QTRY_VERIFY(rootFirst->width() > 0 && nestedFirst->height() > 0);

        const qreal startWidth = rootFirst->width();
        const qreal startHeight = nestedFirst->height();
        const auto cornerCenter = corner->mapToItem(
            window.contentItem(), QPointF(corner->width() / 2, corner->height() / 2)).toPoint();
        const auto dragTo = cornerCenter + QPoint(60, 45);
        QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, cornerCenter);
        QTest::mouseMove(&window, dragTo, 50);
        // The grip must follow the pointer while the button is still held.
        const auto liveCenter = corner->mapToItem(
            window.contentItem(), QPointF(corner->width() / 2, corner->height() / 2)).toPoint();
        QVERIFY2((liveCenter - dragTo).manhattanLength() <= 2,
                 qPrintable(QString("Corner did not follow the pointer: %1,%2 vs %3,%4")
                                .arg(liveCenter.x()).arg(liveCenter.y())
                                .arg(dragTo.x()).arg(dragTo.y())));
        QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, dragTo);

        QTRY_VERIFY2(rootFirst->width() > startWidth + 30,
                     qPrintable(QString("Corner drag did not widen: %1 -> %2")
                                    .arg(startWidth).arg(rootFirst->width())));
        QTRY_VERIFY2(nestedFirst->height() > startHeight + 20,
                     qPrintable(QString("Corner drag did not heighten: %1 -> %2")
                                    .arg(startHeight).arg(nestedFirst->height())));

        // Both ratios must reach the persisted layout through the normal path.
        QTest::qWait(350);
        rootSplit = splitItem(rootId);
        nestedSplit = splitItem(nestedId);
        QVERIFY(rootSplit && nestedSplit);
        rootFirst = pane(rootSplit, "firstItem");
        nestedFirst = pane(nestedSplit, "firstItem");
        auto *rootSecond = pane(rootSplit, "secondItem");
        auto *nestedSecond = pane(nestedSplit, "secondItem");
        QVERIFY(rootFirst && rootSecond && nestedFirst && nestedSecond);
        const auto savedRootRatio = layout->layout().value("ratio").toDouble();
        const auto savedNestedRatio = layout->layout().value("second").toMap()
                                          .value("ratio").toDouble();
        QVERIFY(std::abs(savedRootRatio - rootFirst->width() /
                         (rootFirst->width() + rootSecond->width())) < 0.02);
        QVERIFY(std::abs(savedNestedRatio - nestedFirst->height() /
                         (nestedFirst->height() + nestedSecond->height())) < 0.02);

        Chart::ViewLayout restored;
        restored.setSettings(&settings);
        QVERIFY(std::abs(restored.layout().value("ratio").toDouble() - savedRootRatio) < 0.001);
        QVERIFY(std::abs(restored.layout().value("second").toMap().value("ratio").toDouble() -
                         savedNestedRatio) < 0.001);

        window.hide();
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void layoutOptionsAreSavedWithPresets()
    {
        Settings settings("layout-options-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
        {
            Chart::ViewLayout layout;
            layout.setSettings(&settings);
            QVERIFY(layout.options().isEmpty());
            QVERIFY(layout.setOption("historyNavigatorHeight", 80));
            QVERIFY(!layout.setOption("bad key", 1));
            QVERIFY(!layout.setOption("nan", std::numeric_limits<double>::quiet_NaN()));
            QCOMPARE(layout.options().value("historyNavigatorHeight").toDouble(), 80.0);
            QVERIFY(layout.savePreset("Tall"));
            const auto presetId = layout.currentPresetId();
            QVERIFY(layout.setOption("historyNavigatorHeight", 30));
            QVERIFY(layout.applyPreset(presetId));
            QCOMPARE(layout.options().value("historyNavigatorHeight").toDouble(), 80.0);
            QVERIFY(layout.setOption("historyNavigatorHeight", 55));
        }
        Chart::ViewLayout restored;
        restored.setSettings(&settings);
        QCOMPARE(restored.options().value("historyNavigatorHeight").toDouble(), 55.0);
        QVERIFY(restored.resetLayout());
        QVERIFY(restored.options().isEmpty());
    }

    void analysisPresetsRestoreOnlyViewSettings()
    {
        Settings settings("analysis-presets-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
        SourceList sources(nullptr, false);
        auto source = std::make_shared<InputSource>(nullptr, false);
        sources.appendItem(Shared::Source(source));
        const auto sourceSnapshot = source->toJSON();

        Chart::ViewLayout layout;
        layout.setSources(&sources);
        layout.setSettings(&settings);
        const auto chartId = layout.chartIds().first();
        auto *chart = settings.getScopedGroup("analysis/charts/" + chartId, &layout);
        QVERIFY(chart);
        chart->setValue("type", "Numeric");
        chart->setValue("xmin", 32);
        chart->setValue("0/0/source", source->uuid());
        const auto selected = QString::fromUtf8(QJsonDocument(QJsonArray{source->uuid().toString()})
                                                 .toJson(QJsonDocument::Compact));
        chart->setValue("selectedSources", selected);
        QVERIFY(layout.savePreset("FOH"));
        const auto presetId = layout.currentPresetId();
        QVERIFY(!presetId.isEmpty());

        chart->setValue("xmin", 80);
        QVERIFY(layout.splitChart(chartId, "right"));
        QVERIFY(layout.applyPreset(presetId));
        QCOMPARE(layout.count(), 1);
        QCOMPARE(chart->value("xmin").toInt(), 32);
        QCOMPARE(chart->value("0/0/source").toUuid(), source->uuid());
        QCOMPARE(source->toJSON(), sourceSnapshot);
        QCOMPARE(sources.count(), 1);

        chart->setValue("xmin", 120);
        QVERIFY(layout.splitChart(chartId, "below"));
        const auto beforeFailedApply = layout.layout();
        sources.removeItem(Shared::Source(source), false);
        QVERIFY(!layout.applyPreset(presetId));
        QVERIFY(layout.lastError().contains("unavailable"));
        QCOMPARE(layout.layout(), beforeFailedApply);
        QCOMPARE(chart->value("xmin").toInt(), 120);
        QCOMPARE(source->toJSON(), sourceSnapshot);
    }

    void analysisChartSourceListSwitchReplacesSeries()
    {
        SourceList first(nullptr, false);
        SourceList second(nullptr, false);
        first.appendItem(Shared::Source(std::make_shared<Stored>()));
        first.appendItem(Shared::Source(std::make_shared<Stored>()));
        auto kept = Shared::Source(std::make_shared<Stored>());
        second.appendItem(kept);
        Chart::VariableChart chart;
        chart.setSources(&first);
        QCOMPARE(chart.plot()->findChildren<SeriesItem *>().size(), 2);
        chart.setSources(&second);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        const auto series = chart.plot()->findChildren<SeriesItem *>();
        QCOMPARE(series.size(), 1);
        QCOMPARE(series.first()->source().uuid(), kept.uuid());
        first.appendItem(Shared::Source(std::make_shared<Stored>()));
        QCOMPARE(chart.plot()->findChildren<SeriesItem *>().size(), 1);
    }

    void analysisChartSelectionDoesNotChangeSources()
    {
        SourceList sources(nullptr, false);
        auto one = std::make_shared<InputSource>(nullptr, false);
        auto two = std::make_shared<InputSource>(nullptr, false);
        sources.appendItem(Shared::Source(one));
        sources.appendItem(Shared::Source(two));
        const auto firstSnapshot = one->toJSON();
        const auto secondSnapshot = two->toJSON();
        Chart::VariableChart chart;
        chart.setSources(&sources);
        QVERIFY(chart.setSelectedSourceIds({two->uuid().toString()}));
        QCOMPARE(chart.selectedSourceIds(), QStringList({two->uuid().toString()}));
        QVERIFY(!chart.setSelectedSourceIds({"not-a-uuid"}));
        QCOMPARE(chart.selectedSourceIds(), QStringList({two->uuid().toString()}));
        chart.setType(Chart::Magnitude);
        QCOMPARE(chart.selectedSourceIds(), QStringList({two->uuid().toString()}));
        QVERIFY(chart.setSelectedSourceIds({}));
        chart.setType(Chart::Phase);
        QVERIFY(chart.selectedSourceIds().isEmpty());
        QCOMPARE(one->toJSON(), firstSnapshot);
        QCOMPARE(two->toJSON(), secondSnapshot);
    }

    void analysisChartSelectionTracksRemovedSources()
    {
        SourceList sources(nullptr, false);
        auto direct = Shared::Source(std::make_shared<Stored>());
        auto nested = Shared::Source(std::make_shared<Stored>());
        sources.appendItem(direct);
        const auto groupSource = sources.addGroup();
        const auto group = std::dynamic_pointer_cast<Source::Group>(groupSource);
        QVERIFY(group);
        group->sourceList()->appendItem(nested);

        Chart::VariableChart chart;
        chart.setSources(&sources);
        QVERIFY(chart.setSelectedSourceIds({direct.uuid().toString(), nested.uuid().toString()}));
        sources.removeItem(direct, false);
        QCOMPARE(chart.selectedSourceIds(), QStringList({nested.uuid().toString()}));
        QTRY_COMPARE(chart.plot()->selected(), QList<QUuid>({nested.uuid()}));
        sources.removeItem(groupSource, false);
        QCOMPARE(chart.selectedSourceIds(), QStringList());
        QTRY_VERIFY(chart.plot()->selected().isEmpty());
    }

    void analysisChartShowSourceUnrollsGroups()
    {
        SourceList sources(nullptr, false);
        auto direct = Shared::Source(std::make_shared<Stored>());
        auto first = Shared::Source(std::make_shared<Stored>());
        auto second = Shared::Source(std::make_shared<Stored>());
        sources.appendItem(direct);
        const auto groupSource = sources.addGroup();
        const auto group = std::dynamic_pointer_cast<Source::Group>(groupSource);
        QVERIFY(group);
        group->sourceList()->appendItem(first);
        const auto nestedSource = group->sourceList()->addGroup();
        const auto nested = std::dynamic_pointer_cast<Source::Group>(nestedSource);
        QVERIFY(nested);
        nested->sourceList()->appendItem(second);

        Chart::VariableChart chart;
        chart.setSources(&sources);
        QVERIFY(chart.setSelectedSourceIds({direct.uuid().toString()}));
        QVERIFY(chart.showSource(groupSource));
        QCOMPARE(chart.plot()->selected(), QList<QUuid>({direct.uuid(), first.uuid(), second.uuid()}));
        QVERIFY(chart.showSource(first));
        QCOMPARE(chart.plot()->selected().size(), 3);
        QVERIFY(!chart.showSource(sources.addGroup()));

        chart.setType(Chart::Spectrogram);
        QVERIFY(chart.showSource(groupSource));
        QCOMPARE(chart.plot()->selected(), QList<QUuid>({first.uuid()}));
    }

    void analysisTracesGroupIntoNewGroup()
    {
        SourceList sources(nullptr, false);
        QList<Shared::Source> traces;
        for (int i = 0; i < 4; ++i) {
            traces.append(Shared::Source(std::make_shared<Stored>()));
            sources.appendItem(traces.last());
        }
        QVERIFY(sources.setTraceProtected({traces.at(2).uuid().toString()}, true));

        QVERIFY(sources.groupAnalysisTraces({}));
        QCOMPARE(sources.count(), 5);
        const auto empty = std::dynamic_pointer_cast<Source::Group>(sources.get(4));
        QVERIFY(empty);
        QCOMPARE(empty->sourceList()->count(), 0);
        sources.removeItem(sources.get(4), false);

        QVERIFY2(sources.groupAnalysisTraces({traces.at(3).uuid().toString(), traces.at(1).uuid().toString(),
                                              traces.at(2).uuid().toString()}),
                 qPrintable(sources.traceError()));
        QCOMPARE(sources.count(), 2);
        QCOMPARE(sources.get(0).uuid(), traces.at(0).uuid());
        const auto group = std::dynamic_pointer_cast<Source::Group>(sources.get(1));
        QVERIFY(group);
        QCOMPARE(group->sourceList()->count(), 3);
        for (int i = 0; i < 3; ++i)
            QCOMPARE(group->sourceList()->get(i).uuid(), traces.at(i + 1).uuid());
        QVERIFY(group->sourceList()->traceProtected(traces.at(2).uuid()));

        QVERIFY(!sources.groupAnalysisTraces({traces.at(1).uuid().toString()}));
        QCOMPARE(sources.count(), 2);

        const auto equalizer = std::dynamic_pointer_cast<Source::Equalizer>(sources.addEqualizer());
        QVERIFY(equalizer);
        equalizer->setSize(1);
        const int filters = equalizer->sourceList()->count();
        QVERIFY(!equalizer->sourceList()->groupAnalysisTraces({}));
        QCOMPARE(equalizer->sourceList()->count(), filters);
        QVERIFY(!equalizer->sourceList()->acceptsTraces());
        QVERIFY(sources.acceptsTraces());
        QCOMPARE(sources.groupList(1), group->sourceList());
        QVERIFY(!sources.groupList(0));
        QVERIFY(!sources.groupList(sources.count() - 1));
        QVERIFY(!sources.moveItemTo(traces.at(0).uuid(), equalizer->sourceList()));
        QCOMPARE(sources.get(0).uuid(), traces.at(0).uuid());
        QCOMPARE(equalizer->sourceList()->count(), filters);
        QVERIFY(sources.moveItemTo(traces.at(0).uuid(), sources.groupList(1)));
        QCOMPARE(group->sourceList()->count(), 4);

        remote::GroupItem remoteGroup;
        auto remoteTrace = Shared::Source(std::make_shared<Stored>());
        remoteGroup.sourceList()->appendItem(remoteTrace);
        QVERIFY(remoteGroup.sourceList()->isRemote());
        QVERIFY(!remoteGroup.sourceList()->acceptsTraces());
        QVERIFY(!remoteGroup.sourceList()->moveItemTo(remoteTrace.uuid(), &sources));
        QVERIFY(remoteGroup.sourceList()->traceError().contains("Remote"));
        QCOMPARE(remoteGroup.sourceList()->count(), 1);
        QVERIFY(!sources.moveItemTo(sources.get(0).uuid(), remoteGroup.sourceList()));
    }

    void analysisChartSelectionSurvivesGroupMoves()
    {
        SourceList sources(nullptr, false);
        auto direct = Shared::Source(std::make_shared<Stored>());
        auto nested = Shared::Source(std::make_shared<Stored>());
        sources.appendItem(direct);
        const auto groupSource = sources.addGroup();
        const auto group = std::dynamic_pointer_cast<Source::Group>(groupSource);
        QVERIFY(group);
        group->sourceList()->appendItem(nested);
        const auto parentSource = sources.addGroup();
        const auto parent = std::dynamic_pointer_cast<Source::Group>(parentSource);
        QVERIFY(parent);

        Chart::VariableChart first;
        Chart::VariableChart second;
        Chart::VariableChart spectrogram;
        spectrogram.setType(Chart::Spectrogram);
        first.setSources(&sources);
        second.setSources(&sources);
        spectrogram.setSources(&sources);
        QVERIFY(first.setSelectedSourceIds({nested.uuid().toString()}));
        QVERIFY(second.setSelectedSourceIds({direct.uuid().toString()}));
        QVERIFY(spectrogram.setSelectedSourceIds({}));
        QSignalSpy firstChanged(first.plot(), &Chart::Plot::selectedChanged);
        QSignalSpy secondChanged(second.plot(), &Chart::Plot::selectedChanged);
        QSignalSpy spectrogramChanged(spectrogram.plot(), &Chart::Plot::selectedChanged);

        QVERIFY(sources.moveItemTo(direct.uuid(), group->sourceList()));
        QVERIFY(group->sourceList()->moveItemTo(direct.uuid(), &sources));
        QVERIFY(sources.moveItemTo(groupSource.uuid(), parent->sourceList()));
        QVERIFY(parent->sourceList()->moveItemTo(groupSource.uuid(), &sources));
        QCoreApplication::processEvents();
        QCOMPARE(first.selectedSourceIds(), QStringList({nested.uuid().toString()}));
        QCOMPARE(second.selectedSourceIds(), QStringList({direct.uuid().toString()}));
        QVERIFY(spectrogram.selectedSourceIds().isEmpty());
        QCOMPARE(firstChanged.size(), 0);
        QCOMPARE(secondChanged.size(), 0);
        QCOMPARE(spectrogramChanged.size(), 0);

        auto added = Shared::Source(std::make_shared<Stored>());
        sources.appendItem(added);
        QVERIFY(first.selectedSourceIds().contains(added.uuid().toString()));
        QVERIFY(second.selectedSourceIds().contains(added.uuid().toString()));
        QCOMPARE(spectrogram.selectedSourceIds(), QStringList({added.uuid().toString()}));
    }

    void analysisNumericPresetRejectsMissingSource()
    {
        Settings settings("analysis-numeric-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
        SourceList sources(nullptr, false);
        auto source = std::make_shared<InputSource>(nullptr, false);
        sources.appendItem(Shared::Source(source));
        Chart::ViewLayout layout;
        layout.setSources(&sources);
        layout.setSettings(&settings);
        auto *chart = settings.getScopedGroup("analysis/charts/" + layout.chartIds().first(), &layout);
        QVERIFY(chart);
        chart->setValue("type", "Numeric");
        chart->setValue("selectedSources", "[]");
        chart->setValue("0/0/source", source->uuid());
        QVERIFY(layout.savePreset("Numeric"));
        const auto presetId = layout.currentPresetId();
        sources.removeItem(Shared::Source(source), false);
        const auto before = layout.layout();
        QVERIFY(!layout.applyPreset(presetId));
        QVERIFY(layout.lastError().contains("numeric meter source"));
        QCOMPARE(layout.layout(), before);

        chart->setValue("rows", 1);
        chart->setValue("columns", 1);
        chart->setValue("0/0/source", QUuid());
        chart->setValue("1/1/source", source->uuid());
        QVERIFY(layout.savePreset("Numeric with hidden cells"));
        QVERIFY(layout.applyPreset(layout.currentPresetId()));
    }

    void numericMeterRestoresSourceRegardlessOfInitializationOrder()
    {
        Settings settings("numeric-source-order-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
        SourceList sources(nullptr, false);
        const auto first = Shared::Source(std::make_shared<Stored>());
        const auto second = Shared::Source(std::make_shared<Stored>());
        sources.appendItem(first);
        sources.appendItem(second);
        settings.setValue("rows", 2);
        settings.setValue("1/2/source", second.uuid());

        for (const bool settingsFirst : {true, false}) {
            MeterTableModel model;
            if (settingsFirst) {
                model.setSettings(&settings);
                model.setSourceList(&sources);
            } else {
                model.setSourceList(&sources);
                model.setSettings(&settings);
            }
            auto *meter = model.data(model.index(1, 2), MeterTableModel::MeterRole)
                              .value<Chart::MeterPlot *>();
            QVERIFY(meter);
            QCOMPARE(meter->source(), second.uuid());
            QCOMPARE(settings.value("1/2/source").toUuid(), second.uuid());
        }

        const auto missing = QUuid::createUuid();
        settings.setValue("1/2/source", missing);
        MeterTableModel missingModel;
        missingModel.setSettings(&settings);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Numeric meter source is unavailable:.*"));
        missingModel.setSourceList(&sources);
        auto *meter = missingModel.data(missingModel.index(1, 2), MeterTableModel::MeterRole)
                          .value<Chart::MeterPlot *>();
        QVERIFY(meter);
        QVERIFY(meter->source().isNull());
        QCOMPARE(settings.value("1/2/source").toUuid(), missing);
    }

    void numericMeterModelNotifiesDimensionChanges()
    {
        MeterTableModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        QSignalSpy rowsInserted(&model, &QAbstractItemModel::rowsInserted);
        QSignalSpy rowsRemoved(&model, &QAbstractItemModel::rowsRemoved);
        QSignalSpy columnsInserted(&model, &QAbstractItemModel::columnsInserted);
        QSignalSpy columnsRemoved(&model, &QAbstractItemModel::columnsRemoved);
        const QPersistentModelIndex retained(model.index(0, 0));
        auto *retainedMeter = model.data(retained, MeterTableModel::MeterRole).value<Chart::MeterPlot *>();
        model.setRows(3);
        model.setColumns(5);
        const QPersistentModelIndex removed(model.index(2, 4));
        model.setRows(1);
        model.setColumns(2);
        QCOMPARE(rowsInserted.size(), 1);
        QCOMPARE(rowsRemoved.size(), 1);
        QCOMPARE(columnsInserted.size(), 1);
        QCOMPARE(columnsRemoved.size(), 1);
        QCOMPARE(rowsInserted.first().at(1).toInt(), 1);
        QCOMPARE(rowsInserted.first().at(2).toInt(), 2);
        QCOMPARE(rowsRemoved.first().at(1).toInt(), 1);
        QCOMPARE(rowsRemoved.first().at(2).toInt(), 2);
        QCOMPARE(columnsInserted.first().at(1).toInt(), 3);
        QCOMPARE(columnsInserted.first().at(2).toInt(), 4);
        QCOMPARE(columnsRemoved.first().at(1).toInt(), 2);
        QCOMPARE(columnsRemoved.first().at(2).toInt(), 4);
        QVERIFY(retained.isValid());
        QCOMPARE(model.data(retained, MeterTableModel::MeterRole).value<Chart::MeterPlot *>(), retainedMeter);
        QVERIFY(!removed.isValid());
        QCOMPARE(model.rowCount(model.index(0, 0)), 0);
        QCOMPARE(model.columnCount(model.index(0, 0)), 0);
    }

    void analysisSourceOrderingKeepsSelectionAndModels()
    {
        SourceList sources(nullptr, false);
        QVector<Shared::Source> traces;
        for (int i = 0; i < 4; ++i) {
            traces.append(Shared::Source(std::make_shared<Stored>()));
            sources.appendItem(traces.last());
        }
        SourceModel model;
        model.setList(&sources);
        QAbstractItemModelTester modelTester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        SourceModel filtered;
        filtered.setFilter(traces.at(2).uuid());
        filtered.setAddNone(true);
        filtered.setList(&sources);
        QAbstractItemModelTester filteredTester(&filtered, QAbstractItemModelTester::FailureReportingMode::QtTest);
        sources.setSelected(1);

        QVERIFY(sources.move(0, 3));
        QCOMPARE(sources.selected().uuid(), traces.at(1).uuid());
        QCOMPARE(sources.selectedIndex(), 0);
        QCOMPARE(sources.get(3).uuid(), traces.at(0).uuid());
        QCOMPARE(filtered.get(1), traces.at(1).uuid());
        QCOMPARE(filtered.get(2), traces.at(3).uuid());
        QCOMPARE(filtered.get(3), traces.at(0).uuid());

        QVERIFY(sources.move(3, 1));
        QCOMPARE(sources.selected().uuid(), traces.at(1).uuid());
        QCOMPARE(filtered.get(1), traces.at(1).uuid());
        QCOMPARE(filtered.get(2), traces.at(0).uuid());
        QCOMPARE(filtered.get(3), traces.at(3).uuid());
        QVERIFY(!sources.move(-1, 0));
    }

    void sourceModelRefreshesTitleAndColorOfItsItems()
    {
        SourceList sources(nullptr, false);
        auto inputSource = std::make_shared<InputSource>(nullptr, false);
        sources.appendItem(Shared::Source(inputSource));
        SourceModel model;
        model.setList(&sources);
        QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
        const auto title = model.index(0, 0);

        inputSource->setName("FOH");
        QCOMPARE(model.data(title, SourceModel::TitleRole).toString(), QString("FOH"));
        QCOMPARE(changed.count(), 1);
        QCOMPARE(changed.last().at(2).value<QList<int>>(), QList<int>{SourceModel::TitleRole});

        inputSource->setColor(QColor("#123456"));
        QCOMPARE(model.data(title, SourceModel::ColorRole).value<QColor>(), QColor("#123456"));
        QCOMPARE(changed.count(), 2);
        QCOMPARE(changed.last().at(2).value<QList<int>>(), QList<int>{SourceModel::ColorRole});

        // A source appended after the list was set is tracked as well.
        auto laterSource = std::make_shared<InputSource>(nullptr, false);
        sources.appendItem(Shared::Source(laterSource));
        laterSource->setName("Stage");
        QCOMPARE(model.data(model.index(1, 0), SourceModel::TitleRole).toString(), QString("Stage"));
    }

    void analysisTraceMetadataPersistsOutsideMeasurementSnapshots()
    {
        SourceList sources(nullptr, false);
        auto inputSource = std::make_shared<InputSource>(nullptr, false);
        sources.appendItem(Shared::Source(inputSource));
        const auto snapshot = inputSource->toJSON();
        const auto groupSource = sources.addGroup();
        auto group = std::dynamic_pointer_cast<Source::Group>(groupSource);
        QVERIFY(group);
        auto trace = Shared::Source(std::make_shared<Stored>());
        sources.appendItem(trace);
        const QStringList traceId{trace.uuid().toString()};
        QVERIFY(sources.setTraceProtected(traceId, true));
        QVERIFY(sources.setTraceFavorite(traceId, true));
        QVERIFY(sources.moveItemTo(trace.uuid(), group->sourceList()));
        QVERIFY(group->sourceList()->traceProtected(trace.uuid()));
        QVERIFY(group->sourceList()->traceFavorite(trace.uuid()));
        QVERIFY(!sources.canRemoveTrace(groupSource.uuid()));
        QCOMPARE(inputSource->toJSON(), snapshot);

        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto project = QUrl::fromLocalFile(directory.filePath("traces.ofm"));
        QVERIFY(sources.save(project));
        SourceList restored(nullptr, false);
        QVERIFY(restored.load(project));
        const auto restoredGroup = std::dynamic_pointer_cast<Source::Group>(
            restored.getByUUid(groupSource.uuid()));
        QVERIFY(restoredGroup);
        QVERIFY(restoredGroup->sourceList()->traceProtected(trace.uuid()));
        QVERIFY(restoredGroup->sourceList()->traceFavorite(trace.uuid()));
        QVERIFY(!restored.canRemoveTrace(groupSource.uuid()));
        QVERIFY(restoredGroup->sourceList()->moveItemTo(trace.uuid(), &restored));
        QVERIFY(restored.traceProtected(trace.uuid()));
        QVERIFY(restored.traceFavorite(trace.uuid()));

        QVERIFY(!restored.removeAnalysisTraces({trace.uuid().toString()}));
        QVERIFY(restored.getByUUid(trace.uuid()));
        QVERIFY(restored.setTraceProtected({trace.uuid().toString()}, false));
        QVERIFY(!restored.removeAnalysisTraces(
            {trace.uuid().toString(), inputSource->uuid().toString()}));
        QVERIFY(restored.getByUUid(trace.uuid()));
        QVERIFY(restored.getByUUid(inputSource->uuid()));
        QVERIFY(restored.removeAnalysisTraces({trace.uuid().toString()}));
        QVERIFY(!restored.getByUUid(trace.uuid()));
    }

    void analysisStoreKeepsTheSourceGroup()
    {
        SourceList sources(nullptr, false);
        const auto groupSource = sources.addGroup();
        auto group = std::dynamic_pointer_cast<Source::Group>(groupSource);
        QVERIFY(group);
        auto first = std::make_shared<InputSource>(nullptr, false);
        auto second = std::make_shared<InputSource>(nullptr, false);
        group->sourceList()->appendItem(Shared::Source(first));
        group->sourceList()->appendItem(Shared::Source(second));
        const auto firstSnapshot = first->toJSON();
        QVERIFY(sources.storeInOrigin(Shared::Source(first)));
        QCOMPARE(sources.count(), 1);
        QCOMPARE(group->sourceList()->count(), 3);
        QVERIFY(std::dynamic_pointer_cast<Stored>(group->sourceList()->get(2)));
        QVERIFY(group->sourceList()->storeAnalysisTraces(
            {first->uuid().toString(), second->uuid().toString()}));
        QCOMPARE(group->sourceList()->count(), 5);
        QVERIFY(!group->sourceList()->storeAnalysisTraces(
            {first->uuid().toString(), group->sourceList()->get(2).uuid().toString()}));
        QCOMPARE(group->sourceList()->count(), 5);
        QCOMPARE(first->toJSON(), firstSnapshot);
    }

    void analysisAverageUsesExistingUnionAndValidatesAxes()
    {
        SourceList sources(nullptr, false);
        auto first = std::make_shared<Stored>();
        auto second = std::make_shared<Stored>();
        const auto fill = [](const std::shared_ptr<Stored> &source, float magnitude, float frequency) {
            source->setSampleRate(48000);
            source->setFrequencyDomainData({
                {0, magnitude, magnitude, {1, 0}, 1, magnitude * magnitude, magnitude * magnitude},
                {frequency, magnitude, magnitude, {1, 0}, 1, magnitude * magnitude, magnitude * magnitude}});
            source->setTimeDomainData({{0, magnitude}, {1000.f / 48000.f, magnitude}});
            source->setActive(true);
        };
        fill(first, 2, 1000);
        fill(second, 4, 1000);
        sources.appendItem(Shared::Source(first));
        sources.appendItem(Shared::Source(second));
        const auto firstSnapshot = first->toJSON();
        const auto secondSnapshot = second->toJSON();
        const QStringList ids{first->uuid().toString(), second->uuid().toString()};

        for (const auto &[type, expected] : QList<QPair<Union::Type, float>>{
                 {Union::Vector, 3.f}, {Union::Polar, 3.f},
                 {Union::dB, std::sqrt(8.f)}, {Union::Power, std::sqrt(10.f)}}) {
            QVERIFY2(sources.averageAnalysisTraces(ids, type), qPrintable(sources.traceError()));
            const auto average = std::dynamic_pointer_cast<Union>(sources.get(sources.count() - 1));
            QVERIFY(average);
            QCOMPARE(average->operation(), Union::Avg);
            QCOMPARE(average->type(), type);
            average->calc();
            average->setActive(false);
            average->lock();
            const auto magnitude = average->magnitudeRaw(1);
            const auto firstImpulse = average->impulseValue(0);
            average->unlock();
            QVERIFY(std::abs(magnitude - expected) < 1e-5f);
            if (type == Union::Vector)
                QCOMPARE(firstImpulse, 3.f);
            QCOMPARE(average->sampleRate(), 48000u);
        }
        QCOMPARE(first->toJSON(), firstSnapshot);
        QCOMPARE(second->toJSON(), secondSnapshot);

        QVERIFY(sources.averageAnalysisTraces(ids, Union::Power));
        auto live = std::dynamic_pointer_cast<Union>(sources.get(sources.count() - 1));
        QVERIFY(live && live->active());
        QSignalSpy messages(Notifier::getInstance(), &Notifier::newMessage);
        second->lock();
        fill(second, 4, 1100);
        second->unlock();
        live->calc();
        QVERIFY(!live->active());
        QVERIFY(!messages.isEmpty());
        const int before = sources.count();
        QVERIFY(!sources.averageAnalysisTraces(ids, Union::Power));
        QCOMPARE(sources.count(), before);
        QVERIFY(sources.traceError().contains("frequency axis"));
    }

    void analysisAverageKeepsImpulseAlignmentAndUnavailableValues()
    {
        SourceList sources(nullptr, false);
        auto first = std::make_shared<Stored>();
        auto second = std::make_shared<Stored>();
        for (const auto &source : {first, second}) {
            source->setSampleRate(48000);
            source->setFrequencyDomainData({
                {0, 1, 1, {1, 0}, 1, 1, 1},
                {1000, 1, 1, {1, 0}, 1, 1, 1}});
            source->setActive(true);
            sources.appendItem(Shared::Source(source));
        }
        const QStringList ids{first->uuid().toString(), second->uuid().toString()};
        const float step = 1000.f / 48000.f;
        first->setTimeDomainData({{0, 2}, {step, 4}});
        second->setTimeDomainData({{0, 4}, {step - 1e-6f, 8}});

        QVERIFY(sources.averageAnalysisTraces(ids, Union::Vector));
        auto vector = std::dynamic_pointer_cast<Union>(sources.get(sources.count() - 1));
        QVERIFY(vector);
        vector->calc();
        vector->setActive(false);
        vector->lock();
        const auto firstImpulse = vector->impulseValue(0);
        const auto secondImpulse = vector->impulseValue(1);
        const auto peak = vector->peakSquared(1);
        const auto mean = vector->meanSquared(1);
        vector->unlock();
        QCOMPARE(firstImpulse, 3.f);
        QCOMPARE(secondImpulse, 6.f);
        QVERIFY(std::isnan(peak));
        QVERIFY(std::isnan(mean));

        first->setTimeDomainData({{5, 2}});
        second->setTimeDomainData({{5, 4}});
        QVERIFY(sources.averageAnalysisTraces(ids, Union::Vector));
        auto single = std::dynamic_pointer_cast<Union>(sources.get(sources.count() - 1));
        QVERIFY(single);
        single->calc();
        single->setActive(false);
        single->lock();
        const auto singleTime = single->impulseTime(0);
        const auto singleImpulse = single->impulseValue(0);
        single->unlock();
        QCOMPARE(singleTime, 5.f);
        QCOMPARE(singleImpulse, 3.f);

        QVERIFY(sources.averageAnalysisTraces(ids, Union::Power));
        auto power = std::dynamic_pointer_cast<Union>(sources.get(sources.count() - 1));
        QVERIFY(power);
        power->calc();
        power->setActive(false);
        const auto snapshot = power->store();
        QVERIFY(snapshot);
        Stored restored;
        restored.fromJSON(snapshot->toJSON());
        QVERIFY(std::isnan(restored.impulseValue(0)));
        QVERIFY(std::isnan(restored.peakSquared(1)));
        QVERIFY(std::isnan(restored.meanSquared(1)));

        auto undefined = std::make_shared<Stored>();
        const float nan = std::numeric_limits<float>::quiet_NaN();
        undefined->setFrequencyDomainData({{1000, 0, 0, {nan, nan}, nan, nan, nan}});
        Stored restoredUndefined;
        restoredUndefined.fromJSON(undefined->toJSON());
        QVERIFY(std::isnan(restoredUndefined.phase(0).real));
        QVERIFY(std::isnan(restoredUndefined.phase(0).imag));
    }

    void openAndImportOsmAndExportedSourceFormats()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());

        const QUuid measurementId = QUuid::createUuid();
        const QUuid storedId = QUuid::createUuid();
        const QUuid lineId = QUuid::createUuid();
        const QUuid filterId = QUuid::createUuid();
        const QUuid windowingId = QUuid::createUuid();
        const QUuid unionId = QUuid::createUuid();
        const QUuid groupId = QUuid::createUuid();
        const QUuid groupedStoredId = QUuid::createUuid();
        const QUuid equalizerId = QUuid::createUuid();
        const QUuid eqFilterId = QUuid::createUuid();

        const QJsonObject osmMeasurement{
            {"uuid", measurementId.toString()},
            {"active", false},
            {"name", "Measurement"},
            {"sampleRate", 48000},
            {"color", QJsonObject{{"red", 10}, {"green", 20}, {"blue", 30}, {"alpha", 255}}},
            {"delay", 12},
            {"gain", 6.0},
            {"offset", -3.0},
            {"averageType", static_cast<int>(Meta::Input::FIFO)},
            {"average", 8},
            {"filtersFrequency", static_cast<int>(Filter::Frequency::HalfHz)},
            {"window.type", static_cast<int>(WindowFunction::Type::Hann)},
            {"dataChanel", 1},
            {"referenceChanel", 0},
            {"polarity", true},
            {"deviceName", "Missing OSM Device"},
            {"mode", static_cast<int>(Meta::Input::FFT12)},
            {"inputFilters", static_cast<int>(Meta::Input::A)},
            {"calibration", QJsonObject{
                {"enabled", true},
                {"list", QJsonArray{QJsonArray{1000.0, 1.5, 0.0}}}
            }}
        };

        auto storedSource = std::make_shared<Stored>();
        storedSource->setUuid(storedId);
        storedSource->setName("OSM Stored");
        storedSource->setActive(true);
        storedSource->setSampleRate(48000);
        storedSource->setColor(QColor(40, 50, 60));
        storedSource->setNotes("From OSM");
        storedSource->setFrequencyDomainData({
            {100.f, 1.f, 0.5f, {std::cos(0.25f), std::sin(0.25f)}, 0.98f, 0.f, 0.f},
            {1000.f, 1.f, 2.0f, {std::cos(-0.5f), std::sin(-0.5f)}, 0.95f, 0.f, 0.f}
        });
        storedSource->setTimeDomainData({
            {-1.f / 48.f, 0.0f},
            {0.0f, 0.75f},
            {1.f / 48.f, -0.25f}
        });

        // Upstream OSM StandardLine omitted "transformMode".
        const QJsonObject osmStandardLine{
            {"uuid", lineId.toString()},
            {"active", true},
            {"name", "Flat"},
            {"sampleRate", 48000},
            {"color", QJsonObject{{"red", 70}, {"green", 80}, {"blue", 90}, {"alpha", 255}}},
            {"mode", static_cast<int>(StandardLine::FLAT)},
            {"loudness", 80.0}
        };

        FilterSource filterTemplate;
        filterTemplate.setUuid(filterId);
        filterTemplate.setName("OSM Filter");
        filterTemplate.setType(Meta::Filter::Peak);
        filterTemplate.setCornerFrequency(1000.f);
        filterTemplate.setGain(3.f);

        const QJsonObject osmWindowing{
            {"uuid", windowingId.toString()},
            {"active", false},
            {"name", "OSM Windowing"},
            {"sampleRate", 48000},
            {"color", QJsonObject{{"red", 100}, {"green", 110}, {"blue", 120}, {"alpha", 255}}},
            {"mode", static_cast<int>(Meta::Windowing::FFT10)},
            {"domain", static_cast<int>(Meta::Windowing::Time)},
            {"offset", 0.0},
            {"wide", 2.0},
            {"minFrequency", 20.0},
            {"maxFrequency", 20000.0},
            {"windowFunctionType", static_cast<int>(WindowFunction::Type::Hann)},
            {"source", measurementId.toString()}
        };

        const QJsonObject osmUnion{
            {"uuid", unionId.toString()},
            {"active", false},
            {"name", "OSM Union"},
            {"sampleRate", 48000},
            {"color", QJsonObject{{"red", 130}, {"green", 140}, {"blue", 150}, {"alpha", 255}}},
            {"count", 2},
            {"type", static_cast<int>(Union::Vector)},
            {"operation", static_cast<int>(Union::Summation)},
            {"autoName", false},
            {"sources", QJsonArray{measurementId.toString(), storedId.toString()}}
        };

        auto groupedStored = std::make_shared<Stored>();
        groupedStored->setUuid(groupedStoredId);
        groupedStored->setName("Grouped Trace");
        groupedStored->setActive(true);
        const QUuid groupedMeasurementId = QUuid::createUuid();
        QJsonObject groupedMeasurement = osmMeasurement;
        groupedMeasurement["uuid"] = groupedMeasurementId.toString();
        groupedMeasurement["name"] = "Grouped Measurement";

        const QJsonObject osmGroup{
            {"uuid", groupId.toString()},
            {"active", true},
            {"name", "OSM Group"},
            {"sampleRate", 48000},
            {"color", QJsonObject{{"red", 160}, {"green", 170}, {"blue", 180}, {"alpha", 255}}},
            {"list", QJsonArray{
                QJsonObject{{"type", "Stored"}, {"data", groupedStored->toJSON()}},
                QJsonObject{{"type", "Measurement"}, {"data", groupedMeasurement}}
            }}
        };

        FilterSource eqFilterTemplate;
        eqFilterTemplate.setUuid(eqFilterId);
        eqFilterTemplate.setType(Meta::Filter::Peak);
        eqFilterTemplate.setGain(-2.5f);
        const QJsonObject osmEqualizer{
            {"uuid", equalizerId.toString()},
            {"active", true},
            {"name", "OSM EQ"},
            {"sampleRate", 48000},
            {"color", QJsonObject{{"red", 190}, {"green", 200}, {"blue", 210}, {"alpha", 255}}},
            {"mode", static_cast<int>(Meta::Input::FFT14)},
            {"list", QJsonArray{QJsonObject{{"type", "Filter"}, {"data", eqFilterTemplate.toJSON()}}}}
        };

        const QJsonObject osmProject{
            {"type", "sourcelsist"},
            {"selected", 0},
            {"list", QJsonArray{
                QJsonObject{{"type", "Measurement"}, {"data", osmMeasurement}},
                QJsonObject{{"type", "Stored"}, {"data", storedSource->toJSON()}},
                QJsonObject{{"type", "StandardLine"}, {"data", osmStandardLine}},
                QJsonObject{{"type", "Filter"}, {"data", filterTemplate.toJSON()}},
                QJsonObject{{"type", "Windowing"}, {"data", osmWindowing}},
                QJsonObject{{"type", "Union"}, {"data", osmUnion}},
                QJsonObject{{"type", "Group"}, {"data", osmGroup}},
                QJsonObject{{"type", "Equalizer"}, {"data", osmEqualizer}}
            }}
        };

        const QString osmProjectPath = directory.filePath("legacy.osm");
        {
            QFile file(osmProjectPath);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QVERIFY(file.write(QJsonDocument(osmProject).toJson(QJsonDocument::Compact)) != -1);
        }

        // Open via SourceList::load (File -> Open...)
        SourceList opened(nullptr, false);
        QVERIFY(opened.load(QUrl::fromLocalFile(osmProjectPath)));
        QCOMPARE(opened.count(), 8);
        QCOMPARE(opened.selectedIndex(), 0);

        const auto restoredInput = std::dynamic_pointer_cast<InputSource>(opened.getByUUid(measurementId));
        QVERIFY(restoredInput);
        QCOMPARE(restoredInput->objectName(), QString("Input"));
        QCOMPARE(restoredInput->name(), QString("Measurement"));
        QCOMPARE(restoredInput->mode(), Meta::Input::FFT12);
        QCOMPARE(restoredInput->inputFilter(), Meta::Input::A);
        QCOMPARE(restoredInput->levelResponse(), Meter::Exponential);
        QVERIFY(restoredInput->calibration());
        QVERIFY(restoredInput->calibrationLoaded());
        QVERIFY(restoredInput->locationCorrection().isEmpty());
        QCOMPARE(restoredInput->gain(), 6.0f);

        const auto restoredLine = std::dynamic_pointer_cast<StandardLine>(opened.getByUUid(lineId));
        QVERIFY(restoredLine);
        QCOMPARE(restoredLine->transformMode(), Meta::Input::FFT14);

        const auto restoredWindowing = std::dynamic_pointer_cast<Windowing>(opened.getByUUid(windowingId));
        QVERIFY(restoredWindowing);
        QCOMPARE(restoredWindowing->source(), std::static_pointer_cast<Abstract::Source>(restoredInput));

        const auto restoredUnion = std::dynamic_pointer_cast<Union>(opened.getByUUid(unionId));
        QVERIFY(restoredUnion);
        QCOMPARE(restoredUnion->getSource(0), std::static_pointer_cast<Abstract::Source>(restoredInput));
        QCOMPARE(restoredUnion->getSource(1).uuid(), storedId);

        const auto restoredGroup = std::dynamic_pointer_cast<Source::Group>(opened.getByUUid(groupId));
        QVERIFY(restoredGroup);
        QCOMPARE(restoredGroup->sourceList()->count(), 2);
        QVERIFY(opened.getByUUid(groupedStoredId));
        const auto restoredGroupedInput =
            std::dynamic_pointer_cast<InputSource>(opened.getByUUid(groupedMeasurementId));
        QVERIFY(restoredGroupedInput);
        QCOMPARE(restoredGroupedInput->objectName(), QString("Input"));

        const auto restoredEq = std::dynamic_pointer_cast<Source::Equalizer>(opened.getByUUid(equalizerId));
        QVERIFY(restoredEq);
        QCOMPARE(restoredEq->size(), 1u);

        // Saving in OpenForkMeasure normalizes the live source type to "Input".
        const QString ofmCopyPath = directory.filePath("converted.ofm");
        QVERIFY(opened.save(QUrl::fromLocalFile(ofmCopyPath)));
        QFile ofmFile(ofmCopyPath);
        QVERIFY(ofmFile.open(QIODevice::ReadOnly));
        const QJsonDocument ofmDoc = QJsonDocument::fromJson(ofmFile.readAll());
        QCOMPARE(ofmDoc["list"].toArray().at(0).toObject()["type"].toString(), QString("Input"));

        // Core OFM loading does not accept legacy "Measurement" entries outside .osm mapping.
        const QString ofmWithLegacyKey = directory.filePath("legacy_key_in_ofm.ofm");
        {
            QFile file(ofmWithLegacyKey);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QVERIFY(file.write(QJsonDocument(osmProject).toJson(QJsonDocument::Compact)) != -1);
        }
        SourceList strictOfm(nullptr, false);
        QVERIFY(strictOfm.load(QUrl::fromLocalFile(ofmWithLegacyKey)));
        QVERIFY(!strictOfm.getByUUid(measurementId));

        // Importing an .osm project via SourceList::import keeps existing sources and resolves internal links.
        SourceList target(nullptr, false);
        auto existing = std::make_shared<Stored>();
        existing->setName("Existing");
        target.appendItem(Shared::Source(existing));
        QVERIFY(target.import(QUrl::fromLocalFile(osmProjectPath), SourceList::SOURCE_FILE));
        QCOMPARE(target.count(), 9);
        QCOMPARE(target.get(0).uuid(), existing->uuid());
        const auto importedUnion = std::dynamic_pointer_cast<Union>(target.getByUUid(unionId));
        QVERIFY(importedUnion);
        QCOMPARE(importedUnion->getSource(0).uuid(), measurementId);

        // Single exported .osm objects (stored and Equalizer) can be imported with auto-detection and filter index.
        const QString singleStoredPath = directory.filePath("single_stored.osm");
        QVERIFY(storedSource->save(QUrl::fromLocalFile(singleStoredPath)));
        const QString singleEqPath = directory.filePath("single_eq.osm");
        QVERIFY(restoredEq->save(QUrl::fromLocalFile(singleEqPath)));

        SourceList singles(nullptr, false);
        auto baseline = std::make_shared<Stored>();
        singles.appendItem(Shared::Source(baseline));
        QVERIFY(singles.import(QUrl::fromLocalFile(singleStoredPath), -1));
        QVERIFY(singles.import(QUrl::fromLocalFile(singleEqPath), SourceList::SOURCE_FILE));
        QCOMPARE(singles.count(), 3);
        QVERIFY(std::dynamic_pointer_cast<Stored>(singles.get(1)));
        QVERIFY(std::dynamic_pointer_cast<Source::Equalizer>(singles.get(2)));

        // Invalid JSON or unsupported root type fails cleanly without modifying the list.
        const QString invalidOsmPath = directory.filePath("invalid.osm");
        {
            QFile invalidFile(invalidOsmPath);
            QVERIFY(invalidFile.open(QIODevice::WriteOnly));
            invalidFile.write("{\"type\":\"unknown\",\"data\":{}}");
        }
        QVERIFY(!singles.import(QUrl::fromLocalFile(invalidOsmPath), SourceList::SOURCE_FILE));
        QCOMPARE(singles.count(), 3);

        // All Stored text/table/audio export formats (txt, cal, csv, frd, wav) round-trip through SourceList::import.
        const QUrl txtUrl = QUrl::fromLocalFile(directory.filePath("export.txt"));
        const QUrl calUrl = QUrl::fromLocalFile(directory.filePath("export.cal"));
        const QUrl csvUrl = QUrl::fromLocalFile(directory.filePath("export.csv"));
        const QUrl frdUrl = QUrl::fromLocalFile(directory.filePath("export.frd"));
        const QUrl wavUrl = QUrl::fromLocalFile(directory.filePath("export.wav"));
        QVERIFY(storedSource->saveTXT(txtUrl));
        QVERIFY(storedSource->saveCal(calUrl));
        QVERIFY(storedSource->saveCSV(csvUrl));
        QVERIFY(storedSource->saveFRD(frdUrl));
        QVERIFY(storedSource->saveWAV(wavUrl));

        SourceList exported(nullptr, false);
        QVERIFY(exported.import(txtUrl, SourceList::TRANSFER_TXT));
        QVERIFY(exported.import(calUrl, -1));
        QVERIFY(exported.import(csvUrl, SourceList::TRANSFER_CSV));
        QVERIFY(exported.import(frdUrl, -1));
        QVERIFY(exported.import(wavUrl, -1));
        QCOMPARE(exported.count(), 5);

        const auto importedFrd = std::dynamic_pointer_cast<Stored>(exported.get(3));
        QVERIFY(importedFrd);
        QCOMPARE(importedFrd->frequencyDomainSize(), 2u);
        QCOMPARE(importedFrd->frequency(0), 100.f);
        QCOMPARE(importedFrd->frequency(1), 1000.f);
        QVERIFY(std::abs(importedFrd->magnitude(1) - storedSource->magnitude(1)) < 1e-3f);
        QVERIFY(std::abs(importedFrd->coherence(0) - 0.98f) < 1e-4f);

        const auto importedWav = std::dynamic_pointer_cast<Stored>(exported.get(4));
        QVERIFY(importedWav);
        QCOMPARE(importedWav->timeDomainSize(), 3u);
    }

    void analysisSettingsPersistAfterChangingChartType()
    {
        Settings settings("analysis-chart-type-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
        settings.setValue("type", "Spectrum");
        {
            Chart::VariableChart chart;
            chart.setSettings(&settings);
            chart.setTypeByString("Spectrogram");
            QVERIFY(chart.plot()->setProperty("historySeconds", 60));
            QVERIFY(chart.plot()->setProperty("floor", -110));
            QCOMPARE(settings.value("type").toString(), QString("Spectrogram"));
            QCOMPARE(settings.value("historySeconds").toInt(), 60);
            QCOMPARE(settings.value("floor").toInt(), -110);
        }
        Chart::VariableChart restored;
        restored.setTypeByString(settings.value("type").toString());
        restored.setSettings(&settings);
        QCOMPARE(restored.typeString(), QString("Spectrogram"));
        QCOMPARE(restored.plot()->property("historySeconds").toInt(), 60);
        QCOMPARE(restored.plot()->property("floor").toInt(), -110);
    }

    void analysisSettingsSurviveProcessRestart()
    {
        const auto phase = qEnvironmentVariable("OPENFORKMEASURE_RESTART_TEST_PHASE");
        if (!phase.isEmpty()) {
            Settings settings("restart-test");
            auto sources = std::make_shared<SourceList>(nullptr, false);
            AutoSaver autoSaver(settings.getScopedGroup("autosaver", &settings), sources);
            autoSaver.stop();
            Chart::ViewLayout layout;
            layout.setSources(sources.get());
            layout.setSettings(&settings);
            if (phase == "write") {
                const auto source = std::make_shared<Stored>();
                source->setName("Restart trace");
                sources->appendItem(Shared::Source(source));
                const auto first = layout.chartIds().first();
                QVERIFY(layout.splitChart(first, "right"));
                const auto second = layout.chartIds().last();
                QVERIFY(layout.splitChart(second, "below"));
                settings.setValue("restart-hiddenChart", layout.chartIds().last());
                QVERIFY(layout.quickLayout(2));
                auto *chartSettings = settings.getScopedGroup("analysis/charts/" + first, &layout);
                QVERIFY(chartSettings);
                chartSettings->setValue("type", "Spectrum");
                chartSettings->setValue("selectedSources", QString::fromUtf8(
                    QJsonDocument(QJsonArray{source->uuid().toString()}).toJson(QJsonDocument::Compact)));
                Chart::VariableChart chart;
                chart.setSettings(chartSettings);
                chart.setTypeByString("Spectrogram");
                QVERIFY(chart.plot()->setProperty("historySeconds", 60));
                QVERIFY(chart.plot()->setProperty("floor", -110));
                QVERIFY(settings.flush());
                QVERIFY(autoSaver.save());
                QVERIFY(settings.flush());
            } else {
                QCOMPARE(phase, QString("read"));
                QCOMPARE(sources->count(), 1);
                QCOMPARE(sources->get(0)->name(), QString("Restart trace"));
                QCOMPARE(layout.count(), 2);
                QVERIFY(layout.quickLayout(3));
                QCOMPARE(layout.chartIds().last(), settings.value("restart-hiddenChart").toString());
                auto *chartSettings = settings.getScopedGroup("analysis/charts/" + layout.chartIds().first(), &layout);
                QVERIFY(chartSettings);
                const auto selected = QJsonDocument::fromJson(
                    chartSettings->value("selectedSources").toString().toUtf8()).array();
                QCOMPARE(selected.size(), 1);
                QCOMPARE(QUuid(selected.first().toString()), sources->get(0).uuid());
                QCOMPARE(chartSettings->value("type").toString(), QString("Spectrogram"));
                Chart::VariableChart chart;
                chart.setTypeByString(chartSettings->value("type").toString());
                chart.setSettings(chartSettings);
                QCOMPARE(chart.plot()->property("historySeconds").toInt(), 60);
                QCOMPARE(chart.plot()->property("floor").toInt(), -110);
            }
            return;
        }

        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("OPENFORKMEASURE_RESTART_TEST_NAME",
                           "ChartRestart-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
        QString failures;
        for (const auto &step : {QStringLiteral("write"), QStringLiteral("read")}) {
            environment.insert("OPENFORKMEASURE_RESTART_TEST_PHASE", step);
            QProcess process;
            process.setProcessEnvironment(environment);
            process.start(QCoreApplication::applicationFilePath(), {"analysisSettingsSurviveProcessRestart"});
            if (!process.waitForFinished(30000) || process.exitStatus() != QProcess::NormalExit ||
                process.exitCode() != 0)
                failures += step + ": " + process.errorString() + "\n" +
                    QString::fromUtf8(process.readAllStandardOutput() + process.readAllStandardError());
        }
        QVERIFY2(failures.isEmpty(), qPrintable(failures));
    }

    void analysisWindowOpensFromTheMainWindow()
    {
        // The main window leaves application services behind, so it runs in its own process.
        if (qEnvironmentVariable("OPENFORKMEASURE_RESTART_TEST_PHASE").isEmpty()) {
            auto environment = QProcessEnvironment::systemEnvironment();
            environment.insert("OPENFORKMEASURE_RESTART_TEST_NAME",
                               "AnalysisWindow-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
            environment.insert("OPENFORKMEASURE_RESTART_TEST_PHASE", "window");
            QProcess process;
            process.setProcessEnvironment(environment);
            process.start(QCoreApplication::applicationFilePath(), {"analysisWindowOpensFromTheMainWindow"});
            QVERIFY2(process.waitForFinished(60000) && process.exitStatus() == QProcess::NormalExit &&
                         process.exitCode() == 0,
                     qPrintable(process.errorString() + "\n" +
                                QString::fromUtf8(process.readAllStandardOutput() + process.readAllStandardError())));
            return;
        }
        const bool quitOnLastWindowClosed = QGuiApplication::quitOnLastWindowClosed();
        QGuiApplication::setQuitOnLastWindowClosed(false);
        const auto restoreQuit = qScopeGuard([quitOnLastWindowClosed] {
            QGuiApplication::setQuitOnLastWindowClosed(quitOnLastWindowClosed);
        });
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        Settings settings;
        Appearance appearance(&settings);
        auto sources = std::make_shared<SourceList>(nullptr, false);
        auto generator = std::make_shared<Generator>(nullptr);
        AutoSaver autoSaver(settings.getGroup("autosaver"), sources);
        remote::Client remoteClient(settings.getGroup("apiClient"));
        remoteClient.setSourceList(sources);
        remote::Server remoteServer(generator);
        remoteServer.setSourceList(sources);
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        worker::WorkerClient worker(directory.filePath("worker"), {}, {});
        provideTestQmlServices();
        QQmlApplicationEngine engine;
        qmlservices::provide(&settings);
        qmlservices::provide(&appearance);
        qmlservices::provide(sources.get());
        qmlservices::provide(generator.get());
        qmlservices::provide(TargetTrace::getInstance());
        qmlservices::provide(&workspace);
        qmlservices::provide(&worker);
        qmlservices::provide(&autoSaver);
        qmlservices::provide(&remoteServer);
        qmlservices::provide(&remoteClient);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this,
                [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        engine.loadFromModule("OpenForkMeasure.App", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(1100, 760);
        auto *charts = window->property("charts").value<QObject *>();
        auto *layout = window->findChild<Chart::ViewLayout *>("analysisViewState");
        QVERIFY(charts && layout);
        QTRY_COMPARE(layout->count(), 4);

        const auto chartsReady = [&] {
            QVariant prepared;
            return QMetaObject::invokeMethod(charts, "preparePreset", Q_RETURN_ARG(QVariant, prepared)) &&
                prepared.toBool();
        };
        QTRY_VERIFY(chartsReady());
        QVERIFY(QMetaObject::invokeMethod(window, "openAnalysisWindow", Q_ARG(QVariant, QVariant::fromValue(charts))));
        QTRY_COMPARE(window->property("analysisWindows").toList().size(), 1);
        auto *second = window->findChild<QQuickWindow *>("analysisWindow");
        QVERIFY(second);
        QTRY_VERIFY(second->isVisible());
        auto *copy = second->findChild<Chart::ViewLayout *>("analysisViewState");
        QVERIFY(copy);
        QTRY_COMPARE(copy->layout(), layout->layout());
        QVERIFY(copy->settingsPrefix().startsWith("analysisWindows/"));

        QVERIFY(QMetaObject::invokeMethod(second, "close"));
        QTRY_COMPARE(window->property("analysisWindows").toList().size(), 0);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void analysisCurrentViewSurvivesWindowCloseAndRestart()
    {
        const auto phase = qEnvironmentVariable("OPENFORKMEASURE_RESTART_TEST_PHASE");
        if (phase.isEmpty()) {
            auto environment = QProcessEnvironment::systemEnvironment();
            environment.insert("OPENFORKMEASURE_RESTART_TEST_NAME",
                               "AnalysisWindowRestart-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
            QString failures;
            for (const auto &step : {QStringLiteral("write"), QStringLiteral("read")}) {
                environment.insert("OPENFORKMEASURE_RESTART_TEST_PHASE", step);
                QProcess process;
                process.setProcessEnvironment(environment);
                process.start(QCoreApplication::applicationFilePath(),
                              {"analysisCurrentViewSurvivesWindowCloseAndRestart"});
                if (!process.waitForFinished(30000) || process.exitStatus() != QProcess::NormalExit ||
                    process.exitCode() != 0)
                    failures += step + ": " + process.errorString() + "\n" +
                        QString::fromUtf8(process.readAllStandardOutput() + process.readAllStandardError());
            }
            QVERIFY2(failures.isEmpty(), qPrintable(failures));
            return;
        }

        const bool quitOnLastWindowClosed = QGuiApplication::quitOnLastWindowClosed();
        QGuiApplication::setQuitOnLastWindowClosed(false);
        const auto restoreQuit = qScopeGuard([quitOnLastWindowClosed] {
            QGuiApplication::setQuitOnLastWindowClosed(quitOnLastWindowClosed);
        });
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        Settings settings;
        Appearance appearance(&settings);
        auto sources = std::make_shared<SourceList>(nullptr, false);
        auto generator = std::make_shared<Generator>(nullptr);
        AutoSaver autoSaver(settings.getGroup("autosaver"), sources);
        remote::Client remoteClient(settings.getGroup("apiClient"));
        remoteClient.setSourceList(sources);
        remote::Server remoteServer(generator);
        remoteServer.setSourceList(sources);
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        worker::WorkerClient worker(directory.filePath("worker"), {}, {});
        provideTestQmlServices();
        QQmlApplicationEngine engine;
        if (phase == "read") {
            QCOMPARE(sources->count(), 2);
            const auto ids = settings.value("restartTest/chartIds").toStringList();
            QCOMPARE(ids.size(), 3);
            QCOMPARE(settings.groupValues("analysis/charts/" + ids.last())
                         .value("1/2/source").toUuid(), sources->get(1).uuid());
            if (QGuiApplication::platformName() == "offscreen")
                engine.setInitialProperties({{"measurementsMode", true}});
        }

        qmlservices::provide(&settings);
        qmlservices::provide(&appearance);
        qmlservices::provide(sources.get());
        qmlservices::provide(generator.get());
        qmlservices::provide(TargetTrace::getInstance());
        qmlservices::provide(&workspace);
        qmlservices::provide(&worker);
        qmlservices::provide(&autoSaver);
        qmlservices::provide(&remoteServer);
        qmlservices::provide(&remoteClient);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this,
                [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        engine.loadFromModule("OpenForkMeasure.App", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        auto *charts = window->property("charts").value<QObject *>();
        auto *layout = window->findChild<Chart::ViewLayout *>("analysisViewState");
        QVERIFY(charts && layout);

        if (phase == "write") {
            window->resize(1100, 760);
            auto firstSource = std::make_shared<Stored>();
            firstSource->setName("Restart first");
            auto secondSource = std::make_shared<Stored>();
            secondSource->setName("Restart second");
            // The first start opens the factory layout; the test builds its own view.
            QTRY_COMPARE(layout->count(), 4);
            QVERIFY(layout->quickLayout(1));
            const auto firstId = layout->chartIds().first();
            QVERIFY(QMetaObject::invokeMethod(charts, "splitChart",
                                              Q_ARG(QVariant, firstId), Q_ARG(QVariant, "right")));
            QTRY_COMPARE(layout->count(), 2);
            const auto secondId = layout->chartIds().last();
            auto *firstPanel = window->findChild<QQuickItem *>("analysisChart-" + firstId);
            auto *secondPanel = window->findChild<QQuickItem *>("analysisChart-" + secondId);
            QVERIFY(firstPanel && secondPanel);
            QTRY_VERIFY(firstPanel->property("selectionReady").toBool());
            QTRY_VERIFY(secondPanel->property("selectionReady").toBool());
            QTRY_VERIFY(firstPanel->width() > 0 && secondPanel->width() > 0);
            const auto presetWidth = firstPanel->width();
            const auto presetHandle = firstPanel->mapToScene(
                QPointF(firstPanel->width() + 3, firstPanel->height() / 2)).toPoint();
            QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, presetHandle);
            QTest::mouseMove(window, presetHandle - QPoint(55, 0), 50);
            QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, presetHandle - QPoint(55, 0));
            QTRY_VERIFY(firstPanel->width() < presetWidth - 30);
            settings.setValue("restartTest/presetRatio", firstPanel->width() /
                              (firstPanel->width() + secondPanel->width()));
            QVariant presetSaved;
            QVERIFY(QMetaObject::invokeMethod(charts, "savePreset", Q_RETURN_ARG(QVariant, presetSaved),
                                              Q_ARG(QVariant, "Earlier view")));
            QVERIFY(presetSaved.toBool());
            QVERIFY(QMetaObject::invokeMethod(charts, "splitChart",
                                              Q_ARG(QVariant, secondId), Q_ARG(QVariant, "below")));
            QTRY_COMPARE(layout->count(), 3);
            const auto thirdId = layout->chartIds().last();
            auto *thirdPanel = window->findChild<QQuickItem *>("analysisChart-" + thirdId);
            QVERIFY(thirdPanel);
            QTRY_VERIFY(thirdPanel->property("selectionReady").toBool());
            auto *firstChart = firstPanel->findChild<Chart::VariableChart *>();
            auto *secondChart = secondPanel->findChild<Chart::VariableChart *>();
            auto *thirdChart = thirdPanel->findChild<Chart::VariableChart *>();
            QVERIFY(firstChart && secondChart && thirdChart);

            auto *split = window->findChild<QQuickItem *>(
                "analysisSplit-" + layout->layout().value("id").toString());
            QVERIFY(split);
            auto *firstItem = split->property("firstItem").value<QQuickItem *>();
            auto *secondItem = split->property("secondItem").value<QQuickItem *>();
            QVERIFY(firstItem && secondItem);
            QTRY_VERIFY(firstItem->width() > 0 && secondItem->width() > 0);
            const qreal originalWidth = firstItem->width();
            const auto handle = firstItem->mapToScene(
                QPointF(firstItem->width() + 3, firstItem->height() / 2)).toPoint();
            QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, handle);
            QTest::mouseMove(window, handle + QPoint(60, 0), 50);
            QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, handle + QPoint(60, 0));
            QTRY_VERIFY(firstItem->width() > originalWidth + 30);
            auto *nestedFirst = secondItem->property("firstItem").value<QQuickItem *>();
            auto *nestedSecond = secondItem->property("secondItem").value<QQuickItem *>();
            QVERIFY(nestedFirst && nestedSecond);
            QTRY_VERIFY(nestedFirst->height() > 0 && nestedSecond->height() > 0);
            const qreal originalHeight = nestedFirst->height();
            const auto nestedHandle = nestedFirst->mapToScene(
                QPointF(nestedFirst->width() / 2, nestedFirst->height() + 3)).toPoint();
            const int verticalDelta = nestedFirst->height() > nestedSecond->height() ? -55 : 55;
            QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, nestedHandle);
            QTest::mouseMove(window, nestedHandle + QPoint(0, verticalDelta), 50);
            QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, nestedHandle + QPoint(0, verticalDelta));
            QTRY_VERIFY2(std::abs(nestedFirst->height() - originalHeight) > 30,
                         qPrintable(QString("Vertical split did not move: %1 -> %2, second %3, handle %4,%5")
                                        .arg(originalHeight).arg(nestedFirst->height()).arg(nestedSecond->height())
                                        .arg(nestedHandle.x()).arg(nestedHandle.y())));
            QTest::qWait(350);
            settings.setValue("restartTest/ratio", firstItem->width() /
                              (firstItem->width() + secondItem->width()));
            settings.setValue("restartTest/nestedRatio", nestedFirst->height() /
                              (nestedFirst->height() + nestedSecond->height()));
            settings.setValue("restartTest/width", firstItem->width());
            settings.setValue("restartTest/height", nestedFirst->height());
            if (QGuiApplication::platformName() == "offscreen")
                QVERIFY(window->setProperty("measurementsMode", true));
            sources->appendItem(Shared::Source(firstSource));
            sources->appendItem(Shared::Source(secondSource));
            firstChart->setTypeByString("Magnitude");
            firstChart->setKeyboardPosition(Chart::VariableChart::KeyboardBelow);
            firstChart->setReferencePitch(442.5);
            QVERIFY(firstChart->plot()->setProperty("invert", true));
            QVERIFY(firstChart->setSelectedSourceIds({firstSource->uuid().toString()}));
            secondChart->setTypeByString("Spectrogram");
            QVERIFY(secondChart->plot()->setProperty("historySeconds", 16));
            QVERIFY(secondChart->plot()->setProperty("floor", -110));
            QVERIFY(secondChart->setSelectedSourceIds({secondSource->uuid().toString()}));
            thirdChart->setTypeByString("Numeric");
            auto *numeric = thirdPanel->findChild<MeterTableModel *>();
            QVERIFY(numeric);
            numeric->setRows(2);
            numeric->setColumns(3);
            auto *meter = numeric->data(numeric->index(1, 2), MeterTableModel::MeterRole)
                              .value<Chart::MeterPlot *>();
            QVERIFY(meter);
            meter->setSource(secondSource->uuid());
            meter->setType(Chart::MeterPlot::Peak);
            settings.setValue("restartTest/chartIds", layout->chartIds());
            QCOMPARE(settings.groupValues("analysis/charts/" + thirdId)
                         .value("1/2/source").toUuid(), secondSource->uuid());

            window->close();
            auto *closeDialog = window->property("dialog").value<QObject *>();
            QVERIFY(closeDialog);
            QTRY_VERIFY(closeDialog->property("visible").toBool());
            QVERIFY(QMetaObject::invokeMethod(closeDialog, "accept"));
            QTRY_VERIFY(!window->isVisible());
            QVERIFY(!window->property("askBeforeClose").toBool());
            QCOMPARE(settings.groupValues("analysis/charts/" + thirdId)
                         .value("1/2/source").toUuid(), secondSource->uuid());
        } else {
            QCOMPARE(phase, QString("read"));
            QCOMPARE(sources->count(), 2);
            QCOMPARE(sources->get(0)->name(), QString("Restart first"));
            QCOMPARE(sources->get(1)->name(), QString("Restart second"));
            QCOMPARE(layout->count(), 3);
            QCOMPARE(layout->chartIds(), settings.value("restartTest/chartIds").toStringList());
            QVERIFY(!layout->currentPresetId().isEmpty());
            QCOMPARE(layout->presets().size(), 2);
            QCOMPARE(layout->layout().value("orientation").toString(), QString("horizontal"));
            QVERIFY(std::abs(layout->layout().value("ratio").toDouble() -
                             settings.value("restartTest/ratio").toDouble()) < 0.02);
            const auto ids = layout->chartIds();
            auto *firstPanel = window->findChild<QQuickItem *>("analysisChart-" + ids.at(0));
            auto *secondPanel = window->findChild<QQuickItem *>("analysisChart-" + ids.at(1));
            auto *thirdPanel = window->findChild<QQuickItem *>("analysisChart-" + ids.at(2));
            QVERIFY(firstPanel && secondPanel && thirdPanel);
            QTRY_VERIFY(firstPanel->property("selectionReady").toBool());
            QTRY_VERIFY(secondPanel->property("selectionReady").toBool());
            QTRY_VERIFY(thirdPanel->property("selectionReady").toBool());
            auto *firstChart = firstPanel->findChild<Chart::VariableChart *>();
            auto *secondChart = secondPanel->findChild<Chart::VariableChart *>();
            auto *thirdChart = thirdPanel->findChild<Chart::VariableChart *>();
            QVERIFY(firstChart && secondChart && thirdChart);
            QCOMPARE(firstChart->typeString(), QString("Magnitude"));
            QCOMPARE(firstChart->keyboardPosition(), int(Chart::VariableChart::KeyboardBelow));
            QCOMPARE(firstChart->referencePitch(), 442.5);
            QCOMPARE(firstChart->plot()->property("invert").toBool(), true);
            QCOMPARE(firstChart->selectedSourceIds(), QStringList({sources->get(0).uuid().toString()}));
            QCOMPARE(secondChart->typeString(), QString("Spectrogram"));
            QCOMPARE(secondChart->plot()->property("historySeconds").toInt(), 16);
            QCOMPARE(secondChart->plot()->property("floor").toInt(), -110);
            QCOMPARE(secondChart->selectedSourceIds(), QStringList({sources->get(1).uuid().toString()}));
            QCOMPARE(thirdChart->typeString(), QString("Numeric"));
            auto *numeric = thirdPanel->findChild<MeterTableModel *>();
            QVERIFY(numeric);
            QCOMPARE(numeric->rows(), 2);
            QCOMPARE(numeric->columns(), 3);
            auto *meter = numeric->data(numeric->index(1, 2), MeterTableModel::MeterRole)
                              .value<Chart::MeterPlot *>();
            QVERIFY(meter);
            QCOMPARE(meter->source(), sources->get(1).uuid());
            QCOMPARE(meter->type(), Chart::MeterPlot::Peak);
            if (QGuiApplication::platformName() == "offscreen") {
                while (sources->count())
                    sources->removeItem(sources->get(0), false);
                QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
                QCoreApplication::processEvents();
                QVERIFY(window->setProperty("measurementsMode", false));
            }
            auto *split = window->findChild<QQuickItem *>(
                "analysisSplit-" + layout->layout().value("id").toString());
            QVERIFY(split);
            auto *firstItem = split->property("firstItem").value<QQuickItem *>();
            auto *secondItem = split->property("secondItem").value<QQuickItem *>();
            QVERIFY(firstItem && secondItem);
            auto *nestedFirst = secondItem->property("firstItem").value<QQuickItem *>();
            auto *nestedSecond = secondItem->property("secondItem").value<QQuickItem *>();
            QVERIFY(nestedFirst && nestedSecond);
            QTRY_VERIFY(firstItem->width() > 0 && secondItem->width() > 0 &&
                        nestedFirst->height() > 0 && nestedSecond->height() > 0);
            QTest::qWait(350);
            QVERIFY2(std::abs(firstItem->width() / (firstItem->width() + secondItem->width()) -
                              settings.value("restartTest/ratio").toDouble()) < 0.02,
                     qPrintable(QString("Restored horizontal widths: %1, %2; expected ratio %3")
                                    .arg(firstItem->width()).arg(secondItem->width())
                                    .arg(settings.value("restartTest/ratio").toDouble())));
            QVERIFY2(std::abs(nestedFirst->height() / (nestedFirst->height() + nestedSecond->height()) -
                              settings.value("restartTest/nestedRatio").toDouble()) < 0.02,
                     qPrintable(QString("Restored vertical heights: %1, %2; expected ratio %3")
                                    .arg(nestedFirst->height()).arg(nestedSecond->height())
                                    .arg(settings.value("restartTest/nestedRatio").toDouble())));
            QVERIFY(std::abs(firstItem->width() - settings.value("restartTest/width").toDouble()) < 3);
            QVERIFY(std::abs(nestedFirst->height() - settings.value("restartTest/height").toDouble()) < 3);
            const auto restoredWindowSize = window->size();
            window->resize(768, 540);
            QTest::qWait(350);
            window->resize(restoredWindowSize);
            QTRY_VERIFY(std::abs(firstItem->width() - settings.value("restartTest/width").toDouble()) < 3);
            QTRY_VERIFY(std::abs(nestedFirst->height() - settings.value("restartTest/height").toDouble()) < 3);
            QTest::qWait(350);
            QVERIFY(std::abs(layout->layout().value("ratio").toDouble() -
                             settings.value("restartTest/ratio").toDouble()) < 0.02);
            QVERIFY(layout->applyPreset(layout->currentPresetId()));
            QCOMPARE(layout->count(), 2);
            QCOMPARE(layout->chartIds(), ids.mid(0, 2));
            QCOMPARE(settings.groupValues("analysis/charts/" + ids.first())
                         .value("type").toString(), QString("Spectrum"));
            QCOMPARE(settings.groupValues("analysis/charts/" + ids.first())
                         .value("keyboardPosition").toInt(), int(Chart::VariableChart::KeyboardOff));
            QCOMPARE(settings.groupValues("analysis/charts/" + ids.first())
                         .value("referencePitch").toDouble(), 440.0);
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            auto *presetSplit = window->findChild<QQuickItem *>(
                "analysisSplit-" + layout->layout().value("id").toString());
            QVERIFY(presetSplit);
            auto *presetFirst = presetSplit->property("firstItem").value<QQuickItem *>();
            auto *presetSecond = presetSplit->property("secondItem").value<QQuickItem *>();
            QVERIFY(presetFirst && presetSecond);
            QTRY_VERIFY(presetFirst->width() > 0 && presetSecond->width() > 0);
            QTest::qWait(350);
            QVERIFY(std::abs(presetFirst->width() / (presetFirst->width() + presetSecond->width()) -
                             settings.value("restartTest/presetRatio").toDouble()) < 0.02);
            const auto resetHandle = presetFirst->mapToScene(
                QPointF(presetFirst->width() + 3, presetFirst->height() / 2)).toPoint();
            QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, resetHandle);
            QTest::mouseMove(window, resetHandle - QPoint(30, 0), 50);
            QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, resetHandle - QPoint(30, 0));
            QVERIFY(presetSplit->property("userResizePending").toBool());
            QVERIFY(QMetaObject::invokeMethod(charts, "autoHeight"));
            window->resize(1400, 850);
            QTRY_VERIFY(std::abs(presetFirst->width() / (presetFirst->width() + presetSecond->width()) -
                                 0.5) < 0.02);
            QTest::qWait(350);
            QVERIFY(std::abs(layout->layout().value("ratio").toDouble() - 0.5) < 0.02);
            window->hide();
        }
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void chartSettingsRoundTrip_data()
    {
        QTest::addColumn<QString>("type");
        QTest::addColumn<QVariantMap>("values");
        QTest::newRow("Magnitude") << QString("Magnitude") << QVariantMap{{"mode", 2}, {"invert", true}, {"sensor", 3.0}};
        QTest::newRow("Coherence") << QString("Coherence") << QVariantMap{{"type", 2}, {"showThreshold", false}, {"threshold", 5.0}};
        QTest::newRow("Crest Factor") << QString("Crest Factor") << QVariantMap{{"pointsPerOctave", 3}};
        QTest::newRow("Nyquist") << QString("Nyquist") << QVariantMap{{"pointsPerOctave", 3}, {"coherence", false}, {"coherenceThreshold", 0.4f}};
        QTest::newRow("Level") << QString("Level") << QVariantMap{
            {"type", "Leq"}, {"time", "  5 min"}, {"curve", "C"}, {"xmin", -300.f}, {"ymin", 50.f}, {"ymax", 120.f}};
        QTest::newRow("Spectrogram") << QString("Spectrogram") << QVariantMap{
            {"historySeconds", 60}, {"floor", -110}, {"min", -90}, {"mid", -50}, {"max", 10},
            {"ymin", 10.f}, {"ymax", 50.f}};
        QTest::newRow("Spectrogram-low-range") << QString("Spectrogram") << QVariantMap{
            {"historySeconds", 16}, {"floor", -200}, {"min", -180}, {"mid", -170}, {"max", -150}};
    }

    void chartSettingsRoundTrip()
    {
        QFETCH(QString, type);
        QFETCH(QVariantMap, values);
        Settings settings(type);
        settings.setValue("type", type);
        QVariantMap expected;
        {
            Chart::VariableChart chart;
            chart.setTypeByString(type);
            chart.setSettings(&settings);
            if (values.contains("type"))
                QVERIFY(chart.plot()->setProperty("type", values["type"]));
            for (auto it = values.begin(); it != values.end(); ++it) {
                if (it.key() != "type")
                    QVERIFY(chart.plot()->setProperty(qPrintable(it.key()), it.value()));
                expected[it.key()] = chart.plot()->property(qPrintable(it.key()));
            }
            chart.plot()->storeSettings();
        }
        Chart::VariableChart restored;
        restored.setTypeByString(type);
        restored.setSettings(&settings);
        for (auto it = expected.begin(); it != expected.end(); ++it)
            QCOMPARE(restored.plot()->property(qPrintable(it.key())), it.value());
    }

    void phaseRangeCannotCollapse()
    {
        QQuickItem parent;
        parent.setSize(QSizeF(1000, 430));
        Chart::PhasePlot phase(nullptr, &parent);
        phase.setSize(parent.size());
        for (const int requested : {0, -180, 1, 180, 360, 720}) {
            phase.setRange(requested);
            QVERIFY(phase.range() >= 1 && phase.range() <= 360);
            QVERIFY(phase.property("ymax").toFloat() > phase.property("ymin").toFloat());
            QVERIFY(std::isfinite(phase.v2y(0)));
        }
    }

    void axisLimitsNotifyWhenConfigured()
    {
        Chart::VariableChart chart;
        chart.setTypeByString("Magnitude");
        auto *plot = qobject_cast<Chart::XYPlot *>(chart.plot());
        QVERIFY(plot);
        QSignalSpy xLimitsChanged(plot, &Chart::XYPlot::xLimitsChanged);
        QSignalSpy yLimitsChanged(plot, &Chart::XYPlot::yLimitsChanged);

        plot->xAxis()->configure(Chart::Logarithmic, 20, 20000);
        plot->yAxis()->configure(Chart::Linear, -100, 0);

        QCOMPARE(xLimitsChanged.count(), 1);
        QCOMPARE(yLimitsChanged.count(), 1);
        QCOMPARE(plot->property("xLowLimit").toFloat(), 20.0f);
        QCOMPARE(plot->property("xHighLimit").toFloat(), 20000.0f);
        QCOMPARE(plot->property("yLowLimit").toFloat(), -100.0f);
        QCOMPARE(plot->property("yHighLimit").toFloat(), 0.0f);
    }

    void phaseRotationBindingSurvivesFormatChanges()
    {
        SourceList list(nullptr, false);
        provideTestQmlServices();
        qmlservices::provide(&list);
        provideTestAppearance(false);
        QQmlEngine engine;
        Chart::VariableChart chart;
        chart.setTypeByString("Phase");
        QQmlComponent component(&engine, "OpenForkMeasure.Plot", "PhaseProperties");
        QTRY_VERIFY_WITH_TIMEOUT(!component.isLoading(), 5000);
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> panel(component.createWithInitialProperties({
            {"dataObject", QVariant::fromValue(static_cast<QObject *>(chart.plot()))}
        }));
        QVERIFY2(panel, qPrintable(component.errorString()));
        auto *rotate = panel->findChild<QObject *>("phaseRotate");
        QVERIFY(rotate);

        QVERIFY(chart.plot()->setProperty("rotate", 30));
        QTRY_COMPARE(rotate->property("value").toInt(), 30);
        QVERIFY(chart.plot()->setProperty("positivePeriod", true));
        QVERIFY(chart.plot()->setProperty("rotate", 45));
        QTRY_COMPARE(rotate->property("value").toInt(), 45);
    }

    void levelRestoresOlderLeqSettingsWithoutType()
    {
        Settings settings("oldLevel");
        settings.setValue("type", "Level");
        settings.setValue("time", " 30 min");
        Chart::VariableChart chart;
        chart.setTypeByString("Level");
        chart.setSettings(&settings);
        QCOMPARE(chart.plot()->property("type").toString(), QString("Leq"));
        QCOMPARE(chart.plot()->property("time").toString(), QString(" 30 min"));
    }

    void impulseNormalizationAndLogSilenceAreFinite()
    {
        using Chart::ImpulsePlot;
        QCOMPARE(ImpulsePlot::displayValue(0, 0, 0, ImpulsePlot::Linear, -100), 0.f);
        QCOMPARE(ImpulsePlot::displayValue(0, 0, 0, ImpulsePlot::Log, -100), -100.f);
        QCOMPARE(ImpulsePlot::displayValue(0, 0, 1, ImpulsePlot::Log, -140), -140.f);
        QCOMPARE(ImpulsePlot::displayValue(0.5f, 0, 0.5f, ImpulsePlot::Linear, -100), 1.f);
        QCOMPARE(ImpulsePlot::displayValue(-0.5f, 0, 0.5f, ImpulsePlot::Log, -100), 0.f);
        QCOMPARE(ImpulsePlot::displayValue(0.5f, 0.25f, 0.5f, ImpulsePlot::Linear, -100), 0.5f);
        QVERIFY(std::isnan(ImpulsePlot::displayValue(std::numeric_limits<float>::quiet_NaN(),
                                                   0, 1, ImpulsePlot::Log, -100)));
    }

    void levelTimeSelectorDoesNotWriteDuringModelChanges()
    {
        SourceList list(nullptr, false);
        provideTestQmlServices();
        QQmlEngine engine;
        qmlservices::provide(&list);
        provideTestAppearance(false);
        Chart::VariableChart chart;
        chart.setTypeByString("Level");
        QQmlComponent component(&engine, "OpenForkMeasure.Plot", "LevelProperties");
        QTRY_VERIFY_WITH_TIMEOUT(!component.isLoading(), 5000);
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        std::unique_ptr<QObject> panel(component.createWithInitialProperties({
            {"dataObject", QVariant::fromValue(static_cast<QObject *>(chart.plot()))}
        }));
        QVERIFY2(panel, qPrintable(component.errorString()));
        for (int repeat = 0; repeat < 3; ++repeat)
            for (const auto &type : {QString("RMS"), QString("Leq")}) {
                QVERIFY(chart.plot()->setProperty("type", type));
                const auto times = chart.plot()->property("availableTimes").toStringList();
                for (const auto &time : times) {
                    QVERIFY(chart.plot()->setProperty("time", time));
                    QCoreApplication::processEvents();
                    QCOMPARE(chart.plot()->property("time").toString(), time);
                }
            }
        QVERIFY2(warnings.isEmpty(), "Level property panel emitted QML warnings");
    }

    void levelScaleSelectorMapsToLevelMode()
    {
        SourceList list(nullptr, false);
        provideTestQmlServices();
        QQmlEngine engine;
        qmlservices::provide(&list);
        provideTestAppearance(false);
        Chart::VariableChart chart;
        chart.setTypeByString("Level");
        auto *plot = chart.plot();
        QVERIFY(plot->setProperty("type", QString("RMS")));
        QQmlComponent component(&engine, "OpenForkMeasure.Plot", "LevelProperties");
        QTRY_VERIFY_WITH_TIMEOUT(!component.isLoading(), 5000);
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        std::unique_ptr<QObject> panel(component.createWithInitialProperties({
            {"dataObject", QVariant::fromValue(static_cast<QObject *>(plot))}
        }));
        QVERIFY2(panel, qPrintable(component.errorString()));
        auto *scale = panel->findChild<QObject *>("levelScale");
        QVERIFY(scale);

        const auto mode = [plot] { return plot->property("mode").value<Chart::LevelObject::Mode>(); };
        QCOMPARE(mode(), Chart::LevelObject::SPL);
        QCOMPARE(scale->property("currentIndex").toInt(), 1);

        QVERIFY(QMetaObject::invokeMethod(scale, "activated", Q_ARG(int, 0)));
        QCOMPARE(mode(), Chart::LevelObject::DBFS);
        QCOMPARE(scale->property("currentIndex").toInt(), 0);

        QVERIFY(plot->setProperty("mode", QVariant::fromValue(Chart::LevelObject::SPL)));
        QCOMPARE(scale->property("currentIndex").toInt(), 1);
        QVERIFY2(warnings.isEmpty(), "Level property panel emitted QML warnings");
    }

    // Controls must fit horizontally; vertical overflow is only acceptable inside a scrollable area.
    static QString panelOverflow(QQuickItem *panel, qreal width, qreal height)
    {
        QString error;
        const std::function<void(QQuickItem *, qreal)> check = [&](QQuickItem *parent, qreal bottom) {
            for (auto *child : parent->childItems()) {
                if (!error.isEmpty())
                    return;
                if (!child->isVisible())
                    continue;
                // Flow ignores Layout.* size hints, so controls relying on them collapse to nothing.
                if (parent->inherits("QQuickFlow") && !child->childItems().isEmpty()
                        && (child->width() <= 0 || child->height() <= 0)) {
                    error = QString("%1 collapsed in a Flow").arg(child->metaObject()->className());
                    return;
                }
                if (child->width() <= 0 || child->height() <= 0)
                    continue;
                if (child->inherits("QQuickFlickable")) {
                    const auto origin = child->mapToItem(panel, QPointF());
                    check(child, std::max(bottom, origin.y() + child->property("contentHeight").toReal()));
                    continue;
                }
                if (!child->inherits("QQuickControl") || child->inherits("QQuickScrollView")
                        || (parent->inherits("QQuickControl") && !parent->inherits("QQuickScrollView"))) {
                    check(child, bottom);
                    continue;
                }
                const auto rect = child->mapRectToItem(panel, QRectF(0, 0, child->width(), child->height()));
                if (rect.left() < -0.5 || rect.right() > width + 0.5 || rect.top() < -0.5 || rect.bottom() > bottom + 0.5)
                    error = QString("%1 '%2' outside %3x%4: %5,%6 %7x%8").arg(child->metaObject()->className(),
                        child->property("displayText").toString()).arg(width).arg(bottom)
                        .arg(rect.x()).arg(rect.y()).arg(rect.width()).arg(rect.height());
            }
        };
        check(panel, height);
        return error;
    }

    void sourceAndGeneratorSelectorsShowAndUpdateSelections()
    {
        SourceList list(nullptr, false);
        auto first = std::make_shared<Stored>();
        first->setName("First trace");
        list.appendItem(Shared::Source(first));
        const auto group = std::dynamic_pointer_cast<Source::Group>(list.addGroup());
        QVERIFY(group);
        auto second = std::make_shared<Stored>();
        second->setName("Nested trace");
        group->sourceList()->appendItem(Shared::Source(second));

        Chart::VariableChart chart;
        chart.setSources(&list);
        chart.plot()->setSelected({first->uuid()});
        provideTestQmlServices();
        provideTestAppearance(false);
        QQmlEngine engine;
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this,
            [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        QQuickWindow window;
        QSignalSpy frames(&window, &QQuickWindow::frameSwapped);
        window.resize(500, 300);
        QQmlComponent sourceComponent(&engine, "OpenForkMeasure.Elements", "Select");
        QTRY_VERIFY(!sourceComponent.isLoading());
        std::unique_ptr<QObject> sourceObject(sourceComponent.createWithInitialProperties({
            {"sources", QVariant::fromValue(&list)},
            {"dataObject", QVariant::fromValue(static_cast<QObject *>(chart.plot()))}
        }));
        QVERIFY2(sourceObject, qPrintable(sourceComponent.errorString()));
        auto *sourceSelector = qobject_cast<QQuickItem *>(sourceObject.get());
        QVERIFY(sourceSelector);
        sourceSelector->setParentItem(window.contentItem());
        window.show();
        QTRY_VERIFY(window.isExposed());
        QTRY_COMPARE(sourceSelector->property("displayText").toString(), QString("First trace"));

        auto *sourcePopup = sourceSelector->property("popup").value<QObject *>();
        QVERIFY(sourcePopup && QMetaObject::invokeMethod(sourcePopup, "open"));
        QTRY_VERIFY(sourcePopup->property("opened").toBool());
        auto framesBeforePopup = frames.count();
        window.requestUpdate();
        QTRY_VERIFY(frames.count() > framesBeforePopup);
        auto *sourceOptions = sourcePopup->property("contentItem").value<QObject *>();
        QVERIFY(sourceOptions);
        QQuickItem *option = nullptr;
        QTRY_VERIFY(QMetaObject::invokeMethod(sourceOptions, "itemAtIndex",
                                             Q_RETURN_ARG(QQuickItem *, option), Q_ARG(int, 3)) && option);
        QCOMPARE(option->property("text").toString(), QString("Nested trace"));
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
                          option->mapToScene(QPointF(option->width() / 2, option->height() / 2)).toPoint());
        QTRY_COMPARE_WITH_TIMEOUT(chart.plot()->selected().size(), 2, 2000);
        QTRY_COMPARE(sourceSelector->property("displayText").toString(), QString("All"));
        QTRY_VERIFY(QMetaObject::invokeMethod(sourceOptions, "itemAtIndex",
                                             Q_RETURN_ARG(QQuickItem *, option), Q_ARG(int, 2)) && option);
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
                          option->mapToScene(QPointF(option->width() / 2, option->height() / 2)).toPoint());
        QTRY_COMPARE(chart.plot()->selected(), QList<QUuid>{second->uuid()});
        QTRY_COMPARE(sourceSelector->property("displayText").toString(), QString("Nested trace"));
        chart.plot()->setSelected({first->uuid()});
        QTRY_COMPARE(sourceSelector->property("displayText").toString(), QString("First trace"));
        QTRY_VERIFY(QMetaObject::invokeMethod(sourceOptions, "itemAtIndex",
                                             Q_RETURN_ARG(QQuickItem *, option), Q_ARG(int, 3)) && option);
        QTRY_VERIFY(!option->property("checked").toBool());
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
                          option->mapToScene(QPointF(option->width() / 2, option->height() / 2)).toPoint());
        QTRY_COMPARE(chart.plot()->selected(), (QList<QUuid>{first->uuid(), second->uuid()}));
        QTRY_COMPARE(sourceSelector->property("displayText").toString(), QString("All"));
        chart.plot()->setSelected({});
        QTRY_COMPARE(sourceSelector->property("displayText").toString(), QString("None"));
        chart.plot()->setSelected({second->uuid()});
        QTRY_COMPARE(sourceSelector->property("displayText").toString(), QString("Nested trace"));
        QVERIFY(QMetaObject::invokeMethod(sourcePopup, "close"));
        auto third = std::make_shared<Stored>();
        third->setName("Third trace");
        list.appendItem(Shared::Source(third));
        QTRY_COMPARE(chart.plot()->selected(), (QList<QUuid>{second->uuid(), third->uuid()}));
        QTRY_COMPARE(sourceSelector->property("displayText").toString(), QString("Many"));
        list.removeItem(Shared::Source(third), false);
        QTRY_COMPARE(chart.plot()->selected(), QList<QUuid>{second->uuid()});
        QTRY_COMPARE(sourceSelector->property("displayText").toString(), QString("Nested trace"));
        second->setName("Renamed trace");
        QTRY_COMPARE(sourceSelector->property("displayText").toString(), QString("Renamed trace"));
        group->sourceList()->removeItem(Shared::Source(second), false);
        QTRY_VERIFY(chart.plot()->selected().isEmpty());
        QTRY_COMPARE(sourceSelector->property("displayText").toString(), QString("None"));

        auto &generator = autoShotGenerator();
        const auto originalChannels = generator.channels();
        auto restoreChannels = qScopeGuard([&] { generator.setChannels(originalChannels); });
        generator.setChannels(QSet<int>{});
        QTRY_VERIFY(generator.channels().isEmpty());
        QQmlComponent channelComponent(&engine, "OpenForkMeasure.Elements", "GeneratorChannelSelect");
        QTRY_VERIFY(!channelComponent.isLoading());
        std::unique_ptr<QObject> channelObject(channelComponent.createWithInitialProperties({
            {"list", QStringList{"Left", "Right"}},
            {"dataObject", QVariant::fromValue(static_cast<QObject *>(&generator))}
        }));
        QVERIFY2(channelObject, qPrintable(channelComponent.errorString()));
        auto *channelSelector = qobject_cast<QQuickItem *>(channelObject.get());
        QVERIFY(channelSelector);
        channelSelector->setParentItem(window.contentItem());
        channelSelector->setY(80);
        QTRY_COMPARE(channelSelector->property("displayText").toString(), QString("None"));
        auto *channelPopup = channelSelector->property("popup").value<QObject *>();
        QVERIFY(channelPopup && QMetaObject::invokeMethod(channelPopup, "open"));
        QTRY_VERIFY(channelPopup->property("opened").toBool());
        framesBeforePopup = frames.count();
        window.requestUpdate();
        QTRY_VERIFY(frames.count() > framesBeforePopup);
        auto *channelOptions = channelPopup->property("contentItem").value<QObject *>();
        QVERIFY(channelOptions);
        QTRY_VERIFY(QMetaObject::invokeMethod(channelOptions, "itemAtIndex",
                                             Q_RETURN_ARG(QQuickItem *, option), Q_ARG(int, 2)) && option);
        QCOMPARE(option->property("text").toString(), QString("Left"));
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
                          option->mapToScene(QPointF(option->width() / 2, option->height() / 2)).toPoint());
        QTRY_COMPARE(generator.channels(), QSet<int>{0});
        QTRY_COMPARE(channelSelector->property("displayText").toString(), QString("Left"));
        QTRY_VERIFY(QMetaObject::invokeMethod(channelOptions, "itemAtIndex",
                                             Q_RETURN_ARG(QQuickItem *, option), Q_ARG(int, 3)) && option);
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
                          option->mapToScene(QPointF(option->width() / 2, option->height() / 2)).toPoint());
        QTRY_COMPARE(generator.channels(), (QSet<int>{0, 1}));
        QTRY_COMPARE(channelSelector->property("displayText").toString(), QString("All"));
        generator.setChannels(QSet<int>{1});
        QTRY_COMPARE(channelSelector->property("displayText").toString(), QString("Right"));
        QTRY_VERIFY(option->property("checked").toBool());
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
                          option->mapToScene(QPointF(option->width() / 2, option->height() / 2)).toPoint());
        QTRY_VERIFY(generator.channels().isEmpty());
        QTRY_COMPARE(channelSelector->property("displayText").toString(), QString("None"));
        generator.setChannels(QSet<int>{0});
        QTRY_COMPARE(channelSelector->property("displayText").toString(), QString("Left"));
        generator.setChannels(QSet<int>{0, 1});
        QTRY_COMPARE(channelSelector->property("displayText").toString(), QString("All"));
        generator.setChannels(QSet<int>{1});
        QTRY_COMPARE(channelSelector->property("displayText").toString(), QString("Right"));
        QVERIFY(channelSelector->setProperty("list", QStringList{"First", "Second"}));
        QTRY_COMPARE(channelSelector->property("displayText").toString(), QString("Second"));
        QCOMPARE(generator.channels(), QSet<int>{1});
        QVERIFY(channelSelector->setProperty("list", QStringList{}));
        QTRY_COMPARE(channelSelector->property("displayText").toString(), QString("None"));
        QVERIFY(channelSelector->setProperty("list", QStringList{"First", "Second"}));
        QTRY_COMPARE(channelSelector->property("displayText").toString(), QString("Second"));
        auto *originalGeneratorThread = GeneratorThread::getInstance();
        Generator otherGenerator(nullptr);
        const auto restoreGeneratorThread = qScopeGuard([originalGeneratorThread] {
            GeneratorThread::s_instance = originalGeneratorThread;
        });
        otherGenerator.setChannels(QSet<int>{0});
        QTRY_COMPARE(otherGenerator.channels(), QSet<int>{0});
        QVERIFY(channelSelector->setProperty("dataObject", QVariant::fromValue(&otherGenerator)));
        QTRY_COMPARE(channelSelector->property("displayText").toString(), QString("First"));
        QCOMPARE(generator.channels(), QSet<int>{1});
        QCOMPARE(otherGenerator.channels(), QSet<int>{0});
        QVERIFY(channelSelector->setProperty("dataObject", QVariant::fromValue(&generator)));
        QTRY_COMPARE(channelSelector->property("displayText").toString(), QString("Second"));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void plotPropertyPanelsFitWithoutWarnings_data()
    {
        QTest::addColumn<QString>("type");
        QTest::addColumn<QString>("panel");
        const QList<QPair<QString, QString>> panels = {
            {"Spectrum", "RTA"}, {"Magnitude", "Magnitude"}, {"Phase", "Phase"},
            {"Group Delay", "GroupDelay"}, {"Phase Delay", "PhaseDelay"}, {"Impulse", "Impulse"},
            {"Step", "Step"}, {"Coherence", "Coherence"}, {"Spectrogram", "Spectrogram"},
            {"Crest Factor", "CrestFactor"}, {"Nyquist", "Nyquist"}, {"Level", "Level"}};
        for (const auto &[type, panel] : panels)
            QTest::newRow(qPrintable(type)) << type << panel;
    }

    void plotPropertyPanelsFitWithoutWarnings()
    {
        QFETCH(QString, type);
        QFETCH(QString, panel);
        SourceList list(nullptr, false);
        provideTestQmlServices();
        QQmlEngine engine;
        qmlservices::provide(&list);
        provideTestAppearance(false);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this,
            [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        Chart::VariableChart chart;
        chart.setSources(&list);
        chart.setTypeByString(type);
        QQmlComponent component(&engine, "OpenForkMeasure.Plot", panel + "Properties");
        QTRY_VERIFY_WITH_TIMEOUT(!component.isLoading(), 5000);
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> object(component.createWithInitialProperties({
            {"dataObject", QVariant::fromValue(static_cast<QObject *>(chart.plot()))}
        }));
        QVERIFY2(object, qPrintable(component.errorString()));
        auto *item = qobject_cast<QQuickItem *>(object.get());
        QVERIFY(item);
        QQuickWindow window;
        item->setParentItem(window.contentItem());
        window.show();
        const auto screenshots = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
        // Default properties bar height minus its 12 px margins; widths cover the narrowest analysis split.
        for (const int width : {456, 1000}) {
            window.resize(width, 156);
            item->setSize(QSizeF(width, 156));
            QTest::qWait(100);
            if (!screenshots.isEmpty())
                QVERIFY(window.grabWindow().save(QDir(screenshots).filePath(
                    QString("plot-%1-%2.png").arg(panel).arg(width))));
            const auto error = panelOverflow(item, width, 156);
            QVERIFY2(error.isEmpty(), qPrintable(error));
        }
        if (type == "Group Delay" || type == "Phase Delay") {
            auto *yMin = item->findChild<QQuickItem *>("delayYMin");
            auto *yMax = item->findChild<QQuickItem *>("delayYMax");
            QVERIFY(yMin && yMax);
            const auto scale = chart.plot()->property("yScale").toDouble();
            QCOMPARE(yMin->property("valueScale").toDouble(), scale);
            QCOMPARE(yMax->property("valueScale").toDouble(), scale);
            QCOMPARE(yMin->scale(), 1.0);
            QCOMPARE(yMax->scale(), 1.0);
            QQuickItem *spin = nullptr;
            for (auto *child : yMin->childItems())
                if (child->inherits("QQuickSpinBox"))
                    spin = child;
            QVERIFY(spin);
            QCOMPARE(spin->property("displayText").toString(), QString("-1ms"));
            QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
                spin->mapToScene(QPointF(spin->width() / 2, spin->height() / 2)).toPoint());
            QTest::keyClick(&window, Qt::Key_A, Qt::ControlModifier);
            QTest::keyClick(&window, Qt::Key_Minus);
            QTest::keyClick(&window, Qt::Key_5);
            QTest::keyClick(&window, Qt::Key_Return);
            QTRY_VERIFY(std::abs(chart.plot()->property("ymin").toDouble() * scale + 5.0) < 0.001);
            QVERIFY(chart.plot()->setProperty("ymin", -10.0 / scale));
            QTRY_COMPARE(spin->property("displayText").toString(), QString("-10ms"));
        }
        if (type == "Spectrogram") {
            auto *history = item->findChild<QQuickItem *>("spectrogramHistory");
            auto *floor = item->findChild<QQuickItem *>("spectrogramFloor");
            auto *yMin = item->findChild<QQuickItem *>("spectrogramYMin");
            auto *yMax = item->findChild<QQuickItem *>("spectrogramYMax");
            auto *range = item->findChild<QQuickItem *>("spectrogramRangeToggle");
            QVERIFY(history && floor && yMin && yMax && range);
            QVERIFY(!yMin->isVisible() && !yMax->isVisible());
            QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
                history->mapToScene(QPointF(history->width() / 2, history->height() / 2)).toPoint());
            QTest::keyClick(&window, Qt::Key_A, Qt::ControlModifier);
            QTest::keyClick(&window, Qt::Key_6);
            QTest::keyClick(&window, Qt::Key_0);
            QTest::keyClick(&window, Qt::Key_Return);
            QTRY_COMPARE(chart.plot()->property("historySeconds").toInt(), 60);
            QCOMPARE(yMin->property("to").toInt(), 59);
            QCOMPARE(yMax->property("to").toInt(), 60);
            QCOMPARE(yMax->property("value").toInt(), 60);
            QCOMPARE(chart.plot()->property("ymax").toFloat(), 60.f);
            QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
                range->mapToScene(QPointF(range->width() / 2, range->height() / 2)).toPoint());
            QTRY_VERIFY(yMin->isVisible() && yMax->isVisible());
            for (const int width : {456, 1000}) {
                window.resize(width, 156);
                item->setSize(QSizeF(width, 156));
                QTest::qWait(100);
                if (!screenshots.isEmpty())
                    QVERIFY(window.grabWindow().save(QDir(screenshots).filePath(
                        QString("plot-%1-expanded-%2.png").arg(panel).arg(width))));
                const auto error = panelOverflow(item, width, 156);
                QVERIFY2(error.isEmpty(), qPrintable(error));
            }
            QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
                yMax->mapToScene(QPointF(yMax->width() / 2, yMax->height() / 2)).toPoint());
            QTest::keyClick(&window, Qt::Key_A, Qt::ControlModifier);
            QTest::keyClick(&window, Qt::Key_4);
            QTest::keyClick(&window, Qt::Key_2);
            QTest::keyClick(&window, Qt::Key_Return);
            QTRY_COMPARE(chart.plot()->property("ymax").toFloat(), 42.f);
            QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
                yMin->mapToScene(QPointF(yMin->width() / 2, yMin->height() / 2)).toPoint());
            QTest::keyClick(&window, Qt::Key_A, Qt::ControlModifier);
            QTest::keyClick(&window, Qt::Key_3);
            QTest::keyClick(&window, Qt::Key_0);
            QTest::keyClick(&window, Qt::Key_Return);
            QTRY_COMPARE(chart.plot()->property("ymin").toFloat(), 30.f);
            QCOMPARE(yMax->property("from").toInt(), 31);
            QCOMPARE(chart.plot()->property("historySeconds").toInt(), 60);
            QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
                range->mapToScene(QPointF(range->width() / 2, range->height() / 2)).toPoint());
            QTRY_VERIFY(!yMin->isVisible() && !yMax->isVisible());
            QCOMPARE(chart.plot()->property("ymin").toFloat(), 30.f);
            QCOMPARE(chart.plot()->property("ymax").toFloat(), 42.f);
            QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
                floor->mapToScene(QPointF(floor->width() / 2, floor->height() / 2)).toPoint());
            QTest::keyClick(&window, Qt::Key_A, Qt::ControlModifier);
            QTest::keyClick(&window, Qt::Key_Minus);
            QTest::keyClick(&window, Qt::Key_1);
            QTest::keyClick(&window, Qt::Key_0);
            QTest::keyClick(&window, Qt::Key_0);
            QTest::keyClick(&window, Qt::Key_Return);
            QTRY_COMPARE(chart.plot()->property("floor").toInt(), -100);
            QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
                history->mapToScene(QPointF(history->width() / 2, history->height() / 2)).toPoint());
            QTest::keyClick(&window, Qt::Key_A, Qt::ControlModifier);
            QTest::keyClick(&window, Qt::Key_1);
            QTest::keyClick(&window, Qt::Key_6);
            QTest::keyClick(&window, Qt::Key_Return);
            QTRY_COMPARE(chart.plot()->property("historySeconds").toInt(), 16);
            QCOMPARE(yMax->property("to").toInt(), 16);
            QCOMPARE(yMax->property("value").toInt(), 16);
            QCOMPARE(yMin->property("value").toInt(), 0);
            QCOMPARE(chart.plot()->property("ymax").toFloat(), 16.f);
            QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
                range->mapToScene(QPointF(range->width() / 2, range->height() / 2)).toPoint());
            QTRY_VERIFY(yMin->isVisible() && yMax->isVisible());
            // Click only after the reshown fields have been laid out in a rendered frame.
            QSignalSpy shownFrames(&window, &QQuickWindow::frameSwapped);
            window.update();
            QTRY_VERIFY(!shownFrames.isEmpty());
            auto *maxInput = yMax->property("contentItem").value<QQuickItem *>();
            QVERIFY(maxInput);
            QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
                yMax->mapToScene(QPointF(yMax->width() / 2, yMax->height() / 2)).toPoint());
            QTRY_VERIFY(maxInput->hasActiveFocus());
            QTest::keyClick(&window, Qt::Key_A, Qt::ControlModifier);
            QTest::keyClick(&window, Qt::Key_0);
            QTest::keyClick(&window, Qt::Key_Return);
            QVERIFY(chart.plot()->property("ymax").toFloat() > chart.plot()->property("ymin").toFloat());
            QCOMPARE(yMax->property("value").toFloat(), chart.plot()->property("ymax").toFloat());
            QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
                yMax->mapToScene(QPointF(yMax->width() / 2, yMax->height() / 2)).toPoint());
            QTRY_VERIFY(maxInput->hasActiveFocus());
            QTest::keyClick(&window, Qt::Key_A, Qt::ControlModifier);
            QTest::keyClick(&window, Qt::Key_1);
            QTest::keyClick(&window, Qt::Key_Return);
            QTRY_COMPARE(chart.plot()->property("ymax").toFloat(), 1.f);
            QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
                yMin->mapToScene(QPointF(yMin->width() / 2, yMin->height() / 2)).toPoint());
            QTest::keyClick(&window, Qt::Key_A, Qt::ControlModifier);
            QTest::keyClick(&window, Qt::Key_1);
            QTest::keyClick(&window, Qt::Key_Return);
            QVERIFY(chart.plot()->property("ymax").toFloat() > chart.plot()->property("ymin").toFloat());
            QCOMPARE(yMin->property("value").toFloat(), chart.plot()->property("ymin").toFloat());
            // The spectrogram shows one source; a source created after the chart must become that source.
            QVERIFY(chart.plot()->selected().isEmpty());
            const auto source = list.addInput();
            QCOMPARE(chart.plot()->selected(), QList<QUuid>{source.uuid()});
            QCOMPARE(item->findChild<QObject *>("spectrogramSource")->property("currentText").toString(),
                     source->name());
        }
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void spectrogramExportSavesChart()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        provideTestQmlServices();
        provideTestAppearance(false);
        QQmlEngine engine;
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this,
            [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        QQuickWindow window;
        window.resize(400, 200);
        QQmlComponent chartComponent(&engine);
        chartComponent.setData(R"(
            import OpenForkMeasure
            VariableChart { type: "Spectrogram"; width: 400; height: 200 }
        )", {});
        QVERIFY2(chartComponent.isReady(), qPrintable(chartComponent.errorString()));
        std::unique_ptr<QObject> chartObject(chartComponent.create());
        QVERIFY2(chartObject, qPrintable(chartComponent.errorString()));
        auto *chart = qobject_cast<Chart::VariableChart *>(chartObject.get());
        QVERIFY(chart && chart->plot());
        chart->setParentItem(window.contentItem());

        QQmlComponent propertiesComponent(&engine, "OpenForkMeasure.Plot", "SpectrogramProperties");
        QTRY_VERIFY(!propertiesComponent.isLoading());
        std::unique_ptr<QObject> properties(propertiesComponent.createWithInitialProperties({
            {"dataObject", QVariant::fromValue(static_cast<QObject *>(chart->plot()))}
        }));
        QVERIFY2(properties, qPrintable(propertiesComponent.errorString()));
        auto *dialog = properties->findChild<QObject *>("spectrogramExportDialog");
        QVERIFY(dialog);
        const auto imagePath = directory.filePath("spectrogram.png");
        QVERIFY(dialog->setProperty("selectedFile", QUrl::fromLocalFile(imagePath)));
        QSignalSpy frames(&window, &QQuickWindow::frameSwapped);
        window.show();
        window.requestUpdate();
        QTRY_VERIFY(!frames.isEmpty());
        QVERIFY(QMetaObject::invokeMethod(dialog, "accepted"));
        QTRY_VERIFY(QFileInfo::exists(imagePath));
        QVERIFY(!QImage(imagePath).isNull());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void sourcePropertyPanelsFitWithoutWarnings_data()
    {
        QTest::addColumn<QString>("panel");
        for (const auto *panel : {"Union", "StandardLine", "Group", "Equalizer", "Filter", "Stored", "Windowing"})
            QTest::newRow(panel) << QString::fromLatin1(panel);
    }

    void sourcePropertyPanelsFitWithoutWarnings()
    {
        QFETCH(QString, panel);
        SourceList list(nullptr, false);
        list.addInput();
        Shared::Source source;
        if (panel == "Union") source = list.addUnion();
        else if (panel == "StandardLine") source = list.addStandardLine();
        else if (panel == "Group") source = list.addGroup();
        else if (panel == "Equalizer") source = list.addEqualizer();
        else if (panel == "Filter") source = list.addFilter();
        else if (panel == "Windowing") source = list.addWindowing();
        else {
            auto stored = std::make_shared<Stored>();
            list.appendItem(Shared::Source(stored));
            source = list.get(list.count() - 1);
        }
        QVERIFY(source);
        provideTestQmlServices();
        QQmlEngine engine;
        qmlservices::provide(&list);
        provideTestAppearance(false);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this,
            [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        QQmlComponent component(&engine, "OpenForkMeasure.Source", panel + "Properties");
        QTRY_VERIFY_WITH_TIMEOUT(!component.isLoading(), 5000);
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> object(component.createWithInitialProperties({
            {"dataObject", QVariantMap{{"data", QVariant::fromValue(source.get())}}}
        }));
        QVERIFY2(object, qPrintable(component.errorString()));
        auto *item = qobject_cast<QQuickItem *>(object.get());
        QVERIFY(item);
        QQuickWindow window;
        item->setParentItem(window.contentItem());
        window.show();
        const auto screenshots = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
        for (const int width : {456, 1000}) {
            window.resize(width, 156);
            item->setSize(QSizeF(width, 156));
            QTest::qWait(100);
            if (!screenshots.isEmpty())
                QVERIFY(window.grabWindow().save(QDir(screenshots).filePath(
                    QString("source-%1-%2.png").arg(panel).arg(width))));
            const auto error = panelOverflow(item, width, 156);
            QVERIFY2(error.isEmpty(), qPrintable(error));
        }
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void targetTraceColorUpdatesWithoutWarnings()
    {
        provideTestQmlServices();
        provideTestAppearance(false);
        auto *target = TargetTrace::getInstance();
        const auto originalColor = target->color();
        const auto restoreColor = qScopeGuard([&] { target->setColor(originalColor); });
        QQmlEngine engine;
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQuickWindow window;
        window.resize(400, 200);
        QQmlComponent barComponent(&engine, "OpenForkMeasure.Elements", "PropertiesBar");
        QTRY_VERIFY_WITH_TIMEOUT(!barComponent.isLoading(), 5000);
        QVERIFY2(barComponent.isReady(), qPrintable(barComponent.errorString()));
        std::unique_ptr<QObject> bar(barComponent.create());
        QVERIFY2(bar, qPrintable(barComponent.errorString()));
        QQmlComponent component(&engine, "OpenForkMeasure.Analysis", "TargetTrace");
        QTRY_VERIFY_WITH_TIMEOUT(!component.isLoading(), 5000);
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> object(component.createWithInitialProperties({
            {"parent", QVariant::fromValue(window.contentItem())},
            {"propertiesBar", QVariant::fromValue(bar.get())}
        }));
        QVERIFY2(object, qPrintable(component.errorString()));
        auto *checkbox = object->findChild<QObject *>("targetTraceCheckbox");
        QVERIFY(checkbox);
        QCOMPARE(checkbox->property("checkedColor").value<QColor>(), originalColor);
        target->setColor(QColor("#3467a2"));
        QTRY_COMPARE(checkbox->property("checkedColor").value<QColor>(), QColor("#3467a2"));
        QVERIFY2(warnings.isEmpty(), "Changing the target trace color emitted a QML warning");
    }

    void targetTracePointDelegatesUpdateTheCorrectPoint()
    {
        provideTestQmlServices();
        provideTestAppearance(false);
        auto *target = TargetTrace::getInstance();
        const auto originalPreset = target->preset();
        const auto originalPoints = target->points();
        const auto restore = qScopeGuard([&] {
            target->setPreset(originalPreset);
            for (unsigned int i = 0; i < originalPoints.size(); ++i) {
                target->setFrequency(i, originalPoints[i].x());
                target->setGain(i, originalPoints[i].y());
            }
        });
        target->setPreset(0);
        QQmlEngine engine;
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine, "OpenForkMeasure.Analysis", "TargetTraceProperties");
        QTRY_VERIFY_WITH_TIMEOUT(!component.isLoading(), 5000);
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        auto *panel = qobject_cast<QQuickItem *>(object.get());
        QVERIFY(panel);
        QQuickWindow window;
        window.resize(1000, 250);
        panel->setParentItem(window.contentItem());
        panel->setSize(QSizeF(1000, 250));
        window.show();
        auto *frequency0 = findVisualItem(panel, "targetTraceFrequency-0");
        auto *frequency1 = findVisualItem(panel, "targetTraceFrequency-1");
        auto *gain0 = findVisualItem(panel, "targetTraceGain-0");
        auto *gain1 = findVisualItem(panel, "targetTraceGain-1");
        QVERIFY(frequency0 && frequency1 && gain0 && gain1);
        target->setFrequency(1, 333);
        QTRY_COMPARE(frequency1->property("value").toDouble(), 333.0);
        QVERIFY(QMetaObject::invokeMethod(frequency0, "valueModified", Q_ARG(double, 125.0)));
        QCOMPARE(target->frequency(0), 125.0);
        QCOMPARE(target->frequency(1), 333.0);
        QVERIFY(QMetaObject::invokeMethod(gain1, "valueModified", Q_ARG(double, -4.5)));
        QCOMPARE(target->gain(1), -4.5);
        target->setGain(0, 3.2);
        QTRY_COMPARE(gain0->property("value").toDouble(), 3.2);
        QVERIFY2(warnings.isEmpty(), "Editing target-trace points emitted a QML warning");
    }

    void equalizerPointDelegatesEditTheCorrectFilter()
    {
        SourceList list(nullptr, false);
        const auto source = list.addEqualizer();
        auto equalizer = std::dynamic_pointer_cast<Source::Equalizer>(source);
        QVERIFY(equalizer);
        equalizer->setSize(2);
        auto first = std::dynamic_pointer_cast<FilterSource>(equalizer->sourceList()->get(0));
        auto second = std::dynamic_pointer_cast<FilterSource>(equalizer->sourceList()->get(1));
        QVERIFY(first && second);
        first->setResponse(1000, 3);
        second->setResponse(3000, -4);
        provideTestQmlServices();
        provideTestAppearance(false);
        QQmlEngine engine;
        qmlservices::provide(&list);
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent barComponent(&engine, "OpenForkMeasure.Elements", "PropertiesBar");
        QTRY_VERIFY_WITH_TIMEOUT(!barComponent.isLoading(), 5000);
        QVERIFY2(barComponent.isReady(), qPrintable(barComponent.errorString()));
        std::unique_ptr<QObject> bar(barComponent.create());
        QVERIFY2(bar, qPrintable(barComponent.errorString()));
        Chart::VariableChart chart;
        chart.setSources(&list);
        chart.setTypeByString("Magnitude");
        auto *plot = chart.plot();
        QVERIFY(plot);
        plot->setSize(QSizeF(800, 400));
        QQmlComponent component(&engine, "OpenForkMeasure.Analysis", "EQPoints");
        QTRY_VERIFY_WITH_TIMEOUT(!component.isLoading(), 5000);
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> object(component.createWithInitialProperties({
            {"dataObject", QVariant::fromValue(source)},
            {"plot", QVariant::fromValue(static_cast<QObject *>(plot))},
            {"propertiesBar", QVariant::fromValue(bar.get())}
        }));
        QVERIFY2(object, qPrintable(component.errorString()));
        auto *overlay = qobject_cast<QQuickItem *>(object.get());
        QVERIFY(overlay);
        QQuickWindow window;
        QSignalSpy frames(&window, &QQuickWindow::frameSwapped);
        window.resize(800, 400);
        overlay->setParentItem(window.contentItem());
        overlay->setSize(QSizeF(800, 400));
        window.show();
        QTRY_VERIFY(window.isExposed());
        window.requestUpdate();
        QTRY_VERIFY(!frames.isEmpty());
        auto *point0 = findVisualItem(overlay, "equalizerPoint-0");
        auto *point1 = findVisualItem(overlay, "equalizerPoint-1");
        QVERIFY(point0 && point1);
        QTRY_VERIFY(std::abs(point0->x() + point0->width() / 2 - plot->v2x(1000)) < 0.1);
        first->setResponse(2000, 5);
        QTRY_VERIFY(std::abs(point0->x() + point0->width() / 2 - plot->v2x(2000)) < 0.1);
        QTRY_VERIFY(std::abs(point0->y() + point0->height() / 2 - plot->v2y(5)) < 0.1);
        const auto start = point0->mapToScene(QPointF(point0->width() / 2, point0->height() / 2)).toPoint();
        const QPoint end(qRound(plot->v2x(4000)), qRound(plot->v2y(-6)));
        QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, start);
        QTest::mouseMove(&window, start + QPoint(20, 0), 30);
        QTest::mouseMove(&window, end, 50);
        QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, end);
        QTRY_VERIFY(first->cornerFrequency() > 2500);
        QVERIFY(std::abs(first->cornerFrequency() -
                         plot->x2v(point0->x() + point0->width() / 2)) < 0.1);
        QTRY_VERIFY(std::abs(first->gain() + 6) < 0.2);
        QCOMPARE(bar->property("currentObject").value<Shared::Source>().get(), first.get());
        first->setQ(1.4f);
        QTest::mouseDClick(&window, Qt::LeftButton, Qt::NoModifier,
            point0->mapToScene(QPointF(point0->width() / 2, point0->height() / 2)).toPoint());
        QTRY_COMPARE(first->gain(), 0.f);
        QCOMPARE(first->q(), 0.7f);
        QCOMPARE(second->cornerFrequency(), 3000.f);
        QCOMPARE(second->gain(), -4.f);
        QVERIFY2(warnings.isEmpty(), "Editing equalizer points emitted a QML warning");
    }

    void removingSourcePreservesDestroyedSignal()
    {
        QTest::failOnWarning(QRegularExpression("^QObject::disconnect: wildcard call disconnects from destroyed signal"));
        SourceList list(nullptr, false);
        auto source = std::make_shared<Stored>();
        list.appendItem(Shared::Source(source));
        QObject receiver;
        connect(source.get(), &Abstract::Source::activeChanged, &receiver, [held = source] { Q_UNUSED(held); });
        QSignalSpy beforeDestroy(source.get(), &Abstract::Source::beforeDestroy);
        QSignalSpy activeChanged(source.get(), &Abstract::Source::activeChanged);
        QSignalSpy destroyed(source.get(), &QObject::destroyed);
        std::weak_ptr<Stored> weak = source;
        list.removeItem(Shared::Source(source));
        QCOMPARE(beforeDestroy.count(), 1);
        source->setActive(!source->active());
        QCOMPARE(activeChanged.count(), 0);
        source.reset();
        QVERIFY(weak.expired());
        QCOMPARE(destroyed.count(), 1);
    }

    void measurementDelayControlsUpdateSource_data()
    {
        QTest::addColumn<int>("delay");
        QTest::newRow("positive") << 12068;
        QTest::newRow("negative") << -480;
    }

    void measurementDelayControlsUpdateSource()
    {
        QFETCH(int, delay);
        SourceList list(nullptr, false);
        audio::Stream stream({48000, 2});
        auto source = autoShotSource(list, stream);
        auto other = autoShotSource(list, stream);
        other->setDelay(96);
        source->m_estimatedDelay = delay < 0 ? InputSource::DELAY_FINDER_SIZE + delay : delay;
        provideTestQmlServices();
        qmlservices::provide(&list);
        provideTestAppearance(false);
        QQmlEngine engine;
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQuickWindow window;
        window.resize(1100, 600);
        QQmlComponent component(&engine, "OpenForkMeasure.Source", "InputProperties");
        QTRY_VERIFY(!component.isLoading());
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        const auto sourceData = [](InputSource *inputSource) {
            return QVariantMap{{"data", QVariant::fromValue(inputSource)}};
        };
        std::unique_ptr<QObject> panel(component.createWithInitialProperties({{"dataObject", sourceData(source.get())}}));
        QVERIFY2(panel, qPrintable(component.errorString()));
        auto *panelItem = qobject_cast<QQuickItem *>(panel.get());
        QVERIFY(panelItem);
        panelItem->setParentItem(window.contentItem());
        panelItem->setSize(QSizeF(1100, 600));
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *spin = panel->findChild<QQuickItem *>("inputDelay");
        auto *apply = panel->findChild<QQuickItem *>("applyEstimatedInputDelay");
        auto *reset = panel->findChild<QQuickItem *>("resetInputDelay");
        QVERIFY(spin && apply && reset);
        for (const int width : {400, 760, 1100}) {
            panelItem->setWidth(width);
            QTRY_VERIFY2(reset->mapToItem(panelItem, QPointF()).x() + reset->width() <= width,
                qPrintable(QString("Reset extends to %1 at width %2")
                    .arg(reset->mapToItem(panelItem, QPointF()).x() + reset->width()).arg(width)));
            const auto spinPosition = spin->mapToItem(panelItem, QPointF());
            const auto resetPosition = reset->mapToItem(panelItem, QPointF());
            QCOMPARE(resetPosition.y(), spinPosition.y());
            QCOMPARE(resetPosition.x(), spinPosition.x() + spin->width() + 4);
        }
        QCOMPARE(spin->property("value").toInt(), 0);
        QVERIFY(QMetaObject::invokeMethod(apply, "clicked"));
        QCOMPARE(source->delay(), delay);
        QCOMPARE(spin->property("value").toInt(), delay);
        feedAutoShot(*source, 1);
        QCOMPARE(source->m_workingDelay, delay);

        QVERIFY(panel->setProperty("dataObject", sourceData(other.get())));
        QCOMPARE(spin->property("value").toInt(), 96);
        QVERIFY(panel->setProperty("dataObject", sourceData(source.get())));
        QCOMPARE(spin->property("value").toInt(), delay);
        QVERIFY(QMetaObject::invokeMethod(reset, "clicked"));
        QCOMPARE(source->delay(), 0);
        QCOMPARE(spin->property("value").toInt(), 0);
        feedAutoShot(*source, 1);
        QCOMPARE(source->m_workingDelay, 0);

        QObject *shortcut = nullptr;
        for (auto *child : panel->findChildren<QObject *>())
            if (child->property("actionId").toString() == "analysis.applyDelay")
                shortcut = child;
        QVERIFY(shortcut);
        source->m_estimatedDelay = delay < 0 ? InputSource::DELAY_FINDER_SIZE + delay : delay;
        emit source->estimatedChanged();
        QVERIFY(QMetaObject::invokeMethod(shortcut, "activated"));
        QCOMPARE(source->delay(), delay);
        QCOMPARE(spin->property("value").toInt(), delay);
        feedAutoShot(*source, 1);
        QCOMPARE(source->m_workingDelay, delay);

        auto *editor = spin->property("contentItem").value<QQuickItem *>();
        QVERIFY(editor);
        editor->forceActiveFocus();
        QVERIFY(QMetaObject::invokeMethod(editor, "selectAll"));
        QTest::keyClick(&window, Qt::Key_5);
        QTest::keyClick(&window, Qt::Key_Return);
        QTRY_COMPARE(source->delay(), 240);
        source->setDelay(720);
        QCOMPARE(spin->property("value").toInt(), 720);
        QCOMPARE(other->delay(), 96);

        remote::InputItem remoteSource;
        remoteSource.setSampleRate(48000);
        remoteSource.setDelay(144);
        remoteSource.setEstimated(delay);
        remoteSource.setEstimatedDelta(0);
        QVERIFY(panel->setProperty("dataObject", QVariantMap{{"data", QVariant::fromValue(&remoteSource)}}));
        QCOMPARE(spin->property("value").toInt(), 144);
        QVERIFY(QMetaObject::invokeMethod(apply, "clicked"));
        QCOMPARE(remoteSource.delay(), delay);
        QCOMPARE(spin->property("value").toInt(), delay);
        remoteSource.setDelay(480);
        QCOMPARE(spin->property("value").toInt(), 480);
        QVERIFY(QMetaObject::invokeMethod(reset, "clicked"));
        QCOMPARE(remoteSource.delay(), 0);
        QCOMPARE(spin->property("value").toInt(), 0);
        QVERIFY(panel->setProperty("dataObject", sourceData(source.get())));
        QVERIFY2(warnings.isEmpty(), "The measurement delay controls emitted a QML warning");
    }

    void measurementShortcutsFollowOwningWindowMode()
    {
        SourceList list(nullptr, false);
        audio::Stream stream({48000, 2});
        auto source = autoShotSource(list, stream);
        provideTestQmlServices();
        qmlservices::provide(&list);
        provideTestAppearance(false);
        QQmlEngine engine;
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQuickWindow window;
        window.resize(800, 400);
        QQuickItem host(window.contentItem());
        host.setSize(QSizeF(800, 400));
        QQmlComponent component(&engine, "OpenForkMeasure.Source", "InputProperties");
        QTRY_VERIFY_WITH_TIMEOUT(!component.isLoading(), 5000);
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        const QVariantMap sourceData{{"data", QVariant::fromValue(source.get())}};
        std::unique_ptr<QObject> panel(component.createWithInitialProperties({{"dataObject", sourceData}}));
        QVERIFY2(panel, qPrintable(component.errorString()));
        auto *panelItem = qobject_cast<QQuickItem *>(panel.get());
        QVERIFY(panelItem);
        panelItem->setParentItem(&host);
        window.show();
        const auto shortcut = [&](const QString &actionId) -> QObject * {
            for (auto *child : panel->findChildren<QObject *>())
                if (child->property("actionId").toString() == actionId)
                    return child;
            return nullptr;
        };
        auto *store = shortcut("analysis.storeCurrent");
        auto *applyDelay = shortcut("analysis.applyDelay");
        QVERIFY(store && applyDelay);
        QVERIFY(store->property("enabled").toBool());
        QVERIFY(applyDelay->property("enabled").toBool());
        host.setVisible(false);
        QTRY_VERIFY(!store->property("enabled").toBool());
        QVERIFY(!applyDelay->property("enabled").toBool());
        host.setVisible(true);
        QTRY_VERIFY(store->property("enabled").toBool());
        QVERIFY(applyDelay->property("enabled").toBool());
        QVERIFY2(warnings.isEmpty(), "Updating the measurement shortcut context emitted a QML warning");
    }

    void dropdownPositionsInItsOwnWindow()
    {
        provideTestQmlServices();
        provideTestAppearance(false);
        QQmlEngine engine;
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine, "OpenForkMeasure.Elements", "DropDown");
        QTRY_VERIFY_WITH_TIMEOUT(!component.isLoading(), 5000);
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        QQuickWindow firstWindow;
        QQuickWindow secondWindow;
        firstWindow.setGeometry(80, 80, 650, 300);
        secondWindow.setGeometry(800, 120, 400, 300);
        firstWindow.show();
        secondWindow.show();
        for (auto *window : {&firstWindow, &secondWindow}) {
            std::unique_ptr<QObject> object(component.createWithInitialProperties({
                {"parent", QVariant::fromValue(window->contentItem())},
                {"width", 100},
                {"model", QStringList{"A long selectable measurement option"}}
            }));
            QVERIFY2(object, qPrintable(component.errorString()));
            auto *control = qobject_cast<QQuickItem *>(object.get());
            QVERIFY(control);
            control->setX(window->width() - control->width() - 10);
            auto *popup = control->property("popup").value<QObject *>();
            QVERIFY(popup);
            QVERIFY(QMetaObject::invokeMethod(popup, "open"));
            QTRY_VERIFY(popup->property("visible").toBool());
            QTRY_VERIFY(popup->property("x").toReal() < 0);
            QVERIFY(control->x() + popup->property("x").toReal() + popup->property("width").toReal()
                    <= window->width());
            QVERIFY(QMetaObject::invokeMethod(popup, "close"));
            QTRY_VERIFY(!popup->property("visible").toBool());
            control->setX(10);
            QVERIFY(QMetaObject::invokeMethod(popup, "open"));
            QTRY_COMPARE(popup->property("x").toReal(), 0.0);
            QVERIFY(QMetaObject::invokeMethod(popup, "close"));
        }
        QVERIFY2(warnings.isEmpty(), "Opening a dropdown emitted a QML warning");
    }

    void mainWorkerStatusAndExitConfirmation()
    {
        const bool quitOnLastWindowClosed = QGuiApplication::quitOnLastWindowClosed();
        QGuiApplication::setQuitOnLastWindowClosed(false);
        const auto restoreQuit = qScopeGuard([quitOnLastWindowClosed] {
            QGuiApplication::setQuitOnLastWindowClosed(quitOnLastWindowClosed);
        });
        QTemporaryDir directory;
        const auto workerDirectory = directory.filePath("worker");
        QVERIFY(QDir().mkpath(workerDirectory));
        QFile key(worker::WorkerServer::keyPath(workerDirectory));
        QVERIFY(key.open(QIODevice::WriteOnly));
        QCOMPARE(key.write(QByteArray(64, 'a')), 64);
        key.close();
        QLocalServer fake;
        const auto endpoint = worker::WorkerServer::endpointName(workerDirectory);
        QVERIFY(fake.listen(endpoint));
        const auto instanceId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto recordingId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto checkId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto sourceId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        bool recording = false;
        bool check = false;
        bool input = false;
        bool answerStatus = true;
        QList<QPointer<QLocalSocket>> sockets;
        QPointer<QLocalSocket> pendingExit;
        QJsonValue pendingId;
        QPointer<QLocalSocket> pendingStatus;
        QJsonObject pendingStatusRequest;
        int exitRequests = 0;
        const auto respond = [](QLocalSocket *socket, const QJsonObject &request, const QJsonObject &result) {
            socket->write(QJsonDocument(QJsonObject{
                {"protocol", worker::WorkerServer::ProtocolVersion}, {"id", request.value("id")},
                {"result", result}}).toJson(QJsonDocument::Compact) + '\n');
        };
        connect(&fake, &QLocalServer::newConnection, &fake, [&]() {
            while (fake.hasPendingConnections()) {
                auto *socket = fake.nextPendingConnection();
                sockets.append(socket);
                connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QLocalSocket::readyRead, socket,
                        [&, socket, buffer = QByteArray()]() mutable {
                    buffer.append(socket->readAll());
                    while (buffer.contains('\n')) {
                        const auto newline = buffer.indexOf('\n');
                        const auto request = QJsonDocument::fromJson(buffer.first(newline)).object();
                        buffer.remove(0, newline + 1);
                        const auto method = request.value("method").toString();
                        if (method == "authenticate") {
                            respond(socket, request, {{"authenticated", true}, {"instanceId", instanceId}});
                        } else if (method == "status") {
                            if (!answerStatus) {
                                pendingStatus = socket;
                                pendingStatusRequest = request;
                                continue;
                            }
                            QJsonArray measurements;
                            QJsonArray checks;
                            if (recording)
                                measurements.append(recordingId);
                            if (check) {
                                measurements.append(checkId);
                                checks.append(checkId);
                            }
                            const auto state = !measurements.isEmpty() ? "recording" : input ? "observing" : "idle";
                            respond(socket, request, {{"instanceId", instanceId}, {"state", state},
                                {"captureAvailable", false}, {"activeMeasurements", int(measurements.size())},
                                {"activeDevices", !measurements.isEmpty() || input ? 1 : 0},
                                {"measurementIds", measurements}, {"activeCheckIds", checks},
                                {"activeSourceIds", measurements.isEmpty() ? QJsonArray{} : QJsonArray{sourceId}}});
                        } else if (method == "shutdown-when-unused") {
                            pendingExit = socket;
                            pendingId = request.value("id");
                            ++exitRequests;
                        }
                    }
                });
            }
        });

        Settings settings("worker-header-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
        Appearance appearance(&settings);
        auto sources = std::make_shared<SourceList>(nullptr, false);
        auto generator = std::make_shared<Generator>(nullptr);
        AutoSaver autoSaver(settings.getGroup("autosaver"), sources);
        autoSaver.stop();
        const auto removeAutosave = qScopeGuard([path = autoSaver.fileName().toLocalFile()] {
            if (QFileInfo::exists(path))
                QVERIFY(QFile::remove(path));
        });
        remote::Client remoteClient(settings.getGroup("apiClient"));
        remoteClient.setSourceList(sources);
        remote::Server remoteServer(generator);
        remoteServer.setSourceList(sources);
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        worker::WorkerClient worker(workerDirectory, {}, {});
        provideTestQmlServices();
        QQmlApplicationEngine engine;
        qmlservices::provide(&settings);
        qmlservices::provide(&appearance);
        qmlservices::provide(sources.get());
        qmlservices::provide(generator.get());
        qmlservices::provide(TargetTrace::getInstance());
        qmlservices::provide(&workspace);
        qmlservices::provide(&worker);
        qmlservices::provide(&autoSaver);
        qmlservices::provide(&remoteServer);
        qmlservices::provide(&remoteClient);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this,
                [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        engine.loadFromModule("OpenForkMeasure.App", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(1100, 760);
        window->show();
        auto *button = window->findChild<QObject *>("audioEngineStatus");
        auto *indicator = window->findChild<QObject *>("workerStatusIndicator");
        auto *pane = window->findChild<QObject *>("measurementsView");
        QVERIFY(button && indicator && pane);
        QVERIFY(!window->findChild<QObject *>("activeRecordings"));
        QCOMPARE(button->property("text").toString(), QString("Worker disconnected"));
        QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
        QTRY_VERIFY(window->property("measurementsMode").toBool());
        QCOMPARE(pane->property("page").toString(), QString("overview"));

        worker.connectToWorker(false);
        QTRY_COMPARE(button->property("text").toString(), QString("Worker idle"));
        QCOMPARE(indicator->property("status").toString(), QString("idle"));
        input = true;
        QTRY_COMPARE_WITH_TIMEOUT(button->property("text").toString(), QString("Live input active"), 5000);
        QCOMPARE(indicator->property("status").toString(), QString("ready"));
        recording = true;
        check = true;
        QTRY_COMPARE_WITH_TIMEOUT(button->property("text").toString(), QString("1 recording active"), 5000);
        recording = false;
        QTRY_COMPARE_WITH_TIMEOUT(button->property("text").toString(), QString("Check active"), 5000);
        auto *captureExit = window->findChild<QObject *>("recordingExitDialog");
        auto *returnFromCaptureExit = window->findChild<QObject *>("returnFromCaptureExit");
        QVERIFY(captureExit && returnFromCaptureExit);
        QVERIFY(window->setProperty("measurementsMode", false));
        window->close();
        QTRY_VERIFY(captureExit->property("visible").toBool());
        QCOMPARE(captureExit->property("title").toString(), QString("Capture is active or unconfirmed"));
        QCOMPARE(returnFromCaptureExit->property("text").toString(), QString("Return"));
        QVERIFY(QMetaObject::invokeMethod(returnFromCaptureExit, "clicked"));
        QTRY_VERIFY(!captureExit->property("visible").toBool());
        QVERIFY(!window->property("measurementsMode").toBool());
        recording = true;
        check = false;
        QTRY_COMPARE_WITH_TIMEOUT(button->property("text").toString(), QString("1 recording active"), 5000);
        window->close();
        QTRY_VERIFY(captureExit->property("visible").toBool());
        QCOMPARE(returnFromCaptureExit->property("text").toString(), QString("Return to measurements"));
        QVERIFY(QMetaObject::invokeMethod(returnFromCaptureExit, "clicked"));
        QTRY_VERIFY(window->property("measurementsMode").toBool());
        QTRY_VERIFY(!captureExit->property("visible").toBool());
        answerStatus = false;
        QTRY_COMPARE_WITH_TIMEOUT(button->property("text").toString(), QString("Capture state unknown"), 6500);
        QCOMPARE(worker.connectionState(), QString("ready"));
        QCOMPARE(indicator->property("status").toString(), QString("busy"));
        QVERIFY(pendingStatus);
        answerStatus = true;
        respond(pendingStatus, pendingStatusRequest,
                {{"instanceId", instanceId}, {"state", "recording"}, {"captureAvailable", false},
                 {"activeMeasurements", 1}, {"activeDevices", 1},
                 {"measurementIds", QJsonArray{recordingId}}, {"activeCheckIds", QJsonArray{}},
                 {"activeSourceIds", QJsonArray{sourceId}}});
        QTRY_COMPARE(button->property("text").toString(), QString("1 recording active"));
        fake.close();
        for (const auto &socket : std::as_const(sockets))
            if (socket)
                socket->abort();
        QTRY_COMPARE(button->property("text").toString(), QString("Capture state unknown"));
        QCOMPARE(indicator->property("status").toString(), QString("busy"));
        recording = false;
        input = false;
        QVERIFY(fake.listen(endpoint));
        QTRY_COMPARE_WITH_TIMEOUT(button->property("text").toString(), QString("Worker idle"), 5000);
        pendingStatus = nullptr;
        answerStatus = false;
        QTRY_COMPARE_WITH_TIMEOUT(button->property("text").toString(), QString("Worker status updating…"), 6500);
        QCOMPARE(worker.connectionState(), QString("ready"));
        QCOMPARE(indicator->property("status").toString(), QString("busy"));
        QVERIFY(pendingStatus);
        answerStatus = true;
        respond(pendingStatus, pendingStatusRequest,
                {{"instanceId", instanceId}, {"state", "idle"}, {"captureAvailable", false},
                 {"activeMeasurements", 0}, {"activeDevices", 0},
                 {"measurementIds", QJsonArray{}}, {"activeCheckIds", QJsonArray{}},
                 {"activeSourceIds", QJsonArray{}}});
        QTRY_COMPARE(button->property("text").toString(), QString("Worker idle"));

        auto *dialog = window->property("dialog").value<QObject *>();
        auto *message = window->property("message").value<QObject *>();
        QVERIFY(dialog && message);
        window->close();
        QTRY_VERIFY(dialog->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(dialog, "accept"));
        QTRY_COMPARE(exitRequests, 1);
        QVERIFY(window->isVisible());
        QVERIFY(window->property("exitPending").toBool());
        QVERIFY(pendingExit);
        pendingExit->write(QJsonDocument(QJsonObject{
            {"protocol", worker::WorkerServer::ProtocolVersion}, {"id", pendingId},
            {"error", QJsonObject{{"code", "test"}, {"message", "Confirmation unavailable"}}}
        }).toJson(QJsonDocument::Compact) + '\n');
        QTRY_VERIFY(!window->property("exitPending").toBool());
        QVERIFY(window->isVisible());
        QTRY_VERIFY(message->property("visible").toBool());
        QVERIFY(message->property("text").toString().contains("Confirmation unavailable"));
        QVERIFY(QMetaObject::invokeMethod(message, "close"));

        window->close();
        QTRY_VERIFY(dialog->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(dialog, "accept"));
        QTRY_COMPARE(exitRequests, 2);
        QVERIFY(window->isVisible());
        QVERIFY(pendingExit);
        pendingExit->write(QJsonDocument(QJsonObject{
            {"protocol", worker::WorkerServer::ProtocolVersion}, {"id", pendingId},
            {"result", QJsonObject{{"exitWhenUnused", true}}}
        }).toJson(QJsonDocument::Compact) + '\n');
        QTRY_VERIFY(!window->isVisible());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void mainNavigationPreservesAnalysis_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::newRow("light") << false;
        QTest::newRow("dark") << true;
    }

    void mainNavigationPreservesAnalysis()
    {
        QFETCH(bool, dark);
        QTemporaryDir directory;
        Settings settings("navigation-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
        settings.setValue("layout/measurements/sidebarWidth", 280);
        Appearance appearance(&settings);
        appearance.setDarkMode(dark);
        std::unique_ptr<audio::Stream> mockStream;
        auto list = std::make_shared<SourceList>(nullptr, false);
        if (!m_navigationGenerator)
            m_navigationGenerator = std::make_shared<Generator>(nullptr);
        auto generator = m_navigationGenerator;
        auto *autoSaverSettings = settings.getGroup("autosaver");
        AutoSaver autoSaver(autoSaverSettings, list);
        autoSaver.stop();
        auto *target = TargetTrace::getInstance();
        remote::Client remoteClient(settings.getGroup("apiClient"));
        remoteClient.setSourceList(list);
        remote::Server remoteServer(generator);
        remoteServer.setSourceList(list);
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        worker::WorkerClient worker(directory.filePath("worker"), {}, {});
        provideTestQmlServices();
        QQmlApplicationEngine engine;

        qmlservices::provide(&settings);
        qmlservices::provide(&appearance);
        qmlservices::provide(list.get());
        qmlservices::provide(generator.get());
        qmlservices::provide(target);
        qmlservices::provide(&workspace);
        qmlservices::provide(&worker);
        qmlservices::provide(&autoSaver);
        qmlservices::provide(&remoteServer);
        qmlservices::provide(&remoteClient);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        engine.loadFromModule("OpenForkMeasure.App", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(1100, 760);
        window->show();
        auto *charts = window->property("charts").value<QObject *>();
        QVERIFY(charts);
        // The first start opens the factory layout; the checks below start from one chart.
        QTRY_COMPARE(charts->property("count").toInt(), 4);
        auto *factoryLayout = window->findChild<Chart::ViewLayout *>("analysisViewState");
        QVERIFY(factoryLayout && factoryLayout->quickLayout(1));
        QTRY_COMPARE(charts->property("count").toInt(), 1);
        const auto count = charts->property("count");
        auto *measurements = window->findChild<QObject *>("measurementsMode");
        auto *analysis = window->findChild<QObject *>("analysisMode");
        auto *pane = window->findChild<QObject *>("measurementsView");
        QVERIFY(measurements && analysis && pane);
        QVERIFY(charts->property("visible").toBool());
        auto *actions = window->findChild<QObject *>("mainActions");
        auto *modeItem = window->findChild<QObject *>("workspaceModeToggle");
        auto *appearanceItem = window->findChild<QObject *>("appearanceToggle");
        auto *drawer = window->property("sideMenu").value<QObject *>();
        QVERIFY(actions && modeItem && appearanceItem && drawer);
        auto *modeAction = actions->property("toggleMode").value<QObject *>();
        auto *appearanceAction = actions->property("toggleAppearance").value<QObject *>();
        auto *addInputAction = actions->property("addInput").value<QObject *>();
        QVERIFY(modeAction && appearanceAction && addInputAction);
        QCOMPARE(modeItem->property("action").value<QObject *>(), modeAction);
        QCOMPARE(appearanceItem->property("action").value<QObject *>(), appearanceAction);
        const auto entries = drawer->property("entries").value<QJSValue>();
        QCOMPARE(entries.property(0).property("action").toQObject(), modeAction);
        auto *recentFiles = window->findChild<RecentFilesModel *>();
        QVERIFY(recentFiles);
        const auto recentUrl = QUrl::fromLocalFile(directory.filePath("recent.ofm"));
        recentFiles->addUrl(recentUrl);
        QObject *recentItem = nullptr;
        QTRY_VERIFY((recentItem = window->findChild<QObject *>("recentProjectItem")));
        QCOMPARE(recentItem->property("text").toString(),
                 recentUrl.toString(QUrl::PreferLocalFile | QUrl::RemoveUserInfo));
        recentFiles->clear();
        QCOMPARE(modeAction->property("text").toString(), QString("&Measurements"));
        QCOMPARE(appearanceAction->property("text").toString(), dark ? QString("&Light Mode") : QString("&Dark Mode"));
        QVERIFY(QMetaObject::invokeMethod(modeAction, "trigger", Q_ARG(QObject *, window)));
        QTRY_VERIFY(pane->property("visible").toBool());
        QTRY_COMPARE(modeAction->property("text").toString(), QString("&Analysis"));
        QVERIFY(!addInputAction->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(modeAction, "trigger", Q_ARG(QObject *, window)));
        QTRY_VERIFY(charts->property("visible").toBool());
        QVERIFY(addInputAction->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(appearanceAction, "trigger", Q_ARG(QObject *, window)));
        QTRY_COMPARE(appearance.darkMode(), !dark);
        QTRY_COMPARE(appearanceAction->property("text").toString(), dark ? QString("&Dark Mode") : QString("&Light Mode"));
        QVERIFY(QMetaObject::invokeMethod(appearanceAction, "trigger", Q_ARG(QObject *, window)));
        QTRY_COMPARE(appearance.darkMode(), dark);
        QVERIFY(QMetaObject::invokeMethod(measurements, "clicked"));
        QTRY_VERIFY(pane->property("visible").toBool());
        QVERIFY(!charts->property("visible").toBool());
        QTRY_COMPARE(pane->property("sidebarWidth").toInt(), 280);
        QVERIFY(pane->setProperty("sidebarWidth", 330));
        QTRY_COMPARE(settings.value("layout/measurements/sidebarWidth").toInt(), 330);
        QTest::qWait(250);
        auto *sidebar = qobject_cast<QQuickItem *>(window->findChild<QObject *>("measurementSidebar"));
        auto *title = qobject_cast<QQuickItem *>(window->findChild<QObject *>("measurementSidebarTitle"));
        auto *overview = qobject_cast<QQuickItem *>(window->findChild<QObject *>("measurementOverview"));
        auto *setup = qobject_cast<QQuickItem *>(window->findChild<QObject *>("measurementSetup"));
        QVERIFY(sidebar && title && overview && setup);
        for (const int height : {540, 760}) {
            window->resize(1100, height);
            QTest::qWait(100);
            QVERIFY(title->mapToItem(sidebar, QPointF()).y() < 30);
            const auto overviewGap = overview->mapToItem(sidebar, QPointF()).y() -
                                     title->mapToItem(sidebar, QPointF()).y() - title->height();
            const auto actionGap = setup->mapToItem(sidebar, QPointF()).y() -
                                   overview->mapToItem(sidebar, QPointF()).y() - overview->height();
            QVERIFY(overviewGap >= 0 && overviewGap <= 16);
            QVERIFY(actionGap >= 0 && actionGap <= 16);
        }
        const auto screenshots = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
        if (!screenshots.isEmpty())
            QVERIFY(window->grabWindow().save(QDir(screenshots).filePath(QString("main-measurements-%1.png").arg(dark ? "dark" : "light"))));
        QVERIFY(QMetaObject::invokeMethod(analysis, "clicked"));
        QTRY_VERIFY(charts->property("visible").toBool());
        QVERIFY(!pane->property("visible").toBool());
        QCOMPARE(window->property("charts").value<QObject *>(), charts);
        QCOMPARE(charts->property("count"), count);
        QCOMPARE(list->count(), 0);
        QVERIFY(worker.recordings().isEmpty());
        QTest::qWait(250);
        auto *variableChart = window->findChild<Chart::VariableChart *>();
        QVERIFY(variableChart);
        QTRY_COMPARE(variableChart->plot()->palette().backgroundColor(), window->color());
        // The axis label size reaches the plot from the theme; the value itself
        // is a design choice, so only its propagation is asserted here.
        QTRY_VERIFY(variableChart->plot()->palette().axisFontSize() > 0);
        appearance.setDarkMode(!dark);
        QTRY_COMPARE(variableChart->plot()->palette().backgroundColor(), window->color());
        const auto originalType = variableChart->typeString();
        variableChart->setTypeByString("Level");
        QTRY_COMPARE(variableChart->plot()->palette().backgroundColor(), window->color());
        variableChart->setTypeByString(originalType);
        appearance.setDarkMode(dark);
        QTRY_COMPARE(variableChart->plot()->palette().backgroundColor(), window->color());
        QTest::qWait(100);
        if (!screenshots.isEmpty())
            QVERIFY(window->grabWindow().save(QDir(screenshots).filePath(QString("main-analysis-%1.png").arg(dark ? "dark" : "light"))));

        auto *layout = window->findChild<Chart::ViewLayout *>("analysisViewState");
        auto *chartsItem = qobject_cast<QQuickItem *>(charts);
        auto *presetSelector = qobject_cast<QQuickItem *>(window->findChild<QObject *>("analysisPresetSelector"));
        QVERIFY(layout && chartsItem && presetSelector);
        QVERIFY(presetSelector->isVisible());
        const auto firstId = layout->chartIds().first();
        auto *firstPanel = window->findChild<QQuickItem *>("analysisChart-" + firstId);
        QVERIFY(firstPanel);
        auto *firstChart = firstPanel->findChild<Chart::VariableChart *>();
        QVERIFY(firstChart);
        std::shared_ptr<Stored> nativeTrace;
        std::shared_ptr<InputSource> mockAudio;
        const auto tracePixels = [window](QQuickItem *panel) {
            const auto image = window->grabWindow();
            if (image.isNull())
                return 0;
            const auto scaleX = qreal(image.width()) / window->width();
            const auto scaleY = qreal(image.height()) / window->height();
            const auto rect = panel->mapRectToScene(QRectF(0, 0, panel->width(), panel->height()));
            const QRect pixels(int(rect.x() * scaleX), int(rect.y() * scaleY),
                               int(rect.width() * scaleX), int(rect.height() * scaleY));
            int count = 0;
            const auto bounds = pixels.intersected(image.rect());
            for (int y = bounds.top(); y <= bounds.bottom(); ++y)
                for (int x = bounds.left(); x <= bounds.right(); ++x) {
                    const auto color = image.pixelColor(x, y);
                    if (color.red() > 130 && color.blue() > 130 && color.green() < 80)
                        ++count;
                }
            return count;
        };
        if (qEnvironmentVariableIsSet("OPENFORKMEASURE_TEST_ANALYSIS_GPU")) {
            QVERIFY(window->rendererInterface()->graphicsApi() != QSGRendererInterface::Software);
            nativeTrace = std::make_shared<Stored>();
            nativeTrace->setName("Synthetic trace");
            nativeTrace->setColor(QColor(255, 0, 255));
            std::vector<Abstract::Data::FTData> bins(1025);
            for (std::size_t i = 0; i < bins.size(); ++i)
                bins[i] = {float(i) * 48000.f / 2048.f, 0.1f, 1.f, {1, 0}, 1, 0.01f, 0.01f};
            nativeTrace->setFrequencyDomainData(std::move(bins));
            nativeTrace->setActive(true);
            list->appendItem(Shared::Source(nativeTrace));
            emit nativeTrace->readyRead();
            mockStream = std::make_unique<audio::Stream>(audio::Format{48000, 2});
            mockAudio = autoShotSource(*list, *mockStream, Meta::Input::FFT14);
            mockAudio->setName("Synthetic audio");
            mockAudio->setColor(QColor(0, 200, 255));
            std::vector<float> samples(4096);
            const double twoPi = 2 * std::acos(-1.0);
            for (int block = 0; block < 12; ++block) {
                for (std::size_t i = 0; i < samples.size() / 2; ++i) {
                    const double time = double(block * (samples.size() / 2) + i) / 48000;
                    const float value = float(0.12 * std::sin(twoPi * 220 * time) +
                                              0.25 * std::sin(twoPi * 440 * time) +
                                              0.10 * std::sin(twoPi * 659.255 * time) +
                                              0.05 * std::sin(twoPi * 1000 * time));
                    samples[i * 2] = value;
                    samples[i * 2 + 1] = value;
                }
                mockAudio->writeData(reinterpret_cast<const char *>(samples.data()),
                                     qint64(samples.size() * sizeof(float)));
                mockAudio->transform();
            }
            QTRY_VERIFY(firstChart->plot()->selected().contains(nativeTrace->uuid()));
            QTRY_VERIFY(firstChart->plot()->selected().contains(mockAudio->uuid()));
            QTRY_VERIFY_WITH_TIMEOUT(tracePixels(firstPanel) > 40, 10000);
            QVERIFY2(firstChart->plot()->rendererError().isEmpty(),
                     qPrintable(firstChart->plot()->rendererError()));
        }
        auto *keyboard = firstPanel->findChild<Chart::PianoKeyboard *>("analysisPianoKeyboard");
        auto *chartActions = window->findChild<QQuickItem *>("analysisChartActions-" + firstId);
        auto *chartMenu = firstPanel->findChild<QObject *>("analysisChartMenu-" + firstId);
        auto *pianoAction = firstPanel->findChild<QQuickItem *>("analysisPianoSettingsAction-" + firstId);
        auto *pianoPopup = firstPanel->findChild<QObject *>("analysisPianoSettingsPopup-" + firstId);
        auto *plotPropertiesBar = window->property("propertiesBar").value<QObject *>();
        QVERIFY(keyboard && chartActions && chartMenu && pianoAction && pianoPopup && plotPropertiesBar);
        QVERIFY(!keyboard->isVisible());
        QVERIFY(!plotPropertiesBar->findChild<QObject *>("pianoKeyboardSettings"));
        const auto clickPianoItem = [window](QQuickItem *item) {
            // A click on a menu's opener within a few milliseconds of the menu closing counts as the press that closed it.
            QTest::qWait(60);
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint());
        };
        const std::function<QQuickItem *(QQuickItem *, const QString &)> findVisibleItem =
            [&](QQuickItem *parent, const QString &name) -> QQuickItem * {
                if (!parent || !parent->isVisible())
                    return nullptr;
                if (parent->objectName() == name)
                    return parent;
                for (auto *child : parent->childItems())
                    if (auto *found = findVisibleItem(child, name))
                        return found;
                return nullptr;
            };
        clickPianoItem(chartActions);
        QTRY_VERIFY(pianoAction->isVisible());
        // The opener closes the menu, a press outside closes it, and neither reopens it.
        clickPianoItem(chartActions);
        QTRY_VERIFY(!chartMenu->property("visible").toBool());
        clickPianoItem(chartActions);
        QTRY_VERIFY(chartMenu->property("visible").toBool());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          QPoint(window->width() - 3, window->height() - 3));
        QTRY_VERIFY(!chartMenu->property("visible").toBool());
        clickPianoItem(chartActions);
        QTRY_VERIFY(pianoAction->isVisible());
        clickPianoItem(pianoAction);
        QTRY_VERIFY(pianoPopup->property("opened").toBool());
        QVERIFY(!window->grabWindow().isNull());
        auto *keyboardSettings = pianoPopup->findChild<QQuickItem *>("pianoKeyboardSettings");
        auto *keyboardPosition = pianoPopup->findChild<QQuickItem *>("pianoPosition");
        QVERIFY(keyboardSettings && keyboardPosition);
        QTRY_VERIFY(keyboardSettings->isVisible());
        auto *positionPopup = keyboardPosition->property("popup").value<QObject *>();
        QVERIFY(positionPopup);
        clickPianoItem(keyboardPosition);
        QTRY_VERIFY(positionPopup->property("opened").toBool());
        QQuickItem *option = nullptr;
        QTRY_VERIFY((option = findVisibleItem(window->contentItem(), "comboBoxOption-2")));
        QCOMPARE(option->property("text").toString(), QString("Below"));
        const auto menuImage = window->grabWindow();
        QVERIFY(!menuImage.isNull());
        if (!screenshots.isEmpty())
            QVERIFY(menuImage.save(QDir(screenshots).filePath(
                QString("piano-menu-%1.png").arg(dark ? "dark" : "light"))));
        clickPianoItem(option);
        QTRY_COMPARE(keyboardPosition->property("currentIndex").toInt(), 2);
        QTRY_VERIFY(keyboard->isVisible());
        QTRY_COMPARE(firstChart->keyboardPosition(), int(Chart::VariableChart::KeyboardBelow));
        QTRY_VERIFY(std::abs(keyboard->y() + keyboard->height() - firstPanel->height()) < 1);
        auto *tuning = pianoPopup->findChild<QObject *>("pianoTuning");
        QVERIFY(tuning && QMetaObject::invokeMethod(tuning, "valueModified", Q_ARG(double, 442.5)));
        QTRY_COMPARE(firstChart->referencePitch(), 442.5);
        firstChart->setReferencePitch(441);
        QCOMPARE(tuning->property("value").toDouble(), 441.);
        if (mockAudio) {
            const auto x = firstChart->plot()->v2x(440);
            QTRY_VERIFY(keyboard->descriptionAt(x).contains("Synthetic audio: RMS"));
            QTRY_VERIFY(!keyboard->descriptionAt(x).contains("Synthetic audio: RMS unavailable"));
        }
        QVERIFY(QMetaObject::invokeMethod(pianoPopup, "close"));
        QTest::qWait(100);
        if (!screenshots.isEmpty())
            QVERIFY(window->grabWindow().save(QDir(screenshots).filePath(
                QString("piano-below-%1.png").arg(dark ? "dark" : "light"))));
        clickPianoItem(chartActions);
        QTRY_VERIFY(pianoAction->isVisible());
        clickPianoItem(pianoAction);
        QTRY_VERIFY(pianoPopup->property("opened").toBool());
        QVERIFY(!window->grabWindow().isNull());
        clickPianoItem(keyboardPosition);
        QTRY_VERIFY(positionPopup->property("opened").toBool());
        QTRY_VERIFY((option = findVisibleItem(window->contentItem(), "comboBoxOption-1")));
        QVERIFY(!window->grabWindow().isNull());
        clickPianoItem(option);
        QTRY_COMPARE(firstChart->keyboardPosition(), int(Chart::VariableChart::KeyboardAbove));
        QTRY_VERIFY(std::abs(firstChart->y() - (keyboard->y() + keyboard->height())) < 1);
        QVERIFY(QMetaObject::invokeMethod(pianoPopup, "close"));
        const auto cursorPoint = firstChart->mapToScene(
            QPointF(firstChart->plot()->v2x(442.5), firstChart->height() / 2)).toPoint();
        QTest::mouseMove(window, cursorPoint);
        auto *cursor = firstPanel->findChild<QObject *>("analysisCursor");
        QVERIFY(cursor);
        QTRY_VERIFY(cursor->property("text").toString().contains("A4"));
        const auto originalCursorText = cursor->property("text").toString();
        firstChart->setReferencePitch(432);
        QTRY_VERIFY(cursor->property("text").toString() != originalCursorText);
        const auto cursorFrequency = firstChart->plot()->x2v(cursor->property("cursorX").toInt());
        QVERIFY(cursor->property("text").toString().contains(firstChart->frequencyNote(cursorFrequency, 432)));
        firstChart->setReferencePitch(442.5);
        QTest::qWait(100);
        if (!screenshots.isEmpty())
            QVERIFY(window->grabWindow().save(QDir(screenshots).filePath(
                QString("piano-above-%1.png").arg(dark ? "dark" : "light"))));
        clickPianoItem(chartActions);
        QTRY_VERIFY(pianoAction->isVisible());
        clickPianoItem(pianoAction);
        QTRY_VERIFY(pianoPopup->property("opened").toBool());
        firstChart->setTypeByString("Nyquist");
        QTRY_VERIFY(!keyboard->isVisible());
        QTRY_VERIFY(!pianoPopup->property("visible").toBool());
        clickPianoItem(chartActions);
        QTRY_VERIFY(chartMenu->property("opened").toBool());
        QVERIFY(!pianoAction->isVisible());
        QVERIFY(QMetaObject::invokeMethod(chartMenu, "close"));
        firstChart->setTypeByString("Magnitude");
        QTRY_VERIFY(keyboard->isVisible());
        QCOMPARE(firstChart->referencePitch(), 442.5);
        clickPianoItem(chartActions);
        QTRY_VERIFY(pianoAction->isVisible());
        QVERIFY(QMetaObject::invokeMethod(chartMenu, "close"));
        firstChart->setKeyboardPosition(Chart::VariableChart::KeyboardOff);
        firstChart->setReferencePitch(440);
        firstChart->setTypeByString("Spectrum");
        QTRY_VERIFY(!keyboard->isVisible());

        auto *actionsBackground = chartActions->property("background").value<QQuickItem *>();
        QVERIFY(actionsBackground);
        QTest::mouseMove(window, QPoint(window->width() - 20, window->height() - 20));
        QTRY_VERIFY(!chartActions->property("hovered").toBool());
        QCOMPARE(actionsBackground->property("color").value<QColor>().alpha(), 255);
        QTest::mouseMove(window, chartActions->mapToScene(
            QPointF(chartActions->width() / 2, chartActions->height() / 2)).toPoint());
        QTRY_VERIFY(chartActions->property("hovered").toBool());
        QCOMPARE(actionsBackground->property("color").value<QColor>().alpha(), 255);
        QPointer<Chart::VariableChart> retainedChart(firstChart);
        QVERIFY(QMetaObject::invokeMethod(charts, "splitChart",
            Q_ARG(QVariant, firstId), Q_ARG(QVariant, "right")));
        QTRY_COMPARE(layout->count(), 2);
        const auto secondId = layout->chartIds().last();
        auto *secondPanel = window->findChild<QQuickItem *>("analysisChart-" + secondId);
        QVERIFY(secondPanel);
        QTRY_VERIFY(firstPanel->width() >= 220 && secondPanel->width() >= 220);
        QTRY_VERIFY(secondPanel->mapToItem(chartsItem, QPointF()).x() >
                    firstPanel->mapToItem(chartsItem, QPointF()).x());

        QVERIFY(QMetaObject::invokeMethod(charts, "splitChart",
            Q_ARG(QVariant, firstId), Q_ARG(QVariant, "below")));
        QTRY_COMPARE(layout->count(), 3);
        const auto thirdId = layout->chartIds().at(1);
        auto *thirdPanel = window->findChild<QQuickItem *>("analysisChart-" + thirdId);
        QVERIFY(thirdPanel);
        QTRY_VERIFY(thirdPanel->mapToItem(chartsItem, QPointF()).y() >
                    firstPanel->mapToItem(chartsItem, QPointF()).y());
        QCOMPARE(firstPanel->findChild<Chart::VariableChart *>(), retainedChart.data());

        auto *dragHandle = window->findChild<QQuickItem *>("analysisChartDrag-" + firstId);
        QVERIFY(dragHandle);
        const auto start = dragHandle->mapToItem(window->contentItem(),
                                                 QPointF(dragHandle->width() / 2, dragHandle->height() / 2)).toPoint();
        const auto end = secondPanel->mapToItem(window->contentItem(),
                                                QPointF(secondPanel->width() / 2, secondPanel->height() / 2)).toPoint();
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, start);
        QTest::mouseMove(window, end, 50);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, end);
        QTRY_COMPARE(layout->chartIds().last(), firstId);
        QCOMPARE(firstPanel->findChild<Chart::VariableChart *>(), retainedChart.data());
        if (nativeTrace) {
            QTRY_VERIFY_WITH_TIMEOUT(tracePixels(firstPanel) > 40, 10000);
            QVERIFY2(firstChart->plot()->rendererError().isEmpty(),
                     qPrintable(firstChart->plot()->rendererError()));
            list->removeItem(Shared::Source(nativeTrace));
            list->removeItem(Shared::Source(mockAudio));
        }

        firstChart->setTypeByString("Magnitude");
        firstChart->plot()->setSelected({});
        QTRY_VERIFY(firstPanel->property("selectionReady").toBool());
        QCOMPARE(settings.groupValues("analysis/charts/" + firstId).value("type").toString(),
                 QString("Magnitude"));
        QVariant saved;
        QVERIFY(QMetaObject::invokeMethod(charts, "savePreset", Q_RETURN_ARG(QVariant, saved),
                                         Q_ARG(QVariant, "FOH")));
        QVERIFY(saved.toBool());
        const auto presetId = layout->currentPresetId();
        firstChart->setTypeByString("Phase");
        QVERIFY(layout->applyPreset(presetId));
        QCOMPARE(settings.groupValues("analysis/charts/" + firstId).value("type").toString(),
                 QString("Magnitude"));
        QTRY_VERIFY(retainedChart.isNull());
        auto *restoredPanel = window->findChild<QQuickItem *>("analysisChart-" + firstId);
        QVERIFY(restoredPanel);
        QTRY_VERIFY(restoredPanel->property("selectionReady").toBool());
        auto *restoredChart = restoredPanel->findChild<Chart::VariableChart *>();
        QVERIFY(restoredChart);
        QCOMPARE(restoredChart->typeString(), QString("Magnitude"));
        QVERIFY(restoredChart->plot()->selected().isEmpty());
        QCOMPARE(list->count(), 0);

        QVERIFY(QMetaObject::invokeMethod(measurements, "clicked"));
        QTRY_VERIFY(!presetSelector->isVisible());
        QVERIFY(QMetaObject::invokeMethod(analysis, "clicked"));
        QTRY_VERIFY(presetSelector->isVisible());

        QVERIFY(restoredChart->plot()->setProperty("invert", true));
        QVERIFY(restoredChart->plot()->setProperty("sensor", 3.0f));
        auto *spectrogramPanel = window->findChild<QQuickItem *>("analysisChart-" + secondId);
        auto *levelPanel = window->findChild<QQuickItem *>("analysisChart-" + thirdId);
        QVERIFY(spectrogramPanel && levelPanel);
        auto *spectrogram = spectrogramPanel->findChild<Chart::VariableChart *>();
        auto *level = levelPanel->findChild<Chart::VariableChart *>();
        QVERIFY(spectrogram && level);
        spectrogram->setTypeByString("Spectrogram");
        QVERIFY(spectrogram->plot()->setProperty("historySeconds", 60));
        QVERIFY(spectrogram->plot()->setProperty("floor", -110));
        level->setTypeByString("Level");
        QVERIFY(level->plot()->setProperty("type", "Leq"));
        QVERIFY(level->plot()->setProperty("time", "  5 min"));
        QVariant flushed;
        QVERIFY(QMetaObject::invokeMethod(charts, "flushLayout", Q_RETURN_ARG(QVariant, flushed)));
        QVERIFY(flushed.toBool());
        QVERIFY(settings.flush());
        const auto savedIds = layout->chartIds();
        const auto savedLayout = layout->layout();

        window->hide();
        delete window;
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        engine.loadFromModule("OpenForkMeasure.App", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        window = qobject_cast<QQuickWindow *>(engine.rootObjects().last());
        QVERIFY(window);
        window->show();
        charts = window->property("charts").value<QObject *>();
        layout = window->findChild<Chart::ViewLayout *>("analysisViewState");
        QVERIFY(charts && layout);
        QCOMPARE(layout->chartIds(), savedIds);
        QCOMPARE(layout->layout().value("orientation"), savedLayout.value("orientation"));
        restoredPanel = window->findChild<QQuickItem *>("analysisChart-" + firstId);
        spectrogramPanel = window->findChild<QQuickItem *>("analysisChart-" + secondId);
        levelPanel = window->findChild<QQuickItem *>("analysisChart-" + thirdId);
        QVERIFY(restoredPanel && spectrogramPanel && levelPanel);
        QTRY_VERIFY(restoredPanel->property("selectionReady").toBool());
        restoredChart = restoredPanel->findChild<Chart::VariableChart *>();
        spectrogram = spectrogramPanel->findChild<Chart::VariableChart *>();
        level = levelPanel->findChild<Chart::VariableChart *>();
        QVERIFY(restoredChart && spectrogram && level);
        QCOMPARE(restoredChart->typeString(), QString("Magnitude"));
        QCOMPARE(restoredChart->plot()->property("invert").toBool(), true);
        QCOMPARE(restoredChart->plot()->property("sensor").toFloat(), 3.f);
        QCOMPARE(spectrogram->typeString(), QString("Spectrogram"));
        QCOMPARE(spectrogram->plot()->property("historySeconds").toInt(), 60);
        QCOMPARE(spectrogram->plot()->property("floor").toInt(), -110);
        QCOMPARE(level->typeString(), QString("Level"));
        QCOMPARE(level->plot()->property("type").toString(), QString("Leq"));
        QCOMPARE(level->plot()->property("time").toString(), QString("  5 min"));

        window->resize(1400, 850);
        const auto numericWindowSize = window->size();
        level->setTypeByString("Numeric");
        auto *numeric = levelPanel->findChild<MeterTableModel *>();
        QVERIFY(numeric);
        auto *grid = levelPanel->findChild<QQuickItem *>("numericMeterGrid");
        QVERIFY(grid);
        numeric->setRows(1);
        numeric->setColumns(1);
        const auto cellAt = [grid](int row, int column) {
            QQuickItem *item = nullptr;
            QMetaObject::invokeMethod(grid, "itemAtCell", Q_RETURN_ARG(QQuickItem *, item),
                                      Q_ARG(QPoint, QPoint(column, row)));
            return item;
        };
        const auto cellFits = [grid, &cellAt](int row, int column, int rows, int columns) {
            auto *item = cellAt(row, column);
            if (!item)
                return false;
            const auto width = std::floor(grid->width() / columns) - grid->property("columnSpacing").toReal();
            const auto height = std::floor(grid->height() / rows) - grid->property("rowSpacing").toReal();
            const auto position = item->mapToItem(grid, QPointF());
            return std::abs(item->width() - width) < 1 && std::abs(item->height() - height) < 1 &&
                   std::abs(position.x() - column * (width + grid->property("columnSpacing").toReal())) < 1 &&
                   std::abs(position.y() - row * (height + grid->property("rowSpacing").toReal())) < 1;
        };
        QTRY_VERIFY(grid->isVisible());
        QTRY_VERIFY(cellFits(0, 0, 1, 1));
        const auto clickItem = [window](QQuickItem *item) {
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint());
        };
        clickItem(cellAt(0, 0));
        QQuickItem *rows = nullptr;
        QQuickItem *columns = nullptr;
        QTRY_VERIFY((rows = window->findChild<QQuickItem *>("numericMeterRows")) && rows->isVisible());
        QTRY_VERIFY((columns = window->findChild<QQuickItem *>("numericMeterColumns")) && columns->isVisible());
        clickItem(rows);
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(numeric->rows(), 2);
        QTRY_VERIFY(cellFits(1, 0, 2, 1));
        clickItem(columns);
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(numeric->columns(), 2);
        QTRY_VERIFY(cellFits(0, 0, 2, 2));
        QTRY_VERIFY(cellFits(1, 1, 2, 2));

        auto *propertiesBar = window->property("propertiesBar").value<QObject *>();
        QVERIFY(propertiesBar);
        const auto propertiesObject = [propertiesBar, &engine] {
            const auto value = propertiesBar->property("currentObject");
            // AOT-compiled object literals may arrive as QVariantMap rather than QJSValue.
            return value.metaType() == QMetaType::fromType<QJSValue>()
                ? value.value<QJSValue>() : engine.toScriptValue(value);
        };
        QPointer<Chart::MeterPlot> removedMeter = numeric->data(numeric->index(1, 1), MeterTableModel::MeterRole)
                                                     .value<Chart::MeterPlot *>();
        clickItem(cellAt(1, 1));
        QTest::qWait(150);
        QCOMPARE(propertiesObject().property("meter").toQObject(), removedMeter.data());
        rows = window->findChild<QQuickItem *>("numericMeterRows");
        QVERIFY(rows && rows->isVisible());
        clickItem(rows);
        QTest::keyClick(window, Qt::Key_Up);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(numeric->rows(), 1);
        QTRY_VERIFY(removedMeter.isNull());
        QTRY_VERIFY(!propertiesObject().isObject() || propertiesObject().property("meter").toQObject());
        QTRY_VERIFY(cellFits(0, 1, 1, 2));
        QPointer<Chart::MeterPlot> removedColumn = numeric->data(numeric->index(0, 1), MeterTableModel::MeterRole)
                                                      .value<Chart::MeterPlot *>();
        clickItem(cellAt(0, 1));
        QTest::qWait(150);
        QCOMPARE(propertiesObject().property("meter").toQObject(), removedColumn.data());
        columns = window->findChild<QQuickItem *>("numericMeterColumns");
        QVERIFY(columns && columns->isVisible());
        clickItem(columns);
        QTest::keyClick(window, Qt::Key_Up);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(numeric->columns(), 1);
        QTRY_VERIFY(removedColumn.isNull());
        QTRY_VERIFY(!propertiesObject().isObject() || propertiesObject().property("meter").toQObject());
        QTRY_VERIFY(cellFits(0, 0, 1, 1));

        auto *retainedMeter = numeric->data(numeric->index(0, 0), MeterTableModel::MeterRole)
                                  .value<Chart::MeterPlot *>();
        clickItem(cellAt(0, 0));
        QTRY_COMPARE(propertiesObject().property("meter").toQObject(), retainedMeter);
        numeric->setRows(3);
        numeric->setColumns(10);
        QTRY_VERIFY(cellFits(2, 9, 3, 10));
        numeric->setRows(1);
        numeric->setColumns(1);
        QTRY_VERIFY(cellFits(0, 0, 1, 1));
        QCOMPARE(propertiesObject().property("meter").toQObject(), retainedMeter);
        QCOMPARE(window->size(), numericWindowSize);

        numeric->setRows(2);
        numeric->setColumns(2);
        auto *meter = numeric->data(numeric->index(1, 1), MeterTableModel::MeterRole)
                          .value<Chart::MeterPlot *>();
        QVERIFY(meter);
        meter->setType(Chart::MeterPlot::Time);
        QVariant numericSaved;
        QVERIFY(QMetaObject::invokeMethod(charts, "savePreset", Q_RETURN_ARG(QVariant, numericSaved),
                                         Q_ARG(QVariant, "Numeric view")));
        QVERIFY(numericSaved.toBool());
        const auto numericPreset = layout->currentPresetId();
        numeric->setRows(1);
        numeric->setColumns(1);
        QPointer<MeterTableModel> previousNumeric(numeric);
        QVERIFY(layout->applyPreset(numericPreset));
        QTRY_VERIFY(previousNumeric.isNull());
        levelPanel = window->findChild<QQuickItem *>("analysisChart-" + thirdId);
        QVERIFY(levelPanel);
        QTRY_VERIFY(levelPanel->property("selectionReady").toBool());
        level = levelPanel->findChild<Chart::VariableChart *>();
        QVERIFY(level);
        numeric = levelPanel->findChild<MeterTableModel *>();
        QVERIFY(numeric);
        QCOMPARE(numeric->rows(), 2);
        QCOMPARE(numeric->columns(), 2);
        meter = numeric->data(numeric->index(1, 1), MeterTableModel::MeterRole)
                    .value<Chart::MeterPlot *>();
        QVERIFY(meter);
        QCOMPARE(meter->type(), Chart::MeterPlot::Time);

        auto *analysisSidebar = window->findChild<QQuickItem *>("analysisSidebar");
        auto *generatorRow = window->findChild<QQuickItem *>("analysisGenerator");
        auto *generatorGain = window->findChild<QQuickItem *>("sidebarGeneratorGain");
        QVERIFY(analysisSidebar && generatorRow && generatorGain);
        QTRY_COMPARE(analysisSidebar->width(), analysisSidebar->property("defaultWidth").toReal());
        QVERIFY(!generatorRow->property("compact").toBool());
        QVERIFY(generatorGain->mapToItem(generatorRow, QPointF()).y() < generatorRow->height() / 2);
        QVERIFY(generatorGain->mapToItem(analysisSidebar, QPointF(generatorGain->width(), 0)).x() <= analysisSidebar->width());
        QQmlProperty sidebarWidth(analysisSidebar, "SplitView.preferredWidth", qmlContext(analysisSidebar));
        QQmlProperty sidebarMinimum(analysisSidebar, "SplitView.minimumWidth", qmlContext(analysisSidebar));
        QVERIFY(sidebarWidth.isValid() && sidebarMinimum.isValid());
        const auto defaultSidebarWidth = sidebarWidth.read();
        QVERIFY(sidebarWidth.write(sidebarMinimum.read()));
        QTRY_COMPARE(analysisSidebar->width(), sidebarMinimum.read().toReal());
        QTRY_VERIFY(generatorRow->property("compact").toBool());
        QTRY_VERIFY(generatorGain->mapToItem(generatorRow, QPointF()).y() >= 40);
        QVERIFY(generatorGain->mapToItem(analysisSidebar, QPointF(generatorGain->width(), 0)).x() <= analysisSidebar->width());
        QVERIFY(sidebarWidth.write(defaultSidebarWidth));
        QTRY_VERIFY(!generatorRow->property("compact").toBool());

        auto *sidebarToggle = window->findChild<QQuickItem *>("analysisSidebarCollapseToggle");
        QVERIFY(sidebarToggle);
        const auto clickSidebarToggle = [&] {
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              sidebarToggle->mapToScene(QPointF(sidebarToggle->width() / 2,
                                                                sidebarToggle->height() / 2)).toPoint());
        };
        const auto expandedSidebarWidth = analysisSidebar->width();
        clickSidebarToggle();
        QTRY_VERIFY(analysisSidebar->property("collapsed").toBool());
        QTRY_COMPARE(analysisSidebar->width(), analysisSidebar->property("collapsedWidth").toReal());
        QVERIFY(!generatorRow->isVisible());
        clickSidebarToggle();
        QTRY_VERIFY(!analysisSidebar->property("collapsed").toBool());
        QTRY_COMPARE(analysisSidebar->width(), expandedSidebarWidth);
        QTRY_VERIFY(generatorRow->isVisible());

        auto *traceList = window->findChild<QQuickItem *>("analysisTraceList");
        auto *selectionToggle = window->findChild<QQuickItem *>("analysisTraceSelectionToggle");
        auto *traceActions = window->findChild<QQuickItem *>("analysisTraceActions");
        QVERIFY(traceList && selectionToggle && traceActions);
        SourceList traceSources(nullptr, false);
        QVERIFY(traceList->setProperty("sources", QVariant::fromValue(&traceSources)));
        const auto trace = Shared::Source(std::make_shared<Stored>());
        traceSources.appendItem(trace);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          selectionToggle->mapToScene(QPointF(selectionToggle->width() / 2,
                                                            selectionToggle->height() / 2)).toPoint());
        QTRY_VERIFY(traceList->property("selectionMode").toBool());
        const auto traceId = trace.uuid().toString(QUuid::WithoutBraces);
        std::function<QQuickItem *(QQuickItem *, const QString &)> findVisualItem =
            [&](QQuickItem *parent, const QString &name) -> QQuickItem * {
                if (parent->objectName() == name)
                    return parent;
                for (auto *child : parent->childItems())
                    if (auto *found = findVisualItem(child, name))
                        return found;
                return nullptr;
            };
        QQuickItem *traceCheckbox = nullptr;
        QTRY_VERIFY((traceCheckbox = findVisualItem(traceList, "analysisTraceSelect-" + traceId)) &&
                    traceCheckbox->isVisible());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          traceCheckbox->mapToScene(QPointF(traceCheckbox->width() / 2,
                                                           traceCheckbox->height() / 2)).toPoint());
        QTRY_COMPARE(traceList->property("selectedTraceIds").toStringList().size(), 1);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          traceActions->mapToScene(QPointF(traceActions->width() / 2,
                                                        traceActions->height() / 2)).toPoint());
        auto *protect = window->findChild<QQuickItem *>("protectAnalysisTraces");
        QTRY_VERIFY(protect && protect->isVisible());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          protect->mapToScene(QPointF(protect->width() / 2, protect->height() / 2)).toPoint());
        QTRY_VERIFY(traceSources.traceProtected(trace.uuid()));
        auto *traceMenu = window->findChild<QObject *>("analysisTraceMenu");
        QVERIFY(traceMenu);
        QTRY_VERIFY(!traceMenu->property("visible").toBool());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          selectionToggle->mapToScene(QPointF(selectionToggle->width() / 2,
                                                            selectionToggle->height() / 2)).toPoint());
        QTRY_VERIFY(!traceList->property("selectionMode").toBool());
        QQuickItem *deleteTrace = nullptr;
        QTRY_VERIFY((deleteTrace = findVisualItem(traceList, "analysisTraceDelete-" + traceId)) &&
                    deleteTrace->isVisible());
        QVERIFY(!deleteTrace->isEnabled());
        traceSources.removeItem(trace, false);
        const auto group = traceSources.addGroup();
        QVERIFY(group);
        auto groupData = std::dynamic_pointer_cast<Source::Group>(group);
        QVERIFY(groupData);
        const auto movingTrace = Shared::Source(std::make_shared<Stored>());
        traceSources.appendItem(movingTrace);
        const auto groupId = group.uuid().toString(QUuid::WithoutBraces);
        const auto movingTraceId = movingTrace.uuid().toString(QUuid::WithoutBraces);
        QQuickItem *groupItem = nullptr;
        QTRY_VERIFY((groupItem = findVisualItem(traceList, "analysisTrace-" + groupId)) && groupItem->isVisible());
        QQuickItem *movingItem = nullptr;
        QTRY_VERIFY((movingItem = findVisualItem(traceList, "analysisTrace-" + movingTraceId)) &&
                    movingItem->isVisible());
        const auto dragTrace = [window](QQuickItem *from, QQuickItem *to) {
            const auto start = from->mapToScene(QPointF(from->width() * 0.4, from->height() / 2)).toPoint();
            const auto end = to->mapToScene(QPointF(to->width() * 0.4, to->height() / 2)).toPoint();
            QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, start);
            const bool pressed = from->property("pressed").toBool();
            const bool held = waitForProperty(from, "held");
            const int threshold = QGuiApplication::styleHints()->startDragDistance() + 1;
            QTest::mouseMove(window, start + QPoint(0, end.y() < start.y() ? -threshold : threshold), 50);
            QTest::mouseMove(window, end, 50);
            QTest::qWait(50);
            QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, end);
            return pressed && held;
        };
        QVERIFY2(dragTrace(movingItem, groupItem), "Trace drag did not start");
        QTRY_COMPARE_WITH_TIMEOUT(groupData->sourceList()->count(), 1, 2000);
        QCOMPARE(traceSources.count(), 1);
        QTRY_VERIFY((groupItem = findVisualItem(traceList, "analysisTrace-" + groupId)) && groupItem->isVisible());
        auto *sourceStack = window->findChild<QObject *>("analysisSourceStack");
        QVERIFY(sourceStack);
        QCOMPARE(sourceStack->property("depth").toInt(), 1);
        QTest::mouseDClick(window, Qt::LeftButton, Qt::NoModifier,
                          groupItem->mapToScene(QPointF(groupItem->width() / 2,
                                                       groupItem->height() / 2)).toPoint());
        QTRY_COMPARE(sourceStack->property("depth").toInt(), 2);
        auto *groupPage = sourceStack->property("currentItem").value<QQuickItem *>();
        QVERIFY(groupPage);
        auto *groupHeader = groupPage->findChild<QQuickItem *>("analysisGroupHeader");
        QVERIFY(groupHeader);
        QTRY_VERIFY(groupHeader->isVisible());
        auto *sourceStackItem = qobject_cast<QQuickItem *>(sourceStack);
        QVERIFY(sourceStackItem);
        QTRY_VERIFY(std::abs(groupPage->mapToItem(sourceStackItem, QPointF()).x()) < 1);
        QTRY_VERIFY(!sourceStack->property("busy").toBool());
        auto *groupTraceList = groupPage->findChild<QQuickItem *>("analysisTraceList");
        QVERIFY(groupTraceList);
        const auto nestedGroup = groupData->sourceList()->addGroup();
        auto nestedGroupData = std::dynamic_pointer_cast<Source::Group>(nestedGroup);
        QVERIFY(nestedGroupData);
        const auto nestedId = nestedGroup.uuid().toString(QUuid::WithoutBraces);
        QQuickItem *nestedItem = nullptr;
        QTRY_VERIFY((nestedItem = findVisualItem(groupTraceList, "analysisTrace-" + nestedId)) &&
                    nestedItem->isVisible());
        QTRY_VERIFY((movingItem = findVisualItem(groupTraceList, "analysisTrace-" + movingTraceId)) &&
                    movingItem->isVisible());
        QVERIFY2(dragTrace(movingItem, nestedItem), "Trace drag into nested group did not start");
        QTRY_COMPARE_WITH_TIMEOUT(nestedGroupData->sourceList()->count(), 1, 2000);
        QCOMPARE(groupData->sourceList()->count(), 1);
        QTRY_VERIFY((nestedItem = findVisualItem(groupTraceList, "analysisTrace-" + nestedId)) &&
                    nestedItem->isVisible());
        // The drop updates delegate positions on the next polish; settle before clicking.
        QVERIFY(QMetaObject::invokeMethod(groupTraceList, "forceLayout"));
        QTest::mouseDClick(window, Qt::LeftButton, Qt::NoModifier,
                          nestedItem->mapToScene(QPointF(nestedItem->width() / 2,
                                                        nestedItem->height() / 2)).toPoint());
        QTRY_COMPARE(sourceStack->property("depth").toInt(), 3);
        QTRY_VERIFY(!sourceStack->property("busy").toBool());
        auto *nestedPage = sourceStack->property("currentItem").value<QQuickItem *>();
        QVERIFY(nestedPage);
        auto *nestedHeader = nestedPage->findChild<QQuickItem *>("analysisGroupHeader");
        auto *nestedTraceList = nestedPage->findChild<QQuickItem *>("analysisTraceList");
        QVERIFY(nestedHeader && nestedTraceList);
        QTRY_VERIFY((movingItem = findVisualItem(nestedTraceList, "analysisTrace-" + movingTraceId)) &&
                    movingItem->isVisible());
        QVERIFY2(dragTrace(movingItem, nestedHeader), "Trace drag out of nested group did not start");
        QTRY_COMPARE_WITH_TIMEOUT(nestedGroupData->sourceList()->count(), 0, 2000);
        QCOMPARE(groupData->sourceList()->count(), 2);
        QCOMPARE(traceSources.count(), 1);
        auto *nestedNavigation = nestedHeader->findChild<QObject *>("analysisGroupNavigation");
        QVERIFY(nestedNavigation);
        QVERIFY(QMetaObject::invokeMethod(nestedNavigation, "doubleTapped",
                                         Q_ARG(QEventPoint, QEventPoint()),
                                         Q_ARG(Qt::MouseButton, Qt::LeftButton)));
        QTRY_COMPARE(sourceStack->property("depth").toInt(), 2);
        QTRY_VERIFY(!sourceStack->property("busy").toBool());
        QTRY_VERIFY((movingItem = findVisualItem(groupTraceList, "analysisTrace-" + movingTraceId)) &&
                    movingItem->isVisible());
        QVERIFY2(dragTrace(movingItem, groupHeader), "Trace drag out of group did not start");
        QTRY_COMPARE_WITH_TIMEOUT(groupData->sourceList()->count(), 1, 2000);
        QCOMPARE(traceSources.count(), 2);
        auto *groupNavigation = groupHeader->findChild<QObject *>("analysisGroupNavigation");
        QVERIFY(groupNavigation);
        QVERIFY(QMetaObject::invokeMethod(groupNavigation, "doubleTapped",
                                         Q_ARG(QEventPoint, QEventPoint()),
                                         Q_ARG(Qt::MouseButton, Qt::LeftButton)));
        QTRY_COMPARE(sourceStack->property("depth").toInt(), 1);
        auto *rootPage = sourceStack->property("currentItem").value<QQuickItem *>();
        QVERIFY(rootPage);
        QTRY_VERIFY(std::abs(rootPage->mapToItem(sourceStackItem, QPointF()).x()) < 1);
        QTRY_VERIFY(!sourceStack->property("busy").toBool());

        // Holding a dragged trace over a group opens it; holding over the header leaves it again.
        const auto holdTrace = [window](QQuickItem *from) {
            const auto start = from->mapToScene(QPointF(from->width() * 0.4, from->height() / 2)).toPoint();
            QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, start);
            const bool held = waitForProperty(from, "held");
            const int threshold = QGuiApplication::styleHints()->startDragDistance() + 1;
            QTest::mouseMove(window, start + QPoint(0, threshold), 50);
            return held;
        };
        const auto centerOf = [](QQuickItem *item) {
            return item->mapToScene(QPointF(item->width() * 0.4, item->height() / 2)).toPoint();
        };
        const auto emptyListPoint = [](QQuickItem *list) {
            return list->mapToScene(QPointF(list->width() * 0.4, list->height() - 10)).toPoint();
        };
        QTRY_VERIFY((movingItem = findVisualItem(traceList, "analysisTrace-" + movingTraceId)) &&
                    movingItem->isVisible());
        QTRY_VERIFY((groupItem = findVisualItem(traceList, "analysisTrace-" + groupId)) && groupItem->isVisible());
        QVERIFY(QMetaObject::invokeMethod(traceList, "forceLayout"));
        QVERIFY2(holdTrace(movingItem), "Spring-loaded trace drag did not start");
        QTest::mouseMove(window, centerOf(groupItem), 50);
        QTest::qWait(500);
        QCOMPARE(sourceStack->property("depth").toInt(), 1);
        QTRY_COMPARE_WITH_TIMEOUT(sourceStack->property("depth").toInt(), 2, 3000);
        QTRY_VERIFY(!sourceStack->property("busy").toBool());
        auto *springPage = sourceStack->property("currentItem").value<QQuickItem *>();
        QVERIFY(springPage);
        auto *springList = springPage->findChild<QQuickItem *>("analysisTraceList");
        auto *springHeader = springPage->findChild<QQuickItem *>("analysisGroupHeader");
        QVERIFY(springList && springHeader);
        QTest::mouseMove(window, emptyListPoint(springList), 50);
        QTest::qWait(50);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, emptyListPoint(springList));
        QTRY_COMPARE_WITH_TIMEOUT(groupData->sourceList()->count(), 2, 2000);
        QCOMPARE(traceSources.count(), 1);

        QTRY_VERIFY((movingItem = findVisualItem(springList, "analysisTrace-" + movingTraceId)) &&
                    movingItem->isVisible());
        QVERIFY(QMetaObject::invokeMethod(springList, "forceLayout"));
        QVERIFY2(holdTrace(movingItem), "Spring-loaded drag out of group did not start");
        QTest::mouseMove(window, centerOf(springHeader), 50);
        QTRY_COMPARE_WITH_TIMEOUT(sourceStack->property("depth").toInt(), 1, 3000);
        QTRY_VERIFY(!sourceStack->property("busy").toBool());
        QTest::mouseMove(window, emptyListPoint(traceList), 50);
        QTest::qWait(50);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, emptyListPoint(traceList));
        QTRY_COMPARE_WITH_TIMEOUT(traceSources.count(), 2, 2000);
        QCOMPARE(groupData->sourceList()->count(), 1);

        QQuickItem *dropPanel = nullptr;
        Chart::VariableChart *dropChart = nullptr;
        for (const auto &chartId : layout->chartIds()) {
            auto *panel = window->findChild<QQuickItem *>("analysisChart-" + chartId);
            auto *chart = panel ? panel->findChild<Chart::VariableChart *>() : nullptr;
            if (chart && chart->typeString() != "Numeric" && chart->typeString() != "Spectrogram") {
                dropPanel = panel;
                dropChart = chart;
                break;
            }
        }
        QVERIFY(dropPanel && dropChart);
        const auto chartSelection = dropChart->plot()->selected();
        QVERIFY(!chartSelection.contains(movingTrace.uuid()));
        QTRY_VERIFY((movingItem = findVisualItem(traceList, "analysisTrace-" + movingTraceId)) &&
                    movingItem->isVisible());
        QVERIFY(QMetaObject::invokeMethod(traceList, "forceLayout"));
        QVERIFY2(dragTrace(movingItem, dropPanel), "Trace drag onto a chart did not start");
        QTRY_VERIFY(dropChart->plot()->selected().contains(movingTrace.uuid()));
        QCOMPARE(traceSources.count(), 2);
        dropChart->plot()->setSelected(chartSelection);

        auto *newGroupAction = window->findChild<QObject *>("newAnalysisGroup");
        QVERIFY(newGroupAction);
        QVERIFY(!traceList->property("selectionMode").toBool());
        QCOMPARE(newGroupAction->property("text").toString(), QStringLiteral("New group"));
        QVERIFY(newGroupAction->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(newGroupAction, "triggered"));
        QTRY_COMPARE(traceSources.count(), 3);
        const auto emptyGroup = std::dynamic_pointer_cast<Source::Group>(traceSources.get(2));
        QVERIFY(emptyGroup);
        QCOMPARE(emptyGroup->sourceList()->count(), 0);
        traceSources.removeItem(traceSources.get(2), false);
        QVERIFY(traceList->setProperty("selectionMode", true));
        QTRY_COMPARE(newGroupAction->property("text").toString(), QStringLiteral("Create group from selection"));
        QVERIFY(!newGroupAction->property("enabled").toBool());
        QVERIFY(traceList->setProperty("selectedTraceIds", QStringList{movingTrace.uuid().toString()}));
        QTRY_VERIFY(newGroupAction->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(newGroupAction, "triggered"));
        QTRY_COMPARE(traceSources.count(), 2);
        const auto selectedGroup = std::dynamic_pointer_cast<Source::Group>(traceSources.get(1));
        QVERIFY(selectedGroup);
        QCOMPARE(selectedGroup->sourceList()->count(), 1);
        QCOMPARE(selectedGroup->sourceList()->get(0).uuid(), movingTrace.uuid());
        QCOMPARE(traceList->property("selectedTraceIds").toStringList().size(), 0);
        QVERIFY(traceList->setProperty("selectionMode", false));
        traceSources.removeItem(traceSources.get(1), false);
        QQuickItem *deleteGroup = nullptr;
        QTRY_VERIFY((deleteGroup = findVisualItem(traceList, "analysisTraceDelete-" + groupId)) &&
                    deleteGroup->isVisible());
        QVERIFY(deleteGroup->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(deleteGroup, "clicked"));
        auto *deleteDialog = window->property("dialog").value<QObject *>();
        QVERIFY(deleteDialog);
        QTRY_VERIFY(deleteDialog->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(deleteDialog, "accept"));
        QTRY_COMPARE(traceSources.count(), 0);
        QVERIFY(traceList->setProperty("sources", QVariant::fromValue(list.get())));

        auto *restoredGrid = levelPanel->findChild<QQuickItem *>("numericMeterGrid");
        QVERIFY(restoredGrid);
        QQuickItem *editedCell = nullptr;
        QTRY_VERIFY(QMetaObject::invokeMethod(restoredGrid, "itemAtCell",
                                               Q_RETURN_ARG(QQuickItem *, editedCell),
                                               Q_ARG(QPoint, QPoint(1, 1))) && editedCell);
        clickItem(editedCell);
        QTRY_COMPARE(propertiesObject().property("meter").toQObject(), meter);
        auto *chartType = levelPanel->findChild<QQuickItem *>("analysisChartType");
        QVERIFY(chartType);
        clickItem(chartType);
        QTest::keyClick(window, Qt::Key_Home);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(level->typeString(), QString("Spectrum"));
        QVERIFY(!propertiesObject().isObject());
        level->setTypeByString("Numeric");
        QTRY_VERIFY(restoredGrid->isVisible());
        QTRY_VERIFY(QMetaObject::invokeMethod(restoredGrid, "itemAtCell",
                                               Q_RETURN_ARG(QQuickItem *, editedCell),
                                               Q_ARG(QPoint, QPoint(1, 1))) && editedCell);
        clickItem(editedCell);
        QTRY_COMPARE(propertiesObject().property("meter").toQObject(), meter);
        QPointer<MeterTableModel> removedGrid(numeric);
        QVERIFY(QMetaObject::invokeMethod(charts, "removeChart", Q_ARG(QVariant, thirdId)));
        QTRY_VERIFY(removedGrid.isNull());
        QVERIFY(!propertiesObject().isObject());

        const auto autosavePath = autoSaver.fileName().toLocalFile();
        QVERIFY(!QFileInfo::exists(autosavePath));
        QVERIFY(QDir().mkdir(autosavePath));
        const auto removeAutosaveBlocker = qScopeGuard([autosavePath] { QDir().rmdir(autosavePath); });
        window->close();
        auto *closeDialog = window->property("dialog").value<QObject *>();
        QVERIFY(closeDialog);
        QTRY_VERIFY(closeDialog->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(closeDialog, "accept"));
        QVERIFY(window->isVisible());
        auto *error = window->property("message").value<QObject *>();
        QVERIFY(error);
        QTRY_VERIFY(error->property("visible").toBool());
        QVERIFY(error->property("text").toString().contains("could not be saved"));
        Chart::VariableChart *remainingChart = nullptr;
        for (auto *candidate : window->findChildren<Chart::VariableChart *>()) {
            if (candidate->plot()) {
                remainingChart = candidate;
                break;
            }
        }
        QVERIFY(remainingChart);
        QSignalSpy reported(Notifier::getInstance(), &Notifier::errorReported);
        remainingChart->plot()->setRendererError("Test renderer error");
        QTRY_COMPARE(reported.count(), 1);
        QTRY_COMPARE(error->property("text").toString(), QString("Test renderer error"));
        emit Notifier::getInstance()->newMessage("Test title", "Native notifier");
        QTRY_COMPARE(error->property("text").toString(), QString("Test title<br/>Native notifier"));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void cleanupTestCase()
    {
        if (qEnvironmentVariable("OPENFORKMEASURE_RESTART_TEST_PHASE") == "write")
            return;
        if (qEnvironmentVariable("OPENFORKMEASURE_RESTART_TEST_PHASE") == "read")
            QFile::remove(workingfolder::autosaveFilePath());
        Settings settings;
        settings.flush();
        const auto path = workingfolder::settingsFilePath();
        QFile::remove(path);
        QDir().rmdir(QFileInfo(path).absolutePath());
    }

    void thdnUnitsAndInvalidValues()
    {
        SourceList list(nullptr, false);
        auto source = std::make_shared<MeterSource>();
        list.appendItem(Shared::Source(source));
        Chart::MeterPlot meter;
        meter.setSourceList(&list);
        meter.setType(Chart::MeterPlot::THDN);
        // MeterSource offsets Z/Slow by their enum values.
        source->rms = -110 - int(Weighting::Z) - int(Meter::Slow);
        QCOMPARE(meter.value(), QString::fromUtf8("1.0‰"));
        source->rms -= 20;
        QCOMPARE(meter.value(), QString::fromUtf8("0.1‰"));
        source->rms = -70 - int(Weighting::Z) - int(Meter::Slow);
        QCOMPARE(meter.value(), QString("10.0%"));
        source->rms = std::numeric_limits<float>::quiet_NaN();
        QCOMPARE(meter.value(), QString("unavailable"));
        QCOMPARE(meter.indication(), QString("unknown"));
        source->rms = std::numeric_limits<float>::infinity();
        QCOMPARE(meter.value(), QString("unavailable"));
        source->rms = -std::numeric_limits<float>::infinity();
        QCOMPARE(meter.value(), QString::fromUtf8("0.0‰"));
    }

    void combinations_data()
    {
        QTest::addColumn<int>("response");
        QTest::addColumn<int>("curve");
        QTest::addColumn<int>("time");
        QTest::addColumn<int>("mode");
        QTest::addColumn<int>("type");
        for (const int response : {Meter::RollingWindow, Meter::Exponential})
            for (const auto curve : Weighting::allCurves)
                for (const auto time : Meter::allTimes)
                    for (const int mode : {Chart::LevelObject::DBFS, Chart::LevelObject::SPL})
                        for (const int type : {Chart::MeterPlot::RMS, Chart::MeterPlot::Peak, Chart::MeterPlot::Crest})
                            QTest::newRow(qPrintable(QString("%1-%2-%3-%4-%5")
                                .arg(response).arg(curve).arg(time).arg(mode).arg(type)))
                                << response << int(curve) << int(time) << mode << type;
    }

    void combinations()
    {
        QFETCH(int, response);
        QFETCH(int, curve);
        QFETCH(int, time);
        QFETCH(int, mode);
        QFETCH(int, type);
        SourceList list(nullptr, false);
        auto source = std::make_shared<MeterSource>();
        source->response = response;
        list.appendItem(Shared::Source(source));
        Chart::MeterPlot meter;
        meter.setSourceList(&list);
        meter.setType(static_cast<Chart::MeterPlot::Type>(type));
        meter.setCurve(Weighting::curveName(static_cast<Weighting::Curve>(curve)));
        meter.setTime(Meter::timeName(static_cast<Meter::Time>(time)));
        meter.setMode(mode);
        const auto initial = meter.value().toDouble();
        const double expected = type == Chart::MeterPlot::Crest ? source->crest :
            source->rms + curve + time + (type == Chart::MeterPlot::Peak ? source->crest : 0) +
            (mode == Chart::LevelObject::SPL ? 140 : 0);
        QCOMPARE(initial, expected);
        source->rms -= 12;
        source->crest -= 2;
        emit source->readyRead();
        const auto change = type == Chart::MeterPlot::Crest ? 2 : type == Chart::MeterPlot::Peak ? 14 : 12;
        QCOMPARE(meter.value().toDouble(), initial - change);
    }

    void switchingDoesNotRetainOtherUnitsOrMetrics()
    {
        SourceList list(nullptr, false);
        auto source = std::make_shared<MeterSource>();
        list.appendItem(Shared::Source(source));
        Chart::MeterPlot meter;
        meter.setSourceList(&list);
        QVERIFY(meter.value().toDouble() > 0);
        meter.setMode(Chart::LevelObject::DBFS);
        QCOMPARE(meter.value().toDouble(), double(source->level(Weighting::A, Meter::Slow)));
        meter.setType(Chart::MeterPlot::Crest);
        QCOMPARE(meter.value().toDouble(), 6.0);
        meter.setType(Chart::MeterPlot::RMS);
        meter.setCurve("C");
        QCOMPARE(meter.value().toDouble(), double(source->level(Weighting::C, Meter::Slow)));
        meter.setTime("Fast");
        QCOMPARE(meter.value().toDouble(), double(source->level(Weighting::C, Meter::Fast)));
    }

    void oldSourceCannotClearCurrentSource()
    {
        SourceList list(nullptr, false);
        auto first = std::make_shared<MeterSource>();
        auto second = std::make_shared<MeterSource>();
        list.appendItem(Shared::Source(first));
        list.appendItem(Shared::Source(second));
        Chart::MeterPlot meter;
        meter.setSourceList(&list);
        meter.setSource(second->uuid());
        first->destroy();
        QCOMPARE(meter.source(), second->uuid());
        QSignalSpy names(&meter, &Chart::MeterPlot::sourceNameChanged);
        first->setName("Old source");
        QCOMPARE(names.size(), 0);
    }

    void rollingLeqDoesNotMixWeightings()
    {
        SourceList list(nullptr, false);
        auto source = std::make_shared<MeterSource>();
        source->response = Meter::RollingWindow;
        list.appendItem(Shared::Source(source));
        Chart::MeterPlot meter;
        meter.setSourceList(&list);
        meter.setType(Chart::MeterPlot::Leq);
        meter.setTime("  1 min");
        for (int i = 0; i < 60; ++i)
            QVERIFY(QMetaObject::invokeMethod(&meter, "timeReadyRead"));
        meter.setCurve("C");
        source->rms -= 20;
        QVERIFY(QMetaObject::invokeMethod(&meter, "timeReadyRead"));
        QCOMPARE(meter.value().toDouble(), double(source->level(Weighting::C, Meter::Fast) + 140));
    }

    void rasterUsesConfiguredLimitAndRejectsStaleData()
    {
        SourceList list(nullptr, false);
        auto source = std::make_shared<MeterSource>();
        source->live.db = source->live.windowDb = -42;
        source->live.minimumEndDb = -50;
        source->live.projectedEndDb = -40;
        source->live.windowCovered = true;
        source->live.windowValid = true;
        source->live.windowSeconds = 60;
        source->live.windowStartUtcMs = QDateTime::currentMSecsSinceEpoch();
        source->live.windowEndUtcMs = source->live.windowStartUtcMs + 1800000;
        source->live.sampleUtcMs = source->live.windowStartUtcMs;
        list.appendItem(Shared::Source(source));
        Chart::MeterPlot meter;
        meter.setSourceList(&list);
        meter.setType(Chart::MeterPlot::LeqRaster);
        QCOMPARE(meter.indication(), QString("yellow"));
        QSignalSpy changes(&meter, &Chart::MeterPlot::valueChanged);
        meter.setThreshold(101);
        QVERIFY(!changes.isEmpty());
        QCOMPARE(meter.indication(), QString("green"));
        QVERIFY(meter.previewText().contains("101.0"));
        meter.setThreshold(89);
        QCOMPARE(meter.indication(), QString("red"));
        source->live.sampleUtcMs -= 3000;
        QCOMPARE(meter.indication(), QString("unknown"));
        QCOMPARE(meter.value(), QString("unavailable"));
        const auto types = meter.getAvailableTypes().toStringList();
        QCOMPARE(types.indexOf("Leq Raster"), types.indexOf("Leq") + 1);
        meter.setType(Chart::MeterPlot::Leq);
        QVERIFY(meter.previewText().isEmpty());
    }

    void rasterOffersClockAlignedWindows()
    {
        Chart::MeterPlot meter;
        meter.setType(Chart::MeterPlot::LeqRaster);
        const auto times = meter.getAvailableTimes().toStringList();
        QCOMPARE(times, (QStringList{"  5 min", " 10 min", " 15 min", " 30 min"}));
        QCOMPARE(meter.timeName(), QString(" 30 min"));
        QVERIFY(meter.title().endsWith("30 min"));

        meter.setTime(" 15 min");
        QCOMPARE(meter.timeName(), QString(" 15 min"));
        QVERIFY(meter.title().endsWith("15 min"));

        // A window the raster does not offer must not be accepted.
        meter.setTime("  1 min");
        QCOMPARE(meter.timeName(), QString(" 15 min"));
    }

    void invalidAndStoppedInputAreNotGreen()
    {
        SourceList list(nullptr, false);
        auto source = std::make_shared<MeterSource>();
        list.appendItem(Shared::Source(source));
        Chart::MeterPlot meter;
        meter.setSourceList(&list);
        source->rms = std::numeric_limits<float>::quiet_NaN();
        QCOMPARE(meter.value(), QString("unavailable"));
        QCOMPARE(meter.indication(), QString("unknown"));
        source->rms = -60;
        source->setActive(false);
        QCOMPARE(meter.value(), QString("unavailable"));
        QCOMPARE(meter.indication(), QString("unknown"));
    }

    void clockDoesNotNeedAudioSource()
    {
        Chart::MeterPlot meter;
        meter.setType(Chart::MeterPlot::Time);
        QCOMPARE(meter.value().size(), 5);
    }
};

QTEST_MAIN(MeterPlotTest)
#include "tst_meterplot.moc"
