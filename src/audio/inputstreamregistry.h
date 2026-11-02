#ifndef AUDIO_INPUTSTREAMREGISTRY_H
#define AUDIO_INPUTSTREAMREGISTRY_H

#include "format.h"

#include <QObject>
#include <QString>
#include <functional>
#include <map>
#include <memory>

class InputDevice;

namespace audio {

class Stream;

// Open/close on the owner thread; close each handle before destroying its endpoint.
class InputStreamRegistry : public QObject
{
    Q_OBJECT

public:
    using OpenInput = std::function<Stream *(InputDevice *, const Format &)>;

    explicit InputStreamRegistry(QObject *parent = nullptr);
    ~InputStreamRegistry() override;
    Stream *open(const QString &deviceId, InputDevice *endpoint, const Format &format,
                 const OpenInput &openNative);
    QString lastError() const;

private:
    struct Session;
    Stream *fail(const QString &message);
    std::map<QString, std::shared_ptr<Session>> m_sessions;
    QString m_error;
};

} // namespace audio

#endif
