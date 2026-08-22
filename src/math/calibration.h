#ifndef MATH_CALIBRATION_H
#define MATH_CALIBRATION_H

#include <QTextStream>
#include <QVector>

namespace math {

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

    static Points parse(QTextStream &stream);
    static CalibrationCorrection correctionAt(const Points &points, float frequency);
};

} // namespace math

#endif // MATH_CALIBRATION_H
