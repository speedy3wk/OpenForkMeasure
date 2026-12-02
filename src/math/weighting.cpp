/**
 *  OSM
 *  Copyright (C) 2022  Pavel Smokotnin

 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.

 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.

 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
#include "weighting.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <mutex>
#include <utility>
#include <QDebug>

namespace {

double analogMagnitude(Weighting::Curve curve, double frequency)
{
    const auto highPass = [frequency](double corner) {
        return frequency / std::hypot(frequency, corner);
    };
    const auto lowPass = Weighting::F4 / std::hypot(frequency, Weighting::F4);
    double magnitude = std::pow(highPass(Weighting::F1) * lowPass, 2);
    if (curve == Weighting::A)
        magnitude *= highPass(Weighting::F2) * highPass(Weighting::F3);
    else if (curve == Weighting::B)
        magnitude *= highPass(Weighting::F5);
    return magnitude;
}


struct LowPassPair
{
    double zero[2];
    double pole[2];
};

// The two low-pass sections (1 + zero z^-1) / (1 - pole z^-1) that complete the weighting. The response error
// is the dB deviation of the whole digital weighting from the analogue curve over 10 Hz to the band end,
// relative to its deviation at 1 kHz.
class LowPassFit
{
public:
    static constexpr std::size_t gridSize = 96;
    using Parameters = std::array<double, 4>;

    LowPassFit(Weighting::Curve curve, double rate, double bandEnd)
    {
        std::array<double, 4> corners{Weighting::F1, Weighting::F1, Weighting::F2, Weighting::F3};
        std::size_t cornerCount = 2;
        if (curve == Weighting::A) {
            cornerCount = 4;
        } else if (curve == Weighting::B) {
            corners[2] = Weighting::F5;
            cornerCount = 3;
        }
        const auto fixedDb = [&](double frequency, double &cosine) {
            cosine = std::cos(2.0 * M_PI * frequency / rate);
            double db = -20.0 * std::log10(analogMagnitude(curve, frequency));
            for (std::size_t i = 0; i < cornerCount; ++i) {
                const double pole = std::exp(-2.0 * M_PI * corners[i] / rate);
                db += 10.0 * std::log10((2.0 - 2.0 * cosine) / (1.0 + pole * pole - 2.0 * pole * cosine));
            }
            return db;
        };
        m_referenceFixed = fixedDb(1000.0, m_referenceCosine);
        const double first = 10.0;
        for (std::size_t k = 0; k < gridSize; ++k)
            m_fixed[k] = fixedDb(first * std::pow(bandEnd / first, double(k) / (gridSize - 1)), m_cosine[k]);
    }

    double lowPassDb(const Parameters &p, double cosine) const
    {
        const auto numerator = (1.0 + p[0] * p[0] + 2.0 * p[0] * cosine) * (1.0 + p[2] * p[2] + 2.0 * p[2] * cosine);
        const auto denominator = (1.0 + p[1] * p[1] - 2.0 * p[1] * cosine) * (1.0 + p[3] * p[3] - 2.0 * p[3] * cosine);
        return 10.0 * std::log10(numerator / denominator);
    }

    void residuals(const Parameters &p, std::array<double, gridSize> &out) const
    {
        const double reference = m_referenceFixed + lowPassDb(p, m_referenceCosine);
        for (std::size_t k = 0; k < gridSize; ++k)
            out[k] = m_fixed[k] + lowPassDb(p, m_cosine[k]) - reference;
    }

    double maximumError(const Parameters &p) const
    {
        std::array<double, gridSize> r;
        residuals(p, r);
        double maximum = 0.0;
        for (const auto value : r)
            maximum = std::max(maximum, std::abs(value));
        return std::isfinite(maximum) ? maximum : std::numeric_limits<double>::infinity();
    }

    // Levenberg-Marquardt on weighted residuals; weights are raised where the error is largest, which turns
    // the least-squares fit into an approximate minimax fit.
    Parameters fit(Parameters p) const
    {
        std::array<double, gridSize> weight;
        weight.fill(1.0);
        for (int outer = 0; outer < 6; ++outer) {
            p = levenbergMarquardt(p, weight);
            std::array<double, gridSize> r;
            residuals(p, r);
            double maximum = 0.0;
            for (const auto value : r)
                maximum = std::max(maximum, std::abs(value));
            if (!(maximum > 0.0))
                break;
            double largest = 0.0;
            for (std::size_t k = 0; k < gridSize; ++k) {
                weight[k] *= 0.5 + std::abs(r[k]) / maximum;
                largest = std::max(largest, weight[k]);
            }
            for (auto &value : weight)
                value /= largest;
        }
        return p;
    }

private:
    static constexpr double limit = 0.999;

    double cost(const std::array<double, gridSize> &r, const std::array<double, gridSize> &weight) const
    {
        double sum = 0.0;
        for (std::size_t k = 0; k < gridSize; ++k)
            sum += weight[k] * weight[k] * r[k] * r[k];
        return sum;
    }

    Parameters levenbergMarquardt(Parameters p, const std::array<double, gridSize> &weight) const
    {
        std::array<double, gridSize> r;
        residuals(p, r);
        double current = cost(r, weight);
        double lambda = 1e-3;
        for (int iteration = 0; iteration < 12; ++iteration) {
            std::array<std::array<double, gridSize>, 4> jacobian;
            for (std::size_t j = 0; j < 4; ++j) {
                auto shifted = p;
                constexpr double step = 1e-6;
                shifted[j] += step;
                std::array<double, gridSize> shiftedResidual;
                residuals(shifted, shiftedResidual);
                for (std::size_t k = 0; k < gridSize; ++k)
                    jacobian[j][k] = (shiftedResidual[k] - r[k]) / step;
            }
            double normal[4][4] = {};
            double gradient[4] = {};
            for (std::size_t i = 0; i < 4; ++i) {
                for (std::size_t j = 0; j < 4; ++j)
                    for (std::size_t k = 0; k < gridSize; ++k)
                        normal[i][j] += weight[k] * weight[k] * jacobian[i][k] * jacobian[j][k];
                for (std::size_t k = 0; k < gridSize; ++k)
                    gradient[i] += weight[k] * weight[k] * jacobian[i][k] * r[k];
            }
            bool improved = false;
            for (int attempt = 0; attempt < 8 && !improved; ++attempt, lambda *= 4.0) {
                double a[4][5];
                for (std::size_t i = 0; i < 4; ++i) {
                    for (std::size_t j = 0; j < 4; ++j)
                        a[i][j] = normal[i][j] + (i == j ? lambda * (normal[i][i] + 1e-12) : 0.0);
                    a[i][4] = -gradient[i];
                }
                if (!solve(a))
                    continue;
                auto candidate = p;
                bool valid = true;
                for (std::size_t i = 0; i < 4; ++i) {
                    candidate[i] += a[i][4];
                    valid = valid && std::abs(candidate[i]) < limit;
                }
                if (!valid)
                    continue;
                std::array<double, gridSize> candidateResidual;
                residuals(candidate, candidateResidual);
                const double candidateCost = cost(candidateResidual, weight);
                if (std::isfinite(candidateCost) && candidateCost < current) {
                    p = candidate;
                    r = candidateResidual;
                    current = candidateCost;
                    lambda = std::max(lambda / 12.0, 1e-9);
                    improved = true;
                }
            }
            if (!improved)
                break;
        }
        return p;
    }

    // Gaussian elimination with partial pivoting on the augmented 4 x 5 matrix; the solution ends up in column 4.
    static bool solve(double a[4][5])
    {
        for (std::size_t column = 0; column < 4; ++column) {
            std::size_t pivot = column;
            for (std::size_t row = column + 1; row < 4; ++row)
                if (std::abs(a[row][column]) > std::abs(a[pivot][column]))
                    pivot = row;
            if (!(std::abs(a[pivot][column]) > 1e-300))
                return false;
            if (pivot != column)
                for (std::size_t j = 0; j < 5; ++j)
                    std::swap(a[pivot][j], a[column][j]);
            for (std::size_t row = column + 1; row < 4; ++row) {
                const double factor = a[row][column] / a[column][column];
                for (std::size_t j = column; j < 5; ++j)
                    a[row][j] -= factor * a[column][j];
            }
        }
        for (int row = 3; row >= 0; --row) {
            double sum = a[row][4];
            for (std::size_t j = row + 1; j < 4; ++j)
                sum -= a[row][j] * a[j][4];
            a[row][4] = sum / a[row][row];
        }
        return true;
    }

    std::array<double, gridSize> m_cosine{};
    std::array<double, gridSize> m_fixed{};
    double m_referenceCosine = 0.0;
    double m_referenceFixed = 0.0;
};

// Two identical low-pass sections matched at three points leave up to 0.2 dB of error towards the band end at
// 44.1 and 48 kHz. Two different sections, fitted to the whole band, reduce it to about 0.03 dB at no cost per
// sample. The fit only replaces the matched design where that is clearly worse, and it is cached per rate.
LowPassPair refinedLowPass(Weighting::Curve curve, double rate, double matchedZero, double matchedPole)
{
    static std::mutex mutex;
    static std::map<std::pair<int, unsigned int>, LowPassPair> cache;
    const std::pair<int, unsigned int> key{int(curve), static_cast<unsigned int>(rate)};
    std::lock_guard<std::mutex> lock(mutex);
    if (const auto it = cache.find(key); it != cache.end())
        return it->second;

    const LowPassPair matched{{matchedZero, matchedZero}, {matchedPole, matchedPole}};
    LowPassPair result = matched;
    const LowPassFit fit(curve, rate, std::min(20000.0, 0.46 * rate));
    const LowPassFit::Parameters start{matchedZero, matchedPole, matchedZero, matchedPole};
    const double matchedError = fit.maximumError(start);
    if (matchedError > 0.02) {
        double bestError = matchedError;
        const std::array<LowPassFit::Parameters, 5> starts{{
            {matchedZero + 0.05, matchedPole + 0.05, matchedZero - 0.05, matchedPole - 0.05},
            {0.1, -0.1, 0.5, -0.5}, {0.5, -0.5, 0.1, 0.0}, {0.6, 0.14, 0.24, -0.56}, {0.4, 0.3, -0.3, 0.8}}};
        for (const auto &candidateStart : starts) {
            const auto candidate = fit.fit(candidateStart);
            const double error = fit.maximumError(candidate);
            if (error < bestError * 0.9) {
                bestError = error;
                result = {{candidate[0], candidate[2]}, {candidate[1], candidate[3]}};
            }
        }
    }
    cache.emplace(key, result);
    return result;
}

}

const std::map<Weighting::Curve, QString>Weighting::m_curveMap = {
    {Weighting::A,   "A"},
    {Weighting::B,   "B"},
    {Weighting::C,   "C"},
    //{Weighting::K,   "K"},
    {Weighting::Z,   "Z"},
};

Weighting::Weighting(Curve curve, unsigned int sampleRate) : m_curve(curve), m_sampleRate(sampleRate)
{
    updateCoefficients();
}

float Weighting::operator()(const float &value)
{
    double result = m_gain * value;
    for (std::size_t i = 0; i < m_sectionCount; ++i)
        result = m_sections[i].process(result);
    return static_cast<float>(result);
}

void Weighting::scaleState(double factor) noexcept
{
    for (std::size_t i = 0; i < m_sectionCount; ++i) {
        m_sections[i].previousInput *= factor;
        m_sections[i].previousOutput *= factor;
    }
}

unsigned int Weighting::sampleRate() const
{
    return m_sampleRate;
}

void Weighting::setSampleRate(unsigned int sampleRate)
{
    m_sampleRate = sampleRate;
    updateCoefficients();
}

Weighting::Curve Weighting::curve() const
{
    return m_curve;
}

void Weighting::setCurve(const Curve &curve)
{
    m_curve = curve;
    updateCoefficients();
}

QStringList Weighting::availableCurves()
{
    QStringList typeList;
    for (const auto &type : m_curveMap) {
        typeList << type.second;
    }
    return typeList;
}

QString Weighting::curveName(Weighting::Curve time)
{
    try {
        return m_curveMap.at(time);
    } catch (std::exception &e) {
        qDebug() << __FILE__ << ":" << __LINE__  << e.what();
    }
    Q_ASSERT(false);
    return "";
}

double Weighting::magnitudeDb(Curve curve, double frequency)
{
    if (curve == Z || curve == K)
        return 0.0;
    if (!(frequency > 0.0) || !std::isfinite(frequency))
        return -std::numeric_limits<double>::infinity();
    // analogMagnitude is an amplitude ratio, so the level is 20 log10 of it.
    const auto db = [curve](double f) {
        return 20.0 * std::log10(analogMagnitude(curve, f));
    };
    return db(frequency) - db(1000.0);
}

Weighting::Curve Weighting::curveByName(QString name)
{
    auto it = std::find_if(m_curveMap.begin(), m_curveMap.end(), [name](const auto & el) {
        return el.second == name;
    });
    if (it != m_curveMap.end()) {
        return it->first;
    }
    Q_ASSERT(false);
    return Curve::Z;
}

void Weighting::updateCoefficients()
{
    m_sections = {};
    m_sectionCount = 0;
    m_gain = 1.0;
    if (m_sampleRate == 0) {
        qWarning() << "Frequency weighting requires a positive sample rate.";
        m_gain = std::numeric_limits<double>::quiet_NaN();
        return;
    }
    if (m_curve == Z || m_curve == K)
        return;
    if (m_curve != A && m_curve != B && m_curve != C) {
        qWarning() << "Unsupported frequency weighting curve:" << int(m_curve);
        m_gain = std::numeric_limits<double>::quiet_NaN();
        return;
    }

    const double rate = m_sampleRate;
    const double reference = std::min(1000.0, rate / 4.0);
    const double bandEnd = std::min(20000.0, 0.44 * rate);
    const double fit1 = 0.64 * bandEnd;
    const double fit2 = 0.96 * bandEnd;
    const auto cosine = [rate](double frequency) {
        return std::cos(2.0 * M_PI * frequency / rate);
    };
    const auto lowPassRatio = [reference](double frequency) {
        return (1.0 + std::pow(reference / F4, 2)) /
               (1.0 + std::pow(frequency / F4, 2));
    };
    // Two identical sections have magnitude (1 + u*cos(w))/(1 - v*cos(w)).
    // Match the analogue F4 roll-off at the reference and both in-band anchors.
    const double c0 = cosine(reference), c1 = cosine(fit1), c2 = cosine(fit2);
    const double y1 = lowPassRatio(fit1), y2 = lowPassRatio(fit2);
    const double d1 = c1 - c0, d2 = c2 - c0;
    const double e1 = y1 * c1 - c0, e2 = y2 * c2 - c0;
    const double t1 = y1 - 1.0, t2 = y2 - 1.0;
    const double determinant = d1 * e2 - d2 * e1;
    const double b = (t1 * e2 - t2 * e1) / determinant;
    const double v = (d1 * t2 - d2 * t1) / determinant;
    const double u = b / (1.0 - c0 * (b + v));
    if (!std::isfinite(u) || !std::isfinite(v) || std::abs(u) >= 1.0 || std::abs(v) >= 1.0) {
        qWarning() << "Unable to configure frequency weighting at sample rate" << m_sampleRate;
        m_gain = std::numeric_limits<double>::quiet_NaN();
        return;
    }

    const double zero = u / (1.0 + std::sqrt((1.0 - u) * (1.0 + u)));
    const double pole = v / (1.0 + std::sqrt((1.0 - v) * (1.0 + v)));
    const auto addHighPass = [this, rate](double frequency) {
        m_sections[m_sectionCount++] = {-1.0, std::exp(-2.0 * M_PI * frequency / rate)};
    };
    addHighPass(F1);
    addHighPass(F1);
    if (m_curve == A) {
        addHighPass(F2);
        addHighPass(F3);
    } else if (m_curve == B) {
        addHighPass(F5);
    }
    const auto lowPass = refinedLowPass(m_curve, rate, zero, pole);
    for (std::size_t i = 0; i < 2; ++i)
        m_sections[m_sectionCount++] = {lowPass.zero[i], lowPass.pole[i]};

    const double angle = 2.0 * M_PI * reference / rate;
    const double real = std::cos(angle), imaginary = std::sin(angle);
    double digitalMagnitude = 1.0;
    for (std::size_t i = 0; i < m_sectionCount; ++i) {
        const auto &section = m_sections[i];
        digitalMagnitude *= std::hypot(1.0 + section.zero * real, section.zero * imaginary) /
                            std::hypot(1.0 - section.pole * real, section.pole * imaginary);
    }
    m_gain = analogMagnitude(m_curve, reference) /
             (analogMagnitude(m_curve, 1000.0) * digitalMagnitude);
    if (!std::isfinite(m_gain) || m_gain <= 0.0) {
        qWarning() << "Unable to normalize frequency weighting at sample rate" << m_sampleRate;
        m_gain = std::numeric_limits<double>::quiet_NaN();
    }
}

double Weighting::Section::process(double input)
{
    const double output = input + zero * previousInput + pole * previousOutput;
    previousInput = input;
    previousOutput = output;
    return output;
}
