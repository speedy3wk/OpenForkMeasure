#include "outputstreamregistry.h"
#include "stream.h"

#include <QDebug>
#include <QHash>
#include <QIODevice>
#include <mutex>

namespace audio {

struct OutputStreamRegistry::State
{
    std::mutex mutex;
    QHash<QString, std::shared_ptr<char>> owners;
};

OutputStreamRegistry::OutputStreamRegistry() : m_state(std::make_shared<State>()) {}

Stream *OutputStreamRegistry::open(const QString &deviceId, QIODevice *endpoint, const Format &format,
                                   const OpenOutput &openNative)
{
    if (deviceId.isEmpty() || !endpoint || !format.isValid() || !openNative) {
        qWarning("An output device, endpoint, valid format and native opener are required.");
        return nullptr;
    }
    const auto token = std::make_shared<char>();
    {
        std::lock_guard<std::mutex> guard(m_state->mutex);
        if (m_state->owners.contains(deviceId)) {
            qWarning().noquote() << "Audio output is already owned:" << deviceId;
            return nullptr;
        }
        m_state->owners.insert(deviceId, token);
    }
    const auto release = [state = m_state, deviceId, token]() {
        std::lock_guard<std::mutex> guard(state->mutex);
        if (state->owners.value(deviceId) == token)
            state->owners.remove(deviceId);
    };
    auto *stream = openNative(endpoint, format);
    if (!stream) {
        release();
        return nullptr;
    }
    QObject::connect(stream, &Stream::closeMe, stream, release, Qt::DirectConnection);
    QObject::connect(stream, &QObject::destroyed, release);
    if (!stream->active() || !stream->format().isValid()) {
        qWarning("The native output returned an inactive or invalid stream.");
        stream->close();
        release();
        return nullptr;
    }
    return stream;
}

} // namespace audio
