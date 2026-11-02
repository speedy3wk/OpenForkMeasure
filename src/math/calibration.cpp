#include "calibration.h"

#include <algorithm>
#include <cmath>

namespace math {

Calibration::Points Calibration::parse(QTextStream &stream)
{
    Points points;
    while (!stream.atEnd()) {
        const auto line = stream.readLine().trimmed();
        if (line.isEmpty() || !line.at(0).isDigit()) {
            continue;
        }

        const auto separator = line.contains('\t') ? '\t' : ',';
        const auto columns = line.split(separator);
        if (columns.size() < 2) {
            continue;
        }

        bool frequencyValid = false;
        bool gainValid = false;
        const auto frequency = columns.at(0).toFloat(&frequencyValid);
        const auto gainDb = columns.at(1).toFloat(&gainValid);
        if (!frequencyValid || !gainValid) {
            continue;
        }

        bool phaseValid = true;
        const auto phaseDegrees = columns.size() > 2 ? columns.at(2).toFloat(&phaseValid) : 0.0f;
        if (!phaseValid) {
            continue;
        }

        points.append({frequency, gainDb, phaseDegrees});
    }

    std::sort(points.begin(), points.end(), [](const auto &left, const auto &right) {
        return left.frequency < right.frequency;
    });
    return points;
}

CalibrationCorrection Calibration::correctionAt(const Points &points, float frequency)
{
    if (points.isEmpty()) {
        return {};
    }

    auto right = std::lower_bound(points.cbegin(), points.cend(), frequency,
    [](const CalibrationPoint &point, float value) {
        return point.frequency < value;
    });

    float gainDb = 0.0f;
    float phaseDegrees = 0.0f;
    if (right == points.cbegin()) {
        gainDb = right->gainDb;
        phaseDegrees = right->phaseDegrees;
    } else if (right == points.cend()) {
        gainDb = points.constLast().gainDb;
        phaseDegrees = points.constLast().phaseDegrees;
    } else {
        const auto &left = *(right - 1);
        const auto ratio = (frequency - left.frequency) / (right->frequency - left.frequency);
        gainDb = left.gainDb + ratio * (right->gainDb - left.gainDb);
        phaseDegrees = left.phaseDegrees + ratio * (right->phaseDegrees - left.phaseDegrees);
    }

    constexpr float degreesToRadians = 0.017453292519943295769f;
    return {
        std::pow(10.0f, gainDb / 20.0f),
        phaseDegrees * degreesToRadians
    };
}

} // namespace math
