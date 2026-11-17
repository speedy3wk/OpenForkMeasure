#ifndef TIMELINEINTERVALJSON_H
#define TIMELINEINTERVALJSON_H

#include "math/energyinterval.h"
#include <QJsonObject>
#include <QString>

namespace soundlevel {

// Display/report projection, not a replacement for the complete archive evidence.
QJsonObject timelineIntervalToJson(const EnergyInterval &interval, unsigned int sampleRate);
bool timelineIntervalFromJson(const QJsonObject &object, EnergyInterval &interval, QString &error);
bool appendTimelineIntervalFromJson(const QJsonObject &object, EnergyTimeline &timeline, QString &error);

} // namespace soundlevel

#endif
