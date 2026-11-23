#include <QtTest>
#include <QtEndian>
#include <QCryptographicHash>
#include <QTemporaryDir>

#include <cmath>
#include <complex>
#include <cstring>
#include <deque>
#include <limits>

#include "common/wavfile.h"
#include "math/averaging.h"
#include "math/leq.h"
#include "math/timelinebuckets.h"
#include "math/calibration.h"
#include "math/meter.h"
#include "math/weighting.h"
#include "math/locationcorrection.h"
#include "math/locationspectrumaccumulator.h"
#include "math/systemtuning.h"
#include "chart/levelobject.h"
#include "meta/metainput.h"
#include "remote/metatype.h"
#include "remote/tcpreceiver.h"
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QTcpServer>
#include <QTcpSocket>

struct CustomRemoteValue {
    int value;
};
Q_DECLARE_METATYPE(CustomRemoteValue)

class InputOptionsFixture : public QObject, public Meta::Input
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
    void modeChanged(Meta::Input::Mode) override;
    void averageChanged(unsigned int) override;
    void dataChanelChanged(unsigned int) override;
    void referenceChanelChanged(unsigned int) override;
    void averageTypeChanged(Meta::Input::AverageType) override;
    void windowFunctionTypeChanged(WindowFunction::Type) override;
    void filtersFrequencyChanged(Filter::Frequency) override;
    void delayChanged(int) override;
    void inputFilterChanged(Meta::Input::InputFilter) override;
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
    void fifoFloatAverageRejectsNonFiniteValues_data();
    void fifoFloatAverageRejectsNonFiniteValues();
    void fifoPhaseAverageRejectsNonFiniteValues_data();
    void fifoPhaseAverageRejectsNonFiniteValues();
    void locationCorrectionWeightsTheTransferPerCurve();
    void remoteCorrectionIsPerCurveAndInvalidValuesStayUnavailable();
    void locationCorrectionMatchesTheClosedFormWeighting();
    void locationCorrectionIsZeroWhenDisabledOrDirect();
    void locationSpectrumAccumulatorFindsToneBands();
    void locationSpectrumAccumulatorOmitsBandsCutByNyquist();
    void locationTrendTestReproducesBendatPiersolTable();
    void locationStationarityDetectsDriftingNoise();
    void leqPreservesConstantLevel();
    void leqUsesEnergeticMean();
    void liveLeqStartsWithPartialSampleEnergy();
    void displayTimelineRetainsSampleEnergyAndGaps();
    void timelineBucketsStayAnchoredWhenTheLiveRangeGrows();
    void timelineBucketsOfARangeCoverItWithoutOverlap();
    void liveLeqBudgetUsesEnergyAndRecentLevel();
    void liveLeqHalfHourRolloverExcludesEarlierEnergy();
    void rollingAndRasterLeqRemainIndependent();
    void liveLeqMissingHistoryAndClockChangesAreExplicit();
    void liveLeqWindowsSplitAtClockBoundaries();
    void leqSampleWindowsAreCompleteAndIndependent();
    void leqSampleMaximumRetainsEarlierCompleteWindows();
    void leqStatisticsSinceResetKeepRunningWindows();
    void clockWindowCompletesDespiteDeviceClockDrift();
    void rollingMaximumShowsLevelSoFarBeforeFirstFullWindow();
    void rasterMaximumCountsPartialWindows();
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
    void weightingBandSweep_data();
    void weightingBandSweep();
    void weightingTransientPeak_data();
    void weightingTransientPeak();
    void weightingReconfigurationResetsFilter();
    void meterCalculatesRmsAndPeak();
    void meterUsesRollingWindow();
    void meterRollingPeakRetainsRemainingSamples();
    void meterPeakMatchesRemainingWindow();
    void liveLeqRejectsInvalidPartialSecond();
    void meterExponentialStepAndDecay();
    void meterExponentialSilenceDecaysToZero();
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
    void wavStreamingIsAtomicAndPreservesSamples();
    void wavExclusiveStreamingDoesNotOverwriteAndRetainsInterruptedData();
    void wavStreamingRejectsInvalidWrites();
    void remoteHeaderUsesLittleEndianSize();
    void remoteReceiverHandlesFragmentedFrames();
    void remoteReceiverRejectsOversizedFrames();
    void meanSquaredReturnsUnavailableForMissingData();
    void remoteMetaTypesPreserveCustomFallback();
    void topSubAlignmentFindsDelayAndPolarity();
    void topSubAlignmentRejectsNonFiniteBins();
    void eqProposalCutsResonanceAndIgnoresLevel();
    void eqProposalNeverBoostsNarrowDips();
    void eqProposalRejectsIncoherentData();
    void eqProposalExcludesIncoherentMagnitudeOutliers();
};

void MathTest::fifoFloatAverageRejectsNonFiniteValues_data()
{
    QTest::addColumn<float>("invalid");
    QTest::newRow("nan") << std::numeric_limits<float>::quiet_NaN();
    QTest::newRow("positive-infinity") << std::numeric_limits<float>::infinity();
    QTest::newRow("negative-infinity") << -std::numeric_limits<float>::infinity();
}

void MathTest::fifoFloatAverageRejectsNonFiniteValues()
{
    QFETCH(float, invalid);
    Averaging<float> average;
    average.setSize(1);
    average.setDepth(3);
    average.append(0, 2.f);
    average.append(0, invalid);
    average.append(0, 4.f);
    QCOMPARE(average.value(0), 3.f);
    average.append(0, 8.f);
    QCOMPARE(average.value(0), 6.f);
    average.append(0, 12.f);
    QCOMPARE(average.value(0), 8.f);
    average.append(0, 16.f);
    QCOMPARE(average.value(0), 12.f);
}

void MathTest::fifoPhaseAverageRejectsNonFiniteValues_data()
{
    QTest::addColumn<float>("real");
    QTest::addColumn<float>("imag");
    const auto nan = std::numeric_limits<float>::quiet_NaN();
    const auto infinity = std::numeric_limits<float>::infinity();
    QTest::newRow("nan-real") << nan << 0.f;
    QTest::newRow("nan-imag") << 0.f << nan;
    QTest::newRow("positive-infinity-real") << infinity << 0.f;
    QTest::newRow("negative-infinity-real") << -infinity << 0.f;
    QTest::newRow("positive-infinity-imag") << 0.f << infinity;
    QTest::newRow("negative-infinity-imag") << 0.f << -infinity;
}

void MathTest::fifoPhaseAverageRejectsNonFiniteValues()
{
    QFETCH(float, real);
    QFETCH(float, imag);
    Averaging<Complex> average;
    average.setSize(1);
    average.setDepth(3);
    average.append(0, {1.f, 0.f});
    average.append(0, {real, imag});
    average.append(0, {0.f, 1.f});
    QCOMPARE(average.value(0).real, 0.5f);
    QCOMPARE(average.value(0).imag, 0.5f);
    average.append(0, {-1.f, 0.f});
    QCOMPARE(average.value(0).real, -0.5f);
    QCOMPARE(average.value(0).imag, 0.5f);
    average.append(0, {1.f, -1.f});
    QCOMPARE(average.value(0).real, 0.f);
    QCOMPARE(average.value(0).imag, 0.f);
}

void MathTest::locationCorrectionWeightsTheTransferPerCurve()
{
    math::LocationCorrection correction;
    correction.enabled = true;
    correction.method = QStringLiteral("transfer");
    // A flat transfer must give the same correction for every curve.
    for (const auto frequency : math::LocationCorrection::BandFrequencies)
        correction.bands.append({frequency, 3.0, -60.0});
    for (const auto curve : Weighting::allCurves)
        QVERIFY2(std::abs(correction.correctionDb(curve) - 3.0) < 1e-9,
                 qPrintable(QString("%1: %2").arg(Weighting::curveName(curve))
                            .arg(correction.correctionDb(curve))));

    // A low-frequency-only boost is weighted differently by A and C.
    correction.bands.clear();
    for (const auto frequency : math::LocationCorrection::BandFrequencies)
        correction.bands.append({frequency, frequency <= 100.0 ? 6.0 : 0.0, -60.0});
    const double a = correction.correctionDb(Weighting::A);
    const double c = correction.correctionDb(Weighting::C);
    const double z = correction.correctionDb(Weighting::Z);
    QVERIFY2(c > a, qPrintable(QString("A %1 dB, C %2 dB").arg(a).arg(c)));
    QVERIFY2(z > c, qPrintable(QString("C %1 dB, Z %2 dB").arg(c).arg(z)));
    QVERIFY(a >= 0.0 && z <= 6.0);

    // The monitoring spectrum weights the transfer, so a band without energy cannot dominate.
    correction.bands.clear();
    correction.bands.append({1000.0, 10.0, -120.0});
    correction.bands.append({1000.0, 0.0, -20.0});
    QVERIFY(std::abs(correction.correctionDb(Weighting::Z)) < 1e-6);
}

void MathTest::locationCorrectionMatchesTheClosedFormWeighting()
{
    // IEC 61672-1 Table 3: A-weighting is -19.1 dB at 100 Hz and C-weighting -0.3 dB.
    QVERIFY(std::abs(Weighting::magnitudeDb(Weighting::A, 100.0) + 19.1) < 0.05);
    QVERIFY(std::abs(Weighting::magnitudeDb(Weighting::C, 100.0) + 0.3) < 0.05);

    // Two equally strong bands: 1 kHz unchanged, 100 Hz raised by 6 dB. The weighting acts on the
    // power once, so the 100 Hz band enters with 10^(W_dB / 10), not with its square.
    math::LocationCorrection correction;
    correction.enabled = true;
    correction.method = QStringLiteral("transfer");
    correction.bands.append({100.0, 6.0, 60.0});
    correction.bands.append({1000.0, 0.0, 60.0});
    const auto expected = [](Weighting::Curve curve) {
        const double low = std::pow(10.0, Weighting::magnitudeDb(
            curve, math::LocationCorrection::exactFrequency(100.0)) / 10.0);
        return 10.0 * std::log10((low * std::pow(10.0, 0.6) + 1.0) / (low + 1.0));
    };
    for (const auto curve : {Weighting::A, Weighting::B, Weighting::C}) {
        QVERIFY2(std::abs(correction.correctionDb(curve) - expected(curve)) < 1e-9,
                 qPrintable(QString("%1: %2 dB").arg(Weighting::curveName(curve))
                            .arg(correction.correctionDb(curve))));
    }
    // A at 100 Hz is about -19.1 dB, so 10 log10((1 + 0.0123 * 3.98) / 1.0123) is about 0.155 dB (a squared weighting would give 0.01 dB).
    QVERIFY(std::abs(correction.correctionDb(Weighting::A) - 0.155) < 0.005);
    QVERIFY(std::abs(correction.correctionDb(Weighting::Z) - 10.0 * std::log10((std::pow(10.0, 0.6) + 1.0) / 2.0)) < 1e-9);

    // The exact base-ten midband is used: 63 Hz and 1 kHz map to 10^(k/10).
    QVERIFY(std::abs(math::LocationCorrection::exactFrequency(1000.0) - 1000.0) < 1e-9);
    QVERIFY(std::abs(math::LocationCorrection::exactFrequency(63.0) - 63.0957344) < 1e-6);
    QCOMPARE(math::LocationCorrection::exactFrequency(1234.5), 1234.5);
}

void MathTest::remoteCorrectionIsPerCurveAndInvalidValuesStayUnavailable()
{
    QJsonObject packet;
    for (const auto curve : Weighting::allCurves) {
        QJsonObject values;
        for (const auto time : Meter::allTimes)
            values[Meter::timeName(time)] = -60.0;
        values["SPLCorrectionDb"] = 1.0 + int(curve);
        packet[Weighting::curveName(curve)] = values;
    }
    LevelsFixture remote;
    remote.setLevels(packet);
    // Every curve keeps its own correction instead of only A and C.
    for (const auto curve : Weighting::allCurves)
        QCOMPARE(remote.splCorrection(curve), 1.0f + int(curve));

    // An unusable correction must not read as "uncorrected".
    auto broken = packet["B"].toObject();
    broken["SPLCorrectionDb"] = "invalid";
    packet["B"] = broken;
    remote.setLevels(packet);
    for (const auto curve : Weighting::allCurves)
        QVERIFY2(std::isnan(remote.splCorrection(curve)),
                 qPrintable(QString("%1: %2").arg(Weighting::curveName(curve))
                            .arg(remote.splCorrection(curve))));
}

void MathTest::locationCorrectionIsZeroWhenDisabledOrDirect()
{
    math::LocationCorrection correction;
    correction.method = QStringLiteral("transfer");
    for (const auto frequency : math::LocationCorrection::BandFrequencies)
        correction.bands.append({frequency, 4.0, -60.0});
    QCOMPARE(correction.correctionDb(Weighting::A), 0.0);
    correction.enabled = true;
    QVERIFY(std::abs(correction.correctionDb(Weighting::A) - 4.0) < 1e-9);
    correction.method = QStringLiteral("direct");
    QCOMPARE(correction.correctionDb(Weighting::A), 0.0);
    QVERIFY(correction.valid());
    correction.method = QStringLiteral("transfer");
    correction.bands.clear();
    QVERIFY(!correction.valid());
    QCOMPARE(correction.correctionDb(Weighting::A), 0.0);
}

void MathTest::locationSpectrumAccumulatorFindsToneBands()
{
    constexpr unsigned int rate = 48000;
    math::LocationSpectrumAccumulator accumulator(rate, 1.0);
    // The frame is the next power of two above one second and frames overlap by half:
    // two frame lengths yield three frames.
    std::vector<float> samples(2 * 65536);
    for (std::size_t i = 0; i < samples.size(); ++i)
        samples[i] = float(0.1 * std::sin(2.0 * M_PI * 1000.0 * double(i) / rate));
    accumulator.addSamples(samples.data(), samples.size());
    QCOMPARE(accumulator.frames(), std::size_t(3));
    const auto bands = accumulator.bands();
    QVERIFY(!bands.isEmpty());
    const auto level = [&bands](double frequency) {
        for (const auto &band : bands)
            if (std::abs(band.frequencyHz - frequency) < 1e-9)
                return band.monitorDb;
        return -std::numeric_limits<double>::infinity();
    };
    // One pascal per full scale: a 0.1 amplitude sine is 0.0707 Pa RMS, about 71 dB SPL.
    QVERIFY2(std::abs(level(1000.0) - 70.97) < 0.2,
             qPrintable(QString("1 kHz band %1 dB").arg(level(1000.0))));
    QVERIFY(level(1000.0) > level(500.0) + 40.0);
    QVERIFY(level(1000.0) > level(2000.0) + 40.0);
    // Bands above Nyquist are omitted rather than reported as silence.
    for (const auto &band : bands)
        QVERIFY(band.frequencyHz < rate / 2.0);
}

void MathTest::locationSpectrumAccumulatorOmitsBandsCutByNyquist()
{
    // The 20 kHz band reaches 22.4 kHz, beyond Nyquist at 44.1 kHz, and would read too low.
    constexpr unsigned int rate = 44100;
    math::LocationSpectrumAccumulator accumulator(rate, 1.0);
    std::vector<float> samples(3 * 65536);
    quint32 state = 12345;
    for (auto &sample : samples) {
        state = state * 1664525u + 1013904223u;
        sample = float(double(state >> 8) / double(1u << 24) - 0.5);
    }
    accumulator.addSamples(samples.data(), samples.size());
    const auto bands = accumulator.bands();
    QVERIFY(!bands.isEmpty());
    QCOMPARE(bands.last().frequencyHz, 16000.0);
    for (const auto &band : bands)
        QVERIFY(band.frequencyHz < 20000.0);
    // A gap discards the partial frame, so no half-filled frame is transformed.
    const auto frames = accumulator.frames();
    accumulator.addSamples(samples.data(), 1000);
    accumulator.markDiscontinuity();
    accumulator.addSamples(samples.data(), 1000);
    QCOMPARE(accumulator.frames(), frames);
}

void MathTest::locationTrendTestReproducesBendatPiersolTable()
{
    // Bendat & Piersol, Table A.6: twenty segments are trend free at 5 % for 64 < A <= 125.
    const auto accepted = [](int reverseArrangements) {
        math::LocationBand band;
        band.segments = 20;
        band.reverseArrangements = reverseArrangements;
        return band.trendPValue() >= 0.05;
    };
    QVERIFY(!accepted(64));
    QVERIFY(accepted(65));
    QVERIFY(accepted(125));
    QVERIFY(!accepted(126));
    // Example 4.4 of the book: A = 86 is accepted.
    QVERIFY(accepted(86));
    math::LocationBand untested;
    QVERIFY(!untested.tested());
    QCOMPARE(untested.trendPValue(), 1.0);
    math::LocationBand averaged;
    averaged.independentEstimates = 100.0;
    QVERIFY(std::abs(averaged.randomErrorDb() - 0.4343) < 1e-4);
    QCOMPARE(untested.randomErrorDb(), 0.0);

    // The decision is family-wise: one drifting band among 31 is found, irrelevant ones are ignored.
    QVector<math::LocationBand> bands;
    for (const auto frequency : math::LocationCorrection::BandFrequencies) {
        math::LocationBand band;
        band.frequencyHz = frequency;
        band.monitorDb = 60.0;
        band.segments = 20;
        band.reverseArrangements = 95;
        bands.append(band);
    }
    QVERIFY(math::LocationCorrection::stationarity(bands).stationary());
    bands[10].reverseArrangements = 10;
    auto verdict = math::LocationCorrection::stationarity(bands);
    QVERIFY(verdict.tested);
    QCOMPARE(verdict.drifting, QVector<double>{bands[10].frequencyHz});
    bands[10].monitorDb = 20.0;
    QVERIFY(math::LocationCorrection::stationarity(bands).stationary());
    bands[10].monitorDb = 60.0;
    // Mild trends in a few bands are not rejected after the multiple-testing correction.
    bands[10].reverseArrangements = 70;
    QVERIFY(math::LocationCorrection::stationarity(bands).stationary());
    bands[3].segments = 0;
    bands[3].reverseArrangements = 0;
    QVERIFY(!math::LocationCorrection::stationarity(bands).tested);
}

void MathTest::locationStationarityDetectsDriftingNoise()
{
    constexpr unsigned int rate = 8000;
    const auto noise = [](std::size_t count, double rampStart, double rampEnd) {
        std::vector<float> samples(count);
        quint32 state = 987654321;
        for (std::size_t i = 0; i < count; ++i) {
            state = state * 1664525u + 1013904223u;
            const double gain = rampStart + (rampEnd - rampStart) * double(i) / double(count);
            samples[i] = float(gain * (double(state >> 8) / double(1u << 24) - 0.5));
        }
        return samples;
    };
    const auto verdictOf = [&](const std::vector<float> &samples) {
        math::LocationSpectrumAccumulator accumulator(rate, 1.0);
        accumulator.addSamples(samples.data(), samples.size());
        return math::LocationCorrection::stationarity(accumulator.bands());
    };
    // Steady noise passes; the same noise fading by 6 dB over the capture drifts in every band.
    QVERIFY(verdictOf(noise(20 * rate, 0.5, 0.5)).stationary());
    const auto fading = verdictOf(noise(20 * rate, 1.0, 0.5));
    QVERIFY(fading.tested);
    QVERIFY(!fading.drifting.isEmpty());
    // Too short for ten segments: nothing can be concluded.
    QVERIFY(!verdictOf(noise(4 * rate, 0.5, 0.5)).tested);

    // A long capture merges segments instead of growing without bound.
    math::LocationSpectrumAccumulator longCapture(rate, 1.0);
    const auto samples = noise(200 * rate, 0.5, 0.5);
    longCapture.addSamples(samples.data(), samples.size());
    const auto bands = longCapture.bands();
    QVERIFY(!bands.isEmpty());
    QVERIFY(bands.first().segments >= 16 && bands.first().segments <= int(
        math::LocationSpectrumAccumulator::MaximumGroups));
    QVERIFY(math::LocationCorrection::stationarity(bands).stationary());
    QVERIFY(bands.first().independentEstimates > 100.0);
}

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
    // The timeline stores the same interval the recording archive uses, so the
    // energy is kept as a full-scale sum over the interval's samples.
    QCOMPARE(leq.sampleTimeline().front().sumSquaredFullScale, 10.0);
    QCOMPARE(leq.sampleTimeline().front().firstSample, quint64(0));
    QCOMPARE(leq.sampleTimeline().front().sampleCount, 2u);
    QCOMPARE(leq.sampleTimeline().front().utcStartMs, start);
    QTest::ignoreMessage(QtWarningMsg, "Live Leq preview restarted after a clock or time-zone discontinuity.");
    leq.beginBlock(start + 5000, QTimeZone::UTC);
    leq.addSample(0);
    leq.addSample(std::numeric_limits<float>::quiet_NaN());
    QCOMPARE(leq.sampleTimeline().back().invalidSampleCount, quint64(1));
    QCOMPARE(leq.sampleTimeline().back().firstSample, quint64(2));
    QCOMPARE(leq.sampleTimeline().back().utcStartMs, start + 5000);
    for (int i = 0; i < 4000; ++i)
        leq.addSample(0.5);
    QCOMPARE(leq.sampleTimeline().size(), std::size_t(1800));
    leq.reset();
    QVERIFY(leq.sampleTimeline().empty());
}

void MathTest::timelineBucketsStayAnchoredWhenTheLiveRangeGrows()
{
    // The live observation keeps growing; a bucket that was drawn must keep its
    // start, so a longer range only merges neighbours instead of moving them.
    const auto layout = math::TimelineBuckets::forLive(4, 300, 360);
    QCOMPARE(layout.width, 4.0L);
    QCOMPARE(layout.index(0.0L), 0);
    QCOMPARE(layout.index(3.0L), 0);
    QCOMPARE(layout.index(4.0L), 1);

    const auto grown = math::TimelineBuckets::forLive(4, 400, 360);
    QCOMPARE(grown.width, 8.0L);
    // Every sample that was drawn before still lands in a bucket starting at or
    // before its old start, and the first bucket keeps its origin.
    QCOMPARE(grown.startOf(0), 0.0L);
    for (long double sample = 0; sample < 1200; sample += 4) {
        const auto before = layout.startOf(layout.index(sample));
        const auto after = grown.startOf(grown.index(sample));
        QVERIFY2(after <= before, qPrintable(QString::number(double(sample))));
        QCOMPARE(std::fmod(double(after), double(grown.width)), 0.0);
    }
    // The last bucket is open ended, so the newest samples never fall outside.
    QCOMPARE(grown.index(1e9L), grown.count - 1);
    QCOMPARE(math::TimelineBuckets::forLive(0, 0, 360).width, 1.0L);
}

void MathTest::timelineBucketsOfARangeCoverItWithoutOverlap()
{
    // The archive shows a fixed range; its buckets tile that range exactly.
    const auto layout = math::TimelineBuckets::forRange(100, 1100, 10);
    QCOMPARE(layout.origin, 100.0L);
    QCOMPARE(layout.width, 100.0L);
    QCOMPARE(layout.count, 10);
    QCOMPARE(layout.index(100.0L), 0);
    QCOMPARE(layout.index(199.0L), 0);
    QCOMPARE(layout.index(200.0L), 1);
    QCOMPARE(layout.index(1099.0L), 9);
    for (int bucket = 0; bucket < layout.count - 1; ++bucket)
        QCOMPARE(layout.endOf(bucket), layout.startOf(bucket + 1));
    QVERIFY(std::isinf(double(layout.endOf(layout.count - 1))));
    // A range narrower than the bucket count still gets whole-sample buckets.
    QCOMPARE(math::TimelineBuckets::forRange(0, 3, 10).width, 1.0L);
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
    QCOMPARE(math::ClockWindow::startUtcMs(start, QTimeZone("Asia/Kathmandu"), 30),
             start - 899250);
    // 120 min windows are aligned to even local hours, not to every hour.
    QCOMPARE(math::ClockWindow::startUtcMs(start, QTimeZone::UTC, 120),
             QDateTime(QDate(2026, 11, 3), QTime(8, 0), QTimeZone::UTC).toMSecsSinceEpoch());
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

void MathTest::liveLeqWindowsSplitAtClockBoundaries()
{
    const auto start = QDateTime(QDate(2026, 11, 3), QTime(8, 59, 59, 300), QTimeZone::UTC).toMSecsSinceEpoch();
    const auto nine = start + 700;
    math::Leq leq;
    leq.setSampleRate(10);
    leq.beginBlock(start, QTimeZone::UTC);
    for (int i = 0; i < 8; ++i)
        leq.addSample(1);
    QCOMPARE(leq.sampleTimeline().size(), std::size_t(1));
    QCOMPARE(leq.sampleTimeline().front().sampleCount, quint64(7));
    QCOMPARE(leq.liveWindow(60).windowStartUtcMs, nine);
    QVERIFY(leq.liveWindow(60).windowCovered);
    // A 60 min window outlives the 30 min display timeline.
    for (int i = 0; i < 3600 * 10 - 2; ++i)
        leq.addSample(0.5f);
    const auto hour = leq.liveWindow(60);
    QVERIFY(hour.windowValid);
    QVERIFY(!hour.windowComplete);
    QVERIFY(std::abs(hour.windowSeconds - 3599.9) < 1e-9);
    QVERIFY(std::abs(hour.windowDb - 10 * std::log10((1 + 0.25 * 35998) / 35999)) < 1e-10);
    leq.addSample(0.5f);
    QCOMPARE(leq.sampleTimeline().back().utcStartMs, nine + 3599300);
    QCOMPARE(leq.liveWindow(60).windowStartUtcMs, nine + 3600000);
    QCOMPARE(leq.liveWindow(60).windowSeconds, 0.0);
    leq.addSample(0.5f);
    QCOMPARE(leq.liveWindow(60).windowSeconds, 0.1);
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
    QVERIFY(leq.livePreview(" 30 min").windowValid);
    // A clock discontinuity inside the window leaves it without a value, the same
    // rule the recording's profile levels apply to a gap.
    leq.beginBlock(start + 60000, QTimeZone::UTC);
    leq.addSample(0);
    QCOMPARE(leq.livePreview(" 30 min").windowSeconds, 0.75);
    QVERIFY(std::isnan(leq.livePreview(" 30 min").windowDb));
    QVERIFY(std::isnan(leq.livePreview(" 30 min").minimumEndDb));
    QVERIFY(!leq.livePreview(" 30 min").windowValid);
    QCOMPARE(leq.livePreview(" 30 min").budget(0), math::Leq::LiveValue::Unknown);
    QVERIFY(std::isnan(leq.liveWindow(1).windowDb));
    for (int i = 0; i < 3; ++i)
        leq.addSample(0);
    // The first interval after the discontinuity marks the gap for the display timeline.
    QCOMPARE(leq.sampleTimeline().back().quality & math::EnergyInterval::GapBefore,
             quint32(math::EnergyInterval::GapBefore));

    // Invalid samples keep the value over the valid samples, marked invalid.
    math::Leq invalid;
    invalid.setSampleRate(4);
    invalid.beginBlock(start, QTimeZone::UTC);
    invalid.addSample(1);
    invalid.addSample(std::numeric_limits<float>::quiet_NaN());
    QCOMPARE(invalid.liveWindow(1).windowDb, 0.0);
    QVERIFY(invalid.liveWindow(1).windowCovered);
    QVERIFY(!invalid.liveWindow(1).windowValid);
    QCOMPARE(invalid.livePreview(" 30 min").budget(0), math::Leq::LiveValue::Unknown);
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

void MathTest::leqSampleMaximumRetainsEarlierCompleteWindows()
{
    math::Leq leq;
    leq.setSampleRate(1);
    leq.setTime("  1 min");
    for (int i = 0; i < 59; ++i)
        leq.addSample(0.5f);
    QVERIFY(std::isnan(leq.maximumSampleValue()));
    leq.addSample(0.5f);
    const auto maximum = leq.maximumSampleValue();
    QVERIFY(std::abs(maximum - 20.0 * std::log10(0.5)) < 1e-6);
    for (int i = 0; i < 60; ++i)
        leq.addSample(0.0f);
    QCOMPARE(leq.sampleValue("  1 min"), -std::numeric_limits<float>::infinity());
    QCOMPARE(leq.maximumSampleValue(), maximum);
    leq.reset();
    QVERIFY(std::isnan(leq.maximumSampleValue()));
}

void MathTest::leqStatisticsSinceResetKeepRunningWindows()
{
    math::Leq leq;
    leq.setSampleRate(1);
    leq.beginBlock(QDateTime::fromString("2026-11-07T10:00:00Z", Qt::ISODate).toMSecsSinceEpoch(), QTimeZone::UTC);
    for (int i = 0; i < 60; ++i)
        leq.addSample(0.5f);
    for (int i = 0; i < 60; ++i)
        leq.addSample(0.25f);
    const auto total = leq.total();
    QCOMPARE(total.seconds, 120.0);
    QVERIFY(std::abs(total.db - 10.0 * std::log10((0.25 + 0.0625) / 2.0)) < 1e-9);
    QVERIFY(std::abs(leq.sampledPeak().db - 20.0 * std::log10(0.5)) < 1e-9);
    const auto rolling = leq.rollingMaximum(math::Leq::windowTimeName(1));
    QVERIFY(rolling.complete);
    QVERIFY(std::abs(rolling.db - 20.0 * std::log10(0.5)) < 1e-6);
    const auto window = leq.windowMaximum(1);
    QVERIFY(window.complete);
    QVERIFY(std::abs(window.db - 20.0 * std::log10(0.5)) < 1e-9);
    // A reset restarts the statistics but not the running Leq the meters show.
    leq.resetStatistics();
    QVERIFY(std::isnan(leq.total().db));
    QVERIFY(std::isnan(leq.rollingMaximum(math::Leq::windowTimeName(1)).db));
    QVERIFY(!leq.windowMaximum(1).complete);
    QVERIFY(std::abs(leq.sampleValue(math::Leq::windowTimeName(1)) - 20.0 * std::log10(0.25)) < 1e-6);
    leq.addSample(0.25f);
    QCOMPARE(leq.total().seconds, 1.0);
}

void MathTest::clockWindowCompletesDespiteDeviceClockDrift()
{
    constexpr quint32 rate = 48000;
    const auto start = QDateTime(QDate(2026, 11, 3), QTime(10, 0), QTimeZone::UTC).toMSecsSinceEpoch();
    // The device delivers 46 ppm more samples than nominal per second of host time.
    const auto windowWith = [&](int seconds, quint64 samplesPerSecond) {
        math::ClockWindow window(30);
        quint64 first = 0;
        for (int second = 0; second < seconds; ++second) {
            math::EnergyInterval interval;
            interval.firstSample = first;
            // The recorder cuts the last interval at the window boundary.
            interval.sampleCount = second == seconds - 1 && seconds == 1800 ? rate : samplesPerSecond;
            interval.utcStartMs = start + qint64(second) * 1000;
            if (!second)
                window.begin(start, interval);
            window.add(interval, 1.0, true, false, rate);
            first += interval.sampleCount;
        }
        return window;
    };
    QVERIFY(windowWith(1800, rate + 2).complete(rate));
    QVERIFY(windowWith(1800, rate - 2).complete(rate));
    // A window that ends before its boundary, or whose count is far off, is not complete.
    QVERIFY(!windowWith(1790, rate).complete(rate));
    QVERIFY(!windowWith(1800, rate + 100).complete(rate));
}

void MathTest::rollingMaximumShowsLevelSoFarBeforeFirstFullWindow()
{
    math::Leq leq;
    leq.setSampleRate(1);
    leq.beginBlock(QDateTime::fromString("2026-11-07T10:00:00Z", Qt::ISODate).toMSecsSinceEpoch(), QTimeZone::UTC);
    for (int i = 0; i < 30; ++i)
        leq.addSample(0.5f);
    const auto early = leq.rollingMaximum(math::Leq::windowTimeName(1));
    QVERIFY(!early.complete);
    QCOMPARE(early.seconds, 30.0);
    QVERIFY(std::abs(early.db - 20.0 * std::log10(0.5)) < 1e-6);
    for (int i = 0; i < 30; ++i)
        leq.addSample(0.5f);
    QVERIFY(leq.rollingMaximum(math::Leq::windowTimeName(1)).complete);
}

void MathTest::rasterMaximumCountsPartialWindows()
{
    // The recording starts at 10:15, so the first 30-minute window is partial; it is loud.
    const auto start = QDateTime(QDate(2026, 11, 3), QTime(10, 15), QTimeZone::UTC).toMSecsSinceEpoch();
    const auto run = [&](float firstLevel, float secondLevel, bool &complete, double &db) {
        math::Leq leq;
        leq.setSampleRate(1);
        leq.beginBlock(start, QTimeZone::UTC);
        for (int i = 0; i < 15 * 60; ++i)
            leq.addSample(firstLevel);
        for (int i = 0; i < 30 * 60 + 60; ++i)
            leq.addSample(secondLevel);
        const auto maximum = leq.windowMaximum(30);
        complete = maximum.complete;
        db = maximum.db;
    };
    bool complete = true;
    double db = 0;
    run(0.5f, 0.01f, complete, db);
    QVERIFY(!complete);
    QVERIFY(std::abs(db - 20.0 * std::log10(0.5)) < 1e-6);
    // A complete window that is higher than the partial one wins.
    run(0.01f, 0.5f, complete, db);
    QVERIFY(complete);
    QVERIFY(std::abs(db - 20.0 * std::log10(0.5)) < 1e-6);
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
        math::EnergyAccumulator reference(
            rate, math::EnergyAccumulator::referencePressurePa);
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
    QTest::addColumn<int>("sampleRate");
    QTest::addColumn<int>("curve");
    QTest::addColumn<double>("frequency");
    QTest::addColumn<double>("expectedDb");
    QTest::addColumn<double>("toleranceDb");

    // Independent analogue A/B/C reference values, normalized at 1 kHz.
    struct Reference {
        double frequency;
        double a, b, c;
    };
    const Reference references[] = {
        {20, -50.390, -24.159, -6.219},
        {31.5, -39.525, -17.125, -3.030},
        {63, -26.220, -9.363, -0.821},
        {100, -19.143, -5.647, -0.300},
        {250, -8.674, -1.360, -0.001},
        {500, -3.248, -0.275, 0.033},
        {1000, 0.000, 0.000, 0.000},
        {2000, 1.201, -0.089, -0.170},
        {3150, 1.201, -0.403, -0.500},
        {4000, 0.963, -0.725, -0.826},
        {8000, -1.147, -2.941, -3.047},
        {12500, -4.254, -6.069, -6.177},
        {16000, -6.706, -8.527, -8.635},
        {20000, -9.347, -11.171, -11.279},
    };
    for (const auto rate : {4000, 8000, 11025, 16000, 22050, 32000, 44100,
                            48000, 88200, 96000, 192000, 384000, 1536000}) {
        for (const auto &reference : references) {
            if (reference.frequency > 0.44 * rate ||
                (rate > 192000 && reference.frequency != 100 &&
                 reference.frequency != 1000 && reference.frequency != 20000))
                continue;
            for (const auto curve : {Weighting::A, Weighting::B, Weighting::C}) {
                const double expected = curve == Weighting::A ? reference.a :
                                        curve == Weighting::B ? reference.b : reference.c;
                const double tolerance = reference.frequency == 1000 ? 0.02 :
                                         reference.frequency < 1000 ? 0.10 : 0.27;
                QTest::newRow(qPrintable(QString("%1 %2 %3 Hz").arg(rate)
                                         .arg(Weighting::curveName(curve))
                                         .arg(reference.frequency)))
                    << rate << int(curve) << reference.frequency << expected << tolerance;
            }
        }
    }
}

void MathTest::weightingResponse()
{
    QFETCH(int, sampleRate);
    QFETCH(int, curve);
    QFETCH(double, frequency);
    QFETCH(double, expectedDb);
    QFETCH(double, toleranceDb);

    const int settleSamples = sampleRate;
    const int measuredSamples = sampleRate;
    Weighting weighting(static_cast<Weighting::Curve>(curve), sampleRate);
    double inputEnergy = 0.0;
    double outputEnergy = 0.0;

    for (int sampleIndex = 0; sampleIndex < settleSamples + measuredSamples; ++sampleIndex) {
        const auto input = static_cast<float>(
            0.5 * std::sin(2.0 * M_PI * frequency * sampleIndex / sampleRate));
        const auto output = weighting(input);
        if (sampleIndex >= settleSamples) {
            inputEnergy += double(input) * input;
            outputEnergy += double(output) * output;
        }
    }

    const auto responseDb = 10.0 * std::log10(outputEnergy / inputEnergy);
    QVERIFY2(std::abs(responseDb - expectedDb) <= toleranceDb,
             qPrintable(QString("response %1 dB, expected %2 +/- %3 dB")
                        .arg(responseDb).arg(expectedDb).arg(toleranceDb)));
}

void MathTest::weightingBandSweep_data()
{
    QTest::addColumn<int>("sampleRate");
    QTest::addColumn<int>("curve");
    for (const auto rate : {4000, 8000, 11025, 16000, 22050, 32000, 44100,
                            48000, 88200, 96000, 192000, 384000, 1536000}) {
        for (const auto curve : {Weighting::A, Weighting::B, Weighting::C}) {
            QTest::newRow(qPrintable(QString("%1 %2").arg(rate).arg(Weighting::curveName(curve))))
                << rate << int(curve);
        }
    }
}

void MathTest::weightingBandSweep()
{
    QFETCH(int, sampleRate);
    QFETCH(int, curve);
    constexpr std::size_t points = 64;
    std::array<double, points> frequencies{};
    std::array<std::complex<double>, points> response{}, phase{}, rotation{};
    const double bandEnd = std::min(20000.0, 0.44 * sampleRate);
    for (std::size_t i = 0; i < points; ++i) {
        frequencies[i] = 20.0 * std::pow(bandEnd / 20.0, double(i) / (points - 1));
        phase[i] = 1.0;
        rotation[i] = std::polar(1.0, -2.0 * M_PI * frequencies[i] / sampleRate);
    }
    Weighting weighting(static_cast<Weighting::Curve>(curve), sampleRate);
    for (int i = 0; i < sampleRate / 4; ++i) {
        const double impulse = weighting(i == 0 ? 1.0f : 0.0f);
        for (std::size_t j = 0; j < points; ++j) {
            response[j] += impulse * phase[j];
            phase[j] *= rotation[j];
        }
    }
    const auto analog = [curve](double frequency) {
        const double f2 = frequency * frequency;
        const auto square = [](double value) { return value * value; };
        double result = f2 / (f2 + square(20.598997)) *
                        square(12194.217) / (f2 + square(12194.217));
        if (curve == Weighting::A)
            result *= f2 / std::sqrt((f2 + square(107.65265)) * (f2 + square(737.86223)));
        else if (curve == Weighting::B)
            result *= std::sqrt(f2 / (f2 + square(158.489032)));
        return result;
    };
    const double reference = analog(1000.0);
    for (std::size_t i = 0; i < points; ++i) {
        const double errorDb = 20.0 * std::log10(std::abs(response[i]) * reference / analog(frequencies[i]));
        QVERIFY2(std::abs(errorDb) < 0.25,
                 qPrintable(QString("%1 Hz: response error %2 dB").arg(frequencies[i]).arg(errorDb)));
    }
}

void MathTest::weightingTransientPeak_data()
{
    QTest::addColumn<int>("sampleRate");
    QTest::addColumn<int>("burstFrequency");
    QTest::addColumn<double>("referencePeak");

    // Continuous analogue C-weighting, evaluated independently at >= 1.5 MHz.
    for (const auto rate : {8000, 44100, 48000, 96000, 192000}) {
        QTest::newRow(qPrintable(QString("%1 Gaussian pulse").arg(rate)))
            << rate << 0 << 0.95903;
        QTest::newRow(qPrintable(QString("%1 1 kHz burst").arg(rate)))
            << rate << 1000 << 1.03584;
        if (rate >= 44100)
            QTest::newRow(qPrintable(QString("%1 4 kHz burst").arg(rate)))
                << rate << 4000 << 0.91928;
    }
}

void MathTest::weightingTransientPeak()
{
    QFETCH(int, sampleRate);
    QFETCH(int, burstFrequency);
    QFETCH(double, referencePeak);

    Weighting weighting(Weighting::C, sampleRate);
    double peak = 0.0;
    for (int i = 0; i < sampleRate * 12 / 1000; ++i) {
        const double time = double(i) / sampleRate;
        double input = 0.0;
        if (burstFrequency == 0) {
            const double offset = (time - 0.003) / 0.0001;
            input = std::exp(-0.5 * offset * offset);
        } else if (time >= 0.003 && time < 0.003 + 1.0 / burstFrequency) {
            input = std::sin(2.0 * M_PI * burstFrequency * (time - 0.003));
        }
        peak = std::max(peak, std::abs(double(weighting(static_cast<float>(input)))));
    }
    const double errorDb = 20.0 * std::log10(peak / referencePeak);
    QVERIFY2(std::abs(errorDb) < 0.20, qPrintable(QString("peak error: %1 dB").arg(errorDb)));
}

void MathTest::weightingReconfigurationResetsFilter()
{
    for (const auto curve : {Weighting::A, Weighting::B, Weighting::C}) {
        Weighting filter(curve, 48000);
        for (int i = 0; i < 2048; ++i)
            filter(static_cast<float>(std::sin(i * 0.1)));
        filter.setSampleRate(48000);
        Weighting fresh(curve, 48000);
        for (int i = 0; i < 2048; ++i) {
            const auto sample = static_cast<float>(std::sin(i * 0.17));
            QCOMPARE(filter(sample), fresh(sample));
        }
        filter.setSampleRate(96000);
        Weighting newRate(curve, 96000);
        for (int i = 0; i < 2048; ++i) {
            const auto sample = static_cast<float>(std::cos(i * 0.11));
            QCOMPARE(filter(sample), newRate(sample));
        }
        filter.setCurve(Weighting::Z);
        filter.setCurve(curve);
        Weighting newCurve(curve, 96000);
        QCOMPARE(filter(0.5f), newCurve(0.5f));
    }

    QTest::ignoreMessage(QtWarningMsg, "Frequency weighting requires a positive sample rate.");
    Weighting invalid(Weighting::A, 0);
    QVERIFY(std::isnan(invalid(0.5f)));
    invalid.setSampleRate(48000);
    Weighting recovered(Weighting::A, 48000);
    QCOMPARE(invalid(0.5f), recovered(0.5f));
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

void MathTest::meterExponentialSilenceDecaysToZero()
{
    for (const auto time : Meter::allTimes) {
        Meter meter(Weighting::Z, time, Meter::Exponential);
        meter.setSampleRate(48000);
        meter.addWeighted(1.0);
        const auto tau = time == Meter::Fast ? 0.125 : 1.0;
        // Ideal decay reaches the double subnormal range after about 1630 tau.
        const auto samples = static_cast<int>(48000 * tau * 1700);
        for (int i = 0; i < samples; ++i)
            meter.addWeighted(0.0);
        QVERIFY(meter.valid());
        QVERIFY(meter.value() == 0.0);
        QVERIFY(std::isinf(meter.dB()) && meter.dB() < 0);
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
    weighted.add(std::numeric_limits<float>::infinity());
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
    InputOptionsFixture options;
    QSignalSpy changes(&options, &InputOptionsFixture::levelResponseChanged);
    QCOMPARE(options.levelResponse(), Meter::Exponential);
    QVERIFY(options.setProperty("levelResponse", 0));
    QCOMPARE(options.levelResponse(), Meter::RollingWindow);
    QCOMPARE(changes.size(), 1);
    const auto json = QJsonObject{{"levelResponse", options.property("levelResponse").toInt()}};
    InputOptionsFixture restored;
    restored.setLevelResponse(json.value("levelResponse").toVariant());
    QCOMPARE(restored.levelResponse(), Meter::RollingWindow);
    restored.setLevelResponse(QVariant::fromValue(Meter::Exponential));
    QCOMPARE(restored.levelResponse(), Meter::Exponential);
    QTest::ignoreMessage(QtWarningMsg, "Invalid Input level response: QVariant(int, 2)");
    options.setLevelResponse(QVariant(2));
    QTest::ignoreMessage(QtWarningMsg, "Invalid Input level response: QVariant(double, 0.5)");
    options.setLevelResponse(QVariant(0.5));
    QCOMPARE(options.levelResponse(), Meter::RollingWindow);
    QCOMPARE(changes.size(), 1);
    QVERIFY(options.setProperty("levelResponse", 1));
    QCOMPARE(options.levelResponse(), Meter::Exponential);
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
    InputOptionsFixture options;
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
    QCOMPARE(object->property("response").toInt(), 1);
    QVERIFY(QMetaObject::invokeMethod(object.data(), "choose", Q_ARG(QVariant, 0)));
    QCOMPARE(options.levelResponse(), Meter::RollingWindow);
    QCOMPARE(object->property("response").toInt(), 0);
    options.setLevelResponse(Meter::Exponential);
    QCOMPARE(object->property("response").toInt(), 1);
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

void MathTest::wavStreamingIsAtomicAndPreservesSamples()
{
    QTemporaryDir directory;
    const auto path = directory.filePath("event.wav");
    QFile existing(path);
    QVERIFY(existing.open(QIODevice::WriteOnly));
    QCOMPARE(existing.write("existing evidence"), qint64(17));
    existing.close();

    std::vector<float> samples(5003);
    for (std::size_t i = 0; i < samples.size(); ++i)
        samples[i] = float(int(i % 201) - 100) / 200.0f;
    WavFile writer;
    QVERIFY(writer.beginWrite(path, 48000));
    QVERIFY(writer.appendSamples(samples.data(), samples.size()));
    QVERIFY(existing.open(QIODevice::ReadOnly));
    QCOMPARE(existing.readAll(), QByteArray("existing evidence"));
    existing.close();
    writer.cancelWrite();
    QVERIFY(existing.open(QIODevice::ReadOnly));
    QCOMPARE(existing.readAll(), QByteArray("existing evidence"));
    existing.close();

    QVERIFY(writer.beginWrite(path, 48000));
    QVERIFY(writer.appendSamples(samples.data(), 3));
    QVERIFY(writer.appendSamples(samples.data() + 3, samples.size() - 3));
    QVERIFY(writer.finishWrite());
    QVERIFY(existing.open(QIODevice::ReadOnly));
    const auto bytes = existing.readAll();
    existing.close();
    QCOMPARE(bytes.size(), qsizetype(44 + samples.size() * sizeof(float)));
    QCOMPARE(bytes.left(4), QByteArray("RIFF"));
    QCOMPARE(qFromLittleEndian<quint32>(bytes.constData() + 4), quint32(bytes.size() - 8));
    QCOMPARE(qFromLittleEndian<quint32>(bytes.constData() + 40), quint32(samples.size() * sizeof(float)));
    WavFile reader;
    QVERIFY(reader.load(path));
    QCOMPARE(reader.sampleRate(), 48000);
    for (const auto sample : samples)
        QCOMPARE(reader.nextSample(false), sample);
    bool finished = false;
    QVERIFY(std::isnan(reader.nextSample(false, &finished)));
    QVERIFY(finished);

    QByteArray impulseBytes(2 * sizeof(float), '\0');
    qToLittleEndian(-0.25f, impulseBytes.data());
    qToLittleEndian(0.75f, impulseBytes.data() + sizeof(float));
    WavFile impulseWriter;
    QVERIFY(impulseWriter.save(directory.filePath("impulse.wav"), 44100, impulseBytes));
    WavFile impulseReader;
    QVERIFY(impulseReader.load(directory.filePath("impulse.wav")));
    QCOMPARE(impulseReader.sampleRate(), 44100);
    QCOMPARE(impulseReader.nextSample(false), -0.25f);
    QCOMPARE(impulseReader.nextSample(false), 0.75f);
}

void MathTest::wavStreamingRejectsInvalidWrites()
{
    QTemporaryDir directory;
    const auto path = directory.filePath("event.wav");
    QFile existing(path);
    QVERIFY(existing.open(QIODevice::WriteOnly));
    QCOMPARE(existing.write("original"), qint64(8));
    existing.close();

    WavFile writer;
    QVERIFY(!writer.beginWrite(path, 0));
    QVERIFY(!writer.lastError().isEmpty());
    QVERIFY(!writer.save(path, 48000, QByteArray("abc")));
    QVERIFY(!writer.lastError().isEmpty());
    QVERIFY(writer.beginWrite(path, 48000));
    QVERIFY(!writer.appendSamples(nullptr, 1));
    QVERIFY(!writer.lastError().isEmpty());
    const float sample = 0.25f;
    QVERIFY(!writer.appendSamples(&sample, std::numeric_limits<std::size_t>::max()));
    QVERIFY(!writer.lastError().isEmpty());
    QVERIFY(writer.appendSamples(&sample, 1));
    writer.cancelWrite();
    QVERIFY(!writer.finishWrite());
    QVERIFY(!writer.lastError().isEmpty());
    QVERIFY(existing.open(QIODevice::ReadOnly));
    QCOMPARE(existing.readAll(), QByteArray("original"));
    existing.close();
    QVERIFY(!writer.beginWrite(directory.filePath("missing/event.wav"), 48000));
    QVERIFY(!writer.lastError().isEmpty());

    const auto blockedPath = directory.filePath("blocked.wav");
    QVERIFY(writer.beginWrite(blockedPath, 48000));
    QVERIFY(writer.appendSamples(&sample, 1));
    QVERIFY(QDir().mkdir(blockedPath));
    QVERIFY(!writer.finishWrite());
    QVERIFY(!writer.lastError().isEmpty());
    QVERIFY(QFileInfo(blockedPath).isDir());
}

void MathTest::wavExclusiveStreamingDoesNotOverwriteAndRetainsInterruptedData()
{
    QTemporaryDir directory;
    const auto path = directory.filePath("event.wav");
    const float samples[] = {-0.25f, 0.75f};
    WavFile writer;
    QVERIFY(writer.beginExclusiveWrite(path, 44100));
    QVERIFY(writer.appendSamples(samples, 2));
    WavFile conflicting;
    QVERIFY(!conflicting.beginExclusiveWrite(path, 44100));
    QVERIFY(!conflicting.lastError().isEmpty());
    QVERIFY(writer.finishWrite());

    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto original = file.readAll();
    file.close();
    QCOMPARE(original.size(), qsizetype(44 + 2 * sizeof(float)));
    QCOMPARE(writer.dataSha256(), QCryptographicHash::hash(original.mid(44), QCryptographicHash::Sha256));
    QVERIFY(!conflicting.beginExclusiveWrite(path, 44100));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), original);
    file.close();
    WavFile reader;
    QVERIFY(reader.load(path));
    QCOMPARE(reader.sampleRate(), 44100);
    QCOMPARE(reader.nextSample(false), samples[0]);
    QCOMPARE(reader.nextSample(false), samples[1]);

    QString verifyError;
    QVERIFY2(WavFile::verifyFloat32Mono(path, 44100, 2, writer.dataSha256(), verifyError),
             qPrintable(verifyError));
    QVERIFY(!WavFile::verifyFloat32Mono(path, 48000, 2, writer.dataSha256(), verifyError));
    QVERIFY(!verifyError.isEmpty());
    QVERIFY(!WavFile::verifyFloat32Mono(path, 44100, 3, writer.dataSha256(), verifyError));
    auto tampered = original;
    tampered[44] = char(tampered.at(44) ^ 1);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(file.write(tampered), qint64(tampered.size()));
    file.close();
    QVERIFY(!WavFile::verifyFloat32Mono(path, 44100, 2, writer.dataSha256(), verifyError));
    QVERIFY(verifyError.contains("SHA-256"));
    tampered = original;
    tampered[32] = 2;
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(file.write(tampered), qint64(tampered.size()));
    file.close();
    QVERIFY(!WavFile::verifyFloat32Mono(path, 44100, 2, writer.dataSha256(), verifyError));
    QVERIFY(verifyError.contains("header"));

    const auto partial = directory.filePath("interrupted.wav");
    QVERIFY(writer.beginExclusiveWrite(partial, 48000));
    QVERIFY(writer.appendSamples(samples, 2));
    writer.cancelWrite();
    QVERIFY(writer.dataSha256().isEmpty());
    QFile interrupted(partial);
    QVERIFY(interrupted.open(QIODevice::ReadOnly));
    const auto retained = interrupted.readAll();
    QCOMPARE(retained.size(), qsizetype(44 + 2 * sizeof(float)));
    QCOMPARE(qFromLittleEndian<quint32>(retained.constData() + 40), quint32(0));
    QVERIFY(!conflicting.beginExclusiveWrite(partial, 48000));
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
    const auto header = remote::TCPReceiver::makeHeader(payload);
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
    remote::TCPReceiver receiver(peer.get());
    QSignalSpy received(&receiver, &remote::TCPReceiver::readyRead);
    const QByteArray payload("fragmented modern frame");
    const auto header = remote::TCPReceiver::makeHeader(payload);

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
    remote::TCPReceiver receiver(peer.get());
    QSignalSpy rejected(&receiver, &remote::TCPReceiver::frameError);

    const quint32 encodedSize = qToLittleEndian<quint32>(
        static_cast<quint32>(remote::TCPReceiver::MAX_FRAME_SIZE + 1));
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

namespace {

std::vector<math::tuning::EqPoint> eqResponse(float offsetDb, float centre, float gainDb, float q, float coherence = 0.98f)
{
    std::vector<math::tuning::EqPoint> points;
    for (double f = 20; f <= 20000; f *= std::pow(2.0, 1.0 / 48)) {
        auto level = offsetDb + math::tuning::peakingGainDb(f, centre, gainDb, q);
        points.push_back({static_cast<float>(f), level, coherence});
    }
    return points;
}

} // namespace

void MathTest::topSubAlignmentFindsDelayAndPolarity()
{
    constexpr double base = 4.0, subLeadMs = 1.5;
    std::vector<math::tuning::AlignmentBin> bins;
    for (double f = 40; f <= 200; f += 1) {
        auto phase = [f](double ms) { return static_cast<float>(-2 * M_PI * f * ms / 1000); };
        Complex top, sub;
        top.polar(phase(base));
        sub.polar(phase(base - subLeadMs));
        bins.push_back({static_cast<float>(f), top, sub * -0.8f, 0.95f});
    }

    auto result = math::tuning::alignTopSub(bins, 60, 150, 10);
    QVERIFY(result.valid);
    QVERIFY(result.invertSub);
    QVERIFY(std::abs(result.delayMs - subLeadMs) < 0.021);
    QVERIFY(std::abs(result.summationDb) < 0.01);
    QVERIFY(result.currentSummationDb < result.summationDb - 3);
    QVERIFY(std::abs(result.phaseDifferenceDeg) < 1);

    for (auto &bin : bins) {
        bin.coherence = 0.2f;
    }
    QVERIFY(!math::tuning::alignTopSub(bins, 60, 150, 10).valid);
}

void MathTest::topSubAlignmentRejectsNonFiniteBins()
{
    const auto nan = std::numeric_limits<float>::quiet_NaN();
    const auto infinity = std::numeric_limits<float>::infinity();
    std::vector<math::tuning::AlignmentBin> bins {
        {60, {1, 0}, {1, 0}, 0.95f},
        {80, {1, 0}, {1, 0}, 0.95f},
        {100, {1, 0}, {1, 0}, 0.95f},
        {120, {1, 0}, {1, 0}, 0.95f},
        {140, {1, 0}, {1, 0}, 0.95f},
        {150, {1, 0}, {1, 0}, 0.95f}
    };
    bins[0].coherence = nan;
    bins[1].top.imag = nan;
    bins[2].sub.imag = infinity;

    const auto result = math::tuning::alignTopSub(bins, 60, 150, 10);
    QVERIFY(result.valid);
    QCOMPARE(result.bins, 3u);
}

void MathTest::eqProposalCutsResonanceAndIgnoresLevel()
{
    QCOMPARE(math::tuning::peakingGainDb(1000, 1000, -6, 2), -6.f);

    auto result = math::tuning::proposeEq(eqResponse(5, 1000, 6, 2), {});
    QVERIFY(result.valid);
    QVERIFY(std::abs(result.levelOffsetDb - 5) < 0.5);
    QVERIFY(!result.filters.empty());
    const auto &cut = result.filters.front();
    QVERIFY(cut.gainDb < -4.5 && cut.gainDb > -7.5);
    QVERIFY(std::abs(std::log2(cut.frequency / 1000)) < 1.0 / 12);
    QVERIFY(result.residualRmsDb < result.initialRmsDb / 3);
    QVERIFY(result.residualRmsDb < 1);

    // A matching target leaves nothing to correct.
    std::vector<QPointF> target {{100, 0}, {1000, 6}, {10000, 0}};
    QCOMPARE(math::tuning::targetDb(target, 1000), 6.f);
    QVERIFY(std::abs(math::tuning::targetDb(target, std::sqrt(1000.f * 10000.f)) - 3) < 1e-4);
}

void MathTest::eqProposalNeverBoostsNarrowDips()
{
    auto result = math::tuning::proposeEq(eqResponse(0, 2000, -10, 10), {});
    QVERIFY(result.valid);
    QVERIFY(result.filters.empty());
    QVERIFY(!result.withinTolerance);
    QVERIFY(result.worstResidualDb > 1);
    for (const auto &filter : result.filters) {
        QVERIFY(filter.gainDb <= 0 || std::abs(std::log2(filter.frequency / 2000)) > 0.5);
    }

    auto broad = math::tuning::proposeEq(eqResponse(0, 300, -8, 0.7), {});
    QVERIFY(broad.valid);
    float total = 0;
    for (const auto &filter : broad.filters) {
        QVERIFY(filter.gainDb <= 3.001f);
        QVERIFY(filter.q <= 2.001f);
    }
    for (double f = 40; f <= 16000; f *= 1.05) {
        float sum = 0;
        for (const auto &filter : broad.filters) {
            sum += math::tuning::peakingGainDb(f, filter.frequency, filter.gainDb, filter.q);
        }
        total = std::max(total, sum);
    }
    QVERIFY(total <= 3.02f);
    QVERIFY(!broad.filters.empty());
}

void MathTest::eqProposalRejectsIncoherentData()
{
    QVERIFY(!math::tuning::proposeEq(eqResponse(0, 1000, 6, 2, 0.4f), {}).valid);
}

void MathTest::eqProposalExcludesIncoherentMagnitudeOutliers()
{
    auto points = eqResponse(0, 1000, 0, 1);
    points.push_back({1000, 30, 0});
    const auto result = math::tuning::proposeEq(points, {});
    QVERIFY(result.valid);
    QVERIFY(result.filters.empty());
    QVERIFY(result.withinTolerance);
    QVERIFY(result.worstResidualDb <= 1);
}

QTEST_GUILESS_MAIN(MathTest)

#include "tst_math.moc"
