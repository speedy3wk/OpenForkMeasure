#include "androidservice.h"

#include <QCoreApplication>
#include <QJniObject>

namespace soundlevel {
namespace {

constexpr auto ServiceClass = "io/github/speedy3wk/openforkmeasure/MeasurementService";

} // namespace

bool startAndroidMeasurementService(QString &error)
{
    const auto context = QNativeInterface::QAndroidApplication::context();
    if (!context.isValid()) {
        error = QObject::tr("The Android application context is unavailable.");
        return false;
    }
    const auto result = QJniObject::callStaticObjectMethod(
        ServiceClass, "start", "(Landroid/content/Context;)Ljava/lang/String;", context.object());
    if (!result.isValid()) {
        error = QObject::tr("Cannot contact the Android measurement service.");
        return false;
    }
    error = result.toString();
    return error.isEmpty();
}

void stopAndroidMeasurementService()
{
    if (!QJniObject::callStaticMethod<jboolean>(ServiceClass, "stop", "()Z"))
        qWarning("The Android measurement service was not running when shutdown was requested.");
}

} // namespace soundlevel
