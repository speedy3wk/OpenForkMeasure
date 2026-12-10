/**
 *  OSM
 *  Copyright (C) 2021  Pavel Smokotnin

 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.

 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.

 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
#include "alsa.h"
#include "alsainputtiming.h"
#include "audio/inputdevice.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <vector>
#include <QThread>
#include <QRegularExpression>
#include <QSocketNotifier>
#include <poll.h>

namespace audio
{

namespace
{

// Each transfer moves one period; the ring buffer holds several so a late wake-up
// does not overrun the device.
constexpr snd_pcm_uframes_t AlsaPeriodFrames = 1024;
constexpr unsigned int AlsaPeriodsPerBuffer = 4;
constexpr int AlsaWaitTimeoutMs = 100;
constexpr std::chrono::seconds AlsaStallTimeout{2};
// Sound-server PCMs accept almost any channel count; offer stereo unless the PCM restricts it.
constexpr unsigned int AlsaServerPcmChannels = 2;

struct PcmGuard {
    ~PcmGuard()
    {
        if (handle)
            snd_pcm_close(handle);
    }
    snd_pcm_t* release()
    {
        auto* result = handle;
        handle = nullptr;
        return result;
    }
    snd_pcm_t* handle = nullptr;
};

struct HintString {
    explicit HintString(char* value) : value(value) {}
    ~HintString() { free(value); }
    HintString(const HintString&) = delete;
    HintString& operator=(const HintString&) = delete;
    char* value;
};

bool checkStatus(int errorCode, const char* message)
{
    if (errorCode >= 0)
        return true;
    qCritical() << "ALSA error:" << errorCode << snd_strerror(errorCode) << message;
    return false;
}

QStringList channelNames(unsigned int count)
{
    QStringList names;
    names.reserve(int(count));
    for (unsigned int channel = 1; channel <= count; ++channel)
        names.push_back(QString::number(channel));
    return names;
}

unsigned int probeRate(snd_pcm_t* pcm, snd_pcm_hw_params_t* hw)
{
    if (snd_pcm_hw_params_test_rate(pcm, hw, 48000, 0) == 0)
        return 48000;
    unsigned int sampleRate = 48000;
    if (snd_pcm_hw_params_set_rate_near(pcm, hw, &sampleRate, nullptr) < 0)
        return 0;
    return sampleRate;
}

struct AlsaStreamState {
    snd_pcm_t* handle = nullptr;
    QIODevice* endpoint = nullptr;
    Stream* stream = nullptr;
    QThread* thread = nullptr;
    Plugin::Direction mode = Plugin::Input;
    unsigned int channels = 0;
    unsigned int sampleRate = 0;
    snd_pcm_uframes_t period = 0;
    bool timestamps = false;
    std::vector<float> buffer;
    std::atomic<bool> stopping{false};
};

int64_t timespecNs(const snd_htimestamp_t& value)
{
    if (value.tv_sec < 0 || value.tv_sec > (std::numeric_limits<int64_t>::max() - value.tv_nsec) / 1000000000)
        return -1;
    return int64_t(value.tv_sec) * 1000000000 + value.tv_nsec;
}

// Returns false when the stream cannot continue; the caller reports the loss.
bool recoverPcm(AlsaStreamState& state, int error)
{
    const auto result = snd_pcm_recover(state.handle, error, 1);
    if (result < 0) {
        qWarning() << "ALSA stream lost:" << snd_strerror(error) << "- recovery failed:" << snd_strerror(result);
        return false;
    }
    if (state.mode == Plugin::Input && snd_pcm_state(state.handle) == SND_PCM_STATE_PREPARED) {
        const auto started = snd_pcm_start(state.handle);
        if (started < 0) {
            qWarning() << "ALSA capture restart failed:" << snd_strerror(started);
            return false;
        }
    }
    return true;
}

void runPcm(AlsaStreamState& state)
{
    const auto frameBytes = qint64(state.channels * sizeof(float));
    auto* input = state.mode == Plugin::Input ? qobject_cast<InputDevice*>(state.endpoint) : nullptr;
    std::uint64_t position = 0;
    bool discontinuity = false;
    snd_pcm_uframes_t pending = 0, offset = 0;
    auto lastProgress = std::chrono::steady_clock::now();
    bool failed = false;

    if (state.mode == Plugin::Input && !checkStatus(snd_pcm_start(state.handle), "snd_pcm_start"))
        failed = true;

    while (!failed && !state.stopping.load(std::memory_order_acquire)) {
        const auto ready = snd_pcm_wait(state.handle, AlsaWaitTimeoutMs);
        if (ready < 0) {
            failed = !recoverPcm(state, ready);
            discontinuity = true;
            continue;
        }
        if (ready == 0) {
            if (std::chrono::steady_clock::now() - lastProgress > AlsaStallTimeout) {
                qWarning() << "ALSA stream stalled: no audio for" << AlsaStallTimeout.count() << "seconds";
                failed = true;
            }
            continue;
        }

        snd_pcm_sframes_t frames = 0;
        if (state.mode == Plugin::Input) {
            frames = snd_pcm_readi(state.handle, state.buffer.data(), state.period);
            if (frames > 0) {
                std::optional<int64_t> timestamp;
                bool timestampError = false;
                snd_pcm_uframes_t available = 0;
                if (state.timestamps) {
                    snd_htimestamp_t stamp{};
                    if (snd_pcm_htimestamp(state.handle, &available, &stamp) == 0 && timespecNs(stamp) > 0)
                        timestamp = timespecNs(stamp);
                    else
                        timestampError = true;
                }
                const auto* bytes = reinterpret_cast<const char*>(state.buffer.data());
                const auto size = qint64(frames) * frameBytes;
                if (input) {
                    if (input->isWritable())
                        input->writePacket(bytes, size,
                                           alsaInputTiming(position, std::uint64_t(frames), available, state.sampleRate,
                                                           timestamp, timestampError, discontinuity));
                } else if (state.endpoint->isWritable()) {
                    state.endpoint->write(bytes, size);
                }
                position += std::uint64_t(frames);
                discontinuity = false;
            }
        } else {
            if (pending == 0) {
                std::fill(state.buffer.begin(), state.buffer.end(), 0.f);
                if (state.endpoint->isReadable())
                    state.endpoint->read(reinterpret_cast<char*>(state.buffer.data()),
                                         qint64(state.period) * frameBytes);
                pending = state.period;
                offset = 0;
            }
            frames = snd_pcm_writei(state.handle, state.buffer.data() + offset * state.channels, pending);
            if (frames > 0) {
                offset += snd_pcm_uframes_t(frames);
                pending -= snd_pcm_uframes_t(frames);
            }
        }

        if (frames > 0) {
            lastProgress = std::chrono::steady_clock::now();
        } else if (frames < 0 && frames != -EAGAIN) {
            failed = !recoverPcm(state, int(frames));
            discontinuity = true;
        }
    }

    if (failed && !state.stopping.load(std::memory_order_acquire)) {
        // Explicit device loss: close through the regular stream path so subscribers see it.
        QMetaObject::invokeMethod(state.stream, [stream = state.stream]() { stream->close(); }, Qt::QueuedConnection);
    }
}

} // namespace

AlsaPlugin::AlsaPlugin() : m_list()
{
    m_default[Direction::Input] = DeviceInfo::Id();
    m_default[Direction::Output] = DeviceInfo::Id();
}

AlsaPlugin::~AlsaPlugin()
{
    emit stopStreams(QPrivateSignal{});
    for (auto& entry : m_cardWatches) {
        delete entry.second.notifier;
        snd_ctl_close(entry.second.ctl);
    }
}

QJsonObject AlsaPlugin::inputGain(const DeviceInfo::Id& id, int channel) const
{
    // Only hw/plughw PCMs map to a card mixer; sound-server PCMs apply their volume elsewhere.
    static const QRegularExpression cardPcm(QStringLiteral("^(?:plug)?hw:(\\d+),\\d+$"));
    const auto match = cardPcm.match(id);
    if (!match.hasMatch() || channel < 0)
        return {};
    const int card = match.captured(1).toInt();
    watchCard(card);

    snd_mixer_t* mixer = nullptr;
    if (snd_mixer_open(&mixer, 0) < 0)
        return {};
    const auto cardName = QStringLiteral("hw:%1").arg(card).toLocal8Bit();
    QJsonObject gain;
    if (snd_mixer_attach(mixer, cardName.constData()) >= 0 && snd_mixer_selem_register(mixer, nullptr, nullptr) >= 0 &&
        snd_mixer_load(mixer) >= 0) {
        // The simple mixer does not tell which control feeds which PCM; a single capture
        // volume on the card is unambiguous, several are not attributed to the channel.
        snd_mixer_elem_t* capture = nullptr;
        int controls = 0;
        for (auto* element = snd_mixer_first_elem(mixer); element; element = snd_mixer_elem_next(element)) {
            if (snd_mixer_selem_is_active(element) && snd_mixer_selem_has_capture_volume(element)) {
                capture = element;
                ++controls;
            }
        }
        long centibels = 0;
        if (controls == 1) {
            if (snd_mixer_selem_is_capture_mono(capture)) {
                if (snd_mixer_selem_get_capture_dB(capture, SND_MIXER_SCHN_MONO, &centibels) >= 0)
                    gain.insert(QStringLiteral("device"), centibels / 100.0);
            } else {
                const auto selemChannel = static_cast<snd_mixer_selem_channel_id_t>(channel);
                if (snd_mixer_selem_has_capture_channel(capture, selemChannel) &&
                    snd_mixer_selem_get_capture_dB(capture, selemChannel, &centibels) >= 0)
                    gain.insert(QStringLiteral("channel"), centibels / 100.0);
            }
        }
    }
    snd_mixer_close(mixer);
    return gain;
}

InputGainControl AlsaPlugin::inputGainControl(const DeviceInfo::Id& id, int channel) const
{
    static const QRegularExpression cardPcm(QStringLiteral("^(?:plug)?hw:(\\d+),\\d+$"));
    const auto match = cardPcm.match(id);
    if (!match.hasMatch() || channel < 0)
        return {};
    const int card = match.captured(1).toInt();
    watchCard(card);

    snd_mixer_t* mixer = nullptr;
    if (snd_mixer_open(&mixer, 0) < 0)
        return {};
    const auto cardName = QStringLiteral("hw:%1").arg(card).toLocal8Bit();
    InputGainControl control;
    if (snd_mixer_attach(mixer, cardName.constData()) >= 0 && snd_mixer_selem_register(mixer, nullptr, nullptr) >= 0 &&
        snd_mixer_load(mixer) >= 0) {
        snd_mixer_elem_t* capture = nullptr;
        int controls = 0;
        for (auto* element = snd_mixer_first_elem(mixer); element; element = snd_mixer_elem_next(element)) {
            if (snd_mixer_selem_is_active(element) && snd_mixer_selem_has_capture_volume(element)) {
                capture = element;
                ++controls;
            }
        }
        long minCb = 0, maxCb = 0, currentCb = 0;
        if (controls == 1 && snd_mixer_selem_get_capture_dB_range(capture, &minCb, &maxCb) >= 0 && maxCb > minCb) {
            const auto selemChannel = snd_mixer_selem_is_capture_mono(capture)
                                          ? SND_MIXER_SCHN_MONO
                                          : static_cast<snd_mixer_selem_channel_id_t>(channel);
            if ((snd_mixer_selem_is_capture_mono(capture) ||
                 snd_mixer_selem_has_capture_channel(capture, selemChannel)) &&
                snd_mixer_selem_get_capture_dB(capture, selemChannel, &currentCb) >= 0) {
                control = {true, currentCb / 100.0, minCb / 100.0, maxCb / 100.0, 0.5, 1, QStringLiteral("dB")};
            }
        }
    }
    snd_mixer_close(mixer);
    return control;
}

bool AlsaPlugin::setInputGain(const DeviceInfo::Id& id, int channel, double value)
{
    static const QRegularExpression cardPcm(QStringLiteral("^(?:plug)?hw:(\\d+),\\d+$"));
    const auto match = cardPcm.match(id);
    if (!match.hasMatch() || channel < 0 || !std::isfinite(value))
        return false;
    const int card = match.captured(1).toInt();

    snd_mixer_t* mixer = nullptr;
    if (snd_mixer_open(&mixer, 0) < 0)
        return false;
    const auto cardName = QStringLiteral("hw:%1").arg(card).toLocal8Bit();
    bool ok = false;
    if (snd_mixer_attach(mixer, cardName.constData()) >= 0 && snd_mixer_selem_register(mixer, nullptr, nullptr) >= 0 &&
        snd_mixer_load(mixer) >= 0) {
        snd_mixer_elem_t* capture = nullptr;
        int controls = 0;
        for (auto* element = snd_mixer_first_elem(mixer); element; element = snd_mixer_elem_next(element)) {
            if (snd_mixer_selem_is_active(element) && snd_mixer_selem_has_capture_volume(element)) {
                capture = element;
                ++controls;
            }
        }
        long minCb = 0, maxCb = 0;
        if (controls == 1 && snd_mixer_selem_get_capture_dB_range(capture, &minCb, &maxCb) >= 0 && maxCb > minCb) {
            const long targetCb = std::clamp(static_cast<long>(std::llround(value * 100.0)), minCb, maxCb);
            if (snd_mixer_selem_is_capture_mono(capture)) {
                ok = snd_mixer_selem_set_capture_dB(capture, SND_MIXER_SCHN_MONO, targetCb, 0) >= 0;
            } else {
                const auto selemChannel = static_cast<snd_mixer_selem_channel_id_t>(channel);
                if (snd_mixer_selem_has_capture_channel(capture, selemChannel))
                    ok = snd_mixer_selem_set_capture_dB(capture, selemChannel, targetCb, 0) >= 0;
            }
        }
    }
    snd_mixer_close(mixer);
    if (ok)
        emit inputGainChanged();
    return ok;
}

void AlsaPlugin::watchCard(int card) const
{
    // Notifiers belong to the plugin thread; other threads only read.
    if (QThread::currentThread() != thread() || m_cardWatches.count(card))
        return;
    snd_ctl_t* ctl = nullptr;
    const auto name = QStringLiteral("hw:%1").arg(card).toLocal8Bit();
    if (snd_ctl_open(&ctl, name.constData(), SND_CTL_NONBLOCK) < 0)
        return;
    pollfd descriptor{};
    if (snd_ctl_subscribe_events(ctl, 1) < 0 || snd_ctl_poll_descriptors(ctl, &descriptor, 1) != 1) {
        snd_ctl_close(ctl);
        return;
    }
    auto* notifier = new QSocketNotifier(descriptor.fd, QSocketNotifier::Read);
    auto* self = const_cast<AlsaPlugin*>(this);
    QObject::connect(notifier, &QSocketNotifier::activated, self, [self, ctl]() {
        snd_ctl_event_t* event;
        snd_ctl_event_alloca(&event);
        bool valueChanged = false;
        while (snd_ctl_read(ctl, event) > 0) {
            if (snd_ctl_event_get_type(event) == SND_CTL_EVENT_ELEM &&
                (snd_ctl_event_elem_get_mask(event) & SND_CTL_EVENT_MASK_VALUE))
                valueChanged = true;
        }
        if (valueChanged)
            emit self->inputGainChanged();
    });
    m_cardWatches[card] = {ctl, notifier};
}

QString AlsaPlugin::name() const
{
    return "ALSA";
}

DeviceInfo::List AlsaPlugin::getDeviceInfoList() const
{
    DeviceInfo::List list = {};
    QMap<Direction, DeviceInfo::Id> defaults;
    snd_pcm_t* pcm = nullptr;

    void** hints = nullptr;
    if (snd_device_name_hint(-1, "pcm", &hints) == 0) {
        for (void** hint = hints; *hint; ++hint) {
            HintString pcmName(snd_device_name_get_hint(*hint, "NAME"));
            if (!pcmName.value)
                continue;
            const QString id = QString::fromLocal8Bit(pcmName.value);
            if ((id != QLatin1String("default") && id != QLatin1String("pipewire") && id != QLatin1String("pulse")) ||
                std::any_of(list.cbegin(), list.cend(), [&id](const auto& device) { return device.id() == id; }))
                continue;
            HintString direction(snd_device_name_get_hint(*hint, "IOID"));
            HintString description(snd_device_name_get_hint(*hint, "DESC"));

            DeviceInfo deviceInfo(id, name());
            const auto label =
                description.value ? QString::fromLocal8Bit(description.value).section(QLatin1Char('\n'), 0, 0).trimmed()
                                  : QString();
            deviceInfo.setName(label.isEmpty() ? id : label);

            const auto probe = [&](snd_pcm_stream_t stream, Direction mode) {
                if (direction.value && std::strcmp(direction.value, mode == Input ? "Input" : "Output") != 0)
                    return;
                if (snd_pcm_open(&pcm, pcmName.value, stream, SND_PCM_NONBLOCK) != 0)
                    return;
                snd_pcm_hw_params_t* hw;
                snd_pcm_hw_params_alloca(&hw);
                unsigned int minimum = 0, maximum = 0;
                if (snd_pcm_hw_params_any(pcm, hw) >= 0 && snd_pcm_hw_params_get_channels_min(hw, &minimum) >= 0 &&
                    snd_pcm_hw_params_get_channels_max(hw, &maximum) >= 0 && maximum > 0) {
                    const auto channels = std::max(minimum, std::min(AlsaServerPcmChannels, maximum));
                    if (mode == Input)
                        deviceInfo.setInputChannels(channelNames(channels));
                    else
                        deviceInfo.setOutputChannels(channelNames(channels));
                    if (const auto rate = probeRate(pcm, hw))
                        deviceInfo.setDefaultSampleRate(rate);
                    if (defaults[mode].isNull() || id == QLatin1String("default"))
                        defaults[mode] = id;
                }
                snd_pcm_close(pcm);
            };
            probe(SND_PCM_STREAM_CAPTURE, Input);
            probe(SND_PCM_STREAM_PLAYBACK, Output);
            if (!deviceInfo.inputChannels().isEmpty() || !deviceInfo.outputChannels().isEmpty())
                list << deviceInfo;
        }
        snd_device_name_free_hint(hints);
    }

    int cardIndex = -1;
    while (checkStatus(snd_card_next(&cardIndex), "snd_card_next") && cardIndex > -1) {
        char cardId[32];
        snprintf(cardId, sizeof(cardId), "hw:%d", cardIndex);
        char* rawCardName = nullptr;
        if (!checkStatus(snd_card_get_name(cardIndex, &rawCardName), "snd_card_get_name"))
            continue;
        HintString cardName(rawCardName);
        snd_ctl_t* ctl = nullptr;
        if (!checkStatus(snd_ctl_open(&ctl, cardId, 0), "snd_ctl_open"))
            continue;

        int deviceIndex = -1;
        while (checkStatus(snd_ctl_pcm_next_device(ctl, &deviceIndex), "snd_ctl_pcm_next_device") && deviceIndex > -1) {
            char plugId[64], hwId[64];
            snprintf(hwId, sizeof(hwId), "hw:%d,%d", cardIndex, deviceIndex);
            snprintf(plugId, sizeof(plugId), "plughw:%d,%d", cardIndex, deviceIndex);

            DeviceInfo deviceInfo(plugId, name());
            deviceInfo.setName(QString::fromLocal8Bit(cardName.value) + " #" + QString::number(deviceIndex));

            if (snd_pcm_open(&pcm, plugId, SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK) == 0) {
                snd_pcm_hw_params_t* hw;
                snd_pcm_hw_params_alloca(&hw);
                if (snd_pcm_hw_params_any(pcm, hw) >= 0) {
                    if (const auto rate = probeRate(pcm, hw))
                        deviceInfo.setDefaultSampleRate(rate);
                }
                snd_pcm_close(pcm);
            }

            const auto probe = [&](snd_pcm_stream_t stream, Direction mode) {
                if (snd_pcm_open(&pcm, hwId, stream, SND_PCM_NONBLOCK) != 0)
                    return;
                snd_pcm_hw_params_t* hw;
                snd_pcm_hw_params_alloca(&hw);
                unsigned int channels = 0;
                if (snd_pcm_hw_params_any(pcm, hw) >= 0 && snd_pcm_hw_params_get_channels_max(hw, &channels) >= 0) {
                    if (mode == Input)
                        deviceInfo.setInputChannels(channelNames(channels));
                    else
                        deviceInfo.setOutputChannels(channelNames(channels));
                    if (defaults[mode].isNull())
                        defaults[mode] = QString(plugId);
                }
                snd_pcm_close(pcm);
            };
            probe(SND_PCM_STREAM_CAPTURE, Input);
            probe(SND_PCM_STREAM_PLAYBACK, Output);

            list << deviceInfo;
        }
        snd_ctl_close(ctl);
    }

    std::lock_guard<std::mutex> lock(m_listMutex);
    m_list = list;
    m_default[Input] = defaults.value(Input);
    m_default[Output] = defaults.value(Output);
    return m_list;
}

DeviceInfo::Id AlsaPlugin::defaultDeviceId(const Plugin::Direction& mode) const
{
    std::lock_guard<std::mutex> lock(m_listMutex);
    return m_default.value(mode);
}

Format AlsaPlugin::deviceFormat(const DeviceInfo::Id& id, const Plugin::Direction& mode) const
{
    std::lock_guard<std::mutex> lock(m_listMutex);
    auto deviceIt = std::find_if(m_list.cbegin(), m_list.cend(), [&id](const auto& d) { return d.id() == id; });
    if (deviceIt == m_list.cend()) {
        return {1, 0};
    }
    unsigned int count = (mode == Input ? deviceIt->inputChannels().count() : deviceIt->outputChannels().count());
    return {deviceIt->defaultSampleRate(), count};
}

Stream* AlsaPlugin::open(const DeviceInfo::Id& id, const Plugin::Direction& mode, const Format& format,
                         QIODevice* endpoint)
{
    if (id.isNull() || format.channelCount == 0 || !endpoint) {
        return nullptr;
    }

    const auto direction = (mode == Plugin::Input ? SND_PCM_STREAM_CAPTURE : SND_PCM_STREAM_PLAYBACK);
    PcmGuard pcm;
    if (!checkStatus(snd_pcm_open(&pcm.handle, id.toLocal8Bit().constData(), direction, SND_PCM_NONBLOCK),
                     "snd_pcm_open")) {
        return nullptr;
    }

    unsigned int sampleRate = format.sampleRate;
    snd_pcm_uframes_t periodSize = AlsaPeriodFrames;
    snd_pcm_uframes_t bufferSize = AlsaPeriodFrames * AlsaPeriodsPerBuffer;
    snd_pcm_hw_params_t* hw;
    snd_pcm_hw_params_alloca(&hw);
    if (!checkStatus(snd_pcm_hw_params_any(pcm.handle, hw), "snd_pcm_hw_params_any") ||
        !checkStatus(snd_pcm_hw_params_set_rate_resample(pcm.handle, hw, 1), "set_rate_resample") ||
        !checkStatus(snd_pcm_hw_params_set_access(pcm.handle, hw, SND_PCM_ACCESS_RW_INTERLEAVED), "set_access") ||
        !checkStatus(snd_pcm_hw_params_set_format(pcm.handle, hw, SND_PCM_FORMAT_FLOAT_LE), "set_format") ||
        !checkStatus(snd_pcm_hw_params_set_channels(pcm.handle, hw, format.channelCount), "set_channels") ||
        !checkStatus(snd_pcm_hw_params_set_rate_near(pcm.handle, hw, &sampleRate, nullptr), "set_rate_near") ||
        !checkStatus(snd_pcm_hw_params_set_period_size_near(pcm.handle, hw, &periodSize, nullptr), "set_period_size") ||
        !checkStatus(snd_pcm_hw_params_set_buffer_size_near(pcm.handle, hw, &bufferSize), "set_buffer_size") ||
        !checkStatus(snd_pcm_hw_params(pcm.handle, hw), "snd_pcm_hw_params") ||
        !checkStatus(snd_pcm_hw_params_get_period_size(hw, &periodSize, nullptr), "get_period_size") ||
        !checkStatus(snd_pcm_hw_params_get_buffer_size(hw, &bufferSize), "get_buffer_size")) {
        return nullptr;
    }
    if (periodSize == 0 || periodSize > MaximumInputFramesPerPacket) {
        qCritical() << "ALSA device" << id << "chose an unsupported period of" << periodSize << "frames";
        return nullptr;
    }

    snd_pcm_sw_params_t* sw;
    snd_pcm_sw_params_alloca(&sw);
    if (!checkStatus(snd_pcm_sw_params_current(pcm.handle, sw), "sw_params_current") ||
        !checkStatus(snd_pcm_sw_params_set_avail_min(pcm.handle, sw, periodSize), "set_avail_min") ||
        // Capture is started explicitly; playback starts once the ring buffer is full.
        !checkStatus(snd_pcm_sw_params_set_start_threshold(pcm.handle, sw, mode == Input ? bufferSize * 2 : bufferSize),
                     "set_start_threshold")) {
        return nullptr;
    }
    bool timestamps = mode == Input && snd_pcm_sw_params_set_tstamp_mode(pcm.handle, sw, SND_PCM_TSTAMP_ENABLE) == 0;
    if (timestamps && snd_pcm_sw_params_set_tstamp_type(pcm.handle, sw, SND_PCM_TSTAMP_TYPE_MONOTONIC) != 0) {
        snd_pcm_sw_params_set_tstamp_mode(pcm.handle, sw, SND_PCM_TSTAMP_NONE);
        timestamps = false;
    }
    if (!checkStatus(snd_pcm_sw_params(pcm.handle, sw), "snd_pcm_sw_params")) {
        return nullptr;
    }

    auto state = std::make_shared<AlsaStreamState>();
    state->endpoint = endpoint;
    state->mode = mode;
    state->channels = format.channelCount;
    state->sampleRate = sampleRate;
    state->period = periodSize;
    state->timestamps = timestamps;
    state->buffer.resize(std::size_t(periodSize) * format.channelCount);

    Format streamFormat;
    streamFormat.sampleRate = sampleRate;
    streamFormat.channelCount = format.channelCount;
    auto* stream = new Stream(streamFormat);
    state->stream = stream;
    if (endpoint->openMode() == QIODevice::NotOpen)
        endpoint->open(mode == Input ? QIODevice::WriteOnly : QIODevice::ReadOnly);

    state->thread = QThread::create([state]() { runPcm(*state); });
    state->thread->setObjectName("ALSA " + id);
    state->handle = pcm.release();

    connect(
        stream, &Stream::closeMe, this,
        [state, endpoint, stream]() {
            state->stopping.store(true, std::memory_order_release);
            if (state->thread) {
                state->thread->wait();
                delete state->thread;
                state->thread = nullptr;
            }
            if (state->handle) {
                snd_pcm_drop(state->handle);
                snd_pcm_close(state->handle);
                state->handle = nullptr;
            }
            if (endpoint->isOpen())
                endpoint->close();
            stream->deleteLater();
        },
        Qt::DirectConnection);
    connect(this, &AlsaPlugin::stopStreams, stream, &Stream::close, Qt::DirectConnection);

    state->thread->start(QThread::TimeCriticalPriority);
    return stream;
}

} // namespace audio
