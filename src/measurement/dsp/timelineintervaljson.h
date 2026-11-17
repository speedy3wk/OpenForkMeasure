#ifndef MEASUREMENT_DSP_TIMELINEINTERVALJSON_H
#define MEASUREMENT_DSP_TIMELINEINTERVALJSON_H

#include "energyinterval.h"
#include <QJsonObject>
#include <QString>

namespace soundlevel {

// Display/report projection, not a replacement for the complete archive evidence.
QJsonObject timelineIntervalToJson(const EnergyInterval &interval, unsigned int sampleRate);
bool timelineIntervalFromJson(const QJsonObject &object, EnergyInterval &interval, QString &error);

} // namespace soundlevel

#endif
