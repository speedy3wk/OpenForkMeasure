#ifndef WORKER_WORKERSERVER_H
#define WORKER_WORKERSERVER_H

#include <QObject>
#include <QHash>
#include <QJsonObject>
#include <QLocalServer>
#include <QTimer>
#include <memory>
#include "workerinput.h"
#include "recording.h"
#include <map>
#include <QJsonArray>

class QLocalSocket;
class QLockFile;

namespace worker {

class WorkerServer : public QObject
{
    Q_OBJECT

public:
    enum class StartResult { Started, AlreadyRunning, Failed };
    static constexpr int ProtocolVersion = 1;
    static constexpr int MaximumRequestBytes = worker::inputprotocol::MaximumControlBytes;
    // Eight committed point timelines may exceed the small control-request
    // limit. Responses remain explicitly bounded independently of requests.
    static constexpr int MaximumReplyBytes = 4 * 1024 * 1024;

    explicit WorkerServer(const QString &stateDirectory, QObject *parent = nullptr);
    ~WorkerServer() override;

    StartResult start();
    void setInputOpener(const WorkerInputOpener &opener);
    void setInputGainReader(const WorkerInputGainReader &reader);
    QString lastError() const;
    static QString endpointName(const QString &stateDirectory);
    static QString keyPath(const QString &stateDirectory);
    static QString checkPlaybackLockPath(const QString &stateDirectory);

signals:
    void shutdownRequested();

private:
    struct Connection
    {
        QByteArray buffer;
        bool authenticated = false;
        bool exitRequested = false;
        std::shared_ptr<WorkerInput> input;
    };

    void acceptConnections();
    void readRequests(QLocalSocket *socket);
    void dispatch(QLocalSocket *socket, const QJsonObject &request);
    void handleStatus(QLocalSocket *socket, const QString &id);
    void handleMeasurementStart(QLocalSocket *socket, const QString &id, const QJsonObject &request);
    void handleMeasurementQuery(QLocalSocket *socket, const QString &id, const QString &method,
                                const QJsonObject &request);
    void handleInputOpen(QLocalSocket *socket, const QString &id, const QJsonObject &request);
    void handleShutdownWhenUnused(QLocalSocket *socket, const QString &id);
    void handleShutdown(QLocalSocket *socket, const QString &id);
    bool reply(QLocalSocket *socket, const QString &id, const QJsonObject &result);
    void reject(QLocalSocket *socket, const QString &id, const QString &code, const QString &message,
                bool disconnect = true);
    void releaseCheckLockIfIdle();
    bool hasUnfinishedRecording() const;
    void shutdownIfUnused();
    StartResult fail(const QString &message);

    QString m_directory;
    QString m_lastError;
    QString m_instanceId;
    QString m_startedUtc;
    QByteArray m_token;
    QLocalServer m_server;
    std::unique_ptr<QLockFile> m_lock;
    QHash<QLocalSocket *, Connection> m_connections;
    bool m_started = false;
    bool m_stopping = false;
    WorkerInputOpener m_inputOpener;
    WorkerInputGainReader m_inputGainReader;
    std::unique_ptr<QLockFile> m_checkPlaybackLock;
    QTimer m_checkLockTimer;
    QTimer m_exitTimer;
    bool m_exitWhenUnused = false;
#ifdef Q_OS_ANDROID
    QTimer m_androidIdleTimer;
#endif
    int m_startingChecks = 0;
    std::map<QString, std::unique_ptr<Recording>> m_recordings;
    QJsonArray m_recoveredRecordings;
};

int runMeasurementWorker(int argc, char **argv, const WorkerInputOpener &inputOpener = {},
                         const WorkerInputGainReader &inputGainReader = {});

} // namespace worker

#endif
