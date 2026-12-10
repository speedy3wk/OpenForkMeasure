#include "androidoboe.h"

#include "androidinputtiming.h"
#include "../inputtiming.h"
#include "audio/inputdevice.h"

#include <QCoreApplication>
#include <QJniEnvironment>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPermissions>
#include <QScopeGuard>
#include <QThread>
#include <oboe/Oboe.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <limits>
#include <memory>
#include <optional>
#include <vector>
#include <time.h>

namespace audio
{
namespace
{

constexpr auto AudioClass = "io/github/speedy3wk/openforkmeasure/AndroidAudio";
constexpr auto ServiceClass = "io/github/speedy3wk/openforkmeasure/MeasurementService";
constexpr int BuiltinMicrophone = 15;
constexpr int BuiltinSpeaker = 2;
constexpr int MaximumChannels = 64;
constexpr int BufferCapacityFrames = 4096;
constexpr int MinimumTransferFrames = 256;
constexpr auto IoTimeoutNs = 100000000LL;
constexpr auto StallTimeout = std::chrono::seconds(2);
constexpr auto RecordingStartupTimeout = std::chrono::seconds(3);

void JNICALL nativeDevicesChanged(JNIEnv*, jclass, jlong handle)
{
    auto* plugin = reinterpret_cast<AndroidOboePlugin*>(quintptr(handle));
    if (plugin) {
        QMetaObject::invokeMethod(plugin, [plugin]() { emit plugin->deviceListChanged(); }, Qt::QueuedConnection);
    }
}

QStringList channelNames(int count)
{
    QStringList result;
    result.reserve(count);
    for (int channel = 1; channel <= count; ++channel)
        result.push_back(QString::number(channel));
    return result;
}

int64_t clockTimeNs(clockid_t clock)
{
    timespec value{};
    if (clock_gettime(clock, &value) != 0 || value.tv_sec < 0 || value.tv_nsec < 0 || value.tv_nsec >= 1000000000 ||
        value.tv_sec > (std::numeric_limits<int64_t>::max() - value.tv_nsec) / 1000000000)
        return 0;
    return int64_t(value.tv_sec) * 1000000000 + value.tv_nsec;
}

AndroidClockObservation observeClocks()
{
    AndroidClockObservation observation;
    observation.monotonicBeforeNs = clockTimeNs(CLOCK_MONOTONIC);
    observation.utcNs = clockTimeNs(CLOCK_REALTIME);
    observation.monotonicAfterNs = clockTimeNs(CLOCK_MONOTONIC);
    return observation;
}

bool retainCapture()
{
    return QJniObject::callStaticMethod<jboolean>(ServiceClass, "retainCapture", "()Z");
}

void releaseCapture()
{
    QJniObject::callStaticMethod<void>(ServiceClass, "releaseCapture", "()V");
}

void closeNative(const std::shared_ptr<oboe::AudioStream>& stream)
{
    if (!stream)
        return;
    const auto result = stream->close();
    if (result != oboe::Result::OK)
        qWarning() << "Cannot close Android audio stream:" << oboe::convertToText(result);
}

struct OboeStreamState {
    std::shared_ptr<oboe::AudioStream> native;
    QJniObject android;
    QIODevice* endpoint = nullptr;
    Stream* stream = nullptr;
    QThread* thread = nullptr;
    Plugin::Direction direction = Plugin::Input;
    int32_t deviceId = 0;
    int32_t sessionId = 0;
    int32_t transferFrames = 0;
    unsigned int channels = 0;
    unsigned int sampleRate = 0;
    bool captureRetained = false;
    std::vector<float> buffer;
    std::atomic<bool> stopping{false};
};

void runOboe(OboeStreamState& state)
{
    QJniEnvironment environment;
    auto* input = state.direction == Plugin::Input ? qobject_cast<InputDevice*>(state.endpoint) : nullptr;
    const auto frameBytes = qint64(state.channels) * qint64(sizeof(float));
    auto lastProgress = std::chrono::steady_clock::now();
    const auto started = lastProgress;
    AndroidInputClock clock;
    int32_t previousXruns = 0;
    int32_t pending = 0;
    int32_t offset = 0;
    bool xrunWarning = false;
    bool recordingReported = false;
    bool failed = false;

    while (!failed && !state.stopping.load(std::memory_order_acquire)) {
        if (state.native->getDeviceId() != state.deviceId ||
            state.native->getState() == oboe::StreamState::Disconnected) {
            qWarning() << "Android audio route changed or disconnected for device" << state.deviceId;
            failed = true;
            break;
        }

        if (state.direction == Plugin::Input) {
            const auto recordingStatus = state.android.callMethod<jint>("recordingStatus", "(I)I", state.sessionId);
            if (recordingStatus < 0 || recordingStatus > 2) {
                qWarning("Android returned an invalid microphone capture status.");
                failed = true;
                break;
            }
            if (recordingStatus == 2) {
                qWarning("Android has silenced this microphone capture; stopping the audio stream.");
                failed = true;
                break;
            }
            if (recordingStatus == 0) {
                if (recordingReported || std::chrono::steady_clock::now() - started > RecordingStartupTimeout) {
                    qWarning("Android did not report the microphone capture session; stopping the audio stream.");
                    failed = true;
                    break;
                }
            } else if (recordingStatus > 0) {
                recordingReported = true;
            }
            const auto result = state.native->read(state.buffer.data(), state.transferFrames, IoTimeoutNs);
            if (!result) {
                if (result.error() != oboe::Result::ErrorTimeout) {
                    qWarning() << "Android audio input failed:" << oboe::convertToText(result.error());
                    failed = true;
                }
            } else if (result.value() > 0) {
                const auto frames = result.value();
                if (frames > state.transferFrames) {
                    qWarning("Android audio input returned more frames than requested.");
                    failed = true;
                    break;
                }
                const auto currentStatus = state.android.callMethod<jint>("recordingStatus", "(I)I", state.sessionId);
                if (currentStatus < 0 || currentStatus > 2) {
                    qWarning("Android returned an invalid microphone capture status.");
                    failed = true;
                    break;
                }
                if (currentStatus == 2) {
                    qWarning("Android silenced the microphone while audio was being read.");
                    failed = true;
                    break;
                }
                if (currentStatus == 0) {
                    lastProgress = std::chrono::steady_clock::now();
                    continue;
                }
                bool discontinuity = false;
                if (state.native->isXRunCountSupported()) {
                    const auto xruns = state.native->getXRunCount();
                    if (xruns) {
                        discontinuity = xruns.value() != previousXruns;
                        previousXruns = xruns.value();
                    } else if (!xrunWarning) {
                        qWarning() << "Android audio overrun count is unavailable:"
                                   << oboe::convertToText(xruns.error());
                        xrunWarning = true;
                    }
                } else if (!xrunWarning) {
                    qWarning("Android audio input does not report overruns.");
                    xrunWarning = true;
                }
                std::optional<AndroidFrameTimestamp> timestamp;
                const auto nativeTimestamp = state.native->getTimestamp(CLOCK_MONOTONIC);
                if (nativeTimestamp) {
                    timestamp =
                        AndroidFrameTimestamp{nativeTimestamp.value().position, nativeTimestamp.value().timestamp};
                }
                const auto firstFrame = state.native->getFramesRead() - frames;
                const auto timing = clock.map(firstFrame, state.sampleRate, timestamp, observeClocks(), discontinuity);
                const auto* bytes = reinterpret_cast<const char*>(state.buffer.data());
                const auto size = qint64(frames) * frameBytes;
                const auto written =
                    input ? input->writePacket(bytes, size, timing) : state.endpoint->write(bytes, size);
                if (written != size) {
                    qWarning("Cannot deliver an Android audio input packet.");
                    failed = true;
                }
                lastProgress = std::chrono::steady_clock::now();
            }
        } else {
            if (pending == 0) {
                std::fill(state.buffer.begin(), state.buffer.end(), 0.f);
                const auto read = state.endpoint->read(reinterpret_cast<char*>(state.buffer.data()),
                                                       qint64(state.transferFrames) * frameBytes);
                if (read < 0 || read % frameBytes != 0) {
                    qWarning("Cannot read a complete Android audio output packet.");
                    failed = true;
                    break;
                }
                pending = state.transferFrames;
                offset = 0;
            }
            const auto result =
                state.native->write(state.buffer.data() + std::size_t(offset) * state.channels, pending, IoTimeoutNs);
            if (!result) {
                if (result.error() != oboe::Result::ErrorTimeout) {
                    qWarning() << "Android audio output failed:" << oboe::convertToText(result.error());
                    failed = true;
                }
            } else if (result.value() > 0 && result.value() <= pending) {
                offset += result.value();
                pending -= result.value();
                lastProgress = std::chrono::steady_clock::now();
            } else if (result.value() > pending) {
                qWarning("Android audio output accepted more frames than requested.");
                failed = true;
            }
        }

        if (!failed && std::chrono::steady_clock::now() - lastProgress > StallTimeout) {
            qWarning("Android audio stream stalled.");
            failed = true;
        }
    }

    if (failed && !state.stopping.load(std::memory_order_acquire)) {
        QMetaObject::invokeMethod(state.stream, [stream = state.stream]() { stream->close(); }, Qt::QueuedConnection);
    }
}

} // namespace

AndroidOboePlugin::AndroidOboePlugin()
{
    QJniEnvironment environment;
    const JNINativeMethod methods[] = {{const_cast<char*>("nativeDevicesChanged"), const_cast<char*>("(J)V"),
                                        reinterpret_cast<void*>(nativeDevicesChanged)}};
    if (!environment.registerNativeMethods(AudioClass, methods, 1)) {
        qCritical("Cannot register the Android audio device callback.");
        return;
    }
    const auto context = QNativeInterface::QAndroidApplication::context();
    if (!context.isValid()) {
        qCritical("Android audio has no application context.");
        return;
    }
    m_android = QJniObject(AudioClass, "(Landroid/content/Context;J)V", context.object(),
                           jlong(reinterpret_cast<quintptr>(this)));
    if (!m_android.isValid()) {
        qCritical("Cannot initialize the Android audio manager.");
        return;
    }
    if (auto* application = QCoreApplication::instance()) {
        connect(application, &QCoreApplication::aboutToQuit, this, &AndroidOboePlugin::shutdownAndroid);
        if (QNativeInterface::QAndroidApplication::isActivityContext()) {
            QMicrophonePermission microphone;
            if (application->checkPermission(microphone) == Qt::PermissionStatus::Undetermined) {
                application->requestPermission(microphone, this, [this](const QPermission& permission) {
                    if (permission.status() != Qt::PermissionStatus::Granted)
                        qWarning("Android microphone permission was denied.");
                    emit deviceListChanged();
                });
            }
        }
    }
}

void AndroidOboePlugin::shutdownAndroid()
{
    emit stopStreams(QPrivateSignal{});
    if (m_android.isValid()) {
        m_android.callMethod<void>("close", "()V");
        m_android = QJniObject();
    }
}

AndroidOboePlugin::~AndroidOboePlugin()
{
    // If destroyed during static teardown after main() returned, Qt's JNI cache is already gone;
    // only call into Java while QCoreApplication is still alive.
    if (QCoreApplication::instance())
        shutdownAndroid();
    else
        emit stopStreams(QPrivateSignal{});
}

QString AndroidOboePlugin::name() const
{
    return QStringLiteral("Android Oboe");
}

DeviceInfo::List AndroidOboePlugin::getDeviceInfoList() const
{
    DeviceInfo::List list;
    QMap<Direction, DeviceInfo::Id> defaults;
    if (!m_android.isValid())
        return list;
    const auto json = m_android.callObjectMethod("devices", "()Ljava/lang/String;");
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(json.toString().toUtf8(), &error);
    if (!json.isValid() || error.error != QJsonParseError::NoError || !document.isArray()) {
        qCritical() << "Cannot enumerate Android audio devices:" << error.errorString();
        std::lock_guard<std::mutex> guard(m_listMutex);
        m_list.clear();
        m_default.clear();
        return list;
    }

    const auto entries = document.array();
    const auto unprocessedSupported = m_android.callMethod<jboolean>("supportsUnprocessed", "()Z");
    QMap<QString, int> nameCounts;
    for (const auto& value : entries)
        ++nameCounts[value.toObject().value("name").toString().trimmed()];
    for (const auto& value : entries) {
        const auto device = value.toObject();
        const auto id = device.value("id").toInt();
        const auto channels = device.value("channels").toInt();
        const auto sampleRate = device.value("sampleRate").toInt();
        if (id <= 0 || channels <= 0 || channels > MaximumChannels || sampleRate <= 0) {
            qWarning() << "Ignoring an invalid Android audio device description:" << device;
            continue;
        }
        const auto deviceId = QStringLiteral("android:%1").arg(id);
        DeviceInfo info(deviceId, name());
        auto description = device.value("name").toString().trimmed();
        if (description.isEmpty())
            description = tr("Android audio device %1").arg(id);
        else if (nameCounts.value(description) > 1)
            description += QStringLiteral(" (%1)").arg(id);
        info.setName(description);
        info.setDefaultSampleRate(unsigned(sampleRate));
        const auto type = device.value("type").toInt();
        if (device.value("input").toBool()) {
            info.setInputChannels(channelNames(channels));
            info.setInputMayBeProcessed(!unprocessedSupported);
            if (defaults.value(Input).isEmpty() || type == BuiltinMicrophone)
                defaults[Input] = deviceId;
        }
        if (device.value("output").toBool()) {
            info.setOutputChannels(channelNames(channels));
            if (defaults.value(Output).isEmpty() || type == BuiltinSpeaker)
                defaults[Output] = deviceId;
        }
        list.push_back(info);
    }
    std::lock_guard<std::mutex> guard(m_listMutex);
    m_list = list;
    m_default = defaults;
    return m_list;
}

DeviceInfo::Id AndroidOboePlugin::defaultDeviceId(const Direction& mode) const
{
    std::lock_guard<std::mutex> guard(m_listMutex);
    return m_default.value(mode);
}

Format AndroidOboePlugin::deviceFormat(const DeviceInfo::Id& id, const Direction& mode) const
{
    std::lock_guard<std::mutex> guard(m_listMutex);
    const auto device =
        std::find_if(m_list.cbegin(), m_list.cend(), [&id](const DeviceInfo& info) { return info.id() == id; });
    if (device == m_list.cend())
        return {};
    Format result;
    result.sampleRate = device->defaultSampleRate();
    result.channelCount = unsigned(mode == Input ? device->inputChannels().size() : device->outputChannels().size());
    return result;
}

Stream* AndroidOboePlugin::open(const DeviceInfo::Id& id, const Direction& mode, const Format& format,
                                QIODevice* endpoint)
{
    bool validId = false;
    const auto deviceId = id.startsWith(QStringLiteral("android:")) ? id.mid(8).toInt(&validId) : 0;
    if (!m_android.isValid() || !validId || deviceId <= 0 || !endpoint || !format.isValid() ||
        format.channelCount > MaximumChannels || format.sampleRate > unsigned(std::numeric_limits<int32_t>::max())) {
        qWarning("Cannot open Android audio: invalid device, format or endpoint.");
        return nullptr;
    }
    if (mode == Input && !m_android.callMethod<jboolean>("supportsUnprocessed", "()Z"))
        qWarning("Android does not guarantee unprocessed microphone capture on this device.");

    oboe::AudioStreamBuilder builder;
    builder.setAudioApi(oboe::AudioApi::AAudio);
    builder.setDirection(mode == Input ? oboe::Direction::Input : oboe::Direction::Output);
    builder.setDeviceId(deviceId);
    builder.setSampleRate(int32_t(format.sampleRate));
    builder.setChannelCount(int32_t(format.channelCount));
    builder.setFormat(oboe::AudioFormat::Float);
    builder.setFormatConversionAllowed(true);
    builder.setChannelConversionAllowed(false);
    builder.setSampleRateConversionQuality(oboe::SampleRateConversionQuality::None);
    builder.setSharingMode(oboe::SharingMode::Shared);
    builder.setBufferCapacityInFrames(BufferCapacityFrames);
    builder.setPackageName("io.github.speedy3wk.openforkmeasure");
    if (mode == Input) {
        builder.setInputPreset(oboe::InputPreset::Unprocessed);
        builder.setSessionId(oboe::SessionId::Allocate);
    }
    std::shared_ptr<oboe::AudioStream> native;
    auto result = builder.openStream(native);
    if (result != oboe::Result::OK || !native) {
        qWarning() << "Cannot open Android audio device" << id << ":" << oboe::convertToText(result);
        return nullptr;
    }
    bool captureRetained = false;
    bool endpointOpened = false;
    auto cleanup = qScopeGuard([&]() {
        closeNative(native);
        if (endpointOpened)
            endpoint->close();
        if (captureRetained)
            releaseCapture();
    });
    if (native->getAudioApi() != oboe::AudioApi::AAudio || native->getDeviceId() != deviceId ||
        native->getFormat() != oboe::AudioFormat::Float || native->getChannelCount() != int32_t(format.channelCount) ||
        native->getSampleRate() != int32_t(format.sampleRate) ||
        (mode == Input &&
         (native->getInputPreset() != oboe::InputPreset::Unprocessed || int32_t(native->getSessionId()) <= 0))) {
        qWarning() << "Android audio device did not honor the requested route, format or capture preset:" << id;
        return nullptr;
    }
    const auto openMode = mode == Input ? QIODevice::WriteOnly : QIODevice::ReadOnly;
    if (!endpoint->isOpen()) {
        if (!endpoint->open(openMode)) {
            qWarning("Cannot open the Android audio endpoint.");
            return nullptr;
        }
        endpointOpened = true;
    } else if ((mode == Input && !endpoint->isWritable()) || (mode == Output && !endpoint->isReadable())) {
        qWarning("The Android audio endpoint has the wrong direction.");
        return nullptr;
    }
    if (mode == Input) {
        captureRetained = retainCapture();
        if (!captureRetained) {
            qWarning("Cannot retain the Android foreground measurement service.");
            return nullptr;
        }
    }
    result = native->start();
    if (result != oboe::Result::OK || native->getDeviceId() != deviceId) {
        qWarning() << "Cannot start the requested Android audio route:" << oboe::convertToText(result);
        return nullptr;
    }

    auto state = std::make_shared<OboeStreamState>();
    state->native = native;
    state->android = m_android;
    state->endpoint = endpoint;
    state->direction = mode;
    state->deviceId = deviceId;
    state->sessionId = int32_t(native->getSessionId());
    state->channels = format.channelCount;
    state->sampleRate = format.sampleRate;
    state->captureRetained = captureRetained;
    state->transferFrames =
        std::clamp(native->getFramesPerBurst() * 2, MinimumTransferFrames, int(MaximumInputFramesPerPacket));
    state->buffer.resize(std::size_t(state->transferFrames) * state->channels);
    auto* stream = new Stream(format);
    state->stream = stream;
    state->thread = QThread::create([state]() { runOboe(*state); });
    state->thread->setObjectName("Android audio " + id);
    connect(
        stream, &Stream::closeMe, this,
        [state, endpoint, stream]() {
            state->stopping.store(true, std::memory_order_release);
            state->thread->wait();
            delete state->thread;
            state->thread = nullptr;
            closeNative(state->native);
            state->native.reset();
            if (endpoint->isOpen())
                endpoint->close();
            if (state->captureRetained)
                releaseCapture();
            stream->deleteLater();
        },
        Qt::DirectConnection);
    connect(this, &AndroidOboePlugin::stopStreams, stream, &Stream::close, Qt::DirectConnection);
    cleanup.dismiss();
    state->thread->start();
    return stream;
}

} // namespace audio
