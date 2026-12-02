#pragma once

#include "audio/deviceinfo.h"
#include "audio/format.h"

#include <QObject>
#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>
#include <atomic>
#include <functional>
#include <memory>

class QIODevice;
class QLockFile;
class QTemporaryDir;

namespace workspace {
class Workspace;
}

namespace EventAudioPlayerState
{
    Q_NAMESPACE
    QML_NAMED_ELEMENT(EventAudioPlayerState)
    enum State { Unknown, Idle, Preparing, Playing, Stopping, Error };
    Q_ENUM_NS(State)
}

namespace audio {

class Stream;
class BufferedEventClip;

class EventAudioPlayer : public QObject
{
    Q_OBJECT
    Q_PROPERTY(EventAudioPlayerState::State state READ stateValue NOTIFY stateChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    Q_PROPERTY(QString measurementId READ measurementId NOTIFY stateChanged)
    Q_PROPERTY(QString clipId READ clipId NOTIFY stateChanged)

public:
    struct OutputServices
    {
        std::function<audio::DeviceInfo::List()> devices;
        std::function<QString(const QString &)> deviceKey;
        std::function<audio::Format(const QString &)> format;
        std::function<audio::Stream *(const QString &, QIODevice *, const audio::Format &)> open;
        std::function<bool(QString &)> playbackGuard;
    };

    EventAudioPlayer(workspace::Workspace *workspace, const QString &workerDirectory,
                     OutputServices services, QObject *parent = nullptr);
    ~EventAudioPlayer() override;

    QString state() const;
    EventAudioPlayerState::State stateValue() const;
    QString lastError() const;
    QString measurementId() const;
    QString clipId() const;
    bool busy() const;
    bool usesMeasurement(const QStringList &measurementIds) const;

    Q_INVOKABLE QJsonArray outputDevices() const;
    Q_INVOKABLE bool play(const QString &measurementId, const QString &measurementPointId, const QString &clipId,
                          const QString &deviceId, const QVariantList &channels,
                          double volumeDb, bool headphonesConfirmed);
    Q_INVOKABLE void stop();
    void refreshOutputDevices();

signals:
    void stateChanged();
    void lastErrorChanged();
    void outputDevicesChanged();

private:
    struct Prepared;
    bool selectedDeviceAvailable() const;
    void finishPreparation(const Prepared &prepared, quint64 generation);
    void monitorOutput();
    void closeOutput();
    void setState(const QString &state);
    bool fail(const QString &message);

    workspace::Workspace *m_workspace;
    QString m_workerDirectory;
    OutputServices m_services;
    QString m_state = "idle";
    QString m_lastError;
    QString m_measurementId;
    QString m_clipId;
    QString m_measurementState;
    QVariantMap m_recordingEvidence;
    audio::DeviceInfo m_device;
    QString m_deviceKey;
    QVector<int> m_channels;
    float m_gain = 0;
    quint32 m_sampleRate = 0;
    quint64 m_generation = 0;
    std::shared_ptr<std::atomic<bool>> m_cancel;
    std::shared_ptr<std::atomic<int>> m_outputState;
    std::shared_ptr<QTemporaryDir> m_staging;
    std::unique_ptr<QLockFile> m_checkPlaybackLock;
    std::unique_ptr<BufferedEventClip> m_buffer;
    QPointer<audio::Stream> m_stream;
    QTimer m_monitor;
    QElapsedTimer m_callbackAge;
    quint64 m_lastCallbackCount = 0;
};

} // namespace audio
