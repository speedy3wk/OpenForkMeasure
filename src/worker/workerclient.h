#ifndef WORKER_WORKERCLIENT_H
#define WORKER_WORKERCLIENT_H

#include <QObject>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QLocalSocket>
#include <QTimer>
#include <QVariantMap>
#include <QHash>
#include <QSet>
#include <QQueue>
#include <functional>
#include <optional>

#include "workspace/workspacevalues.h"

namespace worker
{

class WorkerClient : public QObject
{
    Q_OBJECT
    Q_PROPERTY(ConnectionState::State connectionState READ connectionStateValue NOTIFY connectionStateChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged FINAL)
    Q_PROPERTY(workspace::WorkerStatus status READ statusSnapshot NOTIFY statusChanged FINAL)
    Q_PROPERTY(QString lastUpdateUtc READ lastUpdateUtc NOTIFY statusChanged)
    Q_PROPERTY(bool statusFresh READ statusFresh NOTIFY statusChanged FINAL)
    Q_PROPERTY(bool launchSupported READ launchSupported CONSTANT)
    Q_PROPERTY(workspace::Recording recording READ recordingSnapshot NOTIFY recordingChanged)
    Q_PROPERTY(workspace::Recordings recordings READ recordingSnapshots NOTIFY recordingsChanged FINAL)
    Q_PROPERTY(bool recordingMayBeActive READ recordingMayBeActive NOTIFY statusChanged)
    Q_PROPERTY(int activeCheckCount READ activeCheckCount NOTIFY statusChanged FINAL)
    Q_PROPERTY(int activeRecordingCount READ activeRecordingCount NOTIFY statusChanged FINAL)

public:
    WorkerClient(const QString& stateDirectory, const QString& workerExecutable, const QStringList& workerArguments,
                 QObject* parent = nullptr);
    ~WorkerClient() override;

    QString connectionState() const;
    ConnectionState::State connectionStateValue() const;
    QString lastError() const;
    QVariantMap status() const;
    workspace::WorkerStatus statusSnapshot() const;
    QString lastUpdateUtc() const;
    bool statusFresh() const;
    bool launchSupported() const;
    QVariantMap recording() const;
    workspace::Recording recordingSnapshot() const;
    QVariantMap recordings() const;
    workspace::Recordings recordingSnapshots() const;
    QVariantMap recordingFor(QString measurementId) const;
    qint64 recordingAgeMs(const QString& measurementId) const;
    Q_INVOKABLE bool observeRecording(QString measurementId, QString observerId);
    Q_INVOKABLE void releaseRecording(QString measurementId, QString observerId);
    bool recordingMayBeActive() const;
    int activeCheckCount() const;
    int activeRecordingCount() const;
    bool guidedCheckMayBeActive() const;
    Q_INVOKABLE bool sourceMayBeRecording(const QString& sourceId) const;
    using GuidedCheckStartGuard = std::function<bool(QString&)>;
    void setGuidedCheckStartGuard(const GuidedCheckStartGuard& guard);
    void setApplicationSuspended(bool suspended);
    Q_INVOKABLE bool startRecording(const QVariantMap& measurement);
    Q_INVOKABLE bool stopRecording(const QString& measurementId);
    Q_INVOKABLE bool watchRecording(const QString& measurementId);

    Q_INVOKABLE void connectToWorker(bool launchIfNeeded = true);
    Q_INVOKABLE void disconnectFromWorker();
    Q_INVOKABLE bool shutdownIdleWorker();
    Q_INVOKABLE void prepareForAppExit();

signals:
    void connectionStateChanged();
    void lastErrorChanged();
    void statusChanged();
    void workerLaunched(qint64 processId);
    void recordingChanged();
    void recordingsChanged();
    void exitPreparationFinished(bool success, const QString& error);

private:
    void attemptConnection();
    void onConnected();
    void onDisconnected();
    void readReplies();
    void handleReply(const QJsonObject& reply);
    void handleErrorReply(const QString& method, const QString& requestedMeasurement, const QJsonObject& error);
    void handleAuthenticateResult(const QJsonObject& result);
    bool validStatusResult(const QJsonObject& result);
    void applyStatusResult(const QJsonObject& result);
    void handleMeasurementResult(const QString& method, const QString& requestedMeasurement, const QJsonObject& result);
    bool send(const QString& method, const QJsonObject& arguments = {});
    void setState(const QString& state);
    void clearStatus();
    void fail(const QString& message);
    bool recordingCommand(const QString& method, const QJsonObject& arguments);
    void dispatch();
    void publishRecording(const QString& measurementId, QVariantMap snapshot,
                          std::optional<workspace::Recording> typedSnapshot = std::nullopt);
    void updateObservation(const QString& measurementId);
    void focusRecording(const QString& measurementId);
    void clearRequests();
    void finishExitPreparation(const QString& error = {});
    QString requestMeasurement(const QString& method, const QJsonObject& arguments) const;
    QString pendingCommandFor(const QString& measurementId) const;
    bool rejectRecording(const QString& measurementId, const QString& message);

    QString m_directory;
    QString m_executable;
    QStringList m_arguments;
    QLocalSocket m_socket;
    QTimer m_retry;
    QTimer m_heartbeat;
    QTimer m_replyDeadline;
    QElapsedTimer m_connectDeadline;
    QByteArray m_buffer;
    QString m_state = "disconnected";
    QString m_lastError;
    QVariantMap m_status;
    QString m_lastUpdateUtc;
    QString m_instanceId;
    QString m_pendingId;
    QString m_pendingMethod;
    QString m_pendingMeasurement;
    quint64 m_nextRequest = 0;
    bool m_wanted = false;
    bool m_launchIfNeeded = false;
    bool m_launched = false;
    bool m_shutdownRequested = false;
    bool m_exitPreparationPending = false;
    bool m_exitPrepared = false;
    QVariantMap m_recording;
    QVariantMap m_recordings;
    mutable QHash<QString, workspace::Recording> m_cachedRecordingsById;
    mutable workspace::Recordings m_cachedRecordingSnapshots;
    mutable QSet<QString> m_dirtyRecordingIds;
    mutable bool m_recordingSnapshotsDirty = true;
    bool m_recordingsNotifyPending = false;
    bool m_legacyRecordingDirty = false;
    QHash<QString, QSet<QString>> m_observers;
    QHash<QString, QElapsedTimer> m_recordingAges;
    QSet<QString> m_startedMeasurements;
    QSet<QString> m_startingMeasurements;
    QString m_legacyMeasurement;
    QString m_lastPolledMeasurement;
    struct Command {
        QString method;
        QJsonObject arguments;
    };
    QQueue<Command> m_commands;
    QElapsedTimer m_statusAge;
    bool m_statusWasFresh = false;
    QElapsedTimer m_pollAge;
    bool m_lastRequestWasPoll = false;
    bool m_recordingMayBeActive = false;
    bool m_applicationSuspended = false;
    GuidedCheckStartGuard m_guidedCheckStartGuard;
};

} // namespace worker

#endif
