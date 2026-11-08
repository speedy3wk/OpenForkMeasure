#ifndef AUDIO_OUTPUTSTREAMREGISTRY_H
#define AUDIO_OUTPUTSTREAMREGISTRY_H

#include "format.h"
#include <QString>
#include <functional>
#include <memory>

class QIODevice;

namespace audio {

class Stream;

class OutputStreamRegistry
{
public:
    using OpenOutput = std::function<Stream *(QIODevice *, const Format &)>;

    OutputStreamRegistry();
    Stream *open(const QString &deviceId, QIODevice *endpoint, const Format &format,
                 const OpenOutput &openNative);

private:
    struct State;
    std::shared_ptr<State> m_state;
};

} // namespace audio

#endif
