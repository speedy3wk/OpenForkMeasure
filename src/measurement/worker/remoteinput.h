#ifndef SOUNDLEVEL_REMOTEINPUT_H
#define SOUNDLEVEL_REMOTEINPUT_H

#include "audio/stream.h"
#include <QElapsedTimer>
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
    bool subscribe(QString &error);
    bool exchange(const QString &method, const QJsonObject &arguments, QJsonObject &result, QString &error);
    void readPackets();
    void fail(const QString &message);
    void lose(const QString &message);
    void resubscribe();
    void stop();

    QLocalSocket m_socket;
    QTimer m_deadline;
    InputDevice *m_endpoint;
    QString m_directory;
    QString m_executable;
    QStringList m_arguments;
    QString m_device;
    QByteArray m_buffer;
    QElapsedTimer m_resubscriptionAge;
    quint64 m_nextFrame = 0;
    quint64 m_requestId = 0;
    bool m_gapPending = false;
};

} // namespace soundlevel

#endif
