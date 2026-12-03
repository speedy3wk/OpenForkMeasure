#ifndef MATH_CALIBRATION_H
#define MATH_CALIBRATION_H

#include <QTextStream>
#include <QVector>
#include <cmath>

namespace math
{

struct CalibrationPoint {
    float frequency = 0.0f;
    float gainDb = 0.0f;
    float phaseDegrees = 0.0f;
};

struct CalibrationCorrection {
    float gainLinear = 1.0f;
    float phaseRadians = 0.0f;
};

class Calibration
{
public:
    using Points = QVector<CalibrationPoint>;
    static constexpr double referencePressurePa = 20.0e-6;
    static constexpr double splOffsetDb = 140.0;

    static double pressureScaleFromGainDb(double gainDb)
    {
        return referencePressurePa * std::pow(10.0, (splOffsetDb + gainDb) / 20.0);
    }

    static double gainDbFromPressureScale(double pascalsPerFullScale)
    {
        return 20.0 * std::log10(pascalsPerFullScale / referencePressurePa) - splOffsetDb;
    }

    static double levelOffsetDb(double pascalsPerFullScale)
    {
        return 20.0 * (std::log10(pascalsPerFullScale) - std::log10(referencePressurePa));
    }

    static Points parse(QTextStream& stream);
    static CalibrationCorrection correctionAt(const Points& points, float frequency);
};

} // namespace math

#endif // MATH_CALIBRATION_H
