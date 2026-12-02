#ifndef SOURCE_CALIBRATIONCHAIN_H
#define SOURCE_CALIBRATIONCHAIN_H

#include "audio/inputgain.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>

// The settings a calibrator check depends on. A calibration is valid wherever the chain is unchanged.
namespace calibrationchain
{

// `source` is an input source JSON; sampleRate and inputGain come from the bound input.
inline QJsonObject of(const QJsonObject& source, int sampleRate, const QJsonObject& inputGain)
{
    const auto correction = source.value("calibration").toObject();
    return {{"device", source.value("deviceName")},
            {"channel", source.value("dataChanel")},
            {"sampleRate", sampleRate},
            {"gain", source.value("gain")},
            {"correction", correction.value("enabled").toBool() ? correction.value("list") : QJsonValue(false)},
            {"inputGain", inputGain}};
}

inline QStringList changes(const QJsonObject& from, const QJsonObject& to)
{
    const auto tr = [](const char* text) { return QCoreApplication::translate("CalibrationChain", text); };
    QStringList result;
    if (from.value("device") != to.value("device"))
        result << tr("Device %1 → %2").arg(from.value("device").toString(), to.value("device").toString());
    if (from.value("channel") != to.value("channel"))
        result << tr("Channel %1 → %2").arg(from.value("channel").toInt() + 1).arg(to.value("channel").toInt() + 1);
    if (from.value("sampleRate") != to.value("sampleRate"))
        result << tr("%1 → %2 kHz")
                      .arg(from.value("sampleRate").toDouble() / 1000.0, 0, 'g', 4)
                      .arg(to.value("sampleRate").toDouble() / 1000.0, 0, 'g', 4);
    if (from.value("gain") != to.value("gain"))
        result << tr("Gain %1 → %2 dB")
                      .arg(from.value("gain").toDouble(), 0, 'f', 2)
                      .arg(to.value("gain").toDouble(), 0, 'f', 2);
    if (from.value("correction") != to.value("correction"))
        result << tr("Microphone correction changed");
    if (from.value("inputGain") != to.value("inputGain"))
        result << tr("System input %1")
                      .arg(audio::inputgain::describeChange(from.value("inputGain").toObject(),
                                                            to.value("inputGain").toObject()));
    return result;
}

} // namespace calibrationchain

#endif // SOURCE_CALIBRATIONCHAIN_H
