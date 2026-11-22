#include <QtTest>

#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>

#include "math/fieldcheckaccumulator.h"



namespace {

math::FieldCheckConfiguration configuration()
{
    return {math::FieldCheckConfiguration::Phase::Pre, 94.0, 1.0};
}

} // namespace

class FieldCheckAccumulatorTest : public QObject
{
    Q_OBJECT

private slots:
    void emptyAndSingleWindowCannotClaimStability()
    {
        math::FieldCheckAccumulator check(8, 2.0, configuration());
        auto result = check.result();
        QVERIFY(!result.levelsAvailable);
        QVERIFY(!result.stabilityAvailable);
        QVERIFY(std::isnan(result.deviationDb));
        QVERIFY(std::isnan(result.stabilityRangeDb));
        const float samples[] = {0.25f, 0.25f, 0.25f, 0.25f, 0.25f, 0.25f, 0.25f, 0.25f};
        check.addSamples(samples, 8);
        result = check.result();
        QCOMPARE(result.completeWindows, std::size_t(1));
        QCOMPARE(result.partialWindowSamples, std::size_t(0));
        QVERIFY(result.levelsAvailable);
        QVERIFY(!result.stabilityAvailable);
        QVERIFY(std::isnan(result.minimumWindowDb));
    }

    void exactWindowsAndPartialTailRemainDistinct()
    {
        math::FieldCheckAccumulator check(8, 2.0, configuration());
        const std::vector<float> first(8, 0.25f), second(8, 0.5f), tail(3, 0.125f);
        check.addSamples(first.data(), first.size());
        check.addSamples(second.data(), second.size());
        check.addSamples(tail.data(), tail.size());
        const auto result = check.result();
        QCOMPARE(result.energy.sampleCount, std::size_t(19));
        QCOMPARE(result.energy.durationSeconds, 19.0 / 8.0);
        QCOMPARE(result.completeWindows, std::size_t(2));
        QCOMPARE(result.partialWindowSamples, std::size_t(3));
        QVERIFY(result.stabilityAvailable);
        const auto expectedMinimum = 20 * std::log10(0.5 / math::EnergyAccumulator::referencePressurePa);
        const auto expectedMaximum = 20 * std::log10(1.0 / math::EnergyAccumulator::referencePressurePa);
        QVERIFY(std::abs(result.minimumWindowDb - expectedMinimum) < 1e-12);
        QVERIFY(std::abs(result.maximumWindowDb - expectedMaximum) < 1e-12);
        QVERIFY(std::abs(result.stabilityRangeDb - 20 * std::log10(2.0)) < 1e-12);
        QCOMPARE(result.deviationDb, result.energy.leqDb - 94.0);
        QCOMPARE(result.configuration.phase, math::FieldCheckConfiguration::Phase::Pre);
        QCOMPARE(result.configuration.nominalFrequencyHz, 1.0);
    }

    void packetBoundariesDoNotAffectWindows()
    {
        std::vector<float> samples(57);
        for (std::size_t i = 0; i < samples.size(); ++i)
            samples[i] = static_cast<float>((i % 7 + 1) / 10.0);
        math::FieldCheckAccumulator single(8, 2.0, configuration()), split(8, 2.0, configuration());
        single.addSamples(samples.data(), samples.size());
        for (std::size_t i = 0; i < samples.size(); ++i)
            split.addSamples(samples.data() + i, 1);
        const auto one = single.result(), many = split.result();
        QCOMPARE(one.energy.sumSquaredFullScale, many.energy.sumSquaredFullScale);
        QCOMPARE(one.completeWindows, many.completeWindows);
        QCOMPARE(one.partialWindowSamples, many.partialWindowSamples);
        QCOMPARE(one.minimumWindowDb, many.minimumWindowDb);
        QCOMPARE(one.maximumWindowDb, many.maximumWindowDb);
        QCOMPARE(one.stabilityRangeDb, many.stabilityRangeDb);
        QCOMPARE(one.deviationDb, many.deviationDb);
    }

    void silenceInvalidClippingAndDiscontinuityNeverLookStable_data()
    {
        QTest::addColumn<float>("badSample");
        QTest::addColumn<bool>("discontinuity");
        QTest::newRow("silence") << 0.0f << false;
        QTest::newRow("nan") << std::numeric_limits<float>::quiet_NaN() << false;
        QTest::newRow("infinity") << std::numeric_limits<float>::infinity() << false;
        QTest::newRow("positive-clipping") << 1.0f << false;
        QTest::newRow("negative-clipping") << -1.0f << false;
        QTest::newRow("discontinuity") << 0.25f << true;
    }

    void silenceInvalidClippingAndDiscontinuityNeverLookStable()
    {
        QFETCH(float, badSample);
        QFETCH(bool, discontinuity);
        math::FieldCheckAccumulator check(8, 2.0, configuration());
        const std::vector<float> samples(16, badSample), good(16, 0.25f);
        check.addSamples(samples.data(), samples.size());
        if (discontinuity)
            check.markDiscontinuity();
        check.addSamples(good.data(), good.size());
        const auto result = check.result();
        QVERIFY(!result.stabilityAvailable);
        QVERIFY(std::isnan(result.stabilityRangeDb));
        if (badSample != 0.0f) {
            QVERIFY(!result.levelsAvailable);
            QVERIFY(std::isnan(result.deviationDb));
        }
        QCOMPARE(result.continuous, !discontinuity);
    }

    void invalidPointerLeavesObservationUnchanged()
    {
        math::FieldCheckAccumulator check(8, 2.0, configuration());
        const float samples[] = {0.25f, 0.25f};
        check.addSamples(samples, 2);
        const auto before = check.result();
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, check.addSamples(nullptr, 1));
        check.addSamples(nullptr, 0);
        const auto after = check.result();
        QCOMPARE(after.energy.sampleCount, before.energy.sampleCount);
        QCOMPARE(after.energy.sumSquaredFullScale, before.energy.sumSquaredFullScale);
        QCOMPARE(after.partialWindowSamples, before.partialWindowSamples);
    }

    void referenceOnlyChangesDeviationAndNeverAppliesAdjustment()
    {
        auto pre = configuration(), post = pre;
        post.phase = math::FieldCheckConfiguration::Phase::Post;
        post.referenceDb += 20;
        math::FieldCheckAccumulator first(8, 2.0, pre), second(8, 2.0, post);
        const std::vector<float> samples(16, 0.25f);
        first.addSamples(samples.data(), samples.size());
        second.addSamples(samples.data(), samples.size());
        QCOMPARE(first.result().energy.leqDb, second.result().energy.leqDb);
        QCOMPARE(first.result().stabilityRangeDb, 0.0);
        QVERIFY(std::abs(first.result().deviationDb - second.result().deviationDb - 20.0) < 1e-12);
        QCOMPARE(second.result().configuration.phase, math::FieldCheckConfiguration::Phase::Post);
    }

    void rejectsInvalidConfiguration()
    {
        auto settings = configuration();
        for (double value : {-1.0, 201.0, std::numeric_limits<double>::quiet_NaN(),
                             std::numeric_limits<double>::infinity()}) {
            settings.referenceDb = value;
            QVERIFY_THROWS_EXCEPTION(std::invalid_argument, math::FieldCheckAccumulator(8, 2.0, settings));
        }
        settings = configuration();
        for (double value : {0.0, -1.0, 4.0, std::numeric_limits<double>::quiet_NaN(),
                             std::numeric_limits<double>::infinity()}) {
            settings.nominalFrequencyHz = value;
            QVERIFY_THROWS_EXCEPTION(std::invalid_argument, math::FieldCheckAccumulator(8, 2.0, settings));
        }
        settings = configuration();
        settings.phase = static_cast<math::FieldCheckConfiguration::Phase>(99);
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, math::FieldCheckAccumulator(8, 2.0, settings));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, math::FieldCheckAccumulator(0, 2.0, configuration()));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, math::FieldCheckAccumulator(8, 0.0, configuration()));
    }
};

QTEST_APPLESS_MAIN(FieldCheckAccumulatorTest)
#include "tst_fieldcheckaccumulator.moc"
