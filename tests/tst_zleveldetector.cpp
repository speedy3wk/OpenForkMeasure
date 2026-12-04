#include <QtTest>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <vector>

#include "math/calibration.h"
#include "math/rollingleq.h"
#include "math/zleveldetector.h"

using math::EnergyAccumulator;
using math::RollingLeqSet;
using math::ZLevelDetector;

namespace
{

std::uint64_t doubleBits(double value)
{
    std::uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

} // namespace

class ZLevelDetectorTest : public QObject
{
    Q_OBJECT

private slots:
    void calibrationMatchesPreviousLevelFormulaBitExactly()
    {
        for (const double pascalsPerFullScale : {2.0e-5, 0.125, 1.0, 123.456, 1.0e100}) {
            const double previousOffset =
                20.0 * (std::log10(pascalsPerFullScale) - std::log10(EnergyAccumulator::referencePressurePa));
            QCOMPARE(doubleBits(math::Calibration::levelOffsetDb(pascalsPerFullScale)), doubleBits(previousOffset));
        }

        constexpr unsigned int sampleRate = 48000;
        constexpr double pascalsPerFullScale = 0.125;
        ZLevelDetector detector(sampleRate, pascalsPerFullScale);
        std::vector<float> samples(sampleRate);
        for (std::size_t index = 0; index < samples.size(); ++index)
            samples[index] = static_cast<float>(0.5 * std::sin(2.0 * std::acos(-1.0) * 1000.0 * index / sampleRate));
        detector.addSamples(samples.data(), samples.size());

        const auto result = detector.result();
        QVERIFY(result.valid);
        const double previousOffset =
            20.0 * (std::log10(pascalsPerFullScale) - std::log10(EnergyAccumulator::referencePressurePa));
        const double previousLeq =
            10.0 * std::log10(result.energy.sumSquaredFullScale / static_cast<double>(result.energy.sampleCount)) +
            previousOffset;
        const double previousFast = 10.0 * std::log10(result.fastSquaredFullScale) + previousOffset;
        const double previousSlow = 10.0 * std::log10(result.slowSquaredFullScale) + previousOffset;
        QCOMPARE(doubleBits(result.energy.leqDb), doubleBits(previousLeq));
        QCOMPARE(doubleBits(result.fastDb), doubleBits(previousFast));
        QCOMPARE(doubleBits(result.slowDb), doubleBits(previousSlow));
    }

    void doseIntegratesEverySlowSampleIndependentlyOfBlockSize()
    {
        constexpr unsigned rate = 8000;
        math::ZLevelDetector whole(rate, 2.0, Weighting::A), split(rate, 2.0, Weighting::A);
        Weighting filter(Weighting::A, rate);
        Meter slow(Weighting::Z, Meter::Slow, Meter::Exponential);
        slow.setSampleRate(rate);
        std::vector<math::NoiseDose> reference;
        for (const auto& dose : math::occupationalDoses)
            reference.emplace_back(dose.settings);
        std::vector<float> samples(rate * 4);
        for (std::size_t i = 0; i < samples.size(); ++i) {
            samples[i] = float((i < rate ? 0.04 : 0.8) * std::sin(i * 2 * std::acos(-1.0) * 1000 / rate));
            slow.addWeighted(filter(samples[i]));
            const auto las = math::EnergyAccumulator::levelFromMeanSquare(slow.value(), 2.0);
            for (auto& dose : reference)
                dose.add(las, 1.0 / rate);
        }
        whole.addSamples(samples.data(), samples.size());
        math::DosePercents totals{};
        for (std::size_t i = 0; i < samples.size();) {
            const auto count = std::min<std::size_t>(997, samples.size() - i);
            split.addSamples(samples.data() + i, count);
            for (std::size_t j = 0; j < totals.size(); ++j)
                totals[j] += split.result().blockDosePercent[j];
            i += count;
        }
        for (std::size_t j = 0; j < totals.size(); ++j) {
            QVERIFY(reference[j].percent() > 0);
            QVERIFY(std::abs(totals[j] - reference[j].percent()) < 1e-10);
            QVERIFY(std::abs(whole.result().blockDosePercent[j] - totals[j]) < 1e-10);
        }
    }

    void weightedRecordingReusesOsmFilters_data()
    {
        QTest::addColumn<unsigned int>("rate");
        QTest::addColumn<int>("curve");
        for (auto rate : {8000u, 44100u, 48000u, 96000u, 192000u})
            for (auto curve : {Weighting::A, Weighting::C})
                QTest::newRow(qPrintable(QString("%1-%2").arg(rate).arg(int(curve)))) << rate << int(curve);
    }

    void weightedRecordingReusesOsmFilters()
    {
        QFETCH(unsigned int, rate);
        QFETCH(int, curve);
        const auto weighting = static_cast<Weighting::Curve>(curve);
        math::ZLevelDetector whole(rate, 2.0, weighting), split(rate, 2.0, weighting);
        Weighting filter(weighting, rate);
        Meter fast(weighting, Meter::Fast, Meter::Exponential);
        Meter slow(weighting, Meter::Slow, Meter::Exponential);
        fast.setSampleRate(rate);
        slow.setSampleRate(rate);
        math::EnergyAccumulator reference(rate, 2.0);
        std::vector<float> samples(rate * 2);
        for (std::size_t i = 0; i < samples.size(); ++i) {
            samples[i] = float(0.35 * std::sin(i * 2 * std::acos(-1.0) * 1000 / rate) +
                               0.1 * std::sin(i * 2 * std::acos(-1.0) * 63 / rate));
            const auto weighted = filter(samples[i]);
            reference.addSamples(&weighted, 1);
            fast.addWeighted(weighted);
            slow.addWeighted(weighted);
        }
        whole.addSamples(samples.data(), samples.size());
        math::EnergyAccumulator interval(rate, 2.0);
        for (std::size_t i = 0; i < samples.size();) {
            const auto count = std::min<std::size_t>(997, samples.size() - i);
            split.addSamples(samples.data() + i, count, &interval);
            i += count;
        }
        const auto result = split.result();
        QCOMPARE(result.energy.sumSquaredFullScale, reference.result().sumSquaredFullScale);
        QCOMPARE(result.energy.peakFullScale, reference.result().peakFullScale);
        QCOMPARE(result.fastSquaredFullScale, fast.value());
        QCOMPARE(result.slowSquaredFullScale, slow.value());
        QCOMPARE(result.fastMaximumSquaredFullScale, fast.maximumSquared());
        QCOMPARE(result.slowMaximumSquaredFullScale, slow.maximumSquared());
        QCOMPARE(result.interpolatedPeakFullScale, whole.result().interpolatedPeakFullScale);
        QCOMPARE(result.energy.sumSquaredFullScale, whole.result().energy.sumSquaredFullScale);
        QCOMPARE(result.energy.sumSquaredFullScale, interval.result().sumSquaredFullScale);
        QCOMPARE(result.fastSquaredFullScale, whole.result().fastSquaredFullScale);
        split.markDiscontinuity();
        split.addSamples(samples.data(), 16);
        QVERIFY(!split.result().valid);
        split.reset();
        split.addSamples(samples.data(), samples.size());
        QCOMPARE(split.result().energy.sumSquaredFullScale, whole.result().energy.sumSquaredFullScale);
    }

    // IEC 61672-1:2002 5.12 / Table 4: zero-crossing bursts cut from a steady sinusoid, LCpeak - LC against
    // the reference difference. Limits are the class 1 tolerances without the 0.4 dB uncertainty allowance.
    void cPeakMatchesIecToneBursts_data()
    {
        QTest::addColumn<unsigned int>("rate");
        QTest::addColumn<double>("frequency");
        QTest::addColumn<double>("cycles");
        QTest::addColumn<double>("sign");
        QTest::addColumn<double>("referenceDb");
        QTest::addColumn<double>("toleranceDb");
        for (auto rate : {44100u, 48000u, 96000u}) {
            const auto name = [rate](const char* signal) { return QString("%1-%2").arg(rate).arg(signal).toUtf8(); };
            QTest::newRow(name("cycle-31.5Hz").constData()) << rate << 31.5 << 1.0 << 1.0 << 2.5 << 2.0;
            QTest::newRow(name("cycle-500Hz").constData()) << rate << 500.0 << 1.0 << 1.0 << 3.5 << 1.0;
            QTest::newRow(name("cycle-8kHz").constData()) << rate << 8000.0 << 1.0 << 1.0 << 3.4 << 2.0;
            QTest::newRow(name("positive-half-500Hz").constData()) << rate << 500.0 << 0.5 << 1.0 << 2.4 << 1.0;
            QTest::newRow(name("negative-half-500Hz").constData()) << rate << 500.0 << 0.5 << -1.0 << 2.4 << 1.0;
        }
    }

    void cPeakMatchesIecToneBursts()
    {
        QFETCH(unsigned int, rate);
        QFETCH(double, frequency);
        QFETCH(double, cycles);
        QFETCH(double, sign);
        QFETCH(double, referenceDb);
        QFETCH(double, toleranceDb);
        const double pi = std::acos(-1.0);
        constexpr double amplitude = 0.1;
        std::vector<float> steady(rate * 4);
        for (std::size_t i = 0; i < steady.size(); ++i)
            steady[i] = float(amplitude * std::sin(2 * pi * frequency * i / rate));
        // LC of the steady signal from the last two seconds, after the filter has settled.
        math::ZLevelDetector settled(rate, 1.0, Weighting::C);
        settled.addSamples(steady.data(), rate * 2);
        const double settledEnergy = settled.result().energy.sumSquaredFullScale;
        settled.addSamples(steady.data() + rate * 2, rate * 2);
        const double lcDb = 10 * std::log10((settled.result().energy.sumSquaredFullScale - settledEnergy) / (rate * 2));
        // Sub-sample burst offsets cover the phase relation between the burst and the sampling grid.
        for (int phase = 0; phase < 16; ++phase) {
            const double offset = phase / 16.0;
            const std::size_t start = rate / 2;
            std::vector<float> burst(rate * 2, 0.0f);
            for (std::size_t i = 0; i < burst.size(); ++i) {
                const double t = (double(i) - double(start) - offset) / rate;
                if (t >= 0 && t <= cycles / frequency)
                    burst[i] = float(sign * amplitude * std::sin(2 * pi * frequency * t));
            }
            math::ZLevelDetector detector(rate, 1.0, Weighting::C);
            detector.addSamples(burst.data(), burst.size());
            const double differenceDb = 20 * std::log10(detector.result().interpolatedPeakFullScale) - lcDb;
            QVERIFY2(std::abs(differenceDb - referenceDb) <= toleranceDb,
                     qPrintable(QString("offset %1: LCpeak - LC = %2 dB").arg(offset).arg(differenceDb)));
        }
    }

    void parabolicPeakEstimateFindsSubSampleMaximumAcrossBlocks()
    {
        math::ZLevelDetector detector(48000, 1.0);
        const float samples[] = {0.2f, 0.9f, 0.8f};
        detector.addSamples(samples, 2);
        QCOMPARE(detector.result().blockInterpolatedPeakFullScale, double(0.9f));
        detector.addSamples(samples + 2, 1);
        const auto result = detector.result();
        QCOMPARE(result.sampledPeakFullScale, double(0.9f));
        QVERIFY(result.interpolatedPeakFullScale > result.sampledPeakFullScale);
        QVERIFY(std::abs(result.interpolatedPeakFullScale - 0.95625) < 1e-6);
        QCOMPARE(result.blockInterpolatedPeakFullScale, result.interpolatedPeakFullScale);

        const float silence[] = {0.0f, 0.0f};
        detector.addSamples(silence, 2);
        QCOMPARE(detector.result().blockInterpolatedPeakFullScale, 0.0);
        QCOMPARE(detector.result().interpolatedPeakFullScale, result.interpolatedPeakFullScale);

        math::ZLevelDetector negative(48000, 1.0);
        const float negativeSamples[] = {-0.2f, -0.9f, -0.8f};
        negative.addSamples(negativeSamples, 2);
        negative.addSamples(negativeSamples + 2, 1);
        QCOMPARE(negative.result().sampledPeakFullScale, result.sampledPeakFullScale);
        QCOMPARE(negative.result().interpolatedPeakFullScale, result.interpolatedPeakFullScale);
    }

    void recorderUsesTheExistingOsmMeter()
    {
        math::ZLevelDetector detector(48000, math::EnergyAccumulator::referencePressurePa);
        Meter fast(Weighting::Z, Meter::Fast, Meter::Exponential);
        Meter slow(Weighting::Z, Meter::Slow, Meter::Exponential);
        fast.setSampleRate(48000);
        slow.setSampleRate(48000);
        std::vector<float> samples(10003);
        for (std::size_t i = 0; i < samples.size(); ++i) {
            samples[i] = static_cast<float>(std::sin(i * 0.07) * 0.7);
            fast.add(samples[i]);
            slow.add(samples[i]);
        }
        detector.addSamples(samples.data(), samples.size());
        const auto result = detector.result();
        QCOMPARE(result.fastSquaredFullScale, fast.value());
        QCOMPARE(result.slowSquaredFullScale, slow.value());
        QCOMPARE(result.fastMaximumSquaredFullScale, fast.maximumSquared());
        QCOMPARE(result.slowMaximumSquaredFullScale, slow.maximumSquared());
        QCOMPARE(result.fastDb, fast.dB());
        QCOMPARE(result.slowDb, slow.dB());
    }

    void rollingWindowAveragesTheLastWholeIntervals()
    {
        constexpr quint32 rate = 1000;
        math::RollingLeqSet set(rate, {{3, false}, {3, true}});
        // Mean squares 1, 2, 3, 4 per second; C carries twice the energy.
        for (quint64 second = 0; second < 4; ++second)
            set.add(second * rate, rate, double(second + 1) * rate, 2.0 * double(second + 1) * rate, false, false);
        const auto* a = set.find(3, false);
        const auto* c = set.find(3, true);
        QVERIFY(a && c);
        QVERIFY(a->full && a->exact && a->currentFull());
        QCOMPARE(a->meanSquare(), 3.0);
        QCOMPARE(c->meanSquare(), 6.0);
        QCOMPARE(a->maximumFull, 3.0);
        QVERIFY(a->maximumFullExact);
        QCOMPARE(a->maximumObserved, 3.0);
        QVERIFY(!set.find(5, false));
    }

    void rollingWindowMarksEnclosingBadAndGappedWindows()
    {
        constexpr quint32 rate = 1000;
        // 1.5 s intervals cannot tile a 2 s window: the window encloses 3 s.
        math::RollingLeqSet enclosing(rate, {{2, false}});
        enclosing.add(0, 1500, 1500.0, 1500.0, false, false);
        enclosing.add(1500, 1500, 3000.0, 3000.0, false, false);
        const auto* window = enclosing.find(2, false);
        QVERIFY(window->full && !window->exact);
        QCOMPARE(window->meanSquare(), 1.5);
        QVERIFY(!window->maximumFullExact);

        // Exact windows define the maximum, even where an enclosing window is louder.
        math::RollingLeqSet preferred(rate, {{2, false}});
        preferred.add(0, 1500, 9.0 * 1500, 0.0, false, false);
        preferred.add(1500, 1500, 9.0 * 1500, 0.0, false, false);
        QVERIFY(!preferred.find(2, false)->maximumFullExact);
        preferred.add(3000, 1000, 1.0 * 1000, 0.0, false, false);
        preferred.add(4000, 1000, 1.0 * 1000, 0.0, false, false);
        QVERIFY(preferred.find(2, false)->exact);
        QVERIFY(preferred.find(2, false)->maximumFullExact);
        QCOMPARE(preferred.find(2, false)->maximumFull, 1.0);
        preferred.add(5000, 1500, 9.0 * 1500, 0.0, false, false);
        QVERIFY(!preferred.find(2, false)->exact);
        QCOMPARE(preferred.find(2, false)->maximumFull, 1.0);

        // An invalid interval keeps the window out of the assessment until it leaves.
        math::RollingLeqSet bad(rate, {{2, false}});
        bad.add(0, rate, 1.0 * rate, 0.0, false, false);
        bad.add(rate, rate, 4.0 * rate, 0.0, true, false);
        QVERIFY(bad.find(2, false)->full && !bad.find(2, false)->valid());
        QVERIFY(std::isnan(bad.find(2, false)->maximumFull));
        bad.add(2 * rate, rate, 1.0 * rate, 0.0, false, false);
        bad.add(3 * rate, rate, 1.0 * rate, 0.0, false, false);
        QVERIFY(bad.find(2, false)->currentFull());
        QCOMPARE(bad.find(2, false)->maximumFull, 1.0);

        // Missing samples keep the window from being full.
        math::RollingLeqSet gap(rate, {{2, false}});
        gap.add(0, rate, 1.0 * rate, 0.0, false, false);
        gap.add(2 * rate, rate, 1.0 * rate, 0.0, false, false);
        QVERIFY(!gap.find(2, false)->full);
        QVERIFY(std::isnan(gap.find(2, false)->maximumFull));
    }

    void emptyAndSilenceRemainDistinct()
    {
        math::ZLevelDetector detector(48000, 1.0);
        const auto empty = detector.result();
        QVERIFY(!empty.valid);
        QVERIFY(std::isnan(empty.fastDb));
        QVERIFY(std::isnan(empty.slowDb));
        QVERIFY(std::isnan(empty.fastMaximumDb));
        QVERIFY(std::isnan(empty.slowMaximumDb));
        detector.addSamples(nullptr, 0);
        QVERIFY(!detector.result().valid);
        const std::vector<float> silence(48000, 0.0f);
        detector.addSamples(silence.data(), silence.size());
        const auto result = detector.result();
        QVERIFY(result.valid);
        QCOMPARE(result.energy.durationSeconds, 1.0);
        for (const auto value : {result.fastDb, result.slowDb, result.fastMaximumDb, result.slowMaximumDb}) {
            QVERIFY(std::isinf(value));
            QVERIFY(value < 0.0);
        }
        QCOMPARE(result.fastSquaredFullScale, 0.0);
        QCOMPARE(result.slowSquaredFullScale, 0.0);
        QCOMPARE(result.fastMaximumSquaredFullScale, 0.0);
        QCOMPARE(result.slowMaximumSquaredFullScale, 0.0);
    }

    void analyticStepAndDecay_data()
    {
        QTest::addColumn<unsigned int>("rate");
        QTest::newRow("8k") << 8000u;
        QTest::newRow("44k1") << 44100u;
        QTest::newRow("48k") << 48000u;
        QTest::newRow("96k") << 96000u;
        QTest::newRow("192k") << 192000u;
    }

    void analyticStepAndDecay()
    {
        QFETCH(unsigned int, rate);
        math::ZLevelDetector detector(rate, math::EnergyAccumulator::referencePressurePa);
        const std::vector<float> signal(rate, 0.5f);
        detector.addSamples(signal.data(), signal.size());
        const auto step = detector.result();
        QVERIFY(step.valid);
        const auto expected = [](double duration, double tau) {
            return 10.0 * std::log10(0.25 * -std::expm1(-duration / tau));
        };
        QVERIFY(std::abs(step.fastDb - expected(1.0, 0.125)) < 1.0e-9);
        QVERIFY(std::abs(step.slowDb - expected(1.0, 1.0)) < 1.0e-9);
        QVERIFY(std::abs(step.fastSquaredFullScale - 0.25 * -std::expm1(-8.0)) < 1.0e-12);
        QVERIFY(std::abs(step.slowSquaredFullScale - 0.25 * -std::expm1(-1.0)) < 1.0e-12);
        QCOMPARE(step.fastMaximumDb, step.fastDb);
        QCOMPARE(step.slowMaximumDb, step.slowDb);
        const std::vector<float> silence(rate, 0.0f);
        detector.addSamples(silence.data(), silence.size());
        const auto decay = detector.result();
        QVERIFY(std::abs(decay.fastDb - (step.fastDb - 10.0 / (0.125 * std::log(10.0)))) < 1.0e-9);
        QVERIFY(std::abs(decay.slowDb - (step.slowDb - 10.0 / std::log(10.0))) < 1.0e-9);
        QCOMPARE(decay.fastMaximumDb, step.fastDb);
        QCOMPARE(decay.slowMaximumDb, step.slowDb);
        QCOMPARE(decay.energy.sampleCount, std::size_t(2 * rate));
    }

    void impulseMaximaAreNotSampledPeaks()
    {
        constexpr unsigned int rate = 48000;
        math::ZLevelDetector detector(rate, math::EnergyAccumulator::referencePressurePa);
        std::vector<float> pulse(rate, 0.0f);
        pulse[0] = 1.0f;
        detector.addSamples(pulse.data(), pulse.size());
        const auto result = detector.result();
        QVERIFY(result.valid);
        QCOMPARE(result.energy.peakDb, 0.0);
        QCOMPARE(result.energy.clippedSampleCount, std::size_t(1));
        const auto maximum = [](double tau) { return 10.0 * std::log10(-std::expm1(-1.0 / (rate * tau))); };
        QVERIFY(std::abs(result.fastMaximumDb - maximum(0.125)) < 1.0e-12);
        QVERIFY(std::abs(result.slowMaximumDb - maximum(1.0)) < 1.0e-12);
        QVERIFY(result.fastDb < result.fastMaximumDb);
        QVERIFY(result.slowDb < result.slowMaximumDb);
    }

    void exactBlockPartitionIndependence()
    {
        std::vector<float> samples(100003);
        for (std::size_t index = 0; index < samples.size(); ++index)
            samples[index] = static_cast<float>(0.6 * std::sin(0.17 * index) + 0.2 * std::cos(0.019 * index));
        math::ZLevelDetector whole(44100, 2.0);
        math::ZLevelDetector split(44100, 2.0);
        whole.addSamples(samples.data(), samples.size());
        std::size_t offset = 0;
        while (offset < samples.size()) {
            const auto count = std::min<std::size_t>((offset % 997) + 1, samples.size() - offset);
            split.addSamples(samples.data() + offset, count);
            split.addSamples(nullptr, 0);
            offset += count;
        }
        const auto expected = whole.result();
        const auto actual = split.result();
        QVERIFY(actual.valid);
        QCOMPARE(actual.energy.sampleCount, expected.energy.sampleCount);
        QCOMPARE(actual.energy.sumSquaredFullScale, expected.energy.sumSquaredFullScale);
        QCOMPARE(actual.energy.leqDb, expected.energy.leqDb);
        QCOMPARE(actual.energy.peakDb, expected.energy.peakDb);
        QCOMPARE(actual.fastDb, expected.fastDb);
        QCOMPARE(actual.slowDb, expected.slowDb);
        QCOMPARE(actual.fastMaximumDb, expected.fastMaximumDb);
        QCOMPARE(actual.slowMaximumDb, expected.slowMaximumDb);
    }

    void calibrationUsesPressureNotPowerGain()
    {
        const std::vector<float> samples(20000, 0.25f);
        math::ZLevelDetector first(48000, 0.5);
        math::ZLevelDetector second(48000, 1.0);
        first.addSamples(samples.data(), samples.size());
        second.addSamples(samples.data(), samples.size());
        const auto a = first.result();
        const auto b = second.result();
        const auto difference = 20.0 * std::log10(2.0);
        QVERIFY(std::abs(b.fastDb - a.fastDb - difference) < 1.0e-12);
        QVERIFY(std::abs(b.slowDb - a.slowDb - difference) < 1.0e-12);
        QVERIFY(std::abs(b.fastMaximumDb - a.fastMaximumDb - difference) < 1.0e-12);
        QVERIFY(std::abs(b.slowMaximumDb - a.slowMaximumDb - difference) < 1.0e-12);
    }

    void missingSamplesCannotSilentlyResumeAValidTimeResponse()
    {
        math::ZLevelDetector detector(48000, 1.0);
        const float samples[] = {0.5f, std::numeric_limits<float>::quiet_NaN(), 0.25f};
        detector.addSamples(samples, 3);
        auto result = detector.result();
        QVERIFY(!result.valid);
        QVERIFY(!result.energy.valid);
        QCOMPARE(result.energy.sampleCount, std::size_t(3));
        QCOMPARE(result.energy.invalidSampleCount, std::size_t(1));
        QCOMPARE(result.energy.durationSeconds, 3.0 / 48000);
        const std::vector<float> later(48000, 0.5f);
        detector.addSamples(later.data(), later.size());
        result = detector.result();
        QCOMPARE(result.energy.sampleCount, std::size_t(48003));
        QVERIFY(!result.valid);
        QVERIFY(std::isnan(result.fastDb));
        QVERIFY(std::isnan(result.slowDb));
        QVERIFY(std::isnan(result.fastMaximumDb));
        QVERIFY(std::isnan(result.slowMaximumDb));
        QVERIFY(std::isnan(result.fastSquaredFullScale));
        QVERIFY(std::isnan(result.slowSquaredFullScale));
        QVERIFY(std::isnan(result.fastMaximumSquaredFullScale));
        QVERIFY(std::isnan(result.slowMaximumSquaredFullScale));
        detector.reset();
        detector.addSamples(later.data(), later.size());
        QVERIFY(detector.result().valid);
        QCOMPARE(detector.result().energy.sampleCount, std::size_t(48000));
    }

    void rejectedInputCannotPartiallyChangeDetectorState()
    {
        math::ZLevelDetector detector(48000, 1.0);
        const float value = 0.5f;
        detector.addSamples(&value, 1);
        const auto before = detector.result();
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, detector.addSamples(nullptr, 1));
        QVERIFY_THROWS_EXCEPTION(std::overflow_error,
                                 detector.addSamples(&value, std::numeric_limits<std::size_t>::max()));
        const auto after = detector.result();
        QCOMPARE(after.energy.sampleCount, before.energy.sampleCount);
        QCOMPARE(after.fastDb, before.fastDb);
        QCOMPARE(after.slowDb, before.slowDb);
        QCOMPARE(after.fastMaximumDb, before.fastMaximumDb);
        QCOMPARE(after.slowMaximumDb, before.slowMaximumDb);
    }

    void explicitCaptureGapsInvalidateTheSegmentWithoutInventingSamples()
    {
        math::ZLevelDetector detector(48000, 1.0);
        const float samples[] = {0.5f, 0.25f};
        detector.addSamples(samples, 2);
        detector.markDiscontinuity();
        detector.addSamples(samples, 2);
        const auto result = detector.result();
        QVERIFY(!result.valid);
        QCOMPARE(result.energy.sampleCount, std::size_t(4));
        QCOMPARE(result.energy.invalidSampleCount, std::size_t(0));
        QVERIFY(std::isnan(result.fastDb));
        QVERIFY(std::isnan(result.slowDb));
        detector.reset();
        detector.addSamples(samples, 2);
        math::ZLevelDetector fresh(48000, 1.0);
        fresh.addSamples(samples, 2);
        QCOMPARE(detector.result().fastDb, fresh.result().fastDb);
        QCOMPARE(detector.result().slowDb, fresh.result().slowDb);
        QCOMPARE(detector.result().fastMaximumDb, fresh.result().fastMaximumDb);
        QCOMPARE(detector.result().slowMaximumDb, fresh.result().slowMaximumDb);
        QVERIFY(detector.result().valid);
    }

    void extremeFiniteCalibrationAndSamplesDoNotOverflow()
    {
        for (const auto calibration : {std::numeric_limits<double>::denorm_min(), std::numeric_limits<double>::max()}) {
            math::ZLevelDetector detector(48000, calibration);
            const float sample = std::numeric_limits<float>::max();
            detector.addSamples(&sample, 1);
            const auto result = detector.result();
            QVERIFY(result.valid);
            QVERIFY(std::isfinite(result.fastDb));
            QVERIFY(std::isfinite(result.slowDb));
            QVERIFY(std::isfinite(result.fastMaximumDb));
            QVERIFY(std::isfinite(result.slowMaximumDb));
        }
    }

    void invalidConfigurationIsRejected()
    {
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, math::ZLevelDetector(0, 1.0));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, math::ZLevelDetector(48000, 0.0));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, math::ZLevelDetector(48000, -1.0));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 math::ZLevelDetector(48000, std::numeric_limits<double>::quiet_NaN()));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                                 math::ZLevelDetector(48000, std::numeric_limits<double>::infinity()));
    }
};

QTEST_APPLESS_MAIN(ZLevelDetectorTest)
#include "tst_zleveldetector.moc"
