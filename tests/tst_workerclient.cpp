#include <QtTest>
#include <QFile>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTemporaryDir>
#include <QUuid>
#include <functional>
#include <memory>

#include "measurement/worker/workerclient.h"
#include "measurement/worker/workerserver.h"

using namespace soundlevel;

namespace {

void respond(QLocalSocket *socket, const QJsonObject &request, const QJsonObject &result)
{
    socket->write(QJsonDocument(QJsonObject{
        {"protocol", WorkerServer::ProtocolVersion}, {"id", request.value("id")}, {"result", result}
    }).toJson(QJsonDocument::Compact) + '\n');
}

void installResponder(QLocalServer &server,
                      const std::function<void(QLocalSocket *, const QJsonObject &)> &handler)
{
    QObject::connect(&server, &QLocalServer::newConnection, &server, [&server, handler]() {
        auto *socket = server.nextPendingConnection();
        QObject::connect(socket, &QLocalSocket::readyRead, socket,
                         [socket, handler, buffer = QByteArray()]() mutable {
            buffer.append(socket->readAll());
            while (buffer.contains('\n')) {
                const auto newline = buffer.indexOf('\n');
                const auto document = QJsonDocument::fromJson(buffer.first(newline));
                buffer.remove(0, newline + 1);
                QVERIFY(document.isObject());
                handler(socket, document.object());
            }
        });
    });
}

} // namespace

class WorkerClientTest : public QObject
{
    Q_OBJECT

private slots:
    void launchCapabilityMatchesQtPlatformSupport()
    {
        QTemporaryDir directory;
        WorkerClient client(directory.path(), "must-not-be-launched", {});
        QCOMPARE(client.launchSupported(), bool(QT_CONFIG(process)));
        QCOMPARE(client.property("launchSupported").toBool(), client.launchSupported());
        if (!client.launchSupported()) {
            client.connectToWorker(true);
            QCOMPARE(client.connectionState(), "error");
            QVERIFY(!client.lastError().isEmpty());
            QVERIFY(client.status().isEmpty());
        }
    }

    void authenticatesAndPublishesOnlyConfirmedIdleStatus()
    {
        QTemporaryDir directory;
        WorkerServer server(directory.path());
        QCOMPARE(server.start(), WorkerServer::StartResult::Started);
        WorkerClient client(directory.path(), "must-not-be-launched", {});
        QSignalSpy launches(&client, &WorkerClient::workerLaunched);
        client.connectToWorker(false);
        QTRY_COMPARE(client.connectionState(), "ready");
        QCOMPARE(launches.count(), 0);
        QCOMPARE(client.status().value("captureAvailable").toBool(), false);
        QCOMPARE(client.status().value("state").toString(), "idle");
        QCOMPARE(client.status().value("activeSessions").toInt(), 0);
        QVERIFY(!client.lastUpdateUtc().isEmpty());
        const auto firstUpdate = client.lastUpdateUtc();
        QTRY_VERIFY(client.lastUpdateUtc() != firstUpdate);
        QVERIFY(client.lastError().isEmpty());
        QSignalSpy shutdown(&server, &WorkerServer::shutdownRequested);
        QVERIFY(client.shutdownIdleWorker());
        QTRY_COMPARE(client.connectionState(), "disconnected");
        QTRY_VERIFY(!shutdown.isEmpty());
        QVERIFY(client.status().isEmpty());
        QVERIFY(client.lastUpdateUtc().isEmpty());
    }

    void disconnectingTheUiDoesNotStopTheWorker()
    {
        QTemporaryDir directory;
        WorkerServer server(directory.path());
        QCOMPARE(server.start(), WorkerServer::StartResult::Started);
        QString instance;
        {
            WorkerClient first(directory.path(), "must-not-be-launched", {});
            first.connectToWorker(false);
            QTRY_COMPARE(first.connectionState(), "ready");
            instance = first.status().value("instanceId").toString();
        }
        WorkerClient second(directory.path(), "must-not-be-launched", {});
        second.connectToWorker(false);
        QTRY_COMPARE(second.connectionState(), "ready");
        QCOMPARE(second.status().value("instanceId").toString(), instance);
        second.disconnectFromWorker();
        QVERIFY(second.status().isEmpty());
        second.connectToWorker(false);
        QTRY_COMPARE(second.connectionState(), "ready");
        QCOMPARE(second.status().value("instanceId").toString(), instance);
    }

    void reconnectsToANewOwnerWithoutDisplayingStaleStatus()
    {
        QTemporaryDir directory;
        auto server = std::make_unique<WorkerServer>(directory.path());
        QCOMPARE(server->start(), WorkerServer::StartResult::Started);
        WorkerClient client(directory.path(), "must-not-be-launched", {});
        client.connectToWorker(false);
        QTRY_COMPARE(client.connectionState(), "ready");
        const auto firstInstance = client.status().value("instanceId").toString();
        server.reset();
        QTRY_COMPARE(client.connectionState(), "reconnecting");
        QVERIFY(client.status().isEmpty());
        QVERIFY(client.lastUpdateUtc().isEmpty());
        server = std::make_unique<WorkerServer>(directory.path());
        QCOMPARE(server->start(), WorkerServer::StartResult::Started);
        QTRY_COMPARE(client.connectionState(), "ready");
        QVERIFY(client.status().value("instanceId").toString() != firstInstance);
        QVERIFY(client.lastError().isEmpty());
    }

    void malformedLocalKeysAndUnauthorizedRepliesAreExplicitErrors()
    {
        QTemporaryDir directory;
        WorkerServer server(directory.path());
        QCOMPARE(server.start(), WorkerServer::StartResult::Started);
        const auto path = WorkerServer::keyPath(directory.path());
        QFile key(path);
        QVERIFY(key.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(key.write("invalid"), 7);
        key.close();
        WorkerClient client(directory.path(), "must-not-be-launched", {});
        client.connectToWorker(false);
        QTRY_COMPARE(client.connectionState(), "error");
        QVERIFY(client.lastError().contains("malformed"));
        QVERIFY(client.status().isEmpty());
        QVERIFY(key.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(key.write(QByteArray(64, '0')), 64);
        key.close();
        client.connectToWorker(false);
        QTRY_COMPARE(client.connectionState(), "error");
        QVERIFY(client.lastError().contains("unauthorized"));
        QVERIFY(client.status().isEmpty());
    }

    void failedCompanionLaunchCannotBecomeAReadyWorker()
    {
        QTemporaryDir directory;
        WorkerClient client(directory.path(), directory.filePath("missing-worker-executable"), {});
        client.connectToWorker();
        QTRY_COMPARE(client.connectionState(), "error");
        QVERIFY(!client.lastError().isEmpty());
        QVERIFY(client.status().isEmpty());
    }

    void malformedAndOversizedServerRepliesAreRejected_data()
    {
        QTest::addColumn<QByteArray>("bytes");
        QTest::newRow("invalid-json") << QByteArray("not JSON\n");
        QTest::newRow("unexpected-envelope") << QByteArray("{\"protocol\":2,\"id\":\"1\",\"result\":{}}\n");
        QTest::newRow("oversized") << QByteArray(WorkerServer::MaximumRequestBytes + 1, 'x');
    }

    void malformedAndOversizedServerRepliesAreRejected()
    {
        QFETCH(QByteArray, bytes);
        QTemporaryDir directory;
        QFile key(WorkerServer::keyPath(directory.path()));
        QVERIFY(key.open(QIODevice::WriteOnly));
        QCOMPARE(key.write(QByteArray(64, 'a')), 64);
        key.close();
        QLocalServer fake;
        QVERIFY(fake.listen(WorkerServer::endpointName(directory.path())));
        connect(&fake, &QLocalServer::newConnection, this, [&]() {
            auto *socket = fake.nextPendingConnection();
            connect(socket, &QLocalSocket::readyRead, socket, [socket, bytes]() {
                socket->readAll();
                socket->write(bytes);
                socket->flush();
            });
        });
        WorkerClient client(directory.path(), "must-not-be-launched", {});
        client.connectToWorker(false);
        QTRY_COMPARE(client.connectionState(), "error");
        QVERIFY(!client.lastError().isEmpty());
        QVERIFY(client.status().isEmpty());
    }

    void unsupportedStatusIsNeverPublished_data()
    {
        QTest::addColumn<QString>("field");
        QTest::addColumn<QJsonValue>("value");
        QTest::newRow("changed-owner") << QString("instanceId") << QJsonValue(QUuid::createUuid().toString());
        QTest::newRow("recording") << QString("state") << QJsonValue("recording");
        QTest::newRow("capture") << QString("captureAvailable") << QJsonValue(true);
        QTest::newRow("sessions") << QString("activeSessions") << QJsonValue(1);
        QTest::newRow("devices") << QString("activeDevices") << QJsonValue(1);
        QTest::newRow("invalid-count-type") << QString("activeDevices") << QJsonValue(false);
    }

    void unsupportedStatusIsNeverPublished()
    {
        QFETCH(QString, field);
        QFETCH(QJsonValue, value);
        QTemporaryDir directory;
        QFile key(WorkerServer::keyPath(directory.path()));
        QVERIFY(key.open(QIODevice::WriteOnly));
        QCOMPARE(key.write(QByteArray(64, 'a')), 64);
        key.close();
        QLocalServer fake;
        QVERIFY(fake.listen(WorkerServer::endpointName(directory.path())));
        const auto instance = QUuid::createUuid().toString();
        installResponder(fake, [=](QLocalSocket *socket, const QJsonObject &request) {
            if (request.value("method") == QJsonValue("authenticate")) {
                respond(socket, request, {{"authenticated", true}, {"instanceId", instance}});
            } else {
                QJsonObject status{{"instanceId", instance}, {"state", "idle"}, {"captureAvailable", false},
                                   {"activeSessions", 0}, {"activeDevices", 0}};
                status[field] = value;
                respond(socket, request, status);
            }
        });
        WorkerClient client(directory.path(), "must-not-be-launched", {});
        client.connectToWorker(false);
        QTRY_COMPARE(client.connectionState(), "error");
        QVERIFY(client.lastError().contains("unsupported or invalid"));
        QVERIFY(client.status().isEmpty());
        QVERIFY(client.lastUpdateUtc().isEmpty());
    }

    void shutdownWithoutConfirmationDoesNotStopANewOwner()
    {
        QTemporaryDir directory;
        QFile key(WorkerServer::keyPath(directory.path()));
        QVERIFY(key.open(QIODevice::WriteOnly));
        QCOMPARE(key.write(QByteArray(64, 'a')), 64);
        key.close();
        QLocalServer fake;
        QVERIFY(fake.listen(WorkerServer::endpointName(directory.path())));
        const auto instance = QUuid::createUuid().toString();
        int authentications = 0;
        installResponder(fake, [&](QLocalSocket *socket, const QJsonObject &request) {
            if (request.value("method") == QJsonValue("authenticate")) {
                ++authentications;
                respond(socket, request, {{"authenticated", true}, {"instanceId", instance}});
            } else if (request.value("method") == QJsonValue("status")) {
                respond(socket, request, {{"instanceId", instance}, {"state", "idle"},
                                         {"captureAvailable", false}, {"activeSessions", 0}, {"activeDevices", 0}});
            } else {
                socket->abort();
            }
        });
        WorkerClient client(directory.path(), "must-not-be-launched", {});
        client.connectToWorker(false);
        QTRY_COMPARE(client.connectionState(), "ready");
        QVERIFY(client.shutdownIdleWorker());
        QTRY_COMPARE(client.connectionState(), "error");
        QVERIFY(client.lastError().contains("before idle shutdown was confirmed"));
        QVERIFY(client.status().isEmpty());
        QTest::qWait(300);
        QCOMPARE(authentications, 1);
    }

    void disconnectingFromReadySignalDoesNotPublishAStaleReadyState()
    {
        QTemporaryDir directory;
        WorkerServer server(directory.path());
        QCOMPARE(server.start(), WorkerServer::StartResult::Started);
        WorkerClient client(directory.path(), "must-not-be-launched", {});
        connect(&client, &WorkerClient::connectionStateChanged, this, [&]() {
            if (client.connectionState() == "ready")
                client.disconnectFromWorker();
        });
        client.connectToWorker(false);
        QTRY_COMPARE(client.connectionState(), "disconnected");
        QVERIFY(client.status().isEmpty());
        QVERIFY(client.lastUpdateUtc().isEmpty());
    }

    void repeatedAuthenticationDisconnectsStillHaveABoundedDeadline()
    {
        QTemporaryDir directory;
        QFile key(WorkerServer::keyPath(directory.path()));
        QVERIFY(key.open(QIODevice::WriteOnly));
        QCOMPARE(key.write(QByteArray(64, 'a')), 64);
        key.close();
        QLocalServer fake;
        QVERIFY(fake.listen(WorkerServer::endpointName(directory.path())));
        installResponder(fake, [](QLocalSocket *socket, const QJsonObject &) { socket->abort(); });
        WorkerClient client(directory.path(), "must-not-be-launched", {});
        QElapsedTimer elapsed;
        elapsed.start();
        client.connectToWorker(false);
        QTRY_COMPARE_WITH_TIMEOUT(client.connectionState(), "error", 12500);
        QVERIFY(elapsed.elapsed() < 12500);
        QVERIFY(!client.lastError().isEmpty());
        QVERIFY(client.status().isEmpty());
    }

    void anUnansweredRequestHasAnExplicitDeadlineError()
    {
        QTemporaryDir directory;
        QFile key(WorkerServer::keyPath(directory.path()));
        QVERIFY(key.open(QIODevice::WriteOnly));
        QCOMPARE(key.write(QByteArray(64, 'a')), 64);
        key.close();
        QLocalServer fake;
        QVERIFY(fake.listen(WorkerServer::endpointName(directory.path())));
        installResponder(fake, [](QLocalSocket *, const QJsonObject &) {});
        WorkerClient client(directory.path(), "must-not-be-launched", {});
        client.connectToWorker(false);
        QTRY_COMPARE_WITH_TIMEOUT(client.connectionState(), "error", 6500);
        QVERIFY(client.lastError().contains("deadline"));
        QVERIFY(client.status().isEmpty());
    }
};

QTEST_GUILESS_MAIN(WorkerClientTest)
#include "tst_workerclient.moc"
