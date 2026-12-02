#ifndef TIMELINEINTERVALJSON_H
#define TIMELINEINTERVALJSON_H

#include "math/energyinterval.h"
#include <QJsonObject>
#include <QString>

namespace common
{

// Display/report projection, not a replacement for the complete archive evidence.
QJsonObject timelineIntervalToJson(const math::EnergyInterval& interval, unsigned int sampleRate);
bool timelineIntervalFromJson(const QJsonObject& object, math::EnergyInterval& interval, QString& error);
// Curve values travel as the row's "curves" object; LCpeak stays the row's
// lcpeakInterpolatedEstimateDb. Rows without either keep timeline.curves empty.
QJsonObject timelineCurvesToJson(const math::TimelineCurveValues& values);
//! Interval row with its running curve values.
QJsonObject timelineIntervalToJson(const math::EnergyInterval& interval, unsigned int sampleRate,
                                   const math::TimelineCurveValues& curves);
bool appendTimelineIntervalFromJson(const QJsonObject& object, math::EnergyTimeline& timeline, QString& error);

} // namespace common

#endif
