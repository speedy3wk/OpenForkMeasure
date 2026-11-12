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
#include <cmath>
#include <limits>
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

QVariant Weighting::availableCurves()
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
    m_sections[m_sectionCount++] = {zero, pole};
    m_sections[m_sectionCount++] = {zero, pole};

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
