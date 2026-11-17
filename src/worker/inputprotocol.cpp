#include "inputprotocol.h"

#include <QDataStream>
#include <QIODevice>

namespace soundlevel::inputprotocol {
namespace {

void configure(QDataStream &stream)
{
    stream.setVersion(QDataStream::Qt_6_8);
    stream.setByteOrder(QDataStream::LittleEndian);
}

QByteArray frame(const QByteArray &payload)
{
    QByteArray bytes;
    QDataStream stream(&bytes, QIODevice::WriteOnly);
    configure(stream);
    stream << quint32(payload.size());
    bytes += payload;
    return bytes;
}

} // namespace

QByteArray samples(const SampleBlock &block)
{
    QByteArray payload;
    QDataStream stream(&payload, QIODevice::WriteOnly);
    configure(stream);
    stream << quint32(Type::Samples) << quint64(block.firstFrame) << quint32(block.frameCount)
           << quint32(block.channelCount) << quint64(block.timing.devicePosition)
           << qint64(block.timing.monotonicStartNs) << qint64(block.timing.utcStartMs)
           << quint32(block.timing.flags);
    stream.writeRawData(reinterpret_cast<const char *>(block.interleaved.data()),
                        block.interleaved.size() * sizeof(float));
    return frame(payload);
}

QByteArray rate(quint32 sampleRate)
{
    QByteArray payload;
    QDataStream stream(&payload, QIODevice::WriteOnly);
    configure(stream);
    stream << quint32(Type::Rate) << sampleRate;
    return frame(payload);
}

qint64 messageSize(const QByteArray &buffer, QString &error)
{
    if (buffer.size() < 4)
        return 0;
    QDataStream stream(buffer.first(4));
    configure(stream);
    quint32 size;
    stream >> size;
    if (size < 8 || size > MaximumPayload) {
        error = QStringLiteral("Invalid worker input frame size.");
        return -1;
    }
    return qint64(size) + 4;
}

bool decode(const QByteArray &message, Message &decoded, QString &error)
{
    if (messageSize(message, error) != message.size() || message.size() < 12) {
        error = QStringLiteral("Incomplete or invalid worker input frame.");
        return false;
    }
    QDataStream stream(message);
    configure(stream);
    quint32 size, type;
    stream >> size >> type;
    decoded = {};
    if (type == quint32(Type::Rate)) {
        decoded.type = Type::Rate;
        stream >> decoded.sampleRate;
        if (decoded.sampleRate > 0 && decoded.sampleRate <= 1536000 && stream.atEnd())
            return true;
    } else if (type == quint32(Type::Samples)) {
        quint64 firstFrame, position;
        quint32 frames, channels, flags;
        qint64 monotonic, utc;
        stream >> firstFrame >> frames >> channels >> position >> monotonic >> utc >> flags;
        const quint64 samples = quint64(frames) * channels;
        if (stream.status() == QDataStream::Ok && frames > 0 && frames <= MaximumFrames &&
            channels > 0 && channels <= MaximumChannels &&
            quint64(size) == 48 + samples * sizeof(float)) {
            auto &block = decoded.block;
            block.firstFrame = firstFrame;
            block.frameCount = frames;
            block.channelCount = channels;
            block.timing = {position, monotonic, utc, flags};
            block.interleaved.resize(samples);
            if (stream.readRawData(reinterpret_cast<char *>(block.interleaved.data()),
                                   samples * sizeof(float)) == qint64(samples * sizeof(float)) && stream.atEnd())
                return true;
        }
    }
    error = QStringLiteral("Invalid worker input payload.");
    return false;
}

} // namespace soundlevel::inputprotocol
