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

#include <initguid.h>
#include "wasapi.h"
#include "wasapiinputtiming.h"
#include "audio/inputdevice.h"
#include <algorithm>
#include <cmath>
#include <vector>
#include <comdef.h>
#include <Audioclient.h>
#include <endpointvolume.h>
#include <functiondiscoverykeys.h>
#include <avrt.h>
#include <QThread>
#include <atomic>
#include <mutex>
#include <cstring>
#include <memory>

namespace audio
{

bool checkStatus(HRESULT result, QString message = "", std::list<HRESULT> goodStatuses = {S_OK});
#define checkCall(foo, returnval, message)                                                                             \
    if (!checkStatus(foo, QString(message) + " " + QString::number(__LINE__))) {                                       \
        return returnval;                                                                                              \
    };

#define checkEnumerator(returnval)                                                                                     \
    if (!m_enumerator) {                                                                                               \
        qCritical() << "no enumerator";                                                                                \
        return returnval;                                                                                              \
    };

ComScope::ComScope(DWORD model)
{
    const auto result = CoInitializeEx(nullptr, model);
    m_uninitialize = SUCCEEDED(result);
    m_usable = m_uninitialize || result == RPC_E_CHANGED_MODE;
}

ComScope::~ComScope()
{
    if (m_uninitialize)
        CoUninitialize();
}

// Device add/remove/state/default notifications arrive on system threads; the plugin
// signal is delivered to its receivers through queued connections.
class WasapiNotificationClient final : public IMMNotificationClient
{
public:
    explicit WasapiNotificationClient(WasapiPlugin* plugin) : m_plugin(plugin) {}

    void detach()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_plugin = nullptr;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_references; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const auto references = --m_references;
        if (references == 0)
            delete this;
        return references;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override
    {
        if (!object)
            return E_POINTER;
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IMMNotificationClient)) {
            *object = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return changed(); }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return changed(); }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return changed(); }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow, ERole, LPCWSTR) override { return changed(); }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

private:
    HRESULT changed()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_plugin)
            emit m_plugin->deviceListChanged();
        return S_OK;
    }

    std::atomic<ULONG> m_references{1};
    std::mutex m_mutex;
    WasapiPlugin* m_plugin;
};

// Endpoint volume changes arrive on system threads, like device notifications.
class WasapiVolumeCallback final : public IAudioEndpointVolumeCallback
{
public:
    explicit WasapiVolumeCallback(WasapiPlugin* plugin) : m_plugin(plugin) {}

    void detach()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_plugin = nullptr;
    }

    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_references; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const auto references = --m_references;
        if (references == 0)
            delete this;
        return references;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override
    {
        if (!object)
            return E_POINTER;
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IAudioEndpointVolumeCallback)) {
            *object = static_cast<IAudioEndpointVolumeCallback*>(this);
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }

    HRESULT STDMETHODCALLTYPE OnNotify(PAUDIO_VOLUME_NOTIFICATION_DATA) override
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_plugin)
            emit m_plugin->inputGainChanged();
        return S_OK;
    }

private:
    std::atomic<ULONG> m_references{1};
    std::mutex m_mutex;
    WasapiPlugin* m_plugin;
};

namespace
{

template <typename T> void releaseCom(T*& object)
{
    if (object) {
        object->Release();
        object = nullptr;
    }
}

struct CoTaskString {
    ~CoTaskString() { CoTaskMemFree(value); }
    LPWSTR value = nullptr;
};

struct PropVariant {
    PropVariant() { PropVariantInit(&value); }
    ~PropVariant() { PropVariantClear(&value); }
    PROPVARIANT value;
};

struct WasapiDeviceRecord {
    QString id;
    QString name;
    EDataFlow flow = eAll;
    unsigned int sampleRate = 0;
    unsigned int channels = 0;
};

// Returns false for a device that cannot be described; enumeration skips it.
bool describeDevice(IMMDevice* device, WasapiDeviceRecord& record)
{
    CoTaskString id;
    if (!checkStatus(device->GetId(&id.value), "GetId") || !id.value)
        return false;
    record.id = QString::fromWCharArray(id.value);

    IMMEndpoint* endpoint = nullptr;
    if (!checkStatus(device->QueryInterface(__uuidof(IMMEndpoint), reinterpret_cast<void**>(&endpoint)), "IMMEndpoint"))
        return false;
    const bool flowKnown = checkStatus(endpoint->GetDataFlow(&record.flow), "GetDataFlow");
    endpoint->Release();
    if (!flowKnown)
        return false;

    IPropertyStore* properties = nullptr;
    if (!checkStatus(device->OpenPropertyStore(STGM_READ, &properties), "OpenPropertyStore"))
        return false;
    {
        // PKEY_Device_FriendlyName, spelled out because not every toolchain exports it.
        static const PROPERTYKEY friendlyNameKey = {
            {0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};
        PropVariant name;
        if (SUCCEEDED(properties->GetValue(friendlyNameKey, &name.value)) && name.value.vt == VT_LPWSTR &&
            name.value.pwszVal)
            record.name = QString::fromWCharArray(name.value.pwszVal);
    }
    {
        PropVariant format;
        if (SUCCEEDED(properties->GetValue(PKEY_AudioEngine_DeviceFormat, &format.value)) &&
            format.value.vt == VT_BLOB && format.value.blob.pBlobData &&
            format.value.blob.cbSize >= sizeof(WAVEFORMATEX)) {
            const auto* waveFormat = reinterpret_cast<const WAVEFORMATEX*>(format.value.blob.pBlobData);
            record.sampleRate = waveFormat->nSamplesPerSec;
            record.channels = waveFormat->nChannels;
        }
    }
    properties->Release();
    if (record.name.isEmpty())
        record.name = record.id;
    return true;
}

} // namespace

WasapiPlugin::WasapiPlugin() : m_com(COINIT_APARTMENTTHREADED)
{
    if (!checkStatus(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                                      reinterpret_cast<LPVOID*>(&m_enumerator)),
                     "CoCreateInstance"))
        return;
    m_notifications = new WasapiNotificationClient(this);
    if (!checkStatus(m_enumerator->RegisterEndpointNotificationCallback(m_notifications),
                     "RegisterEndpointNotificationCallback"))
        releaseCom(m_notifications);
}

WasapiPlugin::~WasapiPlugin()
{
    emit stopStreams(QPrivateSignal{});
    {
        std::lock_guard<std::mutex> lock(m_volumeMutex);
        if (m_volumeCallback)
            m_volumeCallback->detach();
        for (auto& entry : m_volumes) {
            entry.second->UnregisterControlChangeNotify(m_volumeCallback);
            releaseCom(entry.second);
        }
        m_volumes.clear();
        releaseCom(m_volumeCallback);
    }
    if (m_notifications) {
        m_notifications->detach();
        if (m_enumerator)
            m_enumerator->UnregisterEndpointNotificationCallback(m_notifications);
        releaseCom(m_notifications);
    }
    releaseCom(m_enumerator);
}

QString WasapiPlugin::name() const
{
    return "WASAPI";
}

DeviceInfo::List WasapiPlugin::getDeviceInfoList() const
{
    checkEnumerator({});
    ComScope com(COINIT_APARTMENTTHREADED);
    UINT count = 0;
    DeviceInfo::List list = {};
    IMMDeviceCollection* devices = nullptr;

    checkCall(m_enumerator->EnumAudioEndpoints(EDataFlow::eAll, DEVICE_STATE_ACTIVE, &devices), list,
              "EnumAudioEndpoints");

    if (!checkStatus(devices->GetCount(&count), "GetCount"))
        count = 0;

    for (UINT i = 0; i < count; ++i) {
        IMMDevice* device = nullptr;
        if (!checkStatus(devices->Item(i, &device), "Item"))
            continue;
        WasapiDeviceRecord record;
        const bool described = describeDevice(device, record);
        device->Release();
        if (!described)
            continue;

        DeviceInfo info(record.id, name());
        if (list.indexOf(info) != -1) {
            continue;
        }
        info.setName(record.name);
        info.setDefaultSampleRate(record.sampleRate);

        QStringList channelNames = {};
        channelNames.reserve(record.channels);
        for (UINT currentChannel = 1; currentChannel <= record.channels; ++currentChannel) {
            channelNames.push_back(QString::number(currentChannel));
        }
        switch (record.flow) {
        case EDataFlow::eRender:
            info.setOutputChannels(channelNames);
            break;
        case EDataFlow::eCapture:
            info.setInputChannels(channelNames);
            break;
        default:;
        }
        list.push_back(info);
    }
    devices->Release();
    return list;
}

DeviceInfo::Id WasapiPlugin::defaultDeviceId(const Plugin::Direction& mode) const
{
    checkEnumerator({});
    ComScope com(COINIT_APARTMENTTHREADED);
    IMMDevice* device = nullptr;
    CoTaskString deviceID;
    EDataFlow flow = (mode == Direction::Input ? eCapture : eRender);

    checkCall(m_enumerator->GetDefaultAudioEndpoint(flow, ERole::eMultimedia, &device), {}, "GetDefaultAudioEndpoint");

    const bool found = checkStatus(device->GetId(&deviceID.value), "GetId") && deviceID.value;
    device->Release();
    return found ? QString::fromWCharArray(deviceID.value) : DeviceInfo::Id();
}

Format WasapiPlugin::deviceFormat(const DeviceInfo::Id& id, const Plugin::Direction& mode) const
{
    checkEnumerator({});
    auto list = getDeviceInfoList();
    auto it = std::find_if(list.begin(), list.end(), [&id](auto& e) { return e.id() == id; });

    if (it == list.end()) {
        return {};
    }
    auto device = *it;
    const auto channelCount = static_cast<unsigned int>(mode == Direction::Input ? device.inputChannels().count()
                                                                                 : device.outputChannels().count());

    return {device.defaultSampleRate(), channelCount};
}

QJsonObject WasapiPlugin::inputGain(const DeviceInfo::Id& id, int channel) const
{
    checkEnumerator({});
    if (id.isEmpty() || channel < 0)
        return {};
    ComScope com(COINIT_APARTMENTTHREADED);
    std::lock_guard<std::mutex> lock(m_volumeMutex);
    auto& volume = m_volumes[id];
    if (!volume) {
        IMMDevice* device = nullptr;
        const auto deviceId = id.toStdWString();
        if (FAILED(m_enumerator->GetDevice(deviceId.c_str(), &device))) {
            m_volumes.erase(id);
            return {};
        }
        const auto activated =
            device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&volume));
        device->Release();
        if (FAILED(activated) || !volume) {
            m_volumes.erase(id);
            return {};
        }
        if (!m_volumeCallback)
            m_volumeCallback = new WasapiVolumeCallback(const_cast<WasapiPlugin*>(this));
        volume->RegisterControlChangeNotify(m_volumeCallback);
    }

    // Shared-mode capture always receives the endpoint volume, applied in hardware or by the
    // audio engine. A channel level already includes the master level, so only one is reported.
    float decibels = 0;
    UINT channels = 0;
    if (SUCCEEDED(volume->GetChannelCount(&channels)) && UINT(channel) < channels) {
        if (SUCCEEDED(volume->GetChannelVolumeLevel(UINT(channel), &decibels)) && std::isfinite(decibels))
            return {{QStringLiteral("channel"), double(decibels)}};
        return {};
    }
    if (SUCCEEDED(volume->GetMasterVolumeLevel(&decibels)) && std::isfinite(decibels))
        return {{QStringLiteral("device"), double(decibels)}};
    return {};
}

InputGainControl WasapiPlugin::inputGainControl(const DeviceInfo::Id& id, int channel) const
{
    checkEnumerator({});
    if (id.isEmpty() || channel < 0)
        return {};
    // Ensure the endpoint volume is cached and subscribed via inputGain().
    if (inputGain(id, channel).isEmpty())
        return {};
    ComScope com(COINIT_APARTMENTTHREADED);
    std::lock_guard<std::mutex> lock(m_volumeMutex);
    const auto it = m_volumes.find(id);
    if (it == m_volumes.end() || !it->second)
        return {};
    auto* volume = it->second;
    float minDb = 0.f, maxDb = 0.f, incDb = 0.f;
    if (FAILED(volume->GetVolumeRange(&minDb, &maxDb, &incDb)) || !std::isfinite(minDb) || !std::isfinite(maxDb) ||
        maxDb <= minDb)
        return {};
    float current = 0.f;
    UINT channels = 0;
    bool hasValue = false;
    if (SUCCEEDED(volume->GetChannelCount(&channels)) && UINT(channel) < channels)
        hasValue = SUCCEEDED(volume->GetChannelVolumeLevel(UINT(channel), &current)) && std::isfinite(current);
    else
        hasValue = SUCCEEDED(volume->GetMasterVolumeLevel(&current)) && std::isfinite(current);
    if (!hasValue)
        return {};
    const double step = std::isfinite(incDb) && incDb >= 0.1f ? double(incDb) : 0.5;
    return {true, double(current), double(minDb), double(maxDb), step, 1, QStringLiteral("dB")};
}

bool WasapiPlugin::setInputGain(const DeviceInfo::Id& id, int channel, double value)
{
    checkEnumerator(false);
    if (id.isEmpty() || channel < 0 || !std::isfinite(value))
        return false;
    if (inputGain(id, channel).isEmpty())
        return false;
    ComScope com(COINIT_APARTMENTTHREADED);
    std::lock_guard<std::mutex> lock(m_volumeMutex);
    const auto it = m_volumes.find(id);
    if (it == m_volumes.end() || !it->second)
        return false;
    auto* volume = it->second;
    float minDb = 0.f, maxDb = 0.f, incDb = 0.f;
    if (FAILED(volume->GetVolumeRange(&minDb, &maxDb, &incDb)) || maxDb <= minDb)
        return false;
    const float clamped = static_cast<float>(std::clamp(value, double(minDb), double(maxDb)));
    UINT channels = 0;
    HRESULT hr = E_FAIL;
    if (SUCCEEDED(volume->GetChannelCount(&channels)) && UINT(channel) < channels)
        hr = volume->SetChannelVolumeLevel(UINT(channel), clamped, nullptr);
    else
        hr = volume->SetMasterVolumeLevel(clamped, nullptr);
    if (SUCCEEDED(hr)) {
        emit inputGainChanged();
        return true;
    }
    return false;
}

QDebug operator<<(QDebug dbg, const WAVEFORMATEX& format)
{
    dbg.nospace() << "\nWAVEFORMATEX: {"
                  << "nChannels: " << format.nChannels << " "
                  << "nAvgBytesPerSec: " << format.nAvgBytesPerSec << " "
                  << "nBlockAlign: " << format.nBlockAlign << " "
                  << "nSamplesPerSec: " << format.nSamplesPerSec << " "
                  << "wBitsPerSample: " << format.wBitsPerSample << " "
                  << "wFormatTag: " << format.wFormatTag << " "
                  << "cbSize: " << format.cbSize << " "
                  << "} \n";

    return dbg.maybeSpace();
}

QDebug operator<<(QDebug dbg, const _GUID& guid)
{
    dbg.nospace() << "{" << guid.Data1 << ":" << guid.Data2 << ":" << guid.Data3 << ":" << guid.Data4[0]
                  << guid.Data4[1] << guid.Data4[2] << guid.Data4[3] << guid.Data4[4] << guid.Data4[5] << guid.Data4[6]
                  << guid.Data4[7] << "}";

    return dbg.maybeSpace();
}
namespace
{

constexpr DWORD WasapiStallTimeoutMs = 2000;

// Owns every native object of one open stream; released once, after the audio thread joined.
struct WasapiStreamState {
    ~WasapiStreamState()
    {
        releaseCom(capture);
        releaseCom(render);
        releaseCom(client);
        if (event)
            CloseHandle(event);
    }

    IAudioClient* client = nullptr;
    IAudioCaptureClient* capture = nullptr;
    IAudioRenderClient* render = nullptr;
    HANDLE event = nullptr;
    QThread* thread = nullptr;
    QIODevice* endpoint = nullptr;
    Stream* stream = nullptr;
    UINT32 bufferFrames = 0;
    // The client always runs with the mix-format channel count; the stream exposes the
    // first `channels` of them so Windows never up- or down-mixes measurement signals.
    unsigned int deviceChannels = 0;
    unsigned int channels = 0;
    std::vector<float> scratch;
    std::atomic<bool> stopping{false};
};

bool isFloat32(const WAVEFORMATEX* format)
{
    if (format->wBitsPerSample != 32)
        return false;
    if (format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT)
        return true;
    return format->wFormatTag == WAVE_FORMAT_EXTENSIBLE && format->cbSize >= 22 &&
           reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(format)->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
}

// Float32 at the mix-format channel count, rate and speaker mask.
WAVEFORMATEXTENSIBLE float32MixFormat(const WAVEFORMATEX* mix)
{
    WAVEFORMATEXTENSIBLE format{};
    format.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    format.Format.nChannels = mix->nChannels;
    format.Format.nSamplesPerSec = mix->nSamplesPerSec;
    format.Format.wBitsPerSample = 32;
    format.Format.nBlockAlign = WORD(mix->nChannels * sizeof(float));
    format.Format.nAvgBytesPerSec = format.Format.nBlockAlign * mix->nSamplesPerSec;
    format.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    format.Samples.wValidBitsPerSample = 32;
    format.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    if (mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mix->cbSize >= 22)
        format.dwChannelMask = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(mix)->dwChannelMask;
    else
        format.dwChannelMask = mix->nChannels == 1   ? SPEAKER_FRONT_CENTER
                               : mix->nChannels == 2 ? (SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT)
                                                     : 0;
    return format;
}

void reportStreamLoss(WasapiStreamState& state, const char* reason, HRESULT result)
{
    if (state.stopping.load(std::memory_order_acquire))
        return;
    qWarning() << "WASAPI stream lost:" << reason << Qt::hex << result;
    QMetaObject::invokeMethod(state.stream, [stream = state.stream]() { stream->close(); }, Qt::QueuedConnection);
}

void runCapture(WasapiStreamState& state)
{
    auto* input = qobject_cast<InputDevice*>(state.endpoint);
    const auto frameBytes = qint64(state.channels * sizeof(float));
    while (!state.stopping.load(std::memory_order_acquire)) {
        const auto wait = WaitForSingleObject(state.event, WasapiStallTimeoutMs);
        if (state.stopping.load(std::memory_order_acquire))
            return;
        if (wait != WAIT_OBJECT_0) {
            reportStreamLoss(state, "no capture event within the stall timeout", HRESULT(wait));
            return;
        }
        while (!state.stopping.load(std::memory_order_acquire)) {
            UINT32 frames = 0;
            HRESULT result = state.capture->GetNextPacketSize(&frames);
            if (FAILED(result)) {
                reportStreamLoss(state, "GetNextPacketSize failed", result);
                return;
            }
            if (frames == 0)
                break;
            BYTE* data = nullptr;
            DWORD flags = 0;
            UINT64 devicePosition = 0, qpc100ns = 0;
            result = state.capture->GetBuffer(&data, &frames, &flags, &devicePosition, &qpc100ns);
            if (FAILED(result)) {
                reportStreamLoss(state, "GetBuffer failed", result);
                return;
            }
            const bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0;
            if (frames > state.bufferFrames || (!silent && frames != 0 && !data)) {
                state.capture->ReleaseBuffer(frames);
                reportStreamLoss(state, "invalid capture packet size or missing sample buffer", E_UNEXPECTED);
                return;
            }
            if (frames != 0) {
                const auto timing =
                    wasapiInputTiming(devicePosition, qpc100ns, (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) != 0,
                                      (flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR) != 0);
                const char* bytes = reinterpret_cast<const char*>(data);
                if (silent) {
                    std::fill_n(state.scratch.begin(), std::size_t(frames) * state.channels, 0.f);
                    bytes = reinterpret_cast<const char*>(state.scratch.data());
                } else if (state.channels != state.deviceChannels) {
                    const auto* source = reinterpret_cast<const float*>(data);
                    for (UINT32 frame = 0; frame < frames; ++frame) {
                        std::copy_n(source + std::size_t(frame) * state.deviceChannels, state.channels,
                                    state.scratch.data() + std::size_t(frame) * state.channels);
                    }
                    bytes = reinterpret_cast<const char*>(state.scratch.data());
                }
                const auto size = qint64(frames) * frameBytes;
                if (input)
                    input->writePacket(bytes, size, timing);
                else if (state.endpoint->isWritable())
                    state.endpoint->write(bytes, size);
            }
            result = state.capture->ReleaseBuffer(frames);
            if (FAILED(result)) {
                reportStreamLoss(state, "ReleaseBuffer failed", result);
                return;
            }
        }
    }
}

void runRender(WasapiStreamState& state)
{
    const auto deviceFrameBytes = std::size_t(state.deviceChannels * sizeof(float));
    const auto frameBytes = qint64(state.channels * sizeof(float));
    while (!state.stopping.load(std::memory_order_acquire)) {
        const auto wait = WaitForSingleObject(state.event, WasapiStallTimeoutMs);
        if (state.stopping.load(std::memory_order_acquire))
            return;
        if (wait != WAIT_OBJECT_0) {
            reportStreamLoss(state, "no render event within the stall timeout", HRESULT(wait));
            return;
        }
        UINT32 padding = 0;
        HRESULT result = state.client->GetCurrentPadding(&padding);
        if (FAILED(result) || padding > state.bufferFrames) {
            reportStreamLoss(state, "GetCurrentPadding failed", FAILED(result) ? result : E_UNEXPECTED);
            return;
        }
        const UINT32 frames = state.bufferFrames - padding;
        if (frames == 0)
            continue;
        BYTE* data = nullptr;
        result = state.render->GetBuffer(frames, &data);
        if (FAILED(result)) {
            reportStreamLoss(state, "GetBuffer failed", result);
            return;
        }
        std::memset(data, 0, frames * deviceFrameBytes);
        if (state.channels == state.deviceChannels) {
            if (state.endpoint->isReadable())
                state.endpoint->read(reinterpret_cast<char*>(data), qint64(frames) * frameBytes);
        } else {
            std::fill_n(state.scratch.begin(), std::size_t(frames) * state.channels, 0.f);
            if (state.endpoint->isReadable())
                state.endpoint->read(reinterpret_cast<char*>(state.scratch.data()), qint64(frames) * frameBytes);
            auto* target = reinterpret_cast<float*>(data);
            for (UINT32 frame = 0; frame < frames; ++frame) {
                std::copy_n(state.scratch.data() + std::size_t(frame) * state.channels, state.channels,
                            target + std::size_t(frame) * state.deviceChannels);
            }
        }
        result = state.render->ReleaseBuffer(frames, 0);
        if (FAILED(result)) {
            reportStreamLoss(state, "ReleaseBuffer failed", result);
            return;
        }
    }
}

} // namespace

Stream* WasapiPlugin::open(const DeviceInfo::Id& id, const Plugin::Direction& mode, const Format& format,
                           QIODevice* endpoint)
{
    checkEnumerator({});
    if (!endpoint)
        return nullptr;
    ComScope com(COINIT_APARTMENTTHREADED);
    auto state = std::make_shared<WasapiStreamState>();
    state->endpoint = endpoint;
    state->event = CreateEvent(nullptr, false, false, nullptr);
    if (!state->event) {
        qCritical() << "can't start stream without event handle";
        return nullptr;
    }

    IMMDevice* device = nullptr;
    const auto deviceId = id.toStdWString();
    checkCall(m_enumerator->GetDevice(deviceId.c_str(), &device), nullptr, "GetDevice");
    const auto activated =
        device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&state->client));
    device->Release();
    checkCall(activated, nullptr, "Activate IAudioClient");

    WAVEFORMATEX* mixFormat = nullptr;
    checkCall(state->client->GetMixFormat(&mixFormat), nullptr, "GetMixFormat");
    const auto waveFormat = float32MixFormat(mixFormat);
    const bool convert = !isFloat32(mixFormat);
    CoTaskMemFree(mixFormat);

    state->deviceChannels = waveFormat.Format.nChannels;
    state->channels = format.channelCount ? format.channelCount : state->deviceChannels;
    if (state->deviceChannels == 0 || state->channels > state->deviceChannels) {
        qCritical() << "WASAPI device" << id << "mixes" << state->deviceChannels << "channels; refusing"
                    << state->channels << "to avoid an implicit channel matrix";
        return nullptr;
    }
    Format streamFormat;
    streamFormat.sampleRate = waveFormat.Format.nSamplesPerSec;
    streamFormat.channelCount = state->channels;

    REFERENCE_TIME defaultPeriod;
    checkCall(state->client->GetDevicePeriod(&defaultPeriod, nullptr), nullptr, "GetDevicePeriod");

    // Only the sample format may be converted; channel count and rate equal the mix format.
    const DWORD streamFlags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | (convert ? AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM : 0);
    checkCall(state->client->Initialize(AUDCLNT_SHAREMODE_SHARED, streamFlags, defaultPeriod * 10, 0,
                                        &waveFormat.Format, nullptr),
              nullptr, "Initialize audio client");
    checkCall(state->client->SetEventHandle(state->event), nullptr, "SetEventHandle");
    checkCall(state->client->GetBufferSize(&state->bufferFrames), nullptr, "GetBufferSize");
    state->scratch.resize(std::size_t(state->bufferFrames) * state->channels);

    switch (mode) {
    case Output:
        checkCall(state->client->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&state->render)),
                  nullptr, "GetService IAudioRenderClient");
        if ((endpoint->openMode() == QIODevice::NotOpen && !endpoint->open(QIODevice::ReadOnly)) ||
            !endpoint->isReadable()) {
            qCritical() << "Cannot open the WASAPI output endpoint for reading";
            return nullptr;
        }
        break;
    case Input:
        checkCall(state->client->GetService(__uuidof(IAudioCaptureClient), reinterpret_cast<void**>(&state->capture)),
                  nullptr, "GetService IAudioCaptureClient");
        if (endpoint->openMode() == QIODevice::NotOpen)
            endpoint->open(QIODevice::WriteOnly);
        break;
    }
    if (!checkStatus(state->client->Start(), "start client")) {
        endpoint->close();
        return nullptr;
    }

    auto* stream = new Stream(streamFormat);
    state->stream = stream;
    state->thread = QThread::create([state, mode]() {
        ComScope threadCom(COINIT_MULTITHREADED);
        DWORD taskIndex = 0;
        const HANDLE task = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIndex);
        if (!task)
            qWarning() << "AvSetMmThreadCharacteristicsW failed" << GetLastError();
        if (mode == Input)
            runCapture(*state);
        else
            runRender(*state);
        checkStatus(state->client->Stop(), "stop client");
        if (task)
            AvRevertMmThreadCharacteristics(task);
    });
    state->thread->setObjectName("WASAPI " + id);

    connect(
        stream, &Stream::closeMe, this,
        [state, endpoint, stream]() {
            state->stopping.store(true, std::memory_order_release);
            if (state->thread) {
                SetEvent(state->event);
                state->thread->wait();
                delete state->thread;
                state->thread = nullptr;
            }
            releaseCom(state->capture);
            releaseCom(state->render);
            releaseCom(state->client);
            if (endpoint->isOpen())
                endpoint->close();
            stream->deleteLater();
        },
        Qt::DirectConnection);
    connect(this, &WasapiPlugin::stopStreams, stream, &Stream::close, Qt::DirectConnection);

    state->thread->start(QThread::TimeCriticalPriority);
    return stream;
}

bool checkStatus(HRESULT result, QString message, std::list<HRESULT> goodStatuses)
{
    if (std::find(goodStatuses.begin(), goodStatuses.end(), result) != goodStatuses.end()) {
        return true;
    }

    _com_error error(result);
    LPCTSTR errorMessage = error.ErrorMessage();
    static const QMap<HRESULT, QString> errorDesc = {
        {AUDCLNT_E_ALREADY_INITIALIZED, "AUDCLNT_E_ALREADY_INITIALIZED"},
        {AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED, "AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED"},
        {AUDCLNT_E_BUFFER_SIZE_ERROR, "AUDCLNT_E_BUFFER_SIZE_ERROR"},
        {AUDCLNT_E_CPUUSAGE_EXCEEDED, "AUDCLNT_E_CPUUSAGE_EXCEEDED"},
        {AUDCLNT_E_DEVICE_INVALIDATED, "AUDCLNT_E_DEVICE_INVALIDATED"},
        {AUDCLNT_E_DEVICE_IN_USE, "AUDCLNT_E_DEVICE_IN_USE"},
        {AUDCLNT_E_ENDPOINT_CREATE_FAILED, "AUDCLNT_E_ENDPOINT_CREATE_FAILED"},
        {AUDCLNT_E_INVALID_DEVICE_PERIOD, "AUDCLNT_E_INVALID_DEVICE_PERIOD"},
        {AUDCLNT_E_UNSUPPORTED_FORMAT, "AUDCLNT_E_UNSUPPORTED_FORMAT"},
        {AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED, "AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED"},
        {AUDCLNT_E_BUFDURATION_PERIOD_NOT_EQUAL, "AUDCLNT_E_BUFDURATION_PERIOD_NOT_EQUAL"},
        {AUDCLNT_E_SERVICE_NOT_RUNNING, "AUDCLNT_E_SERVICE_NOT_RUNNING"},
        {E_INVALIDARG, "E_INVALIDARG"}};
    qDebug() << message << Qt::hex << result << QString::fromWCharArray(errorMessage)
             << errorDesc.value(result, "unknown");

    return false;
}

} // namespace audio
