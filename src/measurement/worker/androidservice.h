#pragma once

#include <QString>

namespace soundlevel {

bool startAndroidMeasurementService(QString &error);
void stopAndroidMeasurementService();

} // namespace soundlevel
