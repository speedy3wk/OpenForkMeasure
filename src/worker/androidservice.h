#pragma once

#include <QString>

namespace worker
{

bool startAndroidMeasurementService(QString& error);
void stopAndroidMeasurementService();

} // namespace worker
