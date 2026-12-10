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
#include "audiosession.h"
#include "audio/inputdevice.h"
#include <QPointer>
#include <algorithm>
#include <cmath>
#include <functional>
#import <AVFoundation/AVFoundation.h>

@interface OFMAudioSessionGainObserver : NSObject
@property(nonatomic, assign) audio::AudioSessionPlugin* plugin;
@end

@implementation OFMAudioSessionGainObserver
- (void)observeValueForKeyPath:(NSString*)keyPath
                      ofObject:(id)object
                        change:(NSDictionary<NSKeyValueChangeKey, id>*)change
                       context:(void*)context
{
    Q_UNUSED(object);
    Q_UNUSED(change);
    Q_UNUSED(context);
    if (self.plugin && [keyPath isEqualToString:@"inputGain"]) {
        auto* plugin = self.plugin;
        QMetaObject::invokeMethod(plugin, [plugin]() { emit plugin->inputGainChanged(); }, Qt::AutoConnection);
    }
}
@end

namespace audio
{

bool checkStatus(OSStatus status, QString message = "", std::list<OSStatus> goodStatuses = {noErr});

namespace
{

QString errorText(NSError* error)
{
    return error ? QString::fromNSString(error.localizedDescription) : QStringLiteral("unknown error");
}

void activateSessionAsync(std::function<void(bool, QString)> completion = {})
{
    AVAudioSession* session = [AVAudioSession sharedInstance];
#if defined(__IPHONE_27_0) && __IPHONE_OS_VERSION_MAX_ALLOWED >= __IPHONE_27_0
    if (@available(iOS 27.0, *)) {
        [session activateWithOptions:AVAudioSessionActivationOptionNone
                   completionHandler:^(BOOL activated, NSError* error) {
                     if (completion)
                         completion(activated, error ? errorText(error) : QString());
                   }];
        return;
    }
#endif
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
      NSError* error = nil;
      const BOOL activated = [session setActive:YES error:&error];
      if (completion)
          completion(activated, error ? errorText(error) : QString());
    });
}

void deactivateSessionAsync()
{
    AVAudioSession* session = [AVAudioSession sharedInstance];
#if defined(__IPHONE_27_0) && __IPHONE_OS_VERSION_MAX_ALLOWED >= __IPHONE_27_0
    if (@available(iOS 27.0, *)) {
        [session deactivateWithOptions:AVAudioSessionDeactivationOptionNone
                     completionHandler:^(BOOL, NSError*){
                     }];
        return;
    }
#endif
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
      [session setActive:NO error:nil];
    });
}

void inputCallback(void* inUserData, AudioQueueRef queue, AudioQueueBufferRef inBuffer, const AudioTimeStamp*, UInt32,
                   const AudioStreamPacketDescription*);
void outputCallback(void* inUserData, AudioQueueRef queue, AudioQueueBufferRef inBuffer);

// Single owner of one stream's audio queue; dispose() is idempotent so stop, failed
// restarts and media-service resets never stop or dispose the same queue twice.
struct AudioSessionQueue {
    static constexpr int BufferCount = 3;

    bool create()
    {
        const auto status = mode == Plugin::Output
                                ? AudioQueueNewOutput(&format, outputCallback, this, nullptr, nullptr, 0, &queue)
                                : AudioQueueNewInput(&format, inputCallback, this, nullptr, nullptr, 0, &queue);
        if (!checkStatus(status, mode == Plugin::Output ? "AudioQueueNewOutput" : "AudioQueueNewInput")) {
            queue = nullptr;
            return false;
        }
        for (int i = 0; i < BufferCount; ++i) {
            AudioQueueBufferRef buffer = nullptr;
            if (!checkStatus(AudioQueueAllocateBuffer(queue, bufferSize, &buffer), "AudioQueueAllocateBuffer")) {
                dispose();
                return false;
            }
            if (mode == Plugin::Output) {
                buffer->mAudioDataByteSize = bufferSize;
                outputCallback(this, queue, buffer);
            } else if (!checkStatus(AudioQueueEnqueueBuffer(queue, buffer, 0, nullptr), "AudioQueueEnqueueBuffer")) {
                // Input buffers are only handed to the queue; they hold no samples yet.
                dispose();
                return false;
            }
        }
        if (!checkStatus(AudioQueueStart(queue, nullptr), "AudioQueueStart")) {
            dispose();
            return false;
        }
        return true;
    }

    bool restart()
    {
        if (!queue)
            return false;
        UInt32 running = 0;
        UInt32 size = sizeof(running);
        if (AudioQueueGetProperty(queue, kAudioQueueProperty_IsRunning, &running, &size) != noErr || !running)
            discontinuity = true;
        return checkStatus(AudioQueueStart(queue, nullptr), "restart stream");
    }

    void dispose()
    {
        if (!queue)
            return;
        AudioQueueStop(queue, true);
        AudioQueueDispose(queue, true);
        queue = nullptr;
    }

    QIODevice* endpoint = nullptr;
    Plugin::Direction mode = Plugin::Input;
    AudioStreamBasicDescription format{};
    UInt32 bufferSize = 0;
    AudioQueueRef queue = nullptr;
    // The first packet after an interruption or reset does not continue the previous one.
    std::atomic<bool> discontinuity{false};
};

void outputCallback(void* inUserData, AudioQueueRef queue, AudioQueueBufferRef inBuffer)
{
    auto* state = static_cast<AudioSessionQueue*>(inUserData);
    std::memset(inBuffer->mAudioData, 0, inBuffer->mAudioDataByteSize);
    if (state->endpoint && state->endpoint->isReadable())
        state->endpoint->read(reinterpret_cast<char*>(inBuffer->mAudioData), inBuffer->mAudioDataByteSize);
    checkStatus(AudioQueueEnqueueBuffer(queue, inBuffer, 0, nullptr), "AudioQueueEnqueueBuffer",
                {noErr, kAudioQueueErr_EnqueueDuringReset, kAudioQueueErr_DisposalPending});
}

void inputCallback(void* inUserData, AudioQueueRef queue, AudioQueueBufferRef inBuffer, const AudioTimeStamp*, UInt32,
                   const AudioStreamPacketDescription*)
{
    auto* state = static_cast<AudioSessionQueue*>(inUserData);
    auto* endpoint = state->endpoint;
    if (endpoint && endpoint->isWritable() && inBuffer->mAudioDataByteSize > 0) {
        const auto* bytes = reinterpret_cast<const char*>(inBuffer->mAudioData);
        if (auto* input = qobject_cast<InputDevice*>(endpoint)) {
            InputTiming timing;
            if (state->discontinuity.exchange(false))
                timing.flags |= InputTiming::DeviceDiscontinuity;
            input->writePacket(bytes, inBuffer->mAudioDataByteSize, timing);
        } else {
            endpoint->write(bytes, inBuffer->mAudioDataByteSize);
        }
    }
    checkStatus(AudioQueueEnqueueBuffer(queue, inBuffer, 0, nullptr), "AudioQueueEnqueueBuffer",
                {noErr, kAudioQueueErr_EnqueueDuringReset, kAudioQueueErr_DisposalPending});
}

} // namespace

void audioInterruptHandler(void* userData, unsigned int state, bool shouldResume)
{
    auto plugin = reinterpret_cast<AudioSessionPlugin*>(userData);
    switch (state) {
    case AVAudioSessionInterruptionTypeBegan:
        plugin->beginIterrupt();
        break;
    case AVAudioSessionInterruptionTypeEnded:
        plugin->endInterrupt(shouldResume);
        break;
    }
}
void backgroundModeHandler(void* userData, const bool& background)
{
    auto plugin = reinterpret_cast<AudioSessionPlugin*>(userData);
    if (background) {
        plugin->beginBackground();
    } else {
        plugin->endBackground();
    }
}

void routeChangedHandler(void* userData)
{
    auto plugin = reinterpret_cast<AudioSessionPlugin*>(userData);
    if (!plugin->inInterrupt() && !plugin->inBackground()) {
        emit plugin->deviceListChanged();
    }
}

void mediaServicesResetHandler(void* userData)
{
    reinterpret_cast<AudioSessionPlugin*>(userData)->resetMediaServices();
}

void notificationHandler(CFNotificationCenterRef, void* userData, CFStringRef CFName, const void*,
                         CFDictionaryRef dictionaryRef)
{
    auto* plugin = reinterpret_cast<AudioSessionPlugin*>(userData);
    NSString* name = (__bridge NSString*)CFName;
    std::function<void()> handler;

    if ([name isEqualToString:AVAudioSessionRouteChangeNotification]) {
        handler = [plugin]() { routeChangedHandler(plugin); };
    } else if ([name isEqualToString:AVAudioSessionInterruptionNotification]) {
        NSDictionary* info = (__bridge NSDictionary*)dictionaryRef;
        id type = info[AVAudioSessionInterruptionTypeKey];
        if (![type isKindOfClass:[NSNumber class]]) {
            qWarning() << "AudioSession interruption without a type";
            return;
        }
        id options = info[AVAudioSessionInterruptionOptionKey];
        const bool shouldResume = [options isKindOfClass:[NSNumber class]] &&
                                  ([options unsignedIntegerValue] & AVAudioSessionInterruptionOptionShouldResume);
        const auto interruptionType = static_cast<unsigned int>([type unsignedIntegerValue]);
        handler = [plugin, interruptionType, shouldResume]() {
            audioInterruptHandler(plugin, interruptionType, shouldResume);
        };
    } else if ([name isEqualToString:AVAudioSessionMediaServicesWereResetNotification]) {
        handler = [plugin]() { mediaServicesResetHandler(plugin); };
    } else if ([name isEqualToString:@"UIApplicationDidEnterBackgroundNotification"]) {
        handler = [plugin]() { backgroundModeHandler(plugin, true); };
    } else if ([name isEqualToString:@"UIApplicationWillEnterForegroundNotification"]) {
        handler = [plugin]() { backgroundModeHandler(plugin, false); };
    }
    // AVAudioSession may post from a secondary thread; streams are owned by the plugin thread.
    if (handler)
        QMetaObject::invokeMethod(plugin, handler, Qt::AutoConnection);
}

const DeviceInfo::Id AudioSessionPlugin::OUTPUT_DEVICE_ID = "output";
const DeviceInfo::Id AudioSessionPlugin::INPUT_DEVICE_ID = "input";

AudioSessionPlugin::AudioSessionPlugin()
    : m_permission(std::make_shared<std::atomic<bool>>(false)), m_inInterrupt(false), m_inBackground(false),
      m_deviceList()
{
    auto permission = m_permission;
    [AVAudioApplication requestRecordPermissionWithCompletionHandler:^(BOOL granted) {
      permission->store(granted);
    }];

    configureSession();

    const auto observe = [this](CFStringRef name, CFNotificationSuspensionBehavior behavior) {
        CFNotificationCenterAddObserver(CFNotificationCenterGetLocalCenter(), this, &notificationHandler, name, nullptr,
                                        behavior);
    };
    observe((__bridge CFStringRef)AVAudioSessionRouteChangeNotification, CFNotificationSuspensionBehaviorDrop);
    observe((__bridge CFStringRef)AVAudioSessionInterruptionNotification,
            CFNotificationSuspensionBehaviorDeliverImmediately);
    observe((__bridge CFStringRef)AVAudioSessionMediaServicesWereResetNotification,
            CFNotificationSuspensionBehaviorDeliverImmediately);
    observe(CFSTR("UIApplicationDidEnterBackgroundNotification"), CFNotificationSuspensionBehaviorDeliverImmediately);
    observe(CFSTR("UIApplicationWillEnterForegroundNotification"), CFNotificationSuspensionBehaviorDeliverImmediately);

    OFMAudioSessionGainObserver* observer = [[OFMAudioSessionGainObserver alloc] init];
    observer.plugin = this;
    [[AVAudioSession sharedInstance] addObserver:observer
                                      forKeyPath:@"inputGain"
                                         options:NSKeyValueObservingOptionNew
                                         context:nullptr];
    m_gainObserver = observer;

    connect(this, &Plugin::deviceListChanged, this, [this]() {
        emit inputGainChanged();
        emit restoreStreams(QPrivateSignal{});
    });
}

AudioSessionPlugin::~AudioSessionPlugin()
{
    if (m_gainObserver) {
        OFMAudioSessionGainObserver* observer = static_cast<OFMAudioSessionGainObserver*>(m_gainObserver);
        observer.plugin = nullptr;
        [[AVAudioSession sharedInstance] removeObserver:observer forKeyPath:@"inputGain"];
        [observer release];
        m_gainObserver = nullptr;
    }
    CFNotificationCenterRemoveEveryObserver(CFNotificationCenterGetLocalCenter(), this);
    emit stopStreams(QPrivateSignal{});
    deactivateSessionAsync();
}

bool AudioSessionPlugin::configureSession()
{
    AVAudioSession* session = [AVAudioSession sharedInstance];
    NSError* error = nil;
    // Measurement mode minimises system signal processing such as AGC and voice filtering.
    if (![session
            setCategory:AVAudioSessionCategoryPlayAndRecord
                   mode:AVAudioSessionModeMeasurement
                options:AVAudioSessionCategoryOptionMixWithOthers | AVAudioSessionCategoryOptionAllowBluetoothHFP |
                        AVAudioSessionCategoryOptionAllowBluetoothA2DP | AVAudioSessionCategoryOptionAllowAirPlay
                  error:&error]) {
        m_error = QStringLiteral("Cannot configure the audio session for measurement: ") + errorText(error);
        qWarning() << m_error;
        return false;
    }
    QPointer<AudioSessionPlugin> self(this);
    activateSessionAsync([self](bool activated, const QString& err) {
        if (!activated) {
            QMetaObject::invokeMethod(
                self,
                [self, err]() {
                    if (!self)
                        return;
                    self->m_error = QStringLiteral("Cannot activate the audio session: ") + err;
                    qWarning() << self->m_error;
                },
                Qt::QueuedConnection);
        }
    });
    return true;
}

QString AudioSessionPlugin::name() const
{
    return "AudioSession";
}

DeviceInfo::List AudioSessionPlugin::getDeviceInfoList() const
{
    AVAudioSession* audioSession = AVAudioSession.sharedInstance;
    auto route = audioSession.currentRoute;

    DeviceInfo::List list = {};
    QList<QPair<QString, int>> sampleRates = {{"", static_cast<int>([audioSession sampleRate])}};
    if ([audioSession sampleRate] != 48000) {
        sampleRates.push_back({"48k", 48000});
    }
    if ([audioSession sampleRate] != 96000) {
        sampleRates.push_back({"96k", 96000});
    }

    NSEnumerator* inputs = [[route inputs] objectEnumerator];
    while (id object = [inputs nextObject]) {
        QStringList channelList;
        NSEnumerator* channels = [[object channels] objectEnumerator];
        while (id channel = [channels nextObject]) {
            channelList << QString::number([channel channelNumber]);
        }

        for (auto& sampleRate : sampleRates) {
            QString sampleRateString = " (" + QString::number(sampleRate.second / 1000) + "kHz)";
            DeviceInfo info(INPUT_DEVICE_ID + sampleRate.first, name());
            info.setName(QString::fromNSString([object portName]) + sampleRateString);
            info.setDefaultSampleRate(sampleRate.second);
            info.setInputChannels(channelList);
            list << info;
        }
    }

    NSEnumerator* outputs = [[route outputs] objectEnumerator];
    while (id object = [outputs nextObject]) {
        QStringList channelList;
        NSEnumerator* channels = [[object channels] objectEnumerator];
        while (id channel = [channels nextObject]) {
            channelList << QString::number([channel channelNumber]);
        }

        for (auto& sampleRate : sampleRates) {
            QString sampleRateString = " (" + QString::number(sampleRate.second / 1000) + "kHz)";
            DeviceInfo info(OUTPUT_DEVICE_ID + sampleRate.first, name());
            info.setName(QString::fromNSString([object portName]) + sampleRateString);
            info.setDefaultSampleRate(sampleRate.second);
            info.setOutputChannels(channelList);
            list << info;
        }
    }
    m_deviceList = list;
    return list;
}

DeviceInfo::Id AudioSessionPlugin::defaultDeviceId(const Plugin::Direction& mode) const
{
    switch (mode) {
    case Input:
        return INPUT_DEVICE_ID;
    case Output:
        return OUTPUT_DEVICE_ID;
    }
    return {};
}

Format AudioSessionPlugin::deviceFormat(const DeviceInfo::Id& id, const Plugin::Direction& mode) const
{
    for (auto& device : m_deviceList) {
        if (device.id() == id) {
            const auto count = static_cast<unsigned int>(mode == Input ? device.inputChannels().count()
                                                                       : device.outputChannels().count());
            return {device.defaultSampleRate(), count};
        }
    }
    return {};
}

QJsonObject AudioSessionPlugin::inputGain(const DeviceInfo::Id& id, int channel) const
{
    if (!id.startsWith(INPUT_DEVICE_ID) || channel < 0)
        return {};
    AVAudioSession* session = [AVAudioSession sharedInstance];
    if (!session.inputGainSettable)
        return {};
    const double gain = static_cast<double>(session.inputGain);
    if (!std::isfinite(gain))
        return {};
    return {{QStringLiteral("scalar"), std::clamp(gain, 0.0, 1.0)}};
}

InputGainControl AudioSessionPlugin::inputGainControl(const DeviceInfo::Id& id, int channel) const
{
    if (!id.startsWith(INPUT_DEVICE_ID) || channel < 0)
        return {};
    AVAudioSession* session = [AVAudioSession sharedInstance];
    if (!session.inputGainSettable)
        return {};
    const double gain = static_cast<double>(session.inputGain);
    if (!std::isfinite(gain))
        return {};
    return {true, std::clamp(gain, 0.0, 1.0) * 100.0, 0.0, 100.0, 1.0, 0, QStringLiteral("%")};
}

bool AudioSessionPlugin::setInputGain(const DeviceInfo::Id& id, int channel, double value)
{
    if (!id.startsWith(INPUT_DEVICE_ID) || channel < 0 || !std::isfinite(value))
        return false;
    AVAudioSession* session = [AVAudioSession sharedInstance];
    if (!session.inputGainSettable)
        return false;
    const float scalar = static_cast<float>(std::clamp(value / 100.0, 0.0, 1.0));
    NSError* error = nil;
    if (![session setInputGain:scalar error:&error]) {
        qWarning() << "AudioSession setInputGain failed:" << errorText(error);
        return false;
    }
    emit inputGainChanged();
    return true;
}

Stream* AudioSessionPlugin::open(const DeviceInfo::Id&, const Plugin::Direction& mode, const Format& format,
                                 QIODevice* endpoint)
{
    AVAudioSession* session = [AVAudioSession sharedInstance];
    NSError* error = nil;
    if (![session setPreferredSampleRate:format.sampleRate error:&error])
        qWarning() << "AudioSession setPreferredSampleRate" << format.sampleRate << "failed:" << errorText(error);
    const double sessionRate = session.sampleRate;
    if (sessionRate != format.sampleRate)
        qWarning() << "AudioSession runs at" << sessionRate << "Hz; the audio queue converts to" << format.sampleRate;

    auto state = std::make_shared<AudioSessionQueue>();
    state->endpoint = endpoint;
    state->mode = mode;
    state->format.mSampleRate = format.sampleRate;
    state->format.mFormatID = kAudioFormatLinearPCM;
    state->format.mFormatFlags = kAudioFormatFlagIsFloat;
    state->format.mChannelsPerFrame = format.channelCount;
    state->format.mBitsPerChannel = 32;
    state->format.mReserved = 0;
    state->format.mBytesPerFrame = state->format.mChannelsPerFrame * state->format.mBitsPerChannel / 8;
    state->format.mFramesPerPacket = 1;
    state->format.mBytesPerPacket = state->format.mBytesPerFrame;
    state->bufferSize = state->format.mChannelsPerFrame * 8192 * sizeof(float);

    if (endpoint->openMode() == QIODevice::NotOpen)
        endpoint->open(mode == Output ? QIODevice::ReadOnly : QIODevice::WriteOnly);
    if (!state->create())
        return nullptr;

    auto stream = new Stream(format);
    stream->setDepth(AudioSessionQueue::BufferCount);
    connect(
        stream, &Stream::closeMe, this,
        [state, endpoint, stream]() {
            // Stop the queue before its endpoint goes away.
            state->dispose();
            if (endpoint) {
                endpoint->close();
            }
            delete stream;
        },
        Qt::DirectConnection);

    connect(this, &AudioSessionPlugin::stopStreams, stream, [stream]() { stream->close(); }, Qt::DirectConnection);

    connect(
        this, &AudioSessionPlugin::restoreStreams, stream,
        [state, stream]() {
            if (!state->restart())
                stream->close();
        },
        Qt::DirectConnection);

    connect(
        this, &AudioSessionPlugin::recreateStreams, stream,
        [state, stream]() {
            // Queues from before a media-services reset are invalid and must be rebuilt.
            state->dispose();
            state->discontinuity = true;
            if (!state->create())
                stream->close();
        },
        Qt::DirectConnection);
    return stream;
}

void AudioSessionPlugin::beginIterrupt()
{
    m_inInterrupt = true;
}

void AudioSessionPlugin::endInterrupt(bool shouldResume)
{
    m_inInterrupt = false;
    if (!shouldResume) {
        qWarning() << "AudioSession interruption ended without permission to resume; closing streams";
        emit stopStreams(QPrivateSignal{});
        return;
    }
    QPointer<AudioSessionPlugin> self(this);
    activateSessionAsync([self](bool activated, const QString& err) {
        QMetaObject::invokeMethod(
            self,
            [self, activated, err]() {
                if (!self)
                    return;
                if (!activated) {
                    qWarning() << "Cannot reactivate the audio session after an interruption:" << err;
                    emit self->stopStreams(QPrivateSignal{});
                    return;
                }
                emit self->restoreStreams(QPrivateSignal{});
            },
            Qt::QueuedConnection);
    });
}

void AudioSessionPlugin::resetMediaServices()
{
    qWarning() << "AudioSession media services were reset; rebuilding audio queues";
    if (!configureSession()) {
        emit stopStreams(QPrivateSignal{});
        return;
    }
    emit recreateStreams(QPrivateSignal{});
}

bool AudioSessionPlugin::inInterrupt() const
{
    return m_inInterrupt;
}

void AudioSessionPlugin::beginBackground()
{
    m_inBackground = true;
}

void AudioSessionPlugin::endBackground()
{
    m_inBackground = false;
    activateSessionAsync([](bool activated, const QString& err) {
        if (!activated)
            qWarning() << "Cannot reactivate the audio session in the foreground:" << err;
    });
}

bool AudioSessionPlugin::inBackground() const
{
    return m_inBackground;
}

void AudioSessionPlugin::stopQueues()
{
    emit stopStreams(QPrivateSignal{});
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
