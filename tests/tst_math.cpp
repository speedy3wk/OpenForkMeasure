#include <QtTest>
#include <QtEndian>

#include <cmath>
#include <cstring>
#include <deque>

#include "math/leq.h"
#include "math/calibration.h"
#include "math/meter.h"
#include "math/weighting.h"
#include "chart/levelobject.h"
#include "meta/metameasurement.h"
#include "remote/metatype.h"
#include "remote/tcpreciever.h"
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QTcpServer>
#include <QTcpSocket>

struct CustomRemoteValue {
    int value;
};
Q_DECLARE_METATYPE(CustomRemoteValue)

class MeasurementOptionsFixture : public QObject, public Meta::Measurement
{
    Q_OBJECT
    Q_PROPERTY(Meter::Response levelResponse READ levelResponse WRITE setLevelResponse NOTIFY levelResponseChanged)
public:
    void resetAverage() noexcept override {}
    void applyAutoGain(float) override {}
signals:
    void polarityChanged(bool) override;
    void gainChanged(float) override;
    void offsetChanged(float) override;
    void modeChanged(Meta::Measurement::Mode) override;
    void averageChanged(unsigned int) override;
    void dataChanelChanged(unsigned int) override;
    void referenceChanelChanged(unsigned int) override;
    void averageTypeChanged(Meta::Measurement::AverageType) override;
    void windowFunctionTypeChanged(WindowFunction::Type) override;
    void filtersFrequencyChanged(Filter::Frequency) override;
    void delayChanged(int) override;
    void inputFilterChanged(Meta::Measurement::InputFilter) override;
    void levelResponseChanged(Meter::Response) override;
};

class LevelsFixture : public Abstract::Source
{
    Q_OBJECT
    Q_PROPERTY(int levelResponse MEMBER response)
public:
    int response = Meter::Exponential;
    Shared::Source clone() const override { return {}; }
    void setSampleValue(Weighting::Curve curve, const QString &time, float value)
    {
        m_levelsData.m_sampleLeq[curve][time] = value;
    }
};

class MathTest : public QObject
{
    Q_OBJECT

private slots:
    void leqPreservesConstantLevel();
    void leqUsesEnergeticMean();
    void liveLeqStartsWithPartialSampleEnergy();
    void displayTimelineRetainsSampleEnergyAndGaps();
    void liveLeqBudgetUsesEnergyAndRecentLevel();
    void liveLeqHalfHourRolloverExcludesEarlierEnergy();
    void rollingAndRasterLeqRemainIndependent();
    void liveLeqMissingHistoryAndClockChangesAreExplicit();
    void leqSampleWindowsAreCompleteAndIndependent();
    void leqSampleGapsAndRateChangesResetCoverage();
    void leqLongWindowUsesAllSeconds();
    void integrationTreeTrailingRangesWrap();
    void metersShareOneWeightedSample();
    void sampleLeqUsesExistingRemoteLevelsTransport();
    void remotePeaksRemainDistinctAndMissingPeaksAreUnavailable();
    void currentLeqUsesSharedLiveOrObservedSnapshotEnergy();
    void sampleLeqUsesSharedWeightedEnergy();
    void zWeightingIsFlat();
    void weightingResponse_data();
    void weightingResponse();
    void meterCalculatesRmsAndPeak();
    void meterUsesRollingWindow();
    void meterRollingPeakRetainsRemainingSamples();
    void meterPeakMatchesRemainingWindow();
    void liveLeqRejectsInvalidPartialSecond();
    void meterExponentialStepAndDecay();
    void meterExponentialPeakExpiresWithoutLosingRecordedMaximum();
    void meterResponseSwitchResetsHistory();
    void meterExponentialInvalidInputRequiresReset();
    void circularClearPreservesStorageAndRemovesHistory();
    void measurementLevelResponsePropertyRoundTrip();
    void exponentialMeterReusesOsmWeighting();
    void measurementLevelResponseIsSelectableFromQml();
    void namesRoundTrip();
    void calibrationParsesAndSorts();
    void calibrationInterpolatesAndClamps();
    void acousticGainAndPressureScaleShareSplConvention();
    void remoteHeaderUsesLittleEndianSize();
    void remoteReceiverHandlesFragmentedFrames();
    void remoteReceiverRejectsOversizedFrames();
    void meanSquaredReturnsUnavailableForMissingData();
    void remoteMetaTypesPreserveCustomFallback();
};

void MathTest::leqPreservesConstantLevel()
{
    math::Leq leq;
    leq.setTime("  1 min");

    for (int second = 0; second < 60; ++second) {
        leq.addOneSecondValue(94.0f);
    }

    QVERIFY(std::abs(leq.value() - 94.0f) < 0.001f);
}

void MathTest::liveLeqStartsWithPartialSampleEnergy()
{
    math::Leq leq;
    leq.setSampleRate(8);
    QVERIFY(std::isnan(leq.liveValue(" 30 min").db));
    leq.addSample(0.5f);
    const auto first = leq.liveValue(" 30 min");
    QCOMPARE(first.seconds, 0.125);
    QVERIFY(!first.complete);
    QVERIFY(std::abs(first.db - 20 * std::log10(0.5)) < 1e-10);
    QVERIFY(std::isnan(leq.sampleValue(" 30 min")));
    for (int i = 1; i < 60 * 8; ++i)
        leq.addSample(0.5f);
    const auto minute = leq.liveValue("  1 min");
    QVERIFY(minute.complete);
    QCOMPARE(minute.seconds, 60.0);
    QCOMPARE(minute.db, double(leq.sampleValue("  1 min")));
    QVERIFY(!leq.liveValue(" 30 min").complete);
    leq.reset();
    leq.addSample(0);
    QCOMPARE(leq.liveValue("  1 min").db, -std::numeric_limits<double>::infinity());
}

void MathTest::displayTimelineRetainsSampleEnergyAndGaps()
{
    math::Leq leq;
    leq.setSampleRate(2);
    const auto start = QDateTime::fromString("2026-11-07T10:00:00Z", Qt::ISODate).toMSecsSinceEpoch();
    leq.beginBlock(start, QTimeZone::UTC);
    leq.addSample(1);
    QVERIFY(leq.sampleTimeline().empty());
    leq.addSample(3);
    QCOMPARE(leq.sampleTimeline().size(), std::size_t(1));
    QCOMPARE(leq.sampleTimeline().front().meanSquare, 5.0);
    QCOMPARE(leq.sampleTimeline().front().startUtcMs, start);
    QTest::ignoreMessage(QtWarningMsg, "Live Leq preview restarted after a clock or time-zone discontinuity.");
    leq.beginBlock(start + 5000, QTimeZone::UTC);
    leq.addSample(0);
    leq.addSample(std::numeric_limits<float>::quiet_NaN());
    QVERIFY(!leq.sampleTimeline().back().valid);
    QCOMPARE(leq.sampleTimeline().back().startUtcMs, start + 5000);
    for (int i = 0; i < 4000; ++i)
        leq.addSample(0.5);
    QCOMPARE(leq.sampleTimeline().size(), std::size_t(1800));
    leq.reset();
    QVERIFY(leq.sampleTimeline().empty());
}

void MathTest::liveLeqBudgetUsesEnergyAndRecentLevel()
{
    const auto start = QDateTime(QDate(2026, 11, 3), QTime(9, 0), QTimeZone::UTC).toMSecsSinceEpoch();
    math::Leq leq;
    leq.setSampleRate(4);
    leq.beginBlock(start, QTimeZone::UTC);
    for (int i = 0; i < 40; ++i)
        leq.addSample(2);
    auto preview = leq.livePreview(" 30 min");
    QCOMPARE(preview.budget(0), math::Leq::LiveValue::Reduce);
    QVERIFY(preview.minimumEndDb < 0);
    QVERIFY(std::abs(preview.projectedEndDb - 10 * std::log10(4.0)) < 1e-10);
    for (int i = 0; i < 60 * 4; ++i)
        leq.addSample(0);
    preview = leq.livePreview(" 30 min");
    QCOMPARE(preview.budget(0), math::Leq::LiveValue::Safe);
    QVERIFY(std::abs(preview.minimumEndDb - 10 * std::log10(40.0 / 1800)) < 1e-10);
    QCOMPARE(preview.projectedEndDb, preview.minimumEndDb);

    for (int i = 0; i < 10 * 4; ++i)
        leq.addSample(20);
    QCOMPARE(leq.livePreview(" 30 min").budget(0), math::Leq::LiveValue::Exhausted);
    for (int i = 0; i < 60 * 4; ++i)
        leq.addSample(0);
    QCOMPARE(leq.livePreview(" 30 min").budget(0), math::Leq::LiveValue::Exhausted);

    math::Leq::LiveValue boundary;
    boundary.minimumEndDb = -41;
    QCOMPARE(boundary.budget(99 - 140), math::Leq::LiveValue::Exhausted);
}

void MathTest::liveLeqHalfHourRolloverExcludesEarlierEnergy()
{
    const auto start = QDateTime(QDate(2026, 11, 3), QTime(9, 29, 59, 250),
                                QTimeZone::UTC).toMSecsSinceEpoch();
    math::Leq leq;
    leq.setSampleRate(4);
    leq.beginBlock(start, QTimeZone::UTC);
    leq.addSample(16);
    leq.addSample(0);
    leq.addSample(0);
    leq.addSample(1);
    const auto preview = leq.livePreview(" 30 min");
    QCOMPARE(preview.windowStartUtcMs, start + 750);
    QCOMPARE(preview.windowEndUtcMs, start + 750 + 1800000);
    QCOMPARE(preview.windowSeconds, 0.25);
    QCOMPARE(preview.windowDb, 0.0);
    QVERIFY(preview.windowCovered);
    QVERIFY(std::abs(preview.minimumEndDb - 10 * std::log10(0.25 / 1800)) < 1e-10);
    QVERIFY(preview.db > 10);
    QCOMPARE(math::Leq::halfHourStartUtcMs(start, QTimeZone("Asia/Kathmandu")),
             start - 899250);
}

void MathTest::rollingAndRasterLeqRemainIndependent()
{
    const auto start = QDateTime(QDate(2026, 11, 3), QTime(9, 29), QTimeZone::UTC).toMSecsSinceEpoch();
    math::Leq leq;
    leq.setSampleRate(4);
    leq.beginBlock(start, QTimeZone::UTC);
    for (int i = 0; i < 60 * 4; ++i)
        leq.addSample(1);
    const auto boundary = leq.livePreview(" 30 min");
    QCOMPARE(boundary.db, 0.0);
    QCOMPARE(boundary.windowSeconds, 0.0);
    QVERIFY(std::isnan(boundary.windowDb));

    for (int i = 0; i < 60 * 4; ++i)
        leq.addSample(0.5f);
    const auto live = leq.livePreview(" 30 min");
    QCOMPARE(live.seconds, 120.0);
    QCOMPARE(live.windowSeconds, 60.0);
    QVERIFY(std::abs(live.db - 10 * std::log10(0.625)) < 1e-10);
    QVERIFY(std::abs(live.windowDb - 10 * std::log10(0.25)) < 1e-10);
    QVERIFY(live.windowCovered);
    QCOMPARE(live.budget(-8), math::Leq::LiveValue::Reduce);
    QCOMPARE(live.budget(-5), math::Leq::LiveValue::Safe);
    QCOMPARE(live.budget(-22), math::Leq::LiveValue::Exhausted);
    QCOMPARE(leq.livePreview("  1 min").db, double(leq.sampleValue("  1 min")));
    QCOMPARE(leq.livePreview("  1 min").windowDb, live.windowDb);
}

void MathTest::liveLeqMissingHistoryAndClockChangesAreExplicit()
{
    const auto start = QDateTime(QDate(2026, 11, 3), QTime(9, 10), QTimeZone::UTC).toMSecsSinceEpoch();
    math::Leq leq;
    leq.setSampleRate(4);
    leq.beginBlock(start, QTimeZone::UTC);
    leq.addSample(0.1f);
    QCOMPARE(leq.livePreview(" 30 min").budget(0), math::Leq::LiveValue::Unknown);
    QVERIFY(!leq.livePreview(" 30 min").windowCovered);
    leq.beginBlock(start + 250, QTimeZone::UTC);
    leq.addSample(0.1f);
    QCOMPARE(leq.livePreview(" 30 min").seconds, 0.5);
    QCOMPARE(leq.livePreview(" 30 min").windowSeconds, 0.5);
    QVERIFY(std::abs(leq.livePreview(" 30 min").windowDb - 20 * std::log10(double(0.1f))) < 1e-10);
    leq.beginBlock(start + 60000, QTimeZone::UTC);
    leq.addSample(0);
    QCOMPARE(leq.livePreview(" 30 min").minimumEndDb, -std::numeric_limits<double>::infinity());
    QCOMPARE(leq.livePreview(" 30 min").windowSeconds, 0.25);
    QCOMPARE(leq.livePreview(" 30 min").windowDb, -std::numeric_limits<double>::infinity());
    leq.addSample(std::numeric_limits<float>::quiet_NaN());
    QCOMPARE(leq.livePreview(" 30 min").budget(0), math::Leq::LiveValue::Unknown);
    leq.setSampleRate(8);
    QCOMPARE(leq.livePreview(" 30 min").budget(0), math::Leq::LiveValue::Unknown);
}

void MathTest::leqUsesEnergeticMean()
{
    math::Leq leq;
    leq.setTime("  1 min");

    for (int second = 0; second < 30; ++second) {
        leq.addOneSecondValue(80.0f);
        leq.addOneSecondValue(90.0f);
    }

    const auto expected = 10.0f * std::log10((std::pow(10.0f, 8.0f) + std::pow(10.0f, 9.0f)) / 2.0f);
    QVERIFY(std::abs(leq.value() - expected) < 0.001f);
}

void MathTest::leqSampleWindowsAreCompleteAndIndependent()
{
    math::Leq leq;
    leq.setSampleRate(8);
    for (int i = 0; i < 60 * 8 - 1; ++i)
        leq.addSample(i % 8 == 0 ? 1.0f : 0.0f);
    QVERIFY(std::isnan(leq.sampleValue("  1 min")));
    leq.addSample(0.0f);
    QVERIFY(std::abs(leq.sampleValue("  1 min") - 10.0 * std::log10(1.0 / 8.0)) < 1e-6);
    QVERIFY(std::isnan(leq.sampleValue("  5 min")));
    const auto completed = leq.sampleValue("  1 min");
    for (int i = 0; i < 7; ++i)
        leq.addSample(0.5f);
    QCOMPARE(completed, leq.sampleValue("  1 min"));
    leq.addSample(0.5f);
    const auto expected = 10.0 * std::log10((59.0 / 8.0 + 0.25) / 60.0);
    QVERIFY(std::abs(leq.sampleValue("  1 min") - expected) < 1e-6);
    for (int i = 0; i < 60 * 8; ++i)
        leq.addSample(0.0f);
    QVERIFY(std::isinf(leq.sampleValue("  1 min")));
    QVERIFY(leq.sampleValue("  1 min") < 0);
}

void MathTest::leqSampleGapsAndRateChangesResetCoverage()
{
    math::Leq leq;
    leq.setSampleRate(2);
    for (int i = 0; i < 120; ++i)
        leq.addSample(0.5f);
    QVERIFY(std::abs(leq.sampleValue("  1 min") - 20.0 * std::log10(0.5)) < 1e-6);
    leq.addSample(std::numeric_limits<float>::quiet_NaN());
    leq.addSample(0.5f);
    QVERIFY(std::isnan(leq.sampleValue("  1 min")));
    for (int i = 0; i < 118; ++i)
        leq.addSample(0.5f);
    QVERIFY(std::isnan(leq.sampleValue("  1 min")));
    leq.addSample(0.5f);
    leq.addSample(0.5f);
    QVERIFY(std::isfinite(leq.sampleValue("  1 min")));
    leq.setSampleRate(4);
    QVERIFY(std::isnan(leq.sampleValue("  1 min")));
    for (int i = 0; i < 240; ++i)
        leq.addSample(0.25f);
    QVERIFY(std::abs(leq.sampleValue("  1 min") - 20.0 * std::log10(0.25)) < 1e-6);
    leq.reset();
    QVERIFY(std::isnan(leq.sampleValue("  1 min")));
    QTest::ignoreMessage(QtWarningMsg, "Leq requires a positive sample rate.");
    leq.setSampleRate(0);
    for (int i = 0; i < 240; ++i)
        leq.addSample(1.0f);
    QVERIFY(std::isnan(leq.sampleValue("  1 min")));
    leq.setSampleRate(1);
    for (int i = 0; i < 60; ++i)
        leq.addSample(0.5f);
    QVERIFY(std::isfinite(leq.sampleValue("  1 min")));
}

void MathTest::leqLongWindowUsesAllSeconds()
{
    math::Leq legacy;
    for (int i = 0; i < 7200; ++i)
        legacy.addOneSecondValue(94.0f);
    QVERIFY(std::abs(legacy.value() - 94.0f) < 0.001f);
    math::Leq leq;
    leq.setSampleRate(1);
    for (int i = 0; i < 7200; ++i)
        leq.addSample(0.5f);
    QVERIFY(std::abs(leq.sampleValue("120 min") - 20.0 * std::log10(0.5)) < 1e-6);
    for (int i = 0; i < 3600; ++i)
        leq.addSample(1.0f);
    QVERIFY(std::abs(leq.sampleValue("120 min") - 10.0 * std::log10(0.625)) < 1e-6);
    QCOMPARE(leq.sampleValue(" 60 min"), 0.0f);
    QCOMPARE(leq.sampleValue("  1 min"), 0.0f);
}

void MathTest::integrationTreeTrailingRangesWrap()
{
    math::integration_tree tree(17, 5);
    std::deque<double> expected(17, 0.0);
    for (int i = 0; i < 100; ++i) {
        const double value = i * 0.25;
        tree.add_value(value);
        expected.pop_front();
        expected.push_back(value);
        for (std::size_t count = 0; count <= 17; ++count) {
            double sum = 0;
            for (std::size_t j = expected.size() - count; j < expected.size(); ++j)
                sum += expected[j];
            QCOMPARE(tree.lastValue(count), sum);
        }
    }
    tree.reset();
    QCOMPARE(tree.lastValue(17), 0.0);
}

void MathTest::metersShareOneWeightedSample()
{
    for (const auto response : {Meter::RollingWindow, Meter::Exponential}) {
        for (const auto curve : Weighting::allCurves) {
            Meter sharedFast(curve, Meter::Fast, response);
            Meter sharedSlow(curve, Meter::Slow, response);
            Meter originalFast(curve, Meter::Fast, response);
            Meter originalSlow(curve, Meter::Slow, response);
            for (auto *meter : {&sharedFast, &sharedSlow, &originalFast, &originalSlow})
                meter->setSampleRate(8000);
            for (int i = 0; i < 10000; ++i) {
                const auto sample = static_cast<float>(std::sin(i * 0.1) * 0.25);
                const auto weighted = sharedFast.filterSample(sample);
                sharedFast.addWeighted(weighted);
                sharedSlow.addWeighted(weighted);
                originalFast.add(sample);
                originalSlow.add(sample);
            }
            QCOMPARE(sharedFast.value(), originalFast.value());
            QCOMPARE(sharedSlow.value(), originalSlow.value());
            QCOMPARE(sharedFast.peakSquared(), originalFast.peakSquared());
            QCOMPARE(sharedSlow.peakSquared(), originalSlow.peakSquared());
        }
    }
}

void MathTest::sampleLeqUsesExistingRemoteLevelsTransport()
{
    LevelsFixture source;
    source.setSampleValue(Weighting::A, "  1 min", -6.25f);
    source.setSampleValue(Weighting::C, "  5 min", -std::numeric_limits<float>::infinity());
    const auto packet = QJsonDocument::fromJson(QJsonDocument(source.levels()).toJson()).object();
    QCOMPARE(packet["A"].toObject()["Leq"].toObject()["  1 min"].toDouble(), -6.25);
    QCOMPARE(packet["C"].toObject()["Leq"].toObject()["  5 min"].toString(), QString("-inf"));
    QVERIFY(packet["Z"].toObject()["Leq"].toObject()["  1 min"].isNull());
    LevelsFixture remote;
    remote.setLevels(packet);
    QCOMPARE(remote.sampleLeq(Weighting::A, "  1 min"), -6.25f);
    QVERIFY(std::isinf(remote.level(Weighting::A, Meter::Fast)));
    QVERIFY(remote.level(Weighting::A, Meter::Fast) < 0);
    QVERIFY(std::isinf(remote.sampleLeq(Weighting::C, "  5 min")));
    QVERIFY(remote.sampleLeq(Weighting::C, "  5 min") < 0);
    QVERIFY(std::isnan(remote.sampleLeq(Weighting::Z, "  1 min")));
    source.response = Meter::RollingWindow;
    const auto legacy = source.levels();
    QVERIFY(!legacy["A"].toObject().contains("Leq"));
    remote.setLevels(legacy);
    QVERIFY(std::isnan(remote.sampleLeq(Weighting::A, "  1 min")));
}

void MathTest::remotePeaksRemainDistinctAndMissingPeaksAreUnavailable()
{
    QJsonObject packet;
    for (const auto curve : Weighting::allCurves) {
        QJsonObject values, peaks;
        for (const auto time : Meter::allTimes) {
            values[Meter::timeName(time)] = -60.0 + int(curve) + int(time);
            peaks[Meter::timeName(time)] = -48.0 + int(curve) + int(time);
        }
        values["Peak"] = peaks;
        packet[Weighting::curveName(curve)] = values;
    }
    LevelsFixture source, remote;
    source.setLevels(packet);
    remote.setLevels(QJsonDocument::fromJson(QJsonDocument(source.levels()).toJson()).object());
    for (const auto curve : Weighting::allCurves)
        for (const auto time : Meter::allTimes) {
            QCOMPARE(remote.level(curve, time), -60.f + int(curve) + int(time));
            QCOMPARE(remote.peak(curve, time), -48.f + int(curve) + int(time));
            QCOMPARE(remote.peak(curve, time) - remote.level(curve, time), 12.f);
        }
    auto oldCurve = packet["A"].toObject();
    oldCurve.remove("Peak");
    packet["A"] = oldCurve;
    remote.setLevels(packet);
    QVERIFY(std::isnan(remote.peak(Weighting::A, Meter::Fast)));
    QCOMPARE(remote.level(Weighting::A, Meter::Fast), -60.f);
    auto silentCurve = packet["C"].toObject();
    silentCurve["Peak"] = QJsonObject{{"Fast", "-inf"}, {"Slow", QJsonValue(QJsonValue::Null)}};
    packet["C"] = silentCurve;
    remote.setLevels(packet);
    QCOMPARE(remote.peak(Weighting::C, Meter::Fast), -std::numeric_limits<float>::infinity());
    QVERIFY(std::isnan(remote.peak(Weighting::C, Meter::Slow)));
}

void MathTest::currentLeqUsesSharedLiveOrObservedSnapshotEnergy()
{
    LevelsFixture source;
    source.setActive(true);
    math::Leq snapshots;
    snapshots.setTime(" 30 min");
    snapshots.addOneSecondValue(-60);
    source.response = Meter::RollingWindow;
    QCOMPARE(source.currentLeq(Weighting::A, " 30 min", snapshots).db, -60.0);
    source.setSampleValue(Weighting::A, " 30 min", -42);
    source.response = Meter::Exponential;
    QCOMPARE(source.currentLeq(Weighting::A, " 30 min", snapshots).db, -42.0);
    source.setActive(false);
    QVERIFY(std::isnan(source.currentLeq(Weighting::A, " 30 min", snapshots).db));
}

void MathTest::sampleLeqUsesSharedWeightedEnergy()
{
    constexpr unsigned int rate = 8000;
    for (const auto curve : Weighting::allCurves) {
        math::Leq leq;
        leq.setSampleRate(rate);
        Meter meter(curve, Meter::Fast, Meter::Exponential);
        meter.setSampleRate(rate);
        soundlevel::EnergyAccumulator reference(
            rate, soundlevel::EnergyAccumulator::referencePressurePa);
        for (unsigned int i = 0; i < rate * 60; ++i) {
            const auto sample = static_cast<float>(std::sin(2.0 * M_PI * 440.0 * i / rate) * 0.25);
            const auto weighted = meter.filterSample(sample);
            meter.addWeighted(weighted);
            leq.addSample(weighted);
            reference.addSamples(&weighted, 1);
        }
        QVERIFY(reference.result().valid);
        QVERIFY(std::abs(leq.sampleValue("  1 min") - reference.result().leqDb) < 1e-5);
    }
}

void MathTest::meterPeakMatchesRemainingWindow()
{
    for (const auto response : {Meter::RollingWindow, Meter::Exponential})
        for (const auto time : Meter::allTimes) {
            Meter meter(Weighting::Z, time, response);
            meter.setSampleRate(128);
            const std::size_t window = time == Meter::Fast ? 16 : 128;
            std::deque<double> samples;
            for (int i = 0; i < 1024; ++i) {
                const double sample = i < 800 ? ((i * 37) % 101) / 100.0 - 0.5 : 0;
                const double square = sample * sample;
                samples.push_back(square);
                if (samples.size() > window)
                    samples.pop_front();
                meter.addWeighted(sample);
                QCOMPARE(meter.peakSquared(), *std::max_element(samples.begin(), samples.end()));
            }
        }
}

void MathTest::zWeightingIsFlat()
{
    Weighting weighting(Weighting::Z, 48000);

    QCOMPARE(weighting(0.0f), 0.0f);
    QCOMPARE(weighting(0.25f), 0.25f);
    QCOMPARE(weighting(-0.75f), -0.75f);
}

void MathTest::weightingResponse_data()
{
    QTest::addColumn<int>("curve");
    QTest::addColumn<float>("frequency");
    QTest::addColumn<float>("expectedDb");
    QTest::addColumn<float>("toleranceDb");

    QTest::newRow("A 100 Hz") << static_cast<int>(Weighting::A) << 100.0f << -19.1f << 0.3f;
    QTest::newRow("A 1 kHz") << static_cast<int>(Weighting::A) << 1000.0f << 0.0f << 0.1f;
    QTest::newRow("C 100 Hz") << static_cast<int>(Weighting::C) << 100.0f << -0.3f << 0.2f;
    QTest::newRow("C 1 kHz") << static_cast<int>(Weighting::C) << 1000.0f << 0.0f << 0.1f;
}

void MathTest::weightingResponse()
{
    QFETCH(int, curve);
    QFETCH(float, frequency);
    QFETCH(float, expectedDb);
    QFETCH(float, toleranceDb);

    constexpr int sampleRate = 48000;
    constexpr int settleSamples = sampleRate;
    constexpr int measuredSamples = sampleRate;
    Weighting weighting(static_cast<Weighting::Curve>(curve), sampleRate);
    double inputEnergy = 0.0;
    double outputEnergy = 0.0;

    for (int sampleIndex = 0; sampleIndex < settleSamples + measuredSamples; ++sampleIndex) {
        const auto input = 0.5f * std::sin(2.0f * static_cast<float>(M_PI) * frequency * sampleIndex / sampleRate);
        const auto output = weighting(input);
        if (sampleIndex >= settleSamples) {
            inputEnergy += input * input;
            outputEnergy += output * output;
        }
    }

    const auto responseDb = 10.0 * std::log10(outputEnergy / inputEnergy);
    QVERIFY2(std::abs(responseDb - expectedDb) <= toleranceDb,
             qPrintable(QString("response %1 dB, expected %2 +/- %3 dB")
                        .arg(responseDb).arg(expectedDb).arg(toleranceDb)));
}

void MathTest::meterCalculatesRmsAndPeak()
{
    Meter meter(4);
    meter.add(1.0);
    meter.add(-1.0);
    meter.add(0.5);
    meter.add(-0.5);

    QVERIFY(std::abs(meter.value() - 0.625) < 1.0e-12);
    QVERIFY(std::abs(meter.dB() - 10.0 * std::log10(0.625)) < 1.0e-12);
    QCOMPARE(meter.peakSquared(), 1.0);
    QCOMPARE(meter.peakdB(), 0.0);
}

void MathTest::meterUsesRollingWindow()
{
    Meter meter(2);
    meter.add(1.0);
    meter.add(1.0);
    meter.add(0.5);
    meter.add(0.5);

    QVERIFY(std::abs(meter.value() - 0.25) < 1.0e-12);
    QVERIFY(std::abs(meter.peakSquared() - 0.25) < 1.0e-12);
}

void MathTest::meterRollingPeakRetainsRemainingSamples()
{
    Meter meter(3);
    meter.add(1);
    meter.add(0.75);
    meter.add(0.5);
    meter.add(0.25);
    QCOMPARE(meter.peakSquared(), 0.5625);
    meter.add(0);
    QCOMPARE(meter.peakSquared(), 0.25);
    meter.add(0);
    QCOMPARE(meter.peakSquared(), 0.0625);
    meter.add(0);
    QCOMPARE(meter.peakSquared(), 0.0);
    meter.reset();
    meter.add(0.5);
    QCOMPARE(meter.peakSquared(), 0.25);
}

void MathTest::liveLeqRejectsInvalidPartialSecond()
{
    math::Leq leq;
    leq.setSampleRate(2);
    for (int i = 0; i < 120; ++i)
        leq.addSample(0.5f);
    QVERIFY(leq.liveValue("  1 min").complete);
    leq.addSample(std::numeric_limits<float>::quiet_NaN());
    QVERIFY(std::isnan(leq.liveValue("  1 min").db));
    leq.addSample(0.5f);
    QVERIFY(std::isnan(leq.liveValue("  1 min").db));
    leq.addSample(0.25f);
    QCOMPARE(leq.liveValue("  1 min").seconds, 0.5);
    QVERIFY(!leq.liveValue("  1 min").complete);
    QVERIFY(std::abs(leq.liveValue("  1 min").db - 20 * std::log10(0.25)) < 1e-10);
}

void MathTest::meterExponentialStepAndDecay()
{
    for (const auto time : Meter::allTimes) {
        Meter meter(Weighting::Z, time, Meter::Exponential);
        meter.setSampleRate(48000);
        QVERIFY(!meter.valid());
        QVERIFY(std::isnan(meter.value()));
        for (int i = 0; i < 48000; ++i)
            meter.add(0.5);
        const auto tau = time == Meter::Fast ? 0.125 : 1.0;
        const auto expected = 0.25 * -std::expm1(-1.0 / tau);
        QVERIFY(std::abs(meter.value() - expected) < 1e-12);
        QCOMPARE(meter.maximumSquared(), meter.value());
        QCOMPARE(meter.peakSquared(), 0.25);
        for (int i = 0; i < 48000; ++i)
            meter.add(0.0);
        QVERIFY(std::abs(meter.value() - expected * std::exp(-1.0 / tau)) < 1e-12);
        QVERIFY(std::abs(meter.maximumSquared() - expected) < 1e-12);
        QCOMPARE(meter.peakSquared(), 0.0);
    }
}

void MathTest::meterExponentialPeakExpiresWithoutLosingRecordedMaximum()
{
    for (const auto time : Meter::allTimes) {
        Meter meter(Weighting::C, time, Meter::Exponential);
        meter.setSampleRate(8000);
        const auto window = time == Meter::Fast ? 1000 : 8000;
        meter.addWeighted(1);
        const auto maximum = meter.maximumSquared();
        for (int i = 0; i < window - 1; ++i)
            meter.addWeighted(0.5);
        QCOMPARE(meter.peakSquared(), 1.0);
        meter.addWeighted(0.25);
        QCOMPARE(meter.peakSquared(), 0.25);
        for (int i = 0; i < window - 1; ++i)
            meter.addWeighted(0.25);
        QCOMPARE(meter.peakSquared(), 0.0625);
        for (int i = 0; i < window; ++i)
            meter.addWeighted(0);
        QCOMPARE(meter.peakSquared(), 0.0);
        QVERIFY(std::isinf(meter.peakdB()) && meter.peakdB() < 0);
        QVERIFY(meter.maximumSquared() >= maximum);
        QVERIFY(meter.value() > 0);
        meter.addWeighted(0.75);
        QCOMPARE(meter.peakSquared(), 0.5625);
        meter.reset();
        meter.addWeighted(0.125);
        QCOMPARE(meter.peakSquared(), 0.015625);
        meter.setSampleRate(16000);
        meter.addWeighted(0.25);
        QCOMPARE(meter.peakSquared(), 0.0625);
        for (int i = 0; i < window; ++i)
            meter.addWeighted(0);
        QCOMPARE(meter.peakSquared(), 0.0625);
        for (int i = 0; i < window; ++i)
            meter.addWeighted(0);
        QCOMPARE(meter.peakSquared(), 0.0);
    }
}

void MathTest::meterResponseSwitchResetsHistory()
{
    Meter meter(Weighting::Z, Meter::Fast);
    QCOMPARE(meter.response(), Meter::RollingWindow);
    meter.setSampleRate(8000);
    for (int i = 0; i < 1000; ++i)
        meter.add(1.0);
    QCOMPARE(meter.value(), 1.0);
    meter.setResponse(Meter::Exponential);
    QVERIFY(!meter.valid());
    meter.add(1.0);
    QVERIFY(std::abs(meter.value() - -std::expm1(-1.0 / 1000)) < 1e-15);
    meter.setResponse(Meter::RollingWindow);
    QVERIFY(!meter.valid());
    for (int i = 0; i < 1000; ++i)
        meter.add(0.25);
    QCOMPARE(meter.value(), 0.0625);
    meter.reset();
    meter.add(0.5);
    QCOMPARE(meter.value(), 0.25);
    meter.setResponse(Meter::Exponential);
    meter.setSampleRate(16000);
    meter.add(1.0);
    QVERIFY(std::abs(meter.value() - -std::expm1(-1.0 / 2000)) < 1e-15);
}

void MathTest::meterExponentialInvalidInputRequiresReset()
{
    Meter meter(Weighting::Z, Meter::Fast, Meter::Exponential);
    meter.add(0.5);
    QVERIFY(meter.valid());
    meter.add(std::numeric_limits<double>::quiet_NaN());
    meter.add(0.5);
    QVERIFY(!meter.valid());
    QVERIFY(std::isnan(meter.value()));
    QVERIFY(std::isnan(meter.peakSquared()));
    QVERIFY(std::isnan(meter.maximumSquared()));
    meter.reset();
    meter.add(0.0);
    QVERIFY(meter.valid());
    QCOMPARE(meter.value(), 0.0);
    QVERIFY(std::isinf(meter.dB()) && meter.dB() < 0);
    meter.invalidate();
    QVERIFY(!meter.valid());
    Meter weighted(Weighting::A, Meter::Fast, Meter::Exponential);
    weighted.add(std::numeric_limits<float>::max());
    QVERIFY(!weighted.valid());
    weighted.reset();
    weighted.add(0.0);
    QVERIFY(weighted.valid());
    QCOMPARE(weighted.value(), 0.0);
}

void MathTest::circularClearPreservesStorageAndRemovesHistory()
{
    Container::Circular<float> buffer(2);
    buffer.replace(1.0f);
    buffer.replace(2.0f);
    buffer.clear();
    QCOMPARE(buffer.size(), std::size_t(2));
    QCOMPARE(buffer.collected(), std::size_t(0));
    QCOMPARE(buffer.replace(3.0f), 0.0f);
    QCOMPARE(buffer.replace(4.0f), 0.0f);
    QCOMPARE(buffer.replace(5.0f), 3.0f);
    Container::Circular<float> larger(4);
    buffer = larger;
    for (int i = 0; i < 4; ++i)
        QCOMPARE(buffer.replace(1.0f), 0.0f);
    QCOMPARE(buffer.replace(2.0f), 1.0f);
}

void MathTest::measurementLevelResponsePropertyRoundTrip()
{
    MeasurementOptionsFixture options;
    QSignalSpy changes(&options, &MeasurementOptionsFixture::levelResponseChanged);
    QCOMPARE(options.levelResponse(), Meter::RollingWindow);
    QVERIFY(options.setProperty("levelResponse", 1));
    QCOMPARE(options.levelResponse(), Meter::Exponential);
    QCOMPARE(changes.size(), 1);
    const auto json = QJsonObject{{"levelResponse", options.property("levelResponse").toInt()}};
    MeasurementOptionsFixture restored;
    restored.setLevelResponse(json.value("levelResponse").toVariant());
    QCOMPARE(restored.levelResponse(), Meter::Exponential);
    restored.setLevelResponse(QVariant::fromValue(Meter::RollingWindow));
    QCOMPARE(restored.levelResponse(), Meter::RollingWindow);
    QTest::ignoreMessage(QtWarningMsg, "Invalid Measurement level response: QVariant(int, 2)");
    options.setLevelResponse(QVariant(2));
    QTest::ignoreMessage(QtWarningMsg, "Invalid Measurement level response: QVariant(double, 0.5)");
    options.setLevelResponse(QVariant(0.5));
    QCOMPARE(options.levelResponse(), Meter::Exponential);
    QCOMPARE(changes.size(), 1);
    QVERIFY(options.setProperty("levelResponse", 0));
    QCOMPARE(options.levelResponse(), Meter::RollingWindow);
    QCOMPARE(changes.size(), 2);
}

void MathTest::exponentialMeterReusesOsmWeighting()
{
    for (const auto curve : Weighting::allCurves) {
        Weighting filter(curve, 48000);
        Meter meter(curve, Meter::Fast, Meter::Exponential);
        Meter filtered(Weighting::Z, Meter::Fast, Meter::Exponential);
        meter.setSampleRate(48000);
        filtered.setSampleRate(48000);
        for (int i = 0; i < 48000; ++i) {
            const auto sample = float(0.5 * std::sin(i * 2 * M_PI * 1000 / 48000));
            meter.add(sample);
            filtered.add(filter(sample));
        }
        QCOMPARE(meter.value(), filtered.value());
        QCOMPARE(meter.peakSquared(), filtered.peakSquared());
        QCOMPARE(meter.maximumSquared(), filtered.maximumSquared());
    }
}

void MathTest::measurementLevelResponseIsSelectableFromQml()
{
    MeasurementOptionsFixture options;
    QQmlEngine engine;
    QSignalSpy warnings(&engine, &QQmlEngine::warnings);
    engine.rootContext()->setContextProperty("measurementOptions", &options);
    QQmlComponent component(&engine);
    component.setData("import QtQml\nQtObject {\n"
                      " property int response: measurementOptions.levelResponse\n"
                      " function choose(index) { measurementOptions.levelResponse = index; }\n"
                      "}", QUrl("test:measurement-options.qml"));
    QTRY_COMPARE(component.status(), QQmlComponent::Ready);
    QScopedPointer<QObject> object(component.create());
    QVERIFY2(object, qPrintable(component.errorString()));
    QCOMPARE(object->property("response").toInt(), 0);
    QVERIFY(QMetaObject::invokeMethod(object.data(), "choose", Q_ARG(QVariant, 1)));
    QCOMPARE(options.levelResponse(), Meter::Exponential);
    QCOMPARE(object->property("response").toInt(), 1);
    options.setLevelResponse(Meter::RollingWindow);
    QCOMPARE(object->property("response").toInt(), 0);
    QVERIFY(warnings.isEmpty());
}

void MathTest::namesRoundTrip()
{
    for (const auto curve : Weighting::allCurves) {
        QCOMPARE(Weighting::curveByName(Weighting::curveName(curve)), curve);
    }
    for (const auto time : Meter::allTimes) {
        QCOMPARE(Meter::timeByName(Meter::timeName(time)), time);
    }
}

void MathTest::acousticGainAndPressureScaleShareSplConvention()
{
    QCOMPARE(math::Calibration::pressureScaleFromGainDb(0), 200.0);
    for (double gain : {-90.0, -40.0, -6.5, 0.0, 6.5, 40.0, 90.0}) {
        const auto scale = math::Calibration::pressureScaleFromGainDb(gain);
        QVERIFY(std::abs(math::Calibration::gainDbFromPressureScale(scale) - gain) < 1e-12);
        const double raw = 0.001;
        const auto numericSpl = 20 * std::log10(raw * std::pow(10.0, gain / 20.0)) +
                                Chart::LevelObject::SPL_OFFSET;
        const auto recorderSpl = 20 * std::log10(raw * scale / math::Calibration::referencePressurePa);
        QVERIFY(std::abs(numericSpl - recorderSpl) < 1e-12);
    }
}

void MathTest::calibrationParsesAndSorts()
{
    QString data = "# frequency,gain,phase\n\n1000,0,0\n100\t-20\t-90\ninvalid\n";
    QTextStream stream(&data, QIODevice::ReadOnly);
    const auto points = math::Calibration::parse(stream);

    QCOMPARE(points.size(), 2);
    QCOMPARE(points.at(0).frequency, 100.0f);
    QCOMPARE(points.at(0).gainDb, -20.0f);
    QCOMPARE(points.at(0).phaseDegrees, -90.0f);
    QCOMPARE(points.at(1).frequency, 1000.0f);
}

void MathTest::calibrationInterpolatesAndClamps()
{
    const math::Calibration::Points points {
        {100.0f, -20.0f, -90.0f},
        {1000.0f, 0.0f, 0.0f}
    };

    const auto below = math::Calibration::correctionAt(points, 50.0f);
    QVERIFY(std::abs(below.gainLinear - 0.1f) < 1.0e-6f);
    QVERIFY(std::abs(below.phaseRadians + static_cast<float>(M_PI_2)) < 1.0e-6f);

    const auto middle = math::Calibration::correctionAt(points, 550.0f);
    QVERIFY(std::abs(middle.gainLinear - std::pow(10.0f, -10.0f / 20.0f)) < 1.0e-6f);
    QVERIFY(std::abs(middle.phaseRadians + static_cast<float>(M_PI_4)) < 1.0e-6f);

    const auto above = math::Calibration::correctionAt(points, 2000.0f);
    QCOMPARE(above.gainLinear, 1.0f);
    QCOMPARE(above.phaseRadians, 0.0f);
}

void MathTest::remoteHeaderUsesLittleEndianSize()
{
    const QByteArray payload("soundmeter");
    const auto header = remote::TCPReciever::makeHeader(payload);
    qint32 encodedSize = 0;
    std::memcpy(&encodedSize, header.data(), header.size());

    QCOMPARE(qFromLittleEndian(encodedSize), payload.size());
}

void MathTest::remoteReceiverHandlesFragmentedFrames()
{
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    QTcpSocket client;
    client.connectToHost(QHostAddress::LocalHost, server.serverPort());
    QVERIFY(client.waitForConnected());
    QTRY_VERIFY(server.hasPendingConnections());

    std::unique_ptr<QTcpSocket> peer(server.nextPendingConnection());
    remote::TCPReciever receiver(peer.get());
    QSignalSpy received(&receiver, &remote::TCPReciever::readyRead);
    const QByteArray payload("fragmented modern frame");
    const auto header = remote::TCPReciever::makeHeader(payload);

    QCOMPARE(client.write(header.data(), 2), qint64(2));
    QVERIFY(client.waitForBytesWritten());
    QTest::qWait(10);
    QCOMPARE(received.count(), 0);

    QCOMPARE(client.write(header.data() + 2, 2), qint64(2));
    QVERIFY(client.waitForBytesWritten());
    QCOMPARE(client.write(payload.constData(), 5), qint64(5));
    QVERIFY(client.waitForBytesWritten());
    QCOMPARE(client.write(payload.constData() + 5, payload.size() - 5), qint64(payload.size() - 5));
    QVERIFY(client.waitForBytesWritten());

    QTRY_COMPARE(received.count(), 1);
    QCOMPARE(receiver.data(), payload);
}

void MathTest::remoteReceiverRejectsOversizedFrames()
{
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    QTcpSocket client;
    client.connectToHost(QHostAddress::LocalHost, server.serverPort());
    QVERIFY(client.waitForConnected());
    QTRY_VERIFY(server.hasPendingConnections());

    std::unique_ptr<QTcpSocket> peer(server.nextPendingConnection());
    remote::TCPReciever receiver(peer.get());
    QSignalSpy rejected(&receiver, &remote::TCPReciever::frameError);

    const quint32 encodedSize = qToLittleEndian<quint32>(
        static_cast<quint32>(remote::TCPReciever::MAX_FRAME_SIZE + 1));
    QCOMPARE(client.write(reinterpret_cast<const char *>(&encodedSize), sizeof(encodedSize)),
             qint64(sizeof(encodedSize)));
    QVERIFY(client.waitForBytesWritten());
    QTRY_COMPARE(rejected.count(), 1);
}

void MathTest::meanSquaredReturnsUnavailableForMissingData()
{
    Abstract::Data data;
    std::vector<Abstract::Data::FTData> bins(1);
    bins[0].meanSquared = 0.25f;
    data.setFrequencyDomainData(std::move(bins));

    QCOMPARE(data.meanSquared(0), 0.25f);
    QVERIFY(std::isnan(data.meanSquared(1)));
}

void MathTest::remoteMetaTypesPreserveCustomFallback()
{
    QCOMPARE(remote::metaTypeId(QVariant(true)), static_cast<int>(QMetaType::Bool));
    QCOMPARE(remote::metaTypeId(QVariant(QStringLiteral("level"))), static_cast<int>(QMetaType::QString));

    const QVariant custom = QVariant::fromValue(CustomRemoteValue {42});
    QCOMPARE(remote::metaTypeId(custom), static_cast<int>(QMetaType::User));
}

QTEST_GUILESS_MAIN(MathTest)

#include "tst_math.moc"
