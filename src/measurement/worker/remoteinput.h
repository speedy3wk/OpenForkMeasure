#ifndef SOUNDLEVEL_REMOTEINPUT_H
#define SOUNDLEVEL_REMOTEINPUT_H

#include "audio/stream.h"
#include <QLocalSocket>
#include <QTimer>
#include "inputprotocol.h"

class InputDevice;

namespace soundlevel {

// The existing desktop input registry treats this transport as its native stream.
class RemoteInput : public audio::Stream
{
public:
    static audio::Stream *open(const QString &directory, const QString &executable,
                               const QStringList &arguments, const QString &device,
                               InputDevice *endpoint, const audio::Format &format, QString &error);
    ~RemoteInput() override;

private:
    RemoteInput(InputDevice *endpoint, const audio::Format &format);
    bool initialize(const QString &directory, const QString &executable, const QStringList &arguments,
                    const QString &device, QString &error);
    bool exchange(const QString &method, const QJsonObject &arguments, QJsonObject &result, QString &error);
    void readPackets();
    void fail(const QString &message);
    void stop();

    QLocalSocket m_socket;
    QTimer m_deadline;
    InputDevice *m_endpoint;
    QByteArray m_buffer;
    quint64 m_nextFrame = 0;
    quint64 m_requestId = 0;
};

} // namespace soundlevel

#endif
