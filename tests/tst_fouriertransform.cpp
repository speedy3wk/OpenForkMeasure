#include <QtTest>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "math/fouriertransform.h"

namespace
{

constexpr unsigned int SAMPLE_RATE = 48000;
constexpr unsigned int LOG_SIZE = 1 << 16;

struct Spectrum {
    std::vector<Complex> a, b;
};

class SignalGenerator
{
public:
    float next()
    {
        m_state = m_state * 1664525u + 1013904223u;
        return static_cast<float>(m_state >> 8) / static_cast<float>(1u << 24) * 2.f - 1.f;
    }

private:
    std::uint32_t m_state = 0x2468ace0u;
};

// Literal copy of the original log basis and accumulation: the oracle for bit-identical output.
class ReferenceLog
{
public:
    ReferenceLog(WindowFunction::Type windowType, FourierTransform::Norm norm, FourierTransform::Align align,
                 unsigned int denominator)
        : m_window(windowType), m_align(align), m_inA(LOG_SIZE, 0.f), m_inB(LOG_SIZE, 0.f)
    {
        Complex w;
        const int ppo = 24, octaves = 11;
        unsigned int startWindow = pow(2, 16), startOffset = 1'344'000 / SAMPLE_RATE;
        float wFactor = powf(10.f, static_cast<float>(1.f / (-octaves * ppo / 2.5)));
        float fFactor = powf(1000.f, 1.f / (ppo * octaves));
        unsigned int N, offset;
        float frequency;
        m_basis.resize(ppo * octaves);
        for (unsigned int i = 0; i < m_basis.size(); ++i) {
            N = startWindow * pow(wFactor, i);
            offset = startOffset * pow(wFactor * fFactor, i);
            frequency = static_cast<float>(offset) / (N);

            m_basis[i].N = N / denominator;
            m_basis[i].w.resize(m_basis[i].N);
            float gain(0);
            for (unsigned int j = 0; j < m_basis[i].N; ++j) {
                gain += m_window.pointGain(j, m_basis[i].N) / m_basis[i].N;
            }
            auto normValue = (norm == FourierTransform::Sqrt ? m_basis[i].N : float(1.f));
            float phase = (align == FourierTransform::Center ? -(m_basis[i].N / 2.f) : 0);
            for (unsigned int j = 0; j < m_basis[i].N; ++j, ++phase) {
                w.polar(-2.f * M_PI * phase * frequency);
                w *= m_window.pointGain(j, m_basis[i].N) / (normValue * gain);
                m_basis[i].w[j].value = _mm_set_ps(w.imag, w.real, w.imag, w.real);
            }
        }
    }

    void add(float a, float b)
    {
        m_pointer++;
        if (m_pointer >= LOG_SIZE)
            m_pointer = 0;
        m_inA[m_pointer] = a;
        m_inB[m_pointer] = b;
    }

    Spectrum transform() const
    {
        Spectrum result{std::vector<Complex>(m_basis.size()), std::vector<Complex>(m_basis.size())};
        v4sf data, t, m;
        float stored[4];
        for (unsigned int i = 0; i < m_basis.size(); ++i) {
            data = _mm_set1_ps(0.f);
            int pointer = static_cast<int>(m_pointer);
            switch (m_align) {
            case FourierTransform::Center:
                pointer -= LOG_SIZE / 2;
                pointer -= m_basis[i].N / 2;
                break;
            case FourierTransform::Right:
                pointer -= m_basis[i].N;
                break;
            }
            while (pointer < 0) {
                pointer += LOG_SIZE;
            }
            for (unsigned int j = 0; j < m_basis[i].N; ++j, ++pointer) {
                if (pointer >= static_cast<int>(LOG_SIZE))
                    pointer -= LOG_SIZE;
                t = _mm_set_ps(m_inA[pointer], m_inA[pointer], m_inB[pointer], m_inB[pointer]);
                m = _mm_mul_ps(t, m_basis[i].w[j].value);
                data = _mm_add_ps(data, m);
            }
            _mm_store_ps(stored, data);
            result.a[i].real = stored[3];
            result.a[i].imag = stored[2];
            result.b[i].real = stored[1];
            result.b[i].imag = stored[0];
        }
        return result;
    }

private:
    struct Basis {
        unsigned int N;
        struct Weight {
            v4sf value;
        };
        std::vector<Weight> w;
    };
    WindowFunction m_window;
    FourierTransform::Align m_align;
    std::vector<Basis> m_basis;
    std::vector<float> m_inA, m_inB;
    unsigned int m_pointer = 0;
};

std::uint32_t bits(float value)
{
    std::uint32_t result;
    std::memcpy(&result, &value, sizeof(result));
    return result;
}

void prepareLog(FourierTransform& transform, WindowFunction::Type windowType, FourierTransform::Norm norm,
                FourierTransform::Align align, unsigned int denominator)
{
    transform.setSampleRate(SAMPLE_RATE);
    transform.setType(FourierTransform::Log);
    transform.setWindowFunctionType(windowType);
    transform.setNorm(norm);
    transform.setAlign(align);
    transform.setLogWindowDenominator(denominator);
    transform.prepare();
}

} // namespace

class FourierTransformTest : public QObject
{
    Q_OBJECT

private slots:
    void logMatchesReferenceBitExactly_data();
    void logMatchesReferenceBitExactly();
    void logBenchmark_data();
    void logBenchmark();
};

void FourierTransformTest::logMatchesReferenceBitExactly_data()
{
    QTest::addColumn<int>("window");
    QTest::addColumn<int>("norm");
    QTest::addColumn<int>("align");
    QTest::addColumn<unsigned int>("denominator");

    const std::pair<WindowFunction::Type, const char*> windows[] = {
        {WindowFunction::Hann, "hann"}, {WindowFunction::BlackmanHarris, "blackman-harris"}};
    const std::pair<FourierTransform::Norm, const char*> norms[] = {{FourierTransform::Sqrt, "sqrt"},
                                                                    {FourierTransform::Lin, "lin"}};
    const std::pair<FourierTransform::Align, const char*> aligns[] = {{FourierTransform::Right, "right"},
                                                                      {FourierTransform::Center, "center"}};
    for (const auto& window : windows) {
        for (const auto& norm : norms) {
            for (const auto& align : aligns) {
                for (unsigned int denominator : {1u, 10u, 25u}) {
                    QTest::addRow("%s/%s/%s/1:%u", window.second, norm.second, align.second, denominator)
                        << int(window.first) << int(norm.first) << int(align.first) << denominator;
                }
            }
        }
    }
}

void FourierTransformTest::logMatchesReferenceBitExactly()
{
    QFETCH(int, window);
    QFETCH(int, norm);
    QFETCH(int, align);
    QFETCH(unsigned int, denominator);

    const auto windowType = static_cast<WindowFunction::Type>(window);
    const auto normType = static_cast<FourierTransform::Norm>(norm);
    const auto alignType = static_cast<FourierTransform::Align>(align);
    FourierTransform transform;
    prepareLog(transform, windowType, normType, alignType, denominator);
    ReferenceLog reference(windowType, normType, alignType, denominator);
    QCOMPARE(transform.size(), LOG_SIZE);

    SignalGenerator generator;
    // Several blocks move the circular-buffer position across its wrap point.
    for (unsigned int block : {LOG_SIZE + 1234u, 3840u, 17u, LOG_SIZE / 2 + 11u}) {
        for (unsigned int s = 0; s < block; ++s) {
            const float a = generator.next();
            const float b = generator.next();
            transform.add(a, b);
            reference.add(a, b);
        }
        transform.log();
        const Spectrum expected = reference.transform();
        for (unsigned int i = 0; i < expected.a.size(); ++i) {
            const Complex a = transform.af(i), b = transform.bf(i);
            if (bits(a.real) != bits(expected.a[i].real) || bits(a.imag) != bits(expected.a[i].imag) ||
                bits(b.real) != bits(expected.b[i].real) || bits(b.imag) != bits(expected.b[i].imag)) {
                QFAIL(qPrintable(QStringLiteral("bin %1 differs after pointer %2").arg(i).arg(transform.pointer())));
            }
        }
    }
}

void FourierTransformTest::logBenchmark_data()
{
    QTest::addColumn<int>("align");
    QTest::addColumn<unsigned int>("denominator");
    QTest::newRow("right/1:1") << int(FourierTransform::Right) << 1u;
    QTest::newRow("center/1:1") << int(FourierTransform::Center) << 1u;
    QTest::newRow("right/1:10") << int(FourierTransform::Right) << 10u;
    QTest::newRow("right/1:25") << int(FourierTransform::Right) << 25u;
}

void FourierTransformTest::logBenchmark()
{
    QFETCH(int, align);
    QFETCH(unsigned int, denominator);

    FourierTransform transform;
    prepareLog(transform, WindowFunction::Hann, FourierTransform::Sqrt, static_cast<FourierTransform::Align>(align),
               denominator);
    SignalGenerator generator;
    for (unsigned int s = 0; s < LOG_SIZE + 4321u; ++s) {
        transform.add(generator.next(), generator.next());
    }
    QBENCHMARK
    {
        transform.log();
    }
}

QTEST_APPLESS_MAIN(FourierTransformTest)
#include "tst_fouriertransform.moc"
