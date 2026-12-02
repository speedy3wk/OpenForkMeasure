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
#ifndef WEIGHTING_H
#define WEIGHTING_H

#include <array>
#include <map>
#include <QtMath>
#include <QVariant>
#include "math/filter.h"

class Weighting : public math::Filter
{
public:
    enum Curve {
        A = 0,
        B = 1,
        C = 2,
        K = 3,
        Z = 4
    };

    //! ANSI 1.43-1997
    constexpr static const double F1 = 20.598997;
    constexpr static const double F2 = 107.65265;
    constexpr static const double F3 = 737.86223;
    constexpr static const double F4 = 12194.217;
    constexpr static const double F5 = 158.489032;

    Weighting(Curve curve = C, unsigned int sampleRate = 48000);
    virtual ~Weighting() = default;

    float operator() (const float &value) override;
    //! Scales the filter memory as if all past input had been multiplied by factor.
    void scaleState(double factor) noexcept;

    unsigned int sampleRate() const;
    void setSampleRate(unsigned int sampleRate);

    Curve curve() const;
    void setCurve(const Curve &curve);

    static constexpr Curve allCurves[] = {A, B, C, /*K,*/ Z};
    static QStringList availableCurves();
    static QString curveName(Curve time);
    static Curve curveByName(QString name);
    //! Analytic weighting response in dB at a frequency, normalised to 0 dB at 1 kHz.
    //! Z is flat by definition; K is not a weighting curve and returns 0 dB.
    static double magnitudeDb(Curve curve, double frequency);

private:
    void updateCoefficients();

    Curve m_curve;
    unsigned int m_sampleRate;

    struct Section {
        double zero = 0.0;
        double pole = 0.0;
        double previousInput = 0.0;
        double previousOutput = 0.0;

        double process(double input);
    };

    std::array<Section, 6> m_sections{};
    std::size_t m_sectionCount = 0;
    double m_gain = 1.0;

    static const std::map<Curve, QString> m_curveMap;
};

#endif // WEIGHTING_H
