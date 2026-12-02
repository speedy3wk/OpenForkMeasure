#include <QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QProcess>
#include <QTemporaryDir>

#include "worker/workerserver.h"


namespace
{

struct WorkerProcess {
    QTemporaryDir directory;
    QProcess process;

    ~WorkerProcess()
    {
        stop();
        QLocalServer::removeServer(worker::WorkerServer::endpointName(directory.path()));
    }

    void start() { process.start(QCoreApplication::applicationFilePath(), {"--fixture-worker", directory.path()}); }

    void stop()
    {
        if (process.state() == QProcess::NotRunning)
            return;
        process.terminate();
        if (!process.waitForFinished(3000)) {
            process.kill();
            process.waitForFinished(3000);
        }
    }

    QByteArray token() const
    {
        QFile file(worker::WorkerServer::keyPath(directory.path()));
        if (!file.open(QIODevice::ReadOnly))
            return {};
        return file.readAll();
    }
};

QJsonObject exchange(QLocalSocket& socket, const QJsonObject& request)
{
    const auto bytes = QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n';
    if (socket.write(bytes) != bytes.size())
        return {};
    socket.flush();
    while (!socket.canReadLine())
        if (!socket.waitForReadyRead(3000))
            return {};
    return QJsonDocument::fromJson(socket.readLine()).object();
}

QJsonObject authenticate(QLocalSocket& socket, const QByteArray& token)
{
    return exchange(
        socket, {{"protocol", 1}, {"id", "auth"}, {"method", "authenticate"}, {"token", QString::fromLatin1(token)}});
}

QJsonObject request(QLocalSocket& socket, const QString& method)
{
    return exchange(socket, {{"protocol", 1}, {"id", method}, {"method", method}});
}

} // namespace

class MeasurementWorkerTest : public QObject
{
    Q_OBJECT

private slots:
    void startsHeadlessAuthenticatesAndShutsDown()
    {
        WorkerProcess worker;
        worker.start();
        QVERIFY(worker.process.waitForStarted());
        QTRY_COMPARE(worker.token().size(), 64);
        QLocalSocket socket;
        socket.connectToServer(worker::WorkerServer::endpointName(worker.directory.path()));
        QVERIFY(socket.waitForConnected());
        const auto auth = authenticate(socket, worker.token());
        QCOMPARE(auth.value("protocol").toInt(), 1);
        QVERIFY(auth.value("result").toObject().value("authenticated").toBool());
        const auto status = request(socket, "status").value("result").toObject();
        QCOMPARE(status.value("instanceId"), auth.value("result").toObject().value("instanceId"));
        QCOMPARE(status.value("state").toString(), "idle");
        QCOMPARE(status.value("captureAvailable").toBool(), false);
        QCOMPARE(status.value("activeMeasurements").toInt(), 0);
        QVERIFY(!status.value("startedUtc").toString().isEmpty());
#ifdef Q_OS_UNIX
        const auto permissions = QFile::permissions(worker::WorkerServer::keyPath(worker.directory.path()));
        QVERIFY(!(permissions & (QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ReadOther |
                                 QFileDevice::WriteOther)));
#endif
        QVERIFY(request(socket, "shutdown").value("result").toObject().value("stopping").toBool());
        QVERIFY(worker.process.waitForFinished());
        QCOMPARE(worker.process.exitCode(), 0);
        QVERIFY(!QFileInfo::exists(worker::WorkerServer::keyPath(worker.directory.path())));
    }

    void unauthenticatedAndWrongTokenRequestsFailWithoutStoppingWorker()
    {
        WorkerProcess worker;
        worker.start();
        QVERIFY(worker.process.waitForStarted());
        QTRY_COMPARE(worker.token().size(), 64);
        const auto endpoint = worker::WorkerServer::endpointName(worker.directory.path());
        {
            QLocalSocket socket;
            socket.connectToServer(endpoint);
            QVERIFY(socket.waitForConnected());
            QCOMPARE(request(socket, "status").value("error").toObject().value("code").toString(), "unauthorized");
        }
        {
            QLocalSocket socket;
            socket.connectToServer(endpoint);
            QVERIFY(socket.waitForConnected());
            QCOMPARE(authenticate(socket, QByteArray(64, '0')).value("error").toObject().value("code").toString(),
                     "unauthorized");
        }
        QLocalSocket authorized;
        authorized.connectToServer(endpoint);
        QVERIFY(authorized.waitForConnected());
        QVERIFY(authenticate(authorized, worker.token()).contains("result"));
        QVERIFY(request(authorized, "status").contains("result"));
        QVERIFY(request(authorized, "shutdown").contains("result"));
        QVERIFY(worker.process.waitForFinished());
    }

    void duplicateStartupCannotRemoveOrReplaceTheLiveOwner()
    {
        WorkerProcess worker;
        worker.start();
        QVERIFY(worker.process.waitForStarted());
        QTRY_COMPARE(worker.token().size(), 64);
        const auto token = worker.token();
        QProcess duplicate;
        duplicate.start(QCoreApplication::applicationFilePath(), {"--fixture-worker", worker.directory.path()});
        QVERIFY(duplicate.waitForStarted());
        QVERIFY(duplicate.waitForFinished());
        QCOMPARE(duplicate.exitCode(), 2);
        QCOMPARE(worker.token(), token);
        QLocalSocket socket;
        socket.connectToServer(worker::WorkerServer::endpointName(worker.directory.path()));
        QVERIFY(socket.waitForConnected());
        QVERIFY(authenticate(socket, token).contains("result"));
        QVERIFY(request(socket, "status").contains("result"));
        QVERIFY(request(socket, "shutdown").contains("result"));
        QVERIFY(worker.process.waitForFinished());
    }

    void reconnectAfterClientExitObservesTheSameWorker()
    {
        WorkerProcess worker;
        worker.start();
        QVERIFY(worker.process.waitForStarted());
        QTRY_COMPARE(worker.token().size(), 64);
        QString instance;
        {
            QLocalSocket firstClient;
            firstClient.connectToServer(worker::WorkerServer::endpointName(worker.directory.path()));
            QVERIFY(firstClient.waitForConnected());
            const auto response = authenticate(firstClient, worker.token());
            instance = response.value("result").toObject().value("instanceId").toString();
            QVERIFY(!instance.isEmpty());
        }
        QCOMPARE(worker.process.state(), QProcess::Running);
        QLocalSocket reconnected;
        reconnected.connectToServer(worker::WorkerServer::endpointName(worker.directory.path()));
        QVERIFY(reconnected.waitForConnected());
        QCOMPARE(authenticate(reconnected, worker.token()).value("result").toObject().value("instanceId").toString(),
                 instance);
        QVERIFY(request(reconnected, "shutdown").contains("result"));
        QVERIFY(worker.process.waitForFinished());
    }

    void malformedUnsupportedAndOversizedRequestsAreRejected_data()
    {
        QTest::addColumn<QByteArray>("bytes");
        QTest::addColumn<QString>("code");
        QTest::newRow("invalid-json") << QByteArray("not json\n") << QString("invalid-json");
        QTest::newRow("wrong-version") << QByteArray("{\"protocol\":2,\"id\":\"test\",\"method\":\"status\"}\n")
                                       << QString("invalid-envelope");
        QTest::newRow("oversized") << QByteArray(worker::WorkerServer::MaximumRequestBytes + 1, 'x')
                                   << QString("request-too-large");
    }

    void malformedUnsupportedAndOversizedRequestsAreRejected()
    {
        QFETCH(QByteArray, bytes);
        QFETCH(QString, code);
        WorkerProcess worker;
        worker.start();
        QVERIFY(worker.process.waitForStarted());
        QTRY_COMPARE(worker.token().size(), 64);
        QLocalSocket socket;
        socket.connectToServer(worker::WorkerServer::endpointName(worker.directory.path()));
        QVERIFY(socket.waitForConnected());
        QCOMPARE(socket.write(bytes), bytes.size());
        socket.flush();
        QVERIFY(socket.waitForReadyRead());
        const auto response = QJsonDocument::fromJson(socket.readLine()).object();
        QCOMPARE(response.value("error").toObject().value("code").toString(), code);
        QLocalSocket healthy;
        healthy.connectToServer(worker::WorkerServer::endpointName(worker.directory.path()));
        QVERIFY(healthy.waitForConnected());
        QVERIFY(authenticate(healthy, worker.token()).contains("result"));
        QVERIFY(request(healthy, "shutdown").contains("result"));
        QVERIFY(worker.process.waitForFinished());
    }

    void notYetImplementedAcquisitionIsAnErrorNotSuccess()
    {
        WorkerProcess worker;
        worker.start();
        QVERIFY(worker.process.waitForStarted());
        QTRY_COMPARE(worker.token().size(), 64);
        QLocalSocket socket;
        socket.connectToServer(worker::WorkerServer::endpointName(worker.directory.path()));
        QVERIFY(socket.waitForConnected());
        QVERIFY(authenticate(socket, worker.token()).contains("result"));
        const auto response = request(socket, "start-recording");
        QVERIFY(!response.contains("result"));
        QCOMPARE(response.value("error").toObject().value("code").toString(), "unsupported-method");
    }

    void restartsAfterProcessLossWithANewPrivateKey()
    {
        WorkerProcess worker;
        worker.start();
        QVERIFY(worker.process.waitForStarted());
        QTRY_COMPARE(worker.token().size(), 64);
        const auto oldToken = worker.token();
        worker.process.kill();
        QVERIFY(worker.process.waitForFinished());
        worker.start();
        QVERIFY(worker.process.waitForStarted());
        QTRY_VERIFY(worker.token() != oldToken && worker.token().size() == 64);
        QLocalSocket stale;
        stale.connectToServer(worker::WorkerServer::endpointName(worker.directory.path()));
        QVERIFY(stale.waitForConnected());
        QCOMPARE(authenticate(stale, oldToken).value("error").toObject().value("code").toString(), "unauthorized");
        QLocalSocket current;
        current.connectToServer(worker::WorkerServer::endpointName(worker.directory.path()));
        QVERIFY(current.waitForConnected());
        QVERIFY(authenticate(current, worker.token()).contains("result"));
        QVERIFY(request(current, "shutdown").contains("result"));
        QVERIFY(worker.process.waitForFinished());
    }

    void unauthenticatedConnectionsHaveADeadline()
    {
        WorkerProcess worker;
        worker.start();
        QVERIFY(worker.process.waitForStarted());
        QTRY_COMPARE(worker.token().size(), 64);
        QLocalSocket socket;
        socket.connectToServer(worker::WorkerServer::endpointName(worker.directory.path()));
        QVERIFY(socket.waitForConnected());
        QVERIFY(socket.waitForReadyRead(7000));
        const auto response = QJsonDocument::fromJson(socket.readLine()).object();
        QCOMPARE(response.value("error").toObject().value("code").toString(), "authentication-timeout");
    }

    void fragmentedRequestsAndPipelinedRepliesKeepTheirIds()
    {
        WorkerProcess worker;
        worker.start();
        QVERIFY(worker.process.waitForStarted());
        QTRY_COMPARE(worker.token().size(), 64);
        QLocalSocket socket;
        socket.connectToServer(worker::WorkerServer::endpointName(worker.directory.path()));
        QVERIFY(socket.waitForConnected());
        const auto authentication = QJsonDocument(QJsonObject{{"protocol", 1},
                                                              {"id", "fragmented-auth"},
                                                              {"method", "authenticate"},
                                                              {"token", QString::fromLatin1(worker.token())}})
                                        .toJson(QJsonDocument::Compact) +
                                    '\n';
        const auto split = authentication.size() / 2;
        QCOMPARE(socket.write(authentication.first(split)), split);
        socket.flush();
        QTest::qWait(10);
        QCOMPARE(socket.bytesAvailable(), 0);
        QCOMPARE(socket.write(authentication.sliced(split)), authentication.size() - split);
        socket.flush();
        QVERIFY(socket.waitForReadyRead());
        const auto auth = QJsonDocument::fromJson(socket.readLine()).object();
        QCOMPARE(auth.value("id").toString(), "fragmented-auth");
        QVERIFY(auth.contains("result"));
        const QByteArray pipelined = "{\"protocol\":1,\"id\":\"first\",\"method\":\"status\"}\n"
                                     "{\"protocol\":1,\"id\":\"second\",\"method\":\"status\"}\n";
        QCOMPARE(socket.write(pipelined), pipelined.size());
        socket.flush();
        if (!socket.canReadLine())
            QVERIFY(socket.waitForReadyRead());
        QCOMPARE(QJsonDocument::fromJson(socket.readLine()).object().value("id").toString(), "first");
        if (!socket.canReadLine())
            QVERIFY(socket.waitForReadyRead());
        QCOMPARE(QJsonDocument::fromJson(socket.readLine()).object().value("id").toString(), "second");
        QVERIFY(request(socket, "shutdown").contains("result"));
        QVERIFY(worker.process.waitForFinished());
    }

    void aSlowClientCannotGrowAnUnboundedReplyQueue()
    {
        WorkerProcess worker;
        worker.start();
        QVERIFY(worker.process.waitForStarted());
        QTRY_COMPARE(worker.token().size(), 64);
        QLocalSocket socket;
        socket.connectToServer(worker::WorkerServer::endpointName(worker.directory.path()));
        QVERIFY(socket.waitForConnected());
        QVERIFY(authenticate(socket, worker.token()).contains("result"));
        socket.setReadBufferSize(1);
        QByteArray requests;
        for (int i = 0; i < 10000; ++i)
            requests.append("{\"protocol\":1,\"id\":\"slow-client\",\"method\":\"status\"}\n");
        QCOMPARE(socket.write(requests), requests.size());
        socket.flush();
        QByteArray diagnostics;
        const auto sawLimit = [&]() {
            diagnostics.append(worker.process.readAllStandardError());
            return diagnostics.contains("reply queue limit");
        };
        QTRY_VERIFY_WITH_TIMEOUT(sawLimit(), 5000);
        socket.abort();
        QLocalSocket healthy;
        healthy.connectToServer(worker::WorkerServer::endpointName(worker.directory.path()));
        QVERIFY(healthy.waitForConnected());
        QVERIFY(authenticate(healthy, worker.token()).contains("result"));
        QVERIFY(request(healthy, "shutdown").contains("result"));
        QVERIFY(worker.process.waitForFinished());
    }
};

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    if (app.arguments().size() == 3 && app.arguments().at(1) == "--fixture-worker") {
        worker::WorkerServer worker(app.arguments().at(2));
        const auto result = worker.start();
        if (result == worker::WorkerServer::StartResult::AlreadyRunning)
            return 2;
        if (result != worker::WorkerServer::StartResult::Started)
            return 3;
        QObject::connect(&worker, &worker::WorkerServer::shutdownRequested, &app, &QCoreApplication::quit);
        return app.exec();
    }
    MeasurementWorkerTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_measurementworker.moc"
