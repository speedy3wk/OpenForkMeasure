#include "iosworker.h"
#include "workerserver.h"

#include <QMetaObject>
#include <QThread>
#include <memory>
#include <mutex>

namespace worker
{
namespace
{

class IosWorkerThread : public QThread
{
public:
    IosWorkerThread(QString stateDirectory, WorkerInputOpener inputOpener, WorkerInputGainReader inputGainReader)
        : m_directory(std::move(stateDirectory)), m_inputOpener(std::move(inputOpener)),
          m_inputGainReader(std::move(inputGainReader))
    {
        setObjectName(QStringLiteral("MeasurementWorker"));
    }

    bool waitForStartup(QString& error)
    {
        std::unique_lock<std::mutex> lock(m_mutex);
        m_startedCondition.wait(lock, [this]() { return m_startupDone; });
        error = m_error;
        return m_started;
    }

protected:
    void run() override
    {
        WorkerServer server(m_directory);
        server.setInputOpener(m_inputOpener);
        server.setInputGainReader(m_inputGainReader);
        const auto result = server.start();
        const bool ok =
            result == WorkerServer::StartResult::Started || result == WorkerServer::StartResult::AlreadyRunning;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_started = ok;
            m_error = ok ? QString() : server.lastError();
            m_startupDone = true;
        }
        m_startedCondition.notify_all();
        if (result != WorkerServer::StartResult::Started)
            return;
        QObject::connect(&server, &WorkerServer::shutdownRequested, this, &QThread::quit);
        exec();
    }

private:
    QString m_directory;
    WorkerInputOpener m_inputOpener;
    WorkerInputGainReader m_inputGainReader;
    std::mutex m_mutex;
    std::condition_variable m_startedCondition;
    bool m_startupDone = false;
    bool m_started = false;
    QString m_error;
};

std::mutex& workerMutex()
{
    static std::mutex mutex;
    return mutex;
}

std::unique_ptr<IosWorkerThread>& workerThread()
{
    static std::unique_ptr<IosWorkerThread> thread;
    return thread;
}

} // namespace

bool startIosWorker(const QString& stateDirectory, const WorkerInputOpener& inputOpener,
                    const WorkerInputGainReader& inputGainReader, QString& error)
{
    std::lock_guard<std::mutex> lock(workerMutex());
    auto& thread = workerThread();
    if (thread && thread->isRunning())
        return true;
    if (thread) {
        thread->wait();
        thread.reset();
    }
    thread = std::make_unique<IosWorkerThread>(stateDirectory, inputOpener, inputGainReader);
    thread->start();
    if (!thread->waitForStartup(error)) {
        thread->quit();
        thread->wait();
        thread.reset();
        return false;
    }
    return true;
}

void stopIosWorker()
{
    std::unique_ptr<IosWorkerThread> thread;
    {
        std::lock_guard<std::mutex> lock(workerMutex());
        thread = std::move(workerThread());
    }
    if (!thread)
        return;
    thread->quit();
    thread->wait();
}

} // namespace worker
