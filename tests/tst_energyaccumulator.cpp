#include <QtTest>

#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>

#include "math/energyaccumulator.h"

using math::EnergyAccumulator;

class EnergyAccumulatorTest : public QObject
{
    Q_OBJECT

private slots:
    void emptyResultIsUnavailable();
    void silenceIsValidAndDistinctFromNoData();
    void constantSignalHasAnalyticLevel();
    void sineHasAnalyticEnergyAndPeak();
    void pulseCalculatesEnergyPeakAndClipping();
    void blockBoundariesDoNotChangeResult();
    void invalidSamplesAreCountedAndIncludedInDuration();
    void calibrationScalesLevels();
    void extremeFiniteValuesRemainRepresentable();
    void invalidPointerDoesNotMutateState();
    void sampleCountOverflowDoesNotMutateState();
    void constructorRejectsInvalidConfiguration();
    void resetClearsAllState();
    void aggregateResultsReuseSampleCalculation();
};

void EnergyAccumulatorTest::aggregateResultsReuseSampleCalculation()
{
    for (const auto invalid : {false, true}) {
        math::EnergyAccumulator accumulator(48000, 2.0);
        const float samples[] = {0.0f, 0.25f, -0.5f, 1.0f, invalid ? std::numeric_limits<float>::quiet_NaN() : 0.125f};
        accumulator.addSamples(samples, 5);
        const auto expected = accumulator.result();
        const auto restored = math::EnergyAccumulator::resultFromTotals(
            48000, 2.0, expected.sampleCount, expected.invalidSampleCount, expected.clippedSampleCount,
            expected.sumSquaredFullScale, expected.peakFullScale);
        QCOMPARE(restored.sampleCount, expected.sampleCount);
        QCOMPARE(restored.invalidSampleCount, expected.invalidSampleCount);
        QCOMPARE(restored.clippedSampleCount, expected.clippedSampleCount);
        QCOMPARE(restored.durationSeconds, expected.durationSeconds);
        QCOMPARE(restored.leqDb, expected.leqDb);
        QCOMPARE(restored.peakDb, expected.peakDb);
        QCOMPARE(restored.valid, expected.valid);
    }
    QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                             math::EnergyAccumulator::resultFromTotals(48000, 1.0, 1, 2, 0, 0, 0));
    QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                             math::EnergyAccumulator::resultFromTotals(48000, 1.0, 1, 1, 1, 0, 0));
    QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                             math::EnergyAccumulator::resultFromTotals(48000, 1.0, 1, 0, 0, -1, 0));
    QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                             math::EnergyAccumulator::resultFromTotals(48000, 1.0, 0, 0, 0, 0.25, 0.5));
    QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                             math::EnergyAccumulator::resultFromTotals(48000, 1.0, 1, 0, 0, 0.5, 0.5));
}

void EnergyAccumulatorTest::emptyResultIsUnavailable()
{
    const math::EnergyAccumulator accumulator(48000, 1.0);
    const auto result = accumulator.result();

    QCOMPARE(result.sampleCount, std::size_t(0));
    QCOMPARE(result.invalidSampleCount, std::size_t(0));
    QCOMPARE(result.clippedSampleCount, std::size_t(0));
    QCOMPARE(result.durationSeconds, 0.0);
    QVERIFY(std::isnan(result.leqDb));
    QVERIFY(std::isnan(result.peakDb));
    QVERIFY(!result.valid);
}

void EnergyAccumulatorTest::silenceIsValidAndDistinctFromNoData()
{
    math::EnergyAccumulator accumulator(4, 1.0);
    const float silence[] = {0.0f, -0.0f, 0.0f, 0.0f};
    accumulator.addSamples(silence, 4);
    const auto result = accumulator.result();

    QCOMPARE(result.sampleCount, std::size_t(4));
    QCOMPARE(result.durationSeconds, 1.0);
    QVERIFY(std::isinf(result.leqDb) && result.leqDb < 0.0);
    QVERIFY(std::isinf(result.peakDb) && result.peakDb < 0.0);
    QVERIFY(result.valid);
}

void EnergyAccumulatorTest::constantSignalHasAnalyticLevel()
{
    constexpr double scale = 2.0;
    math::EnergyAccumulator accumulator(1000, scale);
    const float samples[] = {0.5f, 0.5f, 0.5f, 0.5f};
    accumulator.addSamples(samples, 4);
    const auto result = accumulator.result();
    const double expectedDb = 20.0 * std::log10(1.0 / math::EnergyAccumulator::referencePressurePa);

    QVERIFY(std::abs(result.leqDb - expectedDb) < 1.0e-12);
    QVERIFY(std::abs(result.peakDb - expectedDb) < 1.0e-12);
    QCOMPARE(result.durationSeconds, 0.004);
    QVERIFY(result.valid);
}

void EnergyAccumulatorTest::sineHasAnalyticEnergyAndPeak()
{
    constexpr unsigned int sampleRate = 48000;
    constexpr std::size_t sampleCount = sampleRate;
    std::vector<float> samples(sampleCount);
    for (std::size_t index = 0; index < sampleCount; ++index) {
        const double phase = 2.0 * M_PI * 1000.0 * static_cast<double>(index) / sampleRate;
        samples[index] = static_cast<float>(0.5 * std::sin(phase));
    }

    math::EnergyAccumulator accumulator(sampleRate, 2.0);
    accumulator.addSamples(samples.data(), samples.size());
    const auto result = accumulator.result();
    const double expectedLeqDb =
        20.0 * std::log10((1.0 / std::sqrt(2.0)) / math::EnergyAccumulator::referencePressurePa);
    const double expectedPeakDb = 20.0 * std::log10(1.0 / math::EnergyAccumulator::referencePressurePa);

    QVERIFY(std::abs(result.leqDb - expectedLeqDb) < 1.0e-5);
    QVERIFY(std::abs(result.peakDb - expectedPeakDb) < 1.0e-5);
    QCOMPARE(result.durationSeconds, 1.0);
    QVERIFY(result.valid);
}

void EnergyAccumulatorTest::pulseCalculatesEnergyPeakAndClipping()
{
    math::EnergyAccumulator accumulator(4, math::EnergyAccumulator::referencePressurePa);
    const float pulse[] = {0.0f, 1.0f, 0.0f, 0.0f};
    accumulator.addSamples(pulse, 4);
    const auto result = accumulator.result();

    QVERIFY(std::abs(result.leqDb - (10.0 * std::log10(0.25))) < 1.0e-12);
    QCOMPARE(result.peakDb, 0.0);
    QCOMPARE(result.clippedSampleCount, std::size_t(1));
    QVERIFY(result.valid);
}

void EnergyAccumulatorTest::blockBoundariesDoNotChangeResult()
{
    const float samples[] = {0.1f, -0.2f, 0.3f, 0.4f, -0.5f, 0.6f, -0.7f};
    math::EnergyAccumulator oneBlock(44100, 0.25);
    math::EnergyAccumulator manyBlocks(44100, 0.25);

    oneBlock.addSamples(samples, 7);
    manyBlocks.addSamples(samples, 1);
    manyBlocks.addSamples(samples + 1, 0);
    manyBlocks.addSamples(samples + 1, 2);
    manyBlocks.addSamples(samples + 3, 4);

    const auto expected = oneBlock.result();
    const auto actual = manyBlocks.result();
    QCOMPARE(actual.sampleCount, expected.sampleCount);
    QCOMPARE(actual.invalidSampleCount, expected.invalidSampleCount);
    QCOMPARE(actual.clippedSampleCount, expected.clippedSampleCount);
    QCOMPARE(actual.durationSeconds, expected.durationSeconds);
    QCOMPARE(actual.leqDb, expected.leqDb);
    QCOMPARE(actual.peakDb, expected.peakDb);
    QCOMPARE(actual.valid, expected.valid);
}

void EnergyAccumulatorTest::invalidSamplesAreCountedAndIncludedInDuration()
{
    math::EnergyAccumulator accumulator(10, math::EnergyAccumulator::referencePressurePa);
    const float samples[] = {0.5f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                             -std::numeric_limits<float>::infinity(), 1.0f};
    accumulator.addSamples(samples, 5);
    const auto result = accumulator.result();

    QCOMPARE(result.sampleCount, std::size_t(5));
    QCOMPARE(result.invalidSampleCount, std::size_t(3));
    QCOMPARE(result.clippedSampleCount, std::size_t(1));
    QCOMPARE(result.durationSeconds, 0.5);
    QVERIFY(std::abs(result.leqDb - (10.0 * std::log10((0.25 + 1.0) / 2.0))) < 1.0e-12);
    QCOMPARE(result.peakDb, 0.0);
    QVERIFY(!result.valid);
}

void EnergyAccumulatorTest::calibrationScalesLevels()
{
    const float sample[] = {0.25f};
    math::EnergyAccumulator first(1, 0.5);
    math::EnergyAccumulator second(1, 1.0);
    first.addSamples(sample, 1);
    second.addSamples(sample, 1);
    const auto firstResult = first.result();
    const auto secondResult = second.result();

    const double expectedDifference = 20.0 * std::log10(2.0);
    QVERIFY(std::abs((secondResult.leqDb - firstResult.leqDb) - expectedDifference) < 1.0e-12);
    QVERIFY(std::abs((secondResult.peakDb - firstResult.peakDb) - expectedDifference) < 1.0e-12);
}

void EnergyAccumulatorTest::extremeFiniteValuesRemainRepresentable()
{
    math::EnergyAccumulator accumulator(1, 1.0e200);
    const float samples[] = {std::numeric_limits<float>::max(), -std::numeric_limits<float>::max()};
    accumulator.addSamples(samples, 2);
    const auto result = accumulator.result();

    QVERIFY(std::isfinite(result.leqDb));
    QVERIFY(std::isfinite(result.peakDb));
    QVERIFY(result.leqDb > 0.0);
    QVERIFY(std::abs(result.peakDb - result.leqDb) < 1.0e-12);
    QVERIFY(result.valid);
}

void EnergyAccumulatorTest::invalidPointerDoesNotMutateState()
{
    math::EnergyAccumulator accumulator(10, 1.0);
    const float sample[] = {0.25f};
    accumulator.addSamples(sample, 1);
    const auto before = accumulator.result();

    QVERIFY_THROWS_EXCEPTION(std::invalid_argument, accumulator.addSamples(nullptr, 1));
    const auto after = accumulator.result();
    QCOMPARE(after.sampleCount, before.sampleCount);
    QCOMPARE(after.invalidSampleCount, before.invalidSampleCount);
    QCOMPARE(after.clippedSampleCount, before.clippedSampleCount);
    QCOMPARE(after.durationSeconds, before.durationSeconds);
    QCOMPARE(after.leqDb, before.leqDb);
    QCOMPARE(after.peakDb, before.peakDb);
    QCOMPARE(after.valid, before.valid);
    accumulator.addSamples(nullptr, 0);
    QCOMPARE(accumulator.result().sampleCount, before.sampleCount);
}

void EnergyAccumulatorTest::sampleCountOverflowDoesNotMutateState()
{
    math::EnergyAccumulator accumulator(10, 1.0);
    const float sample = 0.25f;
    accumulator.addSamples(&sample, 1);
    const auto before = accumulator.result();

    QVERIFY_THROWS_EXCEPTION(std::overflow_error,
                             accumulator.addSamples(&sample, std::numeric_limits<std::size_t>::max()));
    const auto after = accumulator.result();
    QCOMPARE(after.sampleCount, before.sampleCount);
    QCOMPARE(after.invalidSampleCount, before.invalidSampleCount);
    QCOMPARE(after.clippedSampleCount, before.clippedSampleCount);
    QCOMPARE(after.durationSeconds, before.durationSeconds);
    QCOMPARE(after.leqDb, before.leqDb);
    QCOMPARE(after.peakDb, before.peakDb);
    QCOMPARE(after.valid, before.valid);
}

void EnergyAccumulatorTest::constructorRejectsInvalidConfiguration()
{
    QVERIFY_THROWS_EXCEPTION(std::invalid_argument, math::EnergyAccumulator(0, 1.0));
    QVERIFY_THROWS_EXCEPTION(std::invalid_argument, math::EnergyAccumulator(48000, 0.0));
    QVERIFY_THROWS_EXCEPTION(std::invalid_argument, math::EnergyAccumulator(48000, -1.0));
    QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                             math::EnergyAccumulator(48000, std::numeric_limits<double>::infinity()));
    QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
                             math::EnergyAccumulator(48000, std::numeric_limits<double>::quiet_NaN()));
}

void EnergyAccumulatorTest::resetClearsAllState()
{
    math::EnergyAccumulator accumulator(8, 1.0);
    const float samples[] = {1.0f, std::numeric_limits<float>::quiet_NaN()};
    accumulator.addSamples(samples, 2);
    accumulator.reset();

    const auto result = accumulator.result();
    QCOMPARE(result.sampleCount, std::size_t(0));
    QCOMPARE(result.invalidSampleCount, std::size_t(0));
    QCOMPARE(result.clippedSampleCount, std::size_t(0));
    QCOMPARE(result.durationSeconds, 0.0);
    QVERIFY(std::isnan(result.leqDb));
    QVERIFY(std::isnan(result.peakDb));
    QVERIFY(!result.valid);
}

QTEST_APPLESS_MAIN(EnergyAccumulatorTest)

#include "tst_energyaccumulator.moc"
