#include <QtTest>
#include <cmath>
#include <limits>
#include <memory>
#include <QStandardPaths>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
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

private slots:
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
