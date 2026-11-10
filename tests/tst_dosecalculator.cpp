#include <QtTest>

#include <cmath>

#include "math/dose.h"

namespace {

const math::DosimeterSettings niosh{85, 8, 3, 80, 10};
const math::DosimeterSettings oshaPel{90, 8, 5, 90, 16.61};
const math::DosimeterSettings oshaActionLevel{90, 8, 5, 80, 16.61};

} // namespace

class DoseCalculatorTest : public QObject
{
    Q_OBJECT

private slots:
    void nioshReferenceDurations()
    {
        // NIOSH 98-126 Table 1-1: 88 dB(A) for 4 h and 100 dB(A) for 15 min are each a full dose.
        math::NoiseDose fourHours(niosh);
        fourHours.add(88, 4 * 3600);
        QCOMPARE(fourHours.percent(), 100.0);
        QCOMPARE(fourHours.twaDb(), 85.0);
        math::NoiseDose fifteenMinutes(niosh);
        fifteenMinutes.add(100, 15 * 60);
        QVERIFY(std::abs(fifteenMinutes.percent() - 100.0) < 1e-9);
    }

    void oshaTableG16()
    {
        // 29 CFR 1910.95 Table G-16: 95 dB(A) for 4 h and 100 dB(A) for 2 h are each a full dose.
        math::NoiseDose dose(oshaPel);
        dose.add(95, 2 * 3600);
        dose.add(100, 3600);
        QVERIFY(std::abs(dose.percent() - 100.0) < 1e-9);
        QVERIFY(std::abs(dose.twaDb() - 90.0) < 1e-9);
    }

    void twaConversion()
    {
        math::NoiseDose nioshDose(niosh);
        nioshDose.add(85, 16 * 3600);
        QVERIFY(std::abs(nioshDose.percent() - 200.0) < 1e-9);
        QVERIFY(std::abs(nioshDose.twaDb() - 88.0103) < 1e-4);
        // OSHA Appendix A: a 50 % dose equals the 85 dB(A) action level.
        math::NoiseDose action(oshaActionLevel);
        action.add(85, 8 * 3600);
        QVERIFY(std::abs(action.percent() - 50.0) < 1e-9);
        QVERIFY(std::abs(action.twaDb() - 85.0) < 1e-3);
    }

    void thresholdExcludesQuieterLevels()
    {
        math::NoiseDose pel(oshaPel);
        pel.add(89.95, 8 * 3600);
        QCOMPARE(pel.percent(), 0.0);
        QVERIFY(std::isinf(pel.twaDb()) && pel.twaDb() < 0);
        pel.add(90, 8 * 3600);
        QCOMPARE(pel.percent(), 100.0);
        math::NoiseDose action(oshaActionLevel);
        action.add(80, 8 * 3600);
        QVERIFY(std::abs(action.percent() - 25.0) < 1e-9);
    }

    void manySmallContributionsStayAccurate()
    {
        math::NoiseDose dose(niosh);
        for (int i = 0; i < 8 * 3600 * 48; ++i)
            dose.add(85, 1.0 / 48.0);
        QVERIFY(std::abs(dose.percent() - 100.0) < 1e-9);
    }

    void invalidSettings()
    {
        QVERIFY(niosh.valid());
        QVERIFY(!math::DosimeterSettings{}.valid());
        QVERIFY(!(math::DosimeterSettings{85, 8, 0, 80, 10}.valid()));
    }
};

QTEST_APPLESS_MAIN(DoseCalculatorTest)

#include "tst_dosecalculator.moc"
