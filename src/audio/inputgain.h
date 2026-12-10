#ifndef AUDIO_INPUTGAIN_H
#define AUDIO_INPUTGAIN_H

#include <QCoreApplication>
#include <QJsonObject>
#include <QString>

namespace audio::inputgain
{

// System input volume readings are {"channel": dB, "device": dB} or {"scalar": 0..1};
// either key may be absent.
inline QString describe(const QJsonObject& gain)
{
    const auto format = [](const QJsonValue& value) {
        return QCoreApplication::translate("InputGain", "%1 dB").arg(value.toDouble(), 0, 'f', 1);
    };
    const bool channel = gain.value("channel").isDouble(), device = gain.value("device").isDouble();
    if (channel && device)
        return QCoreApplication::translate("InputGain", "channel %1, device %2")
            .arg(format(gain.value("channel")), format(gain.value("device")));
    if (channel)
        return format(gain.value("channel"));
    if (device)
        return format(gain.value("device"));
    if (gain.value("scalar").isDouble())
        return QCoreApplication::translate("InputGain", "%1%").arg(gain.value("scalar").toDouble() * 100.0, 0, 'f', 0);
    return {};
}

inline QString describeChange(const QJsonObject& from, const QJsonObject& to)
{
    const auto text = [](const QJsonObject& gain) {
        const auto description = describe(gain);
        return description.isEmpty() ? QCoreApplication::translate("InputGain", "not readable") : description;
    };
    return QCoreApplication::translate("InputGain", "%1 → %2").arg(text(from), text(to));
}

} // namespace audio::inputgain

#endif // AUDIO_INPUTGAIN_H
