#ifndef SOUNDLEVEL_WORKERCLIENT_H
#define SOUNDLEVEL_WORKERCLIENT_H

#include <QObject>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QLocalSocket>
#include <QTimer>
#include <QVariantMap>

namespace soundlevel {

class WorkerClient : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString connectionState READ connectionState NOTIFY connectionStateChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    Q_PROPERTY(QVariantMap status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString lastUpdateUtc READ lastUpdateUtc NOTIFY statusChanged)
    Q_PROPERTY(bool launchSupported READ launchSupported CONSTANT)

public:
    WorkerClient(const QString &stateDirectory, const QString &workerExecutable,
                 const QStringList &workerArguments, QObject *parent = nullptr);
    ~WorkerClient() override;

    QString connectionState() const;
    QString lastError() const;
    QVariantMap status() const;
    QString lastUpdateUtc() const;
    bool launchSupported() const;

    Q_INVOKABLE void connectToWorker(bool launchIfNeeded = true);
    Q_INVOKABLE void disconnectFromWorker();
    Q_INVOKABLE bool shutdownIdleWorker();

signals:
    void connectionStateChanged();
    void lastErrorChanged();
    void statusChanged();
    void workerLaunched(qint64 processId);

private:
    void attemptConnection();
    void onConnected();
    void onDisconnected();
    void readReplies();
    void handleReply(const QJsonObject &reply);
    bool send(const QString &method, const QJsonObject &arguments = {});
    void setState(const QString &state);
    void clearStatus();
    void fail(const QString &message);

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
    quint64 m_nextRequest = 0;
    bool m_wanted = false;
    bool m_launchIfNeeded = false;
    bool m_launched = false;
    bool m_shutdownRequested = false;
};

} // namespace soundlevel

#endif
