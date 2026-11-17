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
#include "coreaudio.h"
#include "coreaudiotiming.h"
#include "../../inputdevice.h"
#include <cstdlib>
#include <cmath>
#include <algorithm>
#include <AudioToolbox/AudioToolbox.h>
#include <Block.h>
#include <dispatch/dispatch.h>
#include <QtCore>
#include <cstring>
#include <memory>

template <typename T> struct malloc_guard {
    malloc_guard()
    {
    }

    malloc_guard(const size_t &size)
    {
        setSize(size);
    }

    ~malloc_guard()
    {
        std::free(data);
    }

    void setSize(const size_t &size)
    {
        data = reinterpret_cast<T *>(std::malloc(size));
    }

    T *operator->()
    {
        return data;
    }

    T *data = nullptr;
};

namespace audio {

bool checkStatus(OSStatus status, QString message = "", std::list<OSStatus> goodStatuses = {noErr});

namespace {

struct CoreAudioStreamContext
{
    QIODevice *endpoint = nullptr;
    QObject *owner = nullptr;
    Stream *stream = nullptr;
    AudioObjectID device = kAudioObjectUnknown;
    CoreAudioUtcClock clock;
    std::atomic<bool> closing{false};
    dispatch_queue_t listenerQueue = nullptr;
    AudioObjectPropertyListenerBlock aliveListener = nullptr;
};

const AudioObjectPropertyAddress DeviceIsAliveAddress{
    kAudioDevicePropertyDeviceIsAlive, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};

// Reports device loss once, through the regular stream close path.
void reportDeviceLoss(CoreAudioStreamContext &context, const char *reason)
{
    if (context.closing.exchange(true))
        return;
    qWarning() << "CoreAudio stream lost:" << reason << "device" << context.device;
    // Posted to the plugin: closing deletes the stream, which must not happen inside its own event.
    QMetaObject::invokeMethod(context.owner, [stream = QPointer<Stream>(context.stream)]() {
        if (stream)
            stream->close();
    }, Qt::QueuedConnection);
}

bool deviceAlive(AudioObjectID device)
{
    UInt32 alive = 0;
    UInt32 size = sizeof(alive);
    return AudioObjectGetPropertyData(device, &DeviceIsAliveAddress, 0, nullptr, &size, &alive) == noErr && alive;
}

QString audioObjectString(AudioObjectID object, AudioObjectPropertySelector selector, AudioObjectPropertyScope scope,
                   AudioObjectPropertyElement element)
{
    const AudioObjectPropertyAddress address{selector, scope, element};
    if (!AudioObjectHasProperty(object, &address))
        return {};
    CFStringRef value = nullptr;
    UInt32 size = sizeof(value);
    if (AudioObjectGetPropertyData(object, &address, 0, nullptr, &size, &value) != noErr || !value)
        return {};
    const auto result = QString::fromCFString(value);
    CFRelease(value);
    return result;
}

QString deviceUid(AudioObjectID device)
{
    CFStringRef uid = nullptr;
    UInt32 size = sizeof(uid);
    const AudioObjectPropertyAddress address{
        kAudioDevicePropertyDeviceUID, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    if (!checkStatus(AudioObjectGetPropertyData(device, &address, 0, nullptr, &size, &uid),
                     "read device UID") || !uid)
        return {};
    const auto result = QString::fromCFString(uid);
    CFRelease(uid);
    return result;
}

} // namespace

# define checkCall(foo, returnval, message) \
    if (!checkStatus(foo, message)) {\
    return returnval;\
};

static OSStatus audioObjectListener(AudioObjectID object, UInt32 count,
                                    const AudioObjectPropertyAddress *addresses, void *inClientData)
{
    auto plugin = reinterpret_cast<CoreaudioPlugin *>(inClientData);
    bool inputGainChange = false;
    for (UInt32 index = 0; index < count; ++index) {
        const auto &address = addresses[index];
        if ((address.mSelector == kAudioDevicePropertyVolumeDecibels ||
             address.mSelector == kAudioDevicePropertyVolumeRangeDecibels) &&
            address.mScope == kAudioObjectPropertyScopeInput) {
            inputGainChange = true;
            const int channel = address.mElement == kAudioObjectPropertyElementMain ? -1 :
                                static_cast<int>(address.mElement) - 1;
            emit plugin->inputGainChanged(QString::number(object), channel);
        }
    }
    if (!inputGainChange)
        emit plugin->deviceListChanged();
    return noErr;
};

CoreaudioPlugin::CoreaudioPlugin() : Plugin()
{
    AudioObjectPropertyAddress propertyAddress = {
        kAudioHardwarePropertyDevices,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain
    };
    AudioObjectAddPropertyListener(kAudioObjectSystemObject, &propertyAddress, &audioObjectListener, this);
}

CoreaudioPlugin::~CoreaudioPlugin()
{
    emit stopStreams(QPrivateSignal {});
    const AudioObjectPropertyAddress devicesAddress = {
        kAudioHardwarePropertyDevices,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain
    };
    AudioObjectRemovePropertyListener(kAudioObjectSystemObject, &devicesAddress, &audioObjectListener, this);
    std::lock_guard<std::mutex> lock(m_listenerMutex);
    while (!m_listenerDeviceUids.empty())
        removeDeviceListenersLocked(m_listenerDeviceUids.begin()->first);
    for (const auto &[device, selector, scope, element] : m_listeners) {
        const AudioObjectPropertyAddress address{selector, scope, element};
        // Fails harmlessly for devices that disappeared meanwhile.
        AudioObjectRemovePropertyListener(device, &address, &audioObjectListener, this);
    }
    m_listeners.clear();
}

bool CoreaudioPlugin::watchDeviceProperty(AudioObjectID device, const AudioObjectPropertyAddress &address) const
{
    const auto currentUid = deviceUid(device);
    std::lock_guard<std::mutex> lock(m_listenerMutex);
    const auto knownDevice = m_listenerDeviceUids.find(device);
    if (knownDevice != m_listenerDeviceUids.end() && !currentUid.isEmpty() &&
        knownDevice->second != currentUid)
        removeDeviceListenersLocked(device);

    const ListenerKey key{device, address.mSelector, address.mScope, address.mElement};
    if (m_listeners.count(key))
        return true;
    if (AudioObjectAddPropertyListener(device, &address, &audioObjectListener,
                                       const_cast<CoreaudioPlugin *>(this)) == noErr) {
        m_listeners.insert(key);
        const auto registeredDevice = m_listenerDeviceUids.find(device);
        if (registeredDevice == m_listenerDeviceUids.end())
            m_listenerDeviceUids.emplace(device, currentUid);
        else if (!currentUid.isEmpty())
            registeredDevice->second = currentUid;
        return true;
    }
    return false;
}

void CoreaudioPlugin::removeDeviceListenersLocked(AudioObjectID device) const
{
    for (auto listener = m_listeners.begin(); listener != m_listeners.end();) {
        if (std::get<0>(*listener) != device) {
            ++listener;
            continue;
        }
        const AudioObjectPropertyAddress address{std::get<1>(*listener), std::get<2>(*listener),
                                                 std::get<3>(*listener)};
        AudioObjectRemovePropertyListener(device, &address, &audioObjectListener,
                                          const_cast<CoreaudioPlugin *>(this));
        listener = m_listeners.erase(listener);
    }
    m_listenerDeviceUids.erase(device);
}

void CoreaudioPlugin::reconcileDeviceListeners(const std::vector<AudioObjectID> &devices) const
{
    const std::set<AudioObjectID> present(devices.cbegin(), devices.cend());
    std::vector<AudioObjectID> removed;
    std::lock_guard<std::mutex> lock(m_listenerMutex);
    for (const auto &[device, uid] : m_listenerDeviceUids) {
        if (!present.count(device)) {
            removed.push_back(device);
            continue;
        }
        const auto currentUid = deviceUid(device);
        if (!currentUid.isEmpty() && uid != currentUid)
            removed.push_back(device);
    }
    for (const auto device : removed)
        removeDeviceListenersLocked(device);
}

QString CoreaudioPlugin::name() const
{
    return "CoreAudio";
}

DeviceInfo::List CoreaudioPlugin::getDeviceInfoList() const
{
    DeviceInfo::List list;
    UInt32 propertyDataSize = 0;

    AudioObjectPropertyAddress propertyAddress = {
        kAudioHardwarePropertyDevices,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain
    };

    checkCall(
        AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &propertyAddress, 0, NULL, &propertyDataSize),
        list,
        "kAudioHardwarePropertyDevices Size"
    );

    std::vector<AudioObjectID> deviceIDs;
    deviceIDs.resize(propertyDataSize / sizeof(AudioObjectID));
    checkCall(
        AudioObjectGetPropertyData(kAudioObjectSystemObject, &propertyAddress, 0, NULL, &propertyDataSize, deviceIDs.data()),
        list,
        "kAudioHardwarePropertyDevices Data"
    );
    reconcileDeviceListeners(deviceIDs);

    list.reserve(deviceIDs.size());
    for (auto &deviceID : deviceIDs) {
        const auto deviceName = audioObjectString(deviceID, kAudioObjectPropertyName, kAudioObjectPropertyScopeGlobal,
                                           kAudioObjectPropertyElementMain);
        if (deviceName.isEmpty()) {
            qWarning() << "Skipping CoreAudio device" << deviceID << "without a readable name";
            continue;
        }

        DeviceInfo device(QString::number(deviceID), name());
        device.setName(deviceName);
        device.setDefaultSampleRate(getDeviceDefaultSampleRate(deviceID));
        device.setInputChannels(getDeviceChannelNames(deviceID, Input));
        device.setOutputChannels(getDeviceChannelNames(deviceID, Output));
        list.push_back(device);
    }
    return list;
}

DeviceInfo::Id CoreaudioPlugin::defaultDeviceId(const Plugin::Direction &mode) const
{
    AudioObjectID deviceId = 0;
    UInt32 propertyDataSize = sizeof(deviceId);

    AudioObjectPropertyAddress propertyAddress = {
        (mode == Input ? kAudioHardwarePropertyDefaultInputDevice : kAudioHardwarePropertyDefaultOutputDevice),
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain
    };

    checkCall(
        AudioObjectGetPropertyData(kAudioObjectSystemObject, &propertyAddress, 0, NULL, &propertyDataSize, &deviceId),
        0,
        "Default device data"
    );
    return QString::number(deviceId);
}

QString CoreaudioPlugin::deviceKey(const DeviceInfo::Id &id) const
{
    // AudioObjectIDs are process-local; only the worker boundary uses persistent UIDs.
    return deviceUid(id.toUInt());
}

Format CoreaudioPlugin::deviceFormat(const DeviceInfo::Id &id, const Plugin::Direction &mode) const
{
    return {
        getDeviceDefaultSampleRate(id.toInt()),
        getDeviceChannelCount(id.toInt(), mode)
    };
}

InputGainInfo CoreaudioPlugin::inputGainInfo(const DeviceInfo::Id &id, int channel) const
{
    const auto controls = inputGainInfos(id, channel);
    auto preferred = std::find_if(controls.cbegin(), controls.cend(), [](const auto &info) {
        return !info.shared;
    });
    if (preferred == controls.cend())
        preferred = std::find_if(controls.cbegin(), controls.cend(), [](const auto &info) {
            return info.shared;
        });
    return preferred == controls.cend() ? InputGainInfo{} : *preferred;
}

QList<InputGainInfo> CoreaudioPlugin::inputGainInfos(const DeviceInfo::Id &id, int channel) const
{
    bool idOk = false;
    const auto device = static_cast<AudioObjectID>(id.toUInt(&idOk));
    const auto channelCount = idOk ? getDeviceChannelCount(static_cast<int>(device), Input) : 0;
    if (!device || channel < 0 || static_cast<unsigned int>(channel) >= channelCount)
        return {};

    const auto inspect = [this, device, channel](AudioObjectPropertyElement element, bool shared) {
        InputGainInfo info;
        const AudioObjectPropertyAddress valueAddress{
            kAudioDevicePropertyVolumeDecibels, kAudioObjectPropertyScopeInput, element};
        const AudioObjectPropertyAddress rangeAddress{
            kAudioDevicePropertyVolumeRangeDecibels, kAudioObjectPropertyScopeInput, element};
        if (!AudioObjectHasProperty(device, &valueAddress) ||
            !AudioObjectHasProperty(device, &rangeAddress))
            return info;

        Float32 valueDb = 0.0f;
        UInt32 valueSize = sizeof(valueDb);
        if (AudioObjectGetPropertyData(device, &valueAddress, 0, nullptr, &valueSize, &valueDb) != noErr ||
            !std::isfinite(valueDb))
            return info;

        AudioValueRange range{};
        UInt32 rangeSize = sizeof(range);
        if (AudioObjectGetPropertyData(device, &rangeAddress, 0, nullptr, &rangeSize, &range) != noErr ||
            !std::isfinite(range.mMinimum) || !std::isfinite(range.mMaximum) ||
            range.mMinimum >= range.mMaximum || valueDb < range.mMinimum || valueDb > range.mMaximum)
            return info;

        Boolean settable = false;
        if (AudioObjectIsPropertySettable(device, &valueAddress, &settable) != noErr)
            return info;

        info.available = true;
        info.settable = settable;
        info.shared = shared;
        info.channel = shared ? -1 : channel;
        info.controlType = QStringLiteral("coreaudio-input-volume-control");
        info.minimumDb = range.mMinimum;
        info.maximumDb = range.mMaximum;
        info.valueDb = valueDb;
        info.controlId = shared ? QStringLiteral("input-volume-db:device") :
                                  QStringLiteral("input-volume-db:channel:%1").arg(channel + 1);
        info.observable = watchDeviceProperty(device, valueAddress) &&
                          watchDeviceProperty(device, rangeAddress);
        return info;
    };

    QList<InputGainInfo> controls;
    const auto channelInfo = inspect(static_cast<AudioObjectPropertyElement>(channel + 1), false);
    const auto deviceInfo = inspect(kAudioObjectPropertyElementMain, true);
    if (channelInfo.available)
        controls.append(channelInfo);
    if (deviceInfo.available)
        controls.append(deviceInfo);
    return controls;
}

bool CoreaudioPlugin::setInputGain(const DeviceInfo::Id &id, int channel, double valueDb, QString &error)
{
    error.clear();
    const auto info = inputGainInfo(id, channel);
    if (!info.available || !info.settable || !info.hardwareProven || info.shared ||
        info.channel != channel) {
        error = tr("CoreAudio cannot verify a dedicated physical input gain for this channel.");
        return false;
    }
    if (!std::isfinite(valueDb) || valueDb < info.minimumDb || valueDb > info.maximumDb) {
        error = tr("The requested input gain is outside the CoreAudio device's available range.");
        return false;
    }

    bool idOk = false;
    const auto device = static_cast<AudioObjectID>(id.toUInt(&idOk));
    if (!idOk || !device) {
        error = tr("The selected CoreAudio device is no longer available.");
        return false;
    }
    const auto element = info.shared ? kAudioObjectPropertyElementMain :
                         static_cast<AudioObjectPropertyElement>(channel + 1);
    const AudioObjectPropertyAddress address{
        kAudioDevicePropertyVolumeDecibels, kAudioObjectPropertyScopeInput, element};
    const auto requested = static_cast<Float32>(valueDb);
    const auto status = AudioObjectSetPropertyData(device, &address, 0, nullptr, sizeof(requested), &requested);
    if (status != noErr) {
        error = tr("CoreAudio could not set the input gain (error %1).").arg(status);
        checkStatus(status, "set input gain");
        return false;
    }

    const auto actual = inputGainInfo(id, channel);
    if (!actual.available || actual.controlId != info.controlId) {
        error = tr("CoreAudio changed the input-gain control while applying the setting.");
        return false;
    }
    return true;
}

unsigned int CoreaudioPlugin::getDeviceDefaultSampleRate(const int &deviceID) const
{
    AudioObjectPropertyAddress propertyAddress = {
        kAudioDevicePropertyNominalSampleRate,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain
    };
    UInt32 propertyDataSize = sizeof (Float64);
    Float64 sampleRate;
    checkCall(AudioObjectGetPropertyData(deviceID, &propertyAddress, 0, NULL, &propertyDataSize, &sampleRate),
              48000,
              "getDEviceDefaultSampleRate");

    return sampleRate;
}

unsigned int CoreaudioPlugin::getDeviceChannelCount(const int &deviceID, const Direction &direction) const
{
    AudioObjectPropertyAddress propertyAddress = {
        kAudioDevicePropertyStreamConfiguration,
        (direction == Input ? kAudioObjectPropertyScopeInput : kAudioObjectPropertyScopeOutput),
        kAudioObjectPropertyElementMain
    };
    UInt32 propertyDataSize;
    malloc_guard<AudioBufferList> audioBuffers;

    checkCall(
        AudioObjectGetPropertyDataSize(deviceID, &propertyAddress, 0, NULL, &propertyDataSize),
        0,
        "kAudioDevicePropertyStreamConfiguration Size"
    );

    audioBuffers.setSize(propertyDataSize);
    checkCall(
        AudioObjectGetPropertyData(deviceID, &propertyAddress, 0, NULL, &propertyDataSize, audioBuffers.data),
        0,
        "kAudioDevicePropertyStreamConfiguration Data"
    );

    unsigned int number = 0;
    for (unsigned int i = 0; i < audioBuffers->mNumberBuffers; ++i) {
        number += audioBuffers->mBuffers[i].mNumberChannels;
    }
    watchDeviceProperty(deviceID, propertyAddress);

    return number;
}

QStringList CoreaudioPlugin::getDeviceChannelNames(const int &deviceID, const Direction &direction) const
{
    QStringList list = {};
    const auto scope = (direction == Input ? kAudioObjectPropertyScopeInput : kAudioObjectPropertyScopeOutput);
    auto channels = getDeviceChannelCount(deviceID, direction);
    list.reserve(channels);
    for (UInt32 channelNumber = 1; channelNumber <= channels; ++channelNumber) {
        // Unnamed channels are common; they keep their number instead of truncating the list.
        const auto name = audioObjectString(deviceID, kAudioObjectPropertyElementName, scope, channelNumber);
        list.push_back(name.isEmpty() ? QString::number(channelNumber) : name);
    }
    if (channels)
        watchDeviceProperty(deviceID, {kAudioObjectPropertyElementName, scope, kAudioObjectPropertyElementWildcard});
    return list;
}

Stream *CoreaudioPlugin::open(const DeviceInfo::Id &id, const Plugin::Direction &mode, const Format &format,
                              QIODevice *endpoint)
{
    AudioStreamBasicDescription streamFormat;
    streamFormat.mSampleRate          = format.sampleRate;
    streamFormat.mFormatID            = kAudioFormatLinearPCM;
    streamFormat.mFormatFlags         = kAudioFormatFlagIsFloat;
    streamFormat.mChannelsPerFrame    = format.channelCount;
    streamFormat.mBitsPerChannel      = 32;
    streamFormat.mReserved            = 0;
    streamFormat.mBytesPerFrame       = streamFormat.mChannelsPerFrame * streamFormat.mBitsPerChannel / 8;
    streamFormat.mFramesPerPacket     = 1;
    streamFormat.mBytesPerPacket      = streamFormat.mBytesPerFrame;
    const auto bufferSize       = static_cast<UInt32>(streamFormat.mChannelsPerFrame * 8192 * sizeof(float));

    AudioQueueRef queue;
    AudioQueueBufferRef buffers[3];
    auto context = std::make_shared<CoreAudioStreamContext>();
    context->endpoint = endpoint;
    context->owner = this;
    context->device = AudioObjectID(id.toUInt());

    // Buffers are re-enqueued unconditionally while the queue runs; a closed endpoint
    // must not starve the queue (enqueue during stop/reset is expected and harmless).
    auto outputCallback = [](void *inUserData, AudioQueueRef queue, AudioQueueBufferRef inBuffer) -> void {
        auto *context = static_cast<CoreAudioStreamContext *>(inUserData);
        std::memset(inBuffer->mAudioData, 0, inBuffer->mAudioDataByteSize);
        if (context->endpoint && context->endpoint->isReadable())
            context->endpoint->read(reinterpret_cast<char *>(inBuffer->mAudioData), inBuffer->mAudioDataByteSize);
        checkStatus(AudioQueueEnqueueBuffer(queue, inBuffer, 0, NULL), "AudioQueueEnqueueBuffer",
                    {noErr, kAudioQueueErr_EnqueueDuringReset, kAudioQueueErr_DisposalPending});
    };

    auto inputCallback = [](void *inUserData, AudioQueueRef queue, AudioQueueBufferRef inBuffer,
    const AudioTimeStamp *timestamp, UInt32, const AudioStreamPacketDescription *) -> void {

        auto *context = static_cast<CoreAudioStreamContext *>(inUserData);
        auto *endpoint = context->endpoint;
        if (endpoint && endpoint->isWritable() && inBuffer->mAudioDataByteSize > 0)
        {
            const auto *bytes = reinterpret_cast<const char *>(inBuffer->mAudioData);
            if (auto *input = qobject_cast<InputDevice *>(endpoint))
                input->writePacket(bytes, inBuffer->mAudioDataByteSize,
                    context->clock.map(timestamp, CoreAudioUtcClock::observe()));
            else
                endpoint->write(bytes, inBuffer->mAudioDataByteSize);
        }
        checkStatus(AudioQueueEnqueueBuffer(queue, inBuffer, 0, NULL), "AudioQueueEnqueueBuffer",
                    {noErr, kAudioQueueErr_EnqueueDuringReset, kAudioQueueErr_DisposalPending});
    };

    auto runningListener = [](void *inUserData, AudioQueueRef queue, AudioQueuePropertyID) -> void {
        auto *context = static_cast<CoreAudioStreamContext *>(inUserData);
        if (context->closing.load())
            return;
        UInt32 running = 1;
        UInt32 size = sizeof(running);
        if (AudioQueueGetProperty(queue, kAudioQueueProperty_IsRunning, &running, &size) == noErr && !running)
            reportDeviceLoss(*context, "audio queue stopped");
    };

    switch (mode) {
    case Output: {
        if (endpoint->openMode() == QIODevice::NotOpen) {
            endpoint->open(QIODevice::ReadOnly);
        }
        checkCall(AudioQueueNewOutput(&streamFormat, outputCallback, context.get(), NULL, NULL, 0, &queue),
                  nullptr,
                  "AudioQueueNewOutput");
        break;
    }
    case Input:
        if (endpoint->openMode() == QIODevice::NotOpen) {
            endpoint->open(QIODevice::WriteOnly);
        }
        checkCall(AudioQueueNewInput(&streamFormat, inputCallback, context.get(), NULL, NULL, 0, &queue),
                  nullptr,
                  "AudioQueueNewInput");
        break;
    }

    CFStringRef deviceUID;
    UInt32 propertyDataSize = sizeof(deviceUID);
    AudioObjectPropertyAddress propertyAddress = {
        kAudioDevicePropertyDeviceUID,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain
    };

    if (!checkStatus(
                AudioObjectGetPropertyData(id.toInt(), &propertyAddress, 0, NULL, &propertyDataSize, &deviceUID),
                "kAudioDevicePropertyDeviceUID"
            )) {
        AudioQueueDispose(queue, true);
        return nullptr;
    }

    const auto deviceStatus = AudioQueueSetProperty(queue, kAudioQueueProperty_CurrentDevice,
                                                    &deviceUID, sizeof(deviceUID));
    CFRelease(deviceUID);
    if (!checkStatus(deviceStatus, "select audio queue device")) {
        AudioQueueDispose(queue, true);
        return nullptr;
    }

    for (int i = 0; i < 3; i++) {
        if (!checkStatus(AudioQueueAllocateBuffer(queue, bufferSize, &buffers[i]), "AudioQueueAllocateBuffer")) {
            AudioQueueDispose(queue, true);
            return nullptr;
        }
        buffers[i]->mAudioDataByteSize = bufferSize;
        switch (mode) {

        case Output:
            outputCallback(context.get(), queue, buffers[i]);
            break;
        case Input:
            if (!checkStatus(AudioQueueEnqueueBuffer(queue, buffers[i], 0, nullptr),
                             "AudioQueueEnqueueBuffer input")) {
                AudioQueueDispose(queue, true);
                return nullptr;
            }
            break;
        }
    }
    if (!checkStatus(AudioQueueAddPropertyListener(queue, kAudioQueueProperty_IsRunning, runningListener,
                                                   context.get()), "watch audio queue state")) {
        AudioQueueDispose(queue, true);
        return nullptr;
    }

    auto stream = new Stream(format);
    context->stream = stream;
    // A serial queue lets closing wait for an in-flight listener block before the stream dies.
    context->listenerQueue = dispatch_queue_create("OpenForkMeasure.CoreAudio.deviceAlive", DISPATCH_QUEUE_SERIAL);
    CoreAudioStreamContext *rawContext = context.get();
    context->aliveListener = Block_copy(^(UInt32, const AudioObjectPropertyAddress *) {
        if (!rawContext->closing.load() && !deviceAlive(rawContext->device))
            reportDeviceLoss(*rawContext, "device is no longer alive");
    });
    if (!checkStatus(AudioObjectAddPropertyListenerBlock(context->device, &DeviceIsAliveAddress,
                                                         context->listenerQueue, context->aliveListener),
                     "watch device alive state")) {
        Block_release(context->aliveListener);
        context->aliveListener = nullptr;
    }

    const auto releaseAliveListener = [](CoreAudioStreamContext &context) {
        if (context.aliveListener) {
            AudioObjectRemovePropertyListenerBlock(context.device, &DeviceIsAliveAddress, context.listenerQueue,
                                                   context.aliveListener);
            dispatch_sync(context.listenerQueue, ^{});
            Block_release(context.aliveListener);
            context.aliveListener = nullptr;
        }
        if (context.listenerQueue) {
            dispatch_release(context.listenerQueue);
            context.listenerQueue = nullptr;
        }
    };

    auto res = AudioQueueStart(queue, NULL);
    if (!checkStatus(res, "start output")) {
        context->closing = true;
        releaseAliveListener(*context);
        AudioQueueDispose(queue, true);
        delete stream;
        return nullptr;
    }

    stream->setDepth(std::size(buffers));
    connect(stream, &Stream::closeMe, this, [queue, stream, endpoint, context, releaseAliveListener]() {
        context->closing = true;
        releaseAliveListener(*context);
        AudioQueueStop(queue, true);
        AudioQueueDispose(queue, true);
        if (endpoint) {
            endpoint->close();
        }
        delete stream;
    }, Qt::DirectConnection);
    connect(this, &CoreaudioPlugin::stopStreams, stream, [stream]() {
        stream->close();
    }, Qt::DirectConnection);
    return stream;
}

bool checkStatus(OSStatus status, QString message, std::list<OSStatus> goodStatuses)
{
    if (std::find(goodStatuses.begin(), goodStatuses.end(), status) != goodStatuses.end()) {
        return true;
    }
    union {
        char name[5];
        uint32_t code;
    } error;

    error.code = CFSwapInt32HostToBig(status);
    if (isprint(error.name[0]) && isprint(error.name[1]) && isprint(error.name[2]) && isprint(error.name[3])) {
        error.name[4] = '\0';
        qCritical() << "coreaudio error: '" << error.name << "' " << message;
    } else {
        qCritical() << "coreaudio error: " << status << message;
    }
    return false;
}
} // namespace audio
