#include <QtTest>
#include <QtEndian>

#include <cmath>
#include <cstring>

#include "math/leq.h"
#include "math/calibration.h"
#include "math/meter.h"
#include "math/weighting.h"
#include "remote/metatype.h"
#include "remote/tcpreciever.h"

struct CustomRemoteValue {
    int value;
};
Q_DECLARE_METATYPE(CustomRemoteValue)

class MathTest : public QObject
{
    Q_OBJECT

private slots:
    void leqPreservesConstantLevel();
    void leqUsesEnergeticMean();
    void zWeightingIsFlat();
    void weightingResponse_data();
    void weightingResponse();
    void meterCalculatesRmsAndPeak();
    void meterUsesRollingWindow();
    void namesRoundTrip();
    void calibrationParsesAndSorts();
    void calibrationInterpolatesAndClamps();
    void remoteHeaderUsesLittleEndianSize();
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

void MathTest::namesRoundTrip()
{
    for (const auto curve : Weighting::allCurves) {
        QCOMPARE(Weighting::curveByName(Weighting::curveName(curve)), curve);
    }
    for (const auto time : Meter::allTimes) {
        QCOMPARE(Meter::timeByName(Meter::timeName(time)), time);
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

void MathTest::remoteMetaTypesPreserveCustomFallback()
{
    QCOMPARE(remote::metaTypeId(QVariant(true)), static_cast<int>(QMetaType::Bool));
    QCOMPARE(remote::metaTypeId(QVariant(QStringLiteral("level"))), static_cast<int>(QMetaType::QString));

    const QVariant custom = QVariant::fromValue(CustomRemoteValue {42});
    QCOMPARE(remote::metaTypeId(custom), static_cast<int>(QMetaType::User));
}

QTEST_APPLESS_MAIN(MathTest)

#include "tst_math.moc"
