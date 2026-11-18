#ifndef SOUNDLEVEL_WORKERINPUT_H
#define SOUNDLEVEL_WORKERINPUT_H

#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <atomic>
#include <functional>
#include "audio/format.h"
#include "inputdevice.h"
#include "inputprotocol.h"

class QLocalSocket;
namespace audio { class Stream; }

namespace soundlevel {

using WorkerInputOpener = std::function<audio::Stream *(const QString &, InputDevice *, const audio::Format &)>;
// Reads the system input volume (see audio::Plugin::inputGain) for a device key and channel.
using WorkerInputGainReader = std::function<QJsonObject(const QString &, int)>;

// An IPC observer is one logical subscriber, never the owner of other recordings.
class WorkerInput : public QObject
{
public:
    WorkerInput(QLocalSocket *socket, const audio::Format &format);
    ~WorkerInput() override;
    bool open(const QString &device, const WorkerInputOpener &opener, QString &error);
    void start();
    audio::Format format() const;
    size_t depth() const;
    QString device() const;

private:
    void drain();
    bool send(const QByteArray &bytes);
    void stop();
    void fail(const QString &message);

    QLocalSocket *m_socket;
    audio::Format m_requested;
    QString m_device;
    InputDevice m_endpoint;
    SampleBlockQueue m_queue;
    QPointer<audio::Stream> m_stream;
    QTimer m_timer;
    std::atomic<bool> m_invalid{false};
};

} // namespace soundlevel

#endif
