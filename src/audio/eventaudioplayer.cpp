#include "eventaudioplayer.h"

#include "audio/stream.h"
#include "common/wavfile.h"
#include "storage/eventaudioarchive.h"
#include "worker/workerserver.h"
#include "workspace/workspace.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QIODevice>
#include <QJsonArray>
#include <QLockFile>
#include <QPromise>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QtEndian>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <new>
#include <system_error>
#include <thread>
#include <vector>

namespace audio
{
namespace
{

constexpr quint64 MinimumBufferFrames = 65536;
constexpr int MaximumOutputChannels = 64;
constexpr int OutputMuted = 0;
constexpr int OutputArmed = 1;
constexpr int OutputInvalid = 2;

quint64 bufferFrames(quint32 sampleRate)
{
    return std::max(MinimumBufferFrames, quint64(sampleRate) * 2);
}

float decodeSample(const char* data)
{
    const auto bits = qFromLittleEndian<quint32>(data);
    float sample = 0;
    static_assert(sizeof(sample) == sizeof(bits), "Float32 samples are required");
    std::memcpy(&sample, &bits, sizeof(sample));
    return sample;
}

bool canonicalId(const QString& id)
{
    const QUuid value(id);
    return !value.isNull() && value.toString(QUuid::WithoutBraces) == id;
}

} // namespace

struct EventAudioPlayer::Prepared {
    std::shared_ptr<QTemporaryDir> staging;
    QString audioPath;
    QByteArray initialSamples;
    quint64 sampleCount = 0;
    quint32 sampleRate = 0;
    QString error;
};

class BufferedEventClip final : public QIODevice
{
public:
    enum Error { NoError, InvalidOutput, ReadFailure, Underrun };

    BufferedEventClip(const QString& path, quint32 sampleRate, quint64 sampleCount, const QByteArray& initialSamples,
                      int channelCount, const QVector<int>& channels, float gain,
                      const std::shared_ptr<std::atomic<int>>& outputState)
        : m_path(path), m_sampleRate(sampleRate), m_sampleCount(sampleCount), m_channelCount(channelCount),
          m_channels(channels), m_gain(gain), m_outputState(outputState), m_ring(std::size_t(bufferFrames(sampleRate)))
    {
        const auto initialFrames = quint64(initialSamples.size()) / sizeof(float);
        for (quint64 index = 0; index < initialFrames; ++index)
            m_ring[std::size_t(index)] = decodeSample(initialSamples.constData() + index * sizeof(float));
        m_written.store(initialFrames, std::memory_order_relaxed);
    }

    ~BufferedEventClip() override
    {
        m_stop.store(true, std::memory_order_release);
        if (m_feeder.joinable())
            m_feeder.join();
    }

    bool start(QString& error)
    {
        if (!open(QIODevice::ReadOnly | QIODevice::Unbuffered)) {
            error = QStringLiteral("Cannot initialize the event-audio output buffer.");
            return false;
        }
        if (m_written.load(std::memory_order_relaxed) < m_sampleCount) {
            try {
                m_feeder = std::thread([this]() { feed(); });
            } catch (const std::system_error& failure) {
                error = QStringLiteral("Cannot start the event-audio reader: %1")
                            .arg(QString::fromLocal8Bit(failure.what()));
                close();
                return false;
            }
        }
        return true;
    }

    bool isSequential() const override { return true; }
    Error error() const { return Error(m_error.load(std::memory_order_acquire)); }
    bool finished() const { return m_finished.load(std::memory_order_acquire); }
    quint64 callbackCount() const { return m_callbacks.load(std::memory_order_acquire); }
    quint64 maximumCallbackFrames() const { return m_maxCallback.load(std::memory_order_acquire); }
    void setQueueDepth(size_t depth) { m_queueDepth = depth; }

protected:
    qint64 readData(char* data, qint64 length) override
    {
        if (length <= 0)
            return 0;
        std::memset(data, 0, std::size_t(length));
        const auto frameBytes = qint64(m_channelCount) * qint64(sizeof(float));
        if (length % frameBytes != 0) {
            setError(InvalidOutput);
            return length;
        }
        const auto frames = quint64(length / frameBytes);
        m_callbacks.fetch_add(1, std::memory_order_release);
        auto maximum = m_maxCallback.load(std::memory_order_relaxed);
        while (frames > maximum && !m_maxCallback.compare_exchange_weak(maximum, frames, std::memory_order_release,
                                                                        std::memory_order_relaxed)) {
        }
        if (m_outputState->load(std::memory_order_acquire) != OutputArmed || error() != NoError)
            return length;

        const auto read = m_read.load(std::memory_order_relaxed);
        const auto written = m_written.load(std::memory_order_acquire);
        const auto count = std::min(frames, written - read);
        for (quint64 index = 0; index < count; ++index) {
            if (m_outputState->load(std::memory_order_acquire) != OutputArmed)
                break;
            const auto input = m_ring[std::size_t((read + index) % m_ring.size())];
            const auto output = std::isfinite(input) ? std::clamp(input, -1.0f, 1.0f) * m_gain : 0.0f;
            for (const auto channel : m_channels) {
                const auto offset = (index * quint64(m_channelCount) + quint64(channel)) * sizeof(float);
                std::memcpy(data + offset, &output, sizeof(output));
            }
        }
        m_read.store(read + count, std::memory_order_release);
        if (count < frames) {
            if (read + count < m_sampleCount) {
                setError(Underrun);
            } else {
                m_silentFrames += frames - count;
                const auto tail = std::max(quint64(m_sampleRate),
                                           quint64(m_queueDepth + 1) * m_maxCallback.load(std::memory_order_relaxed));
                if (m_silentFrames >= tail)
                    m_finished.store(true, std::memory_order_release);
            }
        }
        return length;
    }

    qint64 writeData(const char*, qint64) override { return -1; }

private:
    void setError(Error error)
    {
        int expected = NoError;
        m_error.compare_exchange_strong(expected, error, std::memory_order_release);
        m_outputState->store(OutputInvalid, std::memory_order_release);
    }

    void feed()
    {
        QFile input(m_path);
        auto written = m_written.load(std::memory_order_relaxed);
        if (!input.open(QIODevice::ReadOnly) ||
            !input.seek(WavFile::Float32MonoHeaderBytes + qint64(written * sizeof(float)))) {
            setError(ReadFailure);
            return;
        }
        std::array<char, 16384> bytes;
        while (written < m_sampleCount && !m_stop.load(std::memory_order_acquire)) {
            const auto read = m_read.load(std::memory_order_acquire);
            const auto free = quint64(m_ring.size()) - (written - read);
            if (!free) {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                continue;
            }
            const auto count = std::min({free, quint64(bytes.size() / sizeof(float)), m_sampleCount - written});
            const auto size = qint64(count * sizeof(float));
            if (input.read(bytes.data(), size) != size) {
                setError(ReadFailure);
                return;
            }
            for (quint64 index = 0; index < count; ++index)
                m_ring[std::size_t((written + index) % m_ring.size())] =
                    decodeSample(bytes.data() + index * sizeof(float));
            written += count;
            m_written.store(written, std::memory_order_release);
        }
    }

    QString m_path;
    quint32 m_sampleRate;
    quint64 m_sampleCount;
    int m_channelCount;
    QVector<int> m_channels;
    float m_gain;
    std::shared_ptr<std::atomic<int>> m_outputState;
    std::vector<float> m_ring;
    std::thread m_feeder;
    std::atomic<bool> m_stop{false};
    std::atomic<bool> m_finished{false};
    std::atomic<int> m_error{NoError};
    std::atomic<quint64> m_written{0};
    std::atomic<quint64> m_read{0};
    std::atomic<quint64> m_callbacks{0};
    std::atomic<quint64> m_maxCallback{0};
    quint64 m_silentFrames = 0;
    size_t m_queueDepth = 0;
};

EventAudioPlayer::EventAudioPlayer(workspace::Workspace* workspace, const QString& workerDirectory,
                                   OutputServices services, QObject* parent)
    : QObject(parent), m_workspace(workspace), m_workerDirectory(workerDirectory), m_services(std::move(services))
{
    m_monitor.setInterval(50);
    connect(&m_monitor, &QTimer::timeout, this, &EventAudioPlayer::monitorOutput);
    if (m_workspace) {
        connect(m_workspace, &workspace::Workspace::measurementsChanged, this, [this]() {
            if (!busy())
                return;
            const auto measurements = m_workspace->measurements();
            const auto current =
                std::find_if(measurements.cbegin(), measurements.cend(), [this](const QVariant& entry) {
                    return entry.toMap().value("id").toString() == m_measurementId;
                });
            if (current == measurements.cend() || current->toMap().value("state").toString() != m_measurementState ||
                (m_measurementState == "recorded" &&
                 current->toMap().value("recordingEvidence").toMap() != m_recordingEvidence))
                stop();
        });
    }
}

EventAudioPlayer::~EventAudioPlayer()
{
    if (m_cancel)
        m_cancel->store(true, std::memory_order_release);
    closeOutput();
}

QString EventAudioPlayer::state() const
{
    return m_state;
}
EventAudioPlayerState::State EventAudioPlayer::stateValue() const
{
    if (m_state == QStringLiteral("idle"))
        return EventAudioPlayerState::Idle;
    if (m_state == QStringLiteral("preparing"))
        return EventAudioPlayerState::Preparing;
    if (m_state == QStringLiteral("playing"))
        return EventAudioPlayerState::Playing;
    if (m_state == QStringLiteral("stopping"))
        return EventAudioPlayerState::Stopping;
    if (m_state == QStringLiteral("error"))
        return EventAudioPlayerState::Error;
    return EventAudioPlayerState::Unknown;
}
QString EventAudioPlayer::lastError() const
{
    return m_lastError;
}
QString EventAudioPlayer::measurementId() const
{
    return m_measurementId;
}
QString EventAudioPlayer::clipId() const
{
    return m_clipId;
}
bool EventAudioPlayer::busy() const
{
    return m_state == "preparing" || m_state == "stopping" || m_state == "playing";
}
bool EventAudioPlayer::usesMeasurement(const QStringList& ids) const
{
    return busy() && ids.contains(m_measurementId);
}

void EventAudioPlayer::setState(const QString& state)
{
    if (m_state != state) {
        m_state = state;
        emit stateChanged();
    }
}

bool EventAudioPlayer::fail(const QString& message)
{
    closeOutput();
    m_lastError = message;
    qWarning().noquote() << "Event-audio playback:" << message;
    emit lastErrorChanged();
    setState("error");
    return false;
}

QJsonArray EventAudioPlayer::outputDevices() const
{
    QVariantList result;
    if (!m_services.devices || !m_services.deviceKey)
        return {};
    for (const auto& device : m_services.devices()) {
        if (device.id().isEmpty() || device.name().isEmpty() || device.outputChannels().isEmpty() ||
            device.outputChannels().size() > MaximumOutputChannels || m_services.deviceKey(device.id()).isEmpty())
            continue;
        result.append(QVariantMap{{"id", device.id()},
                                  {"name", device.name()},
                                  {"backend", device.pluginName()},
                                  {"channels", device.outputChannels()}});
    }
    return QJsonArray::fromVariantList(result);
}

bool EventAudioPlayer::selectedDeviceAvailable() const
{
    if (!m_services.devices || !m_services.deviceKey)
        return false;
    int matches = 0;
    for (const auto& device : m_services.devices()) {
        if (device.id() != m_device.id())
            continue;
        ++matches;
        if (device.name() != m_device.name() || device.pluginName() != m_device.pluginName() ||
            device.outputChannels() != m_device.outputChannels())
            return false;
    }
    return matches == 1 && !m_deviceKey.isEmpty() && m_services.deviceKey(m_device.id()) == m_deviceKey;
}

bool EventAudioPlayer::play(const QString& measurementId, const QString& measurementPointId, const QString& clipId,
                            const QString& deviceId, const QVariantList& channels, double volumeDb,
                            bool headphonesConfirmed)
{
    if (busy()) {
        m_lastError = tr("Stop the current event-audio review before starting another.");
        qWarning().noquote() << "Event-audio playback:" << m_lastError;
        emit lastErrorChanged();
        return false;
    }
    m_lastError.clear();
    emit lastErrorChanged();
    if (!m_workspace || !m_services.devices || !m_services.deviceKey || !m_services.format || !m_services.open ||
        !m_services.playbackGuard || m_workerDirectory.isEmpty())
        return fail(tr("Local event-audio playback is unavailable."));
    if (!canonicalId(measurementId) || !canonicalId(measurementPointId) || !canonicalId(clipId) || deviceId.isEmpty() ||
        !headphonesConfirmed || !std::isfinite(volumeDb) || volumeDb < -60.0 || volumeDb > 0.0 || channels.isEmpty() ||
        channels.size() > 2)
        return fail(tr(
            "Choose an event, explicitly confirm headphones, select one or two output channels and a playback level from -60 to 0 dB."));
    QString guardError;
    if (!m_services.playbackGuard(guardError))
        return fail(guardError.isEmpty() ? tr("A guided check or unconfirmed worker state prevents playback.")
                                         : guardError);

    int matches = 0;
    for (const auto& device : m_services.devices()) {
        if (device.id() == deviceId) {
            m_device = device;
            ++matches;
        }
    }
    if (matches != 1 || m_device.name().isEmpty() || m_device.outputChannels().isEmpty() ||
        m_device.outputChannels().size() > MaximumOutputChannels)
        return fail(tr("The selected output device is unavailable or ambiguous."));
    m_deviceKey = m_services.deviceKey(deviceId);
    if (m_deviceKey.isEmpty())
        return fail(tr("The selected output device has no verifiable identity."));
    m_channels.clear();
    for (const auto& value : channels) {
        bool ok = false;
        const auto number = value.toDouble(&ok);
        if (!ok || !std::isfinite(number) || std::floor(number) != number || number < 0 ||
            number >= m_device.outputChannels().size() || m_channels.contains(int(number)))
            return fail(tr("Choose distinct channels belonging to the selected output."));
        m_channels.append(int(number));
    }

    storage::EventAudioInventory inventory;
    QString measurementState;
    if (!m_workspace->eventAudioInventory(measurementId, measurementPointId, inventory, measurementState))
        return fail(m_workspace->lastError());
    if (inventory.frozen && !inventory.frozenDigests.contains(clipId))
        return fail(tr("The selected clip is not part of the frozen recording evidence."));
    m_measurementId = measurementId;
    m_clipId = clipId;
    m_measurementState = measurementState;
    m_recordingEvidence.clear();
    for (const auto& entry : m_workspace->measurements())
        if (entry.toMap().value("id").toString() == measurementId)
            m_recordingEvidence = entry.toMap().value("recordingEvidence").toMap();
    m_gain = float(std::pow(10.0, volumeDb / 20.0));
    m_cancel = std::make_shared<std::atomic<bool>>(false);
    const auto cancel = m_cancel;
    const auto generation = ++m_generation;
    auto promise = std::make_shared<QPromise<Prepared>>();
    promise->start();
    auto* watcher = new QFutureWatcher<Prepared>(this);
    connect(watcher, &QFutureWatcher<Prepared>::finished, this, [this, watcher, generation]() {
        const auto prepared = watcher->result();
        watcher->deleteLater();
        finishPreparation(prepared, generation);
    });
    watcher->setFuture(promise->future());
    setState("preparing");
    QThreadPool::globalInstance()->start([promise, inventory, clipId, cancel]() {
        Prepared prepared;
        const auto finish = [&]() {
            promise->addResult(prepared);
            promise->finish();
        };
        QVector<storage::EventAudioEvidence> events;
        if (!storage::EventAudioArchive::inspectInventory(inventory, events, prepared.error)) {
            finish();
            return;
        }
        const auto event = std::find_if(events.cbegin(), events.cend(), [&](const storage::EventAudioEvidence& item) {
            return item.metadata.value("id").toString() == clipId;
        });
        if (event == events.cend()) {
            prepared.error = tr("The selected event clip is unavailable.");
            finish();
            return;
        }
        if (cancel->load(std::memory_order_acquire)) {
            finish();
            return;
        }
        const auto root = QFileInfo(QDir::tempPath()).canonicalFilePath();
        if (root.isEmpty()) {
            prepared.error = tr("Cannot resolve a private temporary directory for event-audio review.");
            finish();
            return;
        }
        prepared.staging = std::make_shared<QTemporaryDir>(QDir(root).filePath("ofm-event-review-XXXXXX"));
        if (!prepared.staging->isValid() ||
            !QFile::setPermissions(prepared.staging->path(),
                                   QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner)) {
            prepared.error = tr("Cannot create a private event-audio review directory.");
            finish();
            return;
        }
        QJsonArray files;
        if (!storage::EventAudioArchive::copyVerifiedClip(*event, prepared.staging->path(), files, prepared.error)) {
            finish();
            return;
        }
        if (cancel->load(std::memory_order_acquire)) {
            finish();
            return;
        }
        bool firstOk = false, endOk = false;
        const auto first = event->metadata.value("firstSample").toString().toULongLong(&firstOk);
        const auto end = event->metadata.value("endSample").toString().toULongLong(&endOk);
        const auto rate = event->metadata.value("sampleRate").toInt();
        if (!firstOk || !endOk || end <= first || rate < 1 || rate > 1536000) {
            prepared.error = tr("The selected event clip has no playable sample data.");
            finish();
            return;
        }
        prepared.sampleCount = end - first;
        prepared.sampleRate = quint32(rate);
        prepared.audioPath = QDir(prepared.staging->path()).filePath(event->metadata.value("audioFile").toString());
        QFile audio(prepared.audioPath);
        const auto initialBytes =
            qint64(std::min(prepared.sampleCount, bufferFrames(prepared.sampleRate)) * sizeof(float));
        if (!audio.open(QIODevice::ReadOnly) || !audio.seek(WavFile::Float32MonoHeaderBytes) ||
            (prepared.initialSamples = audio.read(initialBytes)).size() != initialBytes) {
            prepared.error = tr("Cannot buffer the verified event audio: %1").arg(audio.errorString());
            finish();
            return;
        }
        finish();
    });
    return true;
}

void EventAudioPlayer::finishPreparation(const Prepared& prepared, quint64 generation)
{
    if (generation != m_generation)
        return;
    if (m_cancel && m_cancel->load(std::memory_order_acquire)) {
        m_cancel.reset();
        m_measurementId.clear();
        m_clipId.clear();
        setState("idle");
        return;
    }
    m_cancel.reset();
    if (!prepared.error.isEmpty()) {
        fail(prepared.error);
        return;
    }
    QString error;
    if (!m_services.playbackGuard(error)) {
        fail(error.isEmpty() ? tr("A guided check or unconfirmed worker state prevents playback.") : error);
        return;
    }
    if (!selectedDeviceAvailable()) {
        fail(tr("The selected output device changed during verification. Choose it again."));
        return;
    }
    if (!QDir().mkpath(m_workerDirectory) ||
        !QFile::setPermissions(m_workerDirectory,
                               QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner)) {
        fail(tr("Cannot secure the guided-check ownership directory."));
        return;
    }
    auto lock = std::make_unique<QLockFile>(worker::WorkerServer::checkPlaybackLockPath(m_workerDirectory));
    lock->setStaleLockTime(0);
    if (!lock->tryLock(0)) {
        fail(lock->error() == QLockFile::LockFailedError
                 ? tr("A guided check or another event-audio review is active.")
                 : tr("Cannot establish exclusive ownership for event-audio review."));
        return;
    }
    m_checkPlaybackLock = std::move(lock);
    auto format = m_services.format(m_device.id());
    if (!format.isValid() || format.channelCount != unsigned(m_device.outputChannels().size())) {
        fail(tr("The selected output format is unavailable or changed."));
        return;
    }
    format.sampleRate = prepared.sampleRate;
    m_sampleRate = prepared.sampleRate;
    m_outputState = std::make_shared<std::atomic<int>>(OutputMuted);
    m_staging = prepared.staging;
    try {
        m_buffer = std::make_unique<BufferedEventClip>(prepared.audioPath, prepared.sampleRate, prepared.sampleCount,
                                                       prepared.initialSamples, int(format.channelCount), m_channels,
                                                       m_gain, m_outputState);
    } catch (const std::bad_alloc&) {
        fail(tr("Cannot allocate the bounded event-audio buffer."));
        return;
    }
    if (!m_buffer->start(error)) {
        fail(error);
        return;
    }
    m_stream = m_services.open(m_device.id(), m_buffer.get(), format);
    if (!m_stream || !m_stream->active()) {
        fail(tr("Cannot open the selected output; it may already be in use."));
        return;
    }
    const auto outputState = m_outputState;
    connect(
        m_stream, &audio::Stream::sampleRateChanged, this,
        [outputState]() { outputState->store(OutputInvalid, std::memory_order_release); }, Qt::DirectConnection);
    connect(
        m_stream, &audio::Stream::sampleRateChanged, this,
        [this, generation]() {
            if (generation == m_generation && m_state == "playing")
                fail(tr("The output sample rate changed; event-audio review stopped."));
        },
        Qt::QueuedConnection);
    if (m_stream->format().sampleRate != format.sampleRate || m_stream->format().channelCount != format.channelCount ||
        m_stream->depth() < 1 || m_stream->depth() > 16 || !selectedDeviceAvailable()) {
        fail(tr("The opened output does not match the confirmed device and sample format."));
        return;
    }
    m_buffer->setQueueDepth(m_stream->depth());
    connect(m_stream, &QObject::destroyed, this, [this, generation]() {
        if (generation == m_generation && m_state == "playing")
            fail(tr("The output device closed during event-audio review."));
    });
    m_lastCallbackCount = m_buffer->callbackCount();
    m_callbackAge.start();
    int expected = OutputMuted;
    if (!m_outputState->compare_exchange_strong(expected, OutputArmed, std::memory_order_acq_rel)) {
        fail(tr("The output or verified audio changed before playback could start."));
        return;
    }
    setState("playing");
    m_monitor.start();
}

void EventAudioPlayer::monitorOutput()
{
    if (!m_stream || !m_stream->active() || !m_buffer) {
        fail(tr("The output device closed during event-audio review."));
        return;
    }
    switch (m_buffer->error()) {
    case BufferedEventClip::InvalidOutput:
        fail(tr("The output requested an invalid audio frame."));
        return;
    case BufferedEventClip::ReadFailure:
        fail(tr("The verified event-audio copy could not be read."));
        return;
    case BufferedEventClip::Underrun:
        fail(tr("Event-audio playback stopped because the buffered reader could not keep up."));
        return;
    case BufferedEventClip::NoError:
        break;
    }
    if (m_buffer->finished()) {
        stop();
        return;
    }
    const auto callbacks = m_buffer->callbackCount();
    if (callbacks != m_lastCallbackCount) {
        m_lastCallbackCount = callbacks;
        m_callbackAge.restart();
    } else {
        const auto frames = std::min(m_buffer->maximumCallbackFrames(), quint64(m_sampleRate) * 40);
        const auto interval = qint64(std::min<quint64>(120000, frames * 3000 / m_sampleRate + 5000));
        if (m_callbackAge.elapsed() > interval)
            fail(tr("The output device stopped requesting event-audio data."));
    }
}

void EventAudioPlayer::closeOutput()
{
    m_monitor.stop();
    if (m_outputState)
        m_outputState->store(OutputInvalid, std::memory_order_release);
    if (m_stream) {
        disconnect(m_stream, nullptr, this, nullptr);
        m_stream->close();
        m_stream = nullptr;
    }
    m_buffer.reset();
    m_outputState.reset();
    m_staging.reset();
    m_checkPlaybackLock.reset();
}

void EventAudioPlayer::stop()
{
    if (m_state == "preparing" || m_state == "stopping") {
        if (m_cancel)
            m_cancel->store(true, std::memory_order_release);
        setState("stopping");
        return;
    }
    ++m_generation;
    closeOutput();
    m_measurementId.clear();
    m_clipId.clear();
    setState("idle");
}

void EventAudioPlayer::refreshOutputDevices()
{
    emit outputDevicesChanged();
    if (m_state == "playing" && !selectedDeviceAvailable())
        fail(tr("The confirmed output device changed; event-audio review stopped."));
}

} // namespace audio
