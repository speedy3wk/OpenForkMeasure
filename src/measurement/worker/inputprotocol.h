#ifndef SOUNDLEVEL_INPUTPROTOCOL_H
#define SOUNDLEVEL_INPUTPROTOCOL_H

#include <QByteArray>
#include <QJsonValue>
#include <QString>
#include "measurement/capture/sampleblockqueue.h"

namespace soundlevel::inputprotocol {

constexpr int MaximumControlBytes = 65536;
constexpr quint32 MaximumChannels = 64;
constexpr quint32 MinimumMeasurementSampleRate = 4000;
constexpr quint32 MaximumMeasurementSampleRate = 1536000;
constexpr quint32 MaximumFrames = audio::MaximumInputFramesPerPacket;
constexpr quint32 MaximumPayload = MaximumChannels * MaximumFrames * sizeof(float) + 64;
constexpr qint64 MaximumQueuedBytes = 4 * (MaximumPayload + 4);

constexpr bool validMeasurementSampleRate(quint32 sampleRate)
{
    return sampleRate >= MinimumMeasurementSampleRate && sampleRate <= MaximumMeasurementSampleRate;
}

inline bool validMeasurementSampleRate(const QJsonValue &sampleRate)
{
    const int value = sampleRate.toInt(-1);
    return sampleRate == QJsonValue(value) && value >= 0 && validMeasurementSampleRate(quint32(value));
}

enum class Type : quint32 { Samples = 1, Rate = 2 };

struct Message
{
    Type type = Type::Samples;
    SampleBlock block;
    quint32 sampleRate = 0;
};

QByteArray samples(const SampleBlock &block);
QByteArray rate(quint32 sampleRate);
// Zero means incomplete; negative means invalid. The prefix is not consumed here.
qint64 messageSize(const QByteArray &buffer, QString &error);
bool decode(const QByteArray &message, Message &decoded, QString &error);

} // namespace soundlevel::inputprotocol

#endif
