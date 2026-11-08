#include <QtTest>
#include <cmath>
#include <limits>
#include <memory>
#include <thread>
#include <QStandardPaths>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlApplicationEngine>
#include <QQuickWindow>
#include <QPainter>
#include <QQuickPaintedItem>
#include "chart/seriesesitem.h"
#include "chart/meterplot.h"
#include "chart/variablechart.h"
#include "chart/phaseplot.h"
#include "chart/impulseplot.h"
#include "common/settings.h"
#include "common/workingfolder.h"
#include "model/sourcemodel.h"
#include "sourcelist.h"
#include "source/measurement.h"
#include "audio/client.h"
#include "generator/generatorthread.h"
#include "generator/generator.h"
#include "common/appearance.h"
#include "common/autosaver.h"
#include "common/notifier.h"
#include "targettrace.h"
#include "audio/devicemodel.h"
#include "source/union.h"
#include "source/standardline.h"
#include "source/group.h"
#include "remote/server.h"
#include "remote/remoteclient.h"
#include "measurement/dsp/zleveldetector.h"
#include "measurement/workspace.h"
#include "measurement/worker/workerclient.h"
#include "common/recentfilesmodel.h"
#include "generator/channelmodel.h"
#include "model/metertablemodel.h"
#include "source/filtersource.h"
#include "source/sourcewindowing.h"

class MeterSource : public Abstract::Source
{
    Q_OBJECT
    Q_PROPERTY(int levelResponse MEMBER response NOTIFY responseChanged)
public:
    MeterSource() { setActive(true); }
    Shared::Source clone() const override { return {}; }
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
    void correct(float a, float c) { setSplCorrections(a, c); }
    int response = Meter::Exponential;
    float rms = -60;
    float crest = 6;
    math::Leq::LiveValue live;
signals:
    void responseChanged();
};

class MeterPlotTest : public QObject
{
    Q_OBJECT
    std::unique_ptr<GeneratorThread> m_generator;
    std::shared_ptr<Generator> m_navigationGenerator;

private slots:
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
        auto source = std::make_shared<Measurement>(nullptr, false);
        source->m_timerThread.quit();
        QVERIFY(source->m_timerThread.wait(3000));
        source->setGain(gainDb);
        const QVariantMap location{{"enabled", true}, {"method", "transfer"},
            {"measurementLocation", "FOH"}, {"referenceLocationA", "Front row"}, {"referenceLocationC", "Front row"},
            {"correctionADb", 3.5}, {"correctionCDb", -2.0}, {"evidence", "guided comparison"}};
        QVERIFY(source->applyLocationCorrection(location));
        source->Abstract::Source::setActive(true);
        source->attachAudioStream(stream);
        source->setLevelResponse(Meter::Exponential);

        const auto scale = math::Calibration::pressureScaleFromGainDb(source->gain());
        const std::array<Weighting::Curve, 3> curves{Weighting::A, Weighting::C, Weighting::Z};
        std::array<std::unique_ptr<soundlevel::LevelDetector>, 3> detectors;
        for (std::size_t i = 0; i < curves.size(); ++i)
            detectors[i] = std::make_unique<soundlevel::LevelDetector>(rate, scale, curves[i]);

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

    void analysisResetAndFftModeKeepLiveAndCapturedSamples()
    {
        audio::Format format;
        format.sampleRate = 8000;
        format.channelCount = 2;
        audio::Stream stream(format);
        Measurement source(nullptr, false);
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
        const auto capture = source.beginSourceCapture(80, 512);
        QVERIFY(capture);

        const std::vector<float> samples(160, 0.1f);
        const auto utc = QDateTime::currentMSecsSinceEpoch();
        const auto feed = [&](int index) {
            audio::InputTiming timing;
            timing.flags = audio::InputTiming::DevicePositionValid | audio::InputTiming::MonotonicTimeValid |
                           audio::InputTiming::UtcTimeValid;
            timing.devicePosition = quint64(index) * 80;
            timing.monotonicStartNs = 1000000000LL + qint64(index) * 10000000;
            timing.utcStartMs = utc + qint64(index) * 10;
            const auto bytes = reinterpret_cast<const char *>(samples.data());
            const auto size = qint64(samples.size() * sizeof(float));
            source.captureSourceData(bytes, size, timing);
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
        source.setMode(Meta::Measurement::FFT15);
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
        QCOMPARE(capture->state(), soundlevel::SourceCapture::State::Running);
        QCOMPARE(capture->statistics().droppedFrames, quint64(0));
        soundlevel::SampleBlock block;
        quint64 frames = 0;
        while (capture->tryPop(block)) {
            QCOMPARE(block.firstFrame, frames);
            QCOMPARE(block.interleaved, samples);
            frames += block.frameCount;
        }
        QCOMPARE(frames, quint64(24000));
        QVERIFY(source.endSourceCapture(capture));
    }

    void sharedSourceCorrectionsLeaveRawAndTransferSettingsUnchanged()
    {
        Measurement measurement(nullptr, false);
        measurement.setGain(6);
        measurement.setOffset(-3);
        const QVariantMap location{{"enabled", true}, {"method", "transfer"},
            {"measurementLocation", "FOH"}, {"referenceLocationA", "Front row"}, {"referenceLocationC", "Front row"},
            {"correctionADb", 3.5}, {"correctionCDb", -2.0}, {"evidence", "guided comparison"}};
        QVERIFY(measurement.applyLocationCorrection(location));
        QCOMPARE(measurement.gain(), 6.0f);
        QCOMPARE(measurement.offset(), -3.0f);
        Measurement restored(nullptr, false);
        restored.fromJSON(measurement.toJSON());
        QCOMPARE(restored.locationCorrection(), location);
        QCOMPARE(restored.splCorrection(Weighting::A), 3.5f);
        bool recording = true;
        measurement.setConfigurationGuard([&]() { return recording ? QString("source recording") : QString(); });
        QVERIFY(measurement.setProperty("gain", 9));
        QCOMPARE(measurement.gain(), 6.0f);
        QVERIFY(!measurement.configurationError().isEmpty());
        auto disabled = location;
        disabled["enabled"] = false;
        QVERIFY(!measurement.applyLocationCorrection(disabled));
        QCOMPARE(measurement.splCorrection(Weighting::A), 3.5f);
        recording = false;
        QVERIFY(measurement.applyLocationCorrection(disabled));
        QCOMPARE(measurement.splCorrection(Weighting::A), 0.0f);
        QVERIFY(measurement.configurationError().isEmpty());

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
        meter.setMode(Chart::LevelObject::dBfs);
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
        Measurement source;
        source.Abstract::Source::setActive(true);
        int notifications = 0;
        connect(&source, &Abstract::Source::activeChanged, &source, [&]() {
            source.sampleLeq(Weighting::A, "  1 min");
            source.liveLeq(Weighting::A, "  1 min");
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
    }

    void initTestCase()
    {
        QCoreApplication::setOrganizationName("OpenForkMeasureTests");
        QCoreApplication::setApplicationName("ChartTests-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
        QStandardPaths::setTestModeEnabled(true);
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
        qmlRegisterType<SourceModel>("SourceModel", 1, 0, "SourceModel");
        qmlRegisterUncreatableType<SourceList>("SourceModel", 1, 0, "SourceList", "Fixture only");
        qmlRegisterType<Chart::VariableChart>("OpenForkMeasure", 1, 0, "VariableChart");
        qmlRegisterType<audio::DeviceModel>("Audio", 1, 0, "DeviceModel");
        qmlRegisterType<Measurement>("Measurement", 1, 0, "Measurement");
        qmlRegisterUncreatableMetaObject(Filter::staticMetaObject, "Measurement", 1, 0, "FilterFrequency", "Enums only");
        qmlRegisterType<Union>("OpenForkMeasure", 1, 0, "UnionSource");
        qmlRegisterType<Stored>("Stored", 1, 0, "Stored");
        qmlRegisterType<StandardLine>("StandardLine", 1, 0, "StandardLine");
        qmlRegisterUncreatableType<Shared::Source>("OpenForkMeasure", 1, 0, "sourceShared", "Fixture only");
        qmlRegisterType<Settings>("Settings", 1, 0, "Settings");
        qmlRegisterType<Appearance>("OpenForkMeasure", 1, 0, "Appearance");
        qmlRegisterType<Notifier>("OpenForkMeasure", 1, 0, "Notifier");
        qmlRegisterType<Chart::MeterPlot>("OpenForkMeasure", 1, 0, "MeterPlot");
        qmlRegisterType<Source::Group>("OpenForkMeasure", 1, 0, "SourceGroup");
        qmlRegisterType<RecentFilesModel>("OpenForkMeasureModule", 1, 0, "RecentFilesModel");
        qmlRegisterType<GeneratorChannelModel>("OpenForkMeasureModule", 1, 0, "GeneratorChannelModel");
        qmlRegisterType<MeterTableModel>("OpenForkMeasureModule", 1, 0, "MeterTableModel");
        qmlRegisterType<FilterSource>("OpenForkMeasureModule", 1, 0, "FilterSource");
        qmlRegisterType<Windowing>("OpenForkMeasureModule", 1, 0, "Windowing");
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
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("sourceList", &list);
        engine.rootContext()->setContextProperty("applicationAppearance", QVariantMap{{"darkMode", false}});
        engine.rootContext()->setContextProperty("applicationWindow",
            QVariantMap{{"homeFolder", QUrl::fromLocalFile(QDir::tempPath())}});
        Chart::VariableChart chart;
        chart.setTypeByString("Level");
        QQmlComponent component(&engine, QUrl("qrc:/Plot/LevelProperties.qml"));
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
        Settings settings("navigation");
        settings.setValue("layout/measurements/sidebarWidth", 280);
        Appearance appearance(&settings);
        appearance.setDarkMode(dark);
        auto list = std::make_shared<SourceList>(nullptr, false);
        if (!m_navigationGenerator)
            m_navigationGenerator = std::make_shared<Generator>(nullptr);
        auto generator = m_navigationGenerator;
        AutoSaver autoSaver(settings.getGroup("autosaver"), list);
        autoSaver.stop();
        auto *target = TargetTrace::getInstance();
        remote::Client remoteClient(settings.getGroup("apiClient"));
        remoteClient.setSourceList(list);
        remote::Server remoteServer(generator);
        remoteServer.setSourceList(list);
        soundlevel::Workspace workspace(directory.filePath("workspace.sqlite"));
        soundlevel::WorkerClient worker(directory.filePath("worker"), {}, {});
        QQmlApplicationEngine engine;
        auto *context = engine.rootContext();
        context->setContextProperty("appVersion", "Test");
        context->setContextProperty("applicationSettings", &settings);
        context->setContextProperty("applicationAppearance", &appearance);
        context->setContextProperty("sourceList", list.get());
        context->setContextProperty("generatorModel", generator.get());
        context->setContextProperty("targetTraceModel", target);
        context->setContextProperty("notifier", Notifier::getInstance());
        context->setContextProperty("measurementWorkspace", &workspace);
        context->setContextProperty("measurementWorker", &worker);
        context->setContextProperty("autoSaver", &autoSaver);
        context->setContextProperty("remoteServer", &remoteServer);
        context->setContextProperty("remoteClient", &remoteClient);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        engine.load(QUrl("qrc:/main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(1100, 760);
        window->show();
        auto *charts = window->property("charts").value<QObject *>();
        QVERIFY(charts);
        const auto count = charts->property("count");
        auto *measurements = window->findChild<QObject *>("measurementsMode");
        auto *analysis = window->findChild<QObject *>("analysisMode");
        auto *pane = window->findChild<QObject *>("measurementWorkspacePane");
        QVERIFY(measurements && analysis && pane);
        QVERIFY(charts->property("visible").toBool());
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
        auto *newMeasurement = qobject_cast<QQuickItem *>(window->findChild<QObject *>("newLocalMeasurement"));
        QVERIFY(sidebar && title && overview && newMeasurement);
        for (const int height : {540, 760}) {
            window->resize(1100, height);
            QTest::qWait(100);
            QVERIFY(title->mapToItem(sidebar, QPointF()).y() < 30);
            const auto overviewGap = overview->mapToItem(sidebar, QPointF()).y() -
                                     title->mapToItem(sidebar, QPointF()).y() - title->height();
            const auto actionGap = newMeasurement->mapToItem(sidebar, QPointF()).y() -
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
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void cleanupTestCase()
    {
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
        QTest::addColumn<bool>("hold");
        for (const int response : {Meter::RollingWindow, Meter::Exponential})
            for (const auto curve : Weighting::allCurves)
                for (const auto time : Meter::allTimes)
                    for (const int mode : {Chart::LevelObject::dBfs, Chart::LevelObject::SPL})
                        for (const int type : {Chart::MeterPlot::RMS, Chart::MeterPlot::Peak, Chart::MeterPlot::Crest})
                            for (const bool hold : {false, true})
                                QTest::newRow(qPrintable(QString("%1-%2-%3-%4-%5-%6")
                                    .arg(response).arg(curve).arg(time).arg(mode).arg(type).arg(hold)))
                                    << response << int(curve) << int(time) << mode << type << hold;
    }

    void combinations()
    {
        QFETCH(int, response);
        QFETCH(int, curve);
        QFETCH(int, time);
        QFETCH(int, mode);
        QFETCH(int, type);
        QFETCH(bool, hold);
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
        meter.setPeakHold(hold);
        const auto initial = meter.value().toDouble();
        const double expected = type == Chart::MeterPlot::Crest ? source->crest :
            source->rms + curve + time + (type == Chart::MeterPlot::Peak ? source->crest : 0) +
            (mode == Chart::LevelObject::SPL ? 140 : 0);
        QCOMPARE(initial, expected);
        source->rms -= 12;
        source->crest -= 2;
        emit source->readyRead();
        const auto change = type == Chart::MeterPlot::Crest ? 2 : type == Chart::MeterPlot::Peak ? 14 : 12;
        QCOMPARE(meter.value().toDouble(), hold ? initial : initial - change);
        meter.reset();
        QCOMPARE(meter.value().toDouble(), initial - change);
    }

    void switchingDoesNotRetainOtherUnitsOrMetrics()
    {
        SourceList list(nullptr, false);
        auto source = std::make_shared<MeterSource>();
        list.appendItem(Shared::Source(source));
        Chart::MeterPlot meter;
        meter.setSourceList(&list);
        meter.setPeakHold(true);
        QVERIFY(meter.value().toDouble() > 0);
        meter.setMode(Chart::LevelObject::dBfs);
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
