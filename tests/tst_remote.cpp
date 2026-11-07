#include <QtTest>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QSslServer>
#include <QSslSocket>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QQuickItem>
#include <algorithm>

#include "remote/identity.h"
#include "remote/network.h"
#include "remote/server.h"
#include "remote/remoteclient.h"
#include "remote/items/measurementitem.h"
#include "sourcelist.h"
#include "measurement/workspace.h"
#include "measurement/worker/workerclient.h"
#include "measurement/worker/workerserver.h"
#include "audio/stream.h"
#include "inputdevice.h"
#include "model/sourcemodel.h"
#include "chart/meterplot.h"
#include "generator.h"

class TestRemoteSource : public Abstract::Source
{
public:
    TestRemoteSource()
    {
        setObjectName("Stored");
        FTData bin;
        bin.frequency = 1000;
        bin.peakSquared = 4;
        bin.meanSquared = 0.25f;
        setFrequencyDomainData({bin});
    }
    Shared::Source clone() const override { return {}; }
};

static int countVisual(QQuickItem *item, const QString &name)
{
    if (!item)
        return 0;
    int count = item->objectName() == name ? 1 : 0;
    for (auto *child : item->childItems())
        count += countVisual(child, name);
    return count;
}

static QQuickItem *findVisual(QQuickItem *item, const QString &name)
{
    if (!item)
        return nullptr;
    if (item->objectName() == name)
        return item;
    for (auto *child : item->childItems()) {
        if (auto *match = findVisual(child, name))
            return match;
    }
    return nullptr;
}

class RemoteIdentityTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void createsPersistentPrivateIdentityAndPairingCode();
    void tlsPeerPinAcceptsOnlyThePairedCertificate();
    void networkRequiresPinnedPeerAndSecret();
    void pairedObserverReadsServerWorkspaceAndCannotDelete();
    void generatorRequiresSeparateGrantAndReportsPending();
    void remoteLiveLeqPreservesUnavailableAndSilentValues();
    void remoteDelayUsesSourceSamplesAndRate();
    void recordingContinuesAcrossNetworkLoss();
    void reportRejectsCorruptAndOversizedChunks();
};

void RemoteIdentityTest::generatorRequiresSeparateGrantAndReportsPending()
{
    QTemporaryDir state(QDir(QCoreApplication::applicationDirPath()).filePath("remote-generator-XXXXXX"));
    QVERIFY(state.isValid());
    QSslCertificate certificate;
    QSslKey privateKey;
    QString error;
    QVERIFY2(remote::Identity::loadOrCreate(QDir(state.path()).filePath("identity"),
                                            certificate, privateKey, error), qPrintable(error));
    remote::PairingCode pairing;
    QVERIFY(remote::Identity::parsePairingCode(remote::Identity::createPairingCode(certificate), pairing));
    soundlevel::Workspace workspace(QDir(state.path()).filePath("workspace.sqlite"));
    QVERIFY(workspace.initialize());
    soundlevel::WorkerClient worker(QDir(state.path()).filePath("worker"), QString(), {});
    auto generator = std::make_shared<Generator>(nullptr);
    remote::Server service(generator);
    service.setSourceList(std::make_shared<SourceList>(nullptr, false));
    service.setMeasurementServices(&workspace, &worker);
    remote::Network server, client;
    QVERIFY(server.configureServer(certificate, privateKey, pairing.secret, 0));
    server.setTcpCallback([&service](const QHostAddress &&address, const QByteArray &&data) {
        return service.tcpCallback(std::move(address), std::move(data));
    });
    QVERIFY(server.startTCPServer());
    client.setPeerCredentials(pairing.fingerprint, pairing.secret);
    auto context = std::make_shared<QObject>();
    QJsonObject response;
    int replies = 0;
    auto request = [&](QJsonObject arguments) {
        const QJsonObject message{{"protocolVersion", remote::PROTOCOL_VERSION},
            {"message", "workspaceCommand"}, {"commandId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
            {"operation", "setGenerator"}, {"arguments", arguments}};
        remote::Network::responseErrorCallbacks callbacks {context,
            [&](const QByteArray &data) { response = QJsonDocument::fromJson(data).object(); ++replies; },
            []() {}};
        client.sendTCP(QJsonDocument(message).toJson(QJsonDocument::Compact),
                       QStringLiteral("127.0.0.1"), server.port(), callbacks);
    };
    const QJsonObject valid{{"field", "gain"}, {"value", -33}, {"confirmed", true}};
    request(valid);
    QTRY_COMPARE_WITH_TIMEOUT(replies, 1, 10000);
    QCOMPARE(response.value("state").toString(), "denied");
    service.setControlEnabled(true);
    request(valid);
    QTRY_COMPARE_WITH_TIMEOUT(replies, 2, 10000);
    QCOMPARE(response.value("state").toString(), "rejected");
    QCOMPARE(generator->gain(), -6.f);
    service.setGeneratorEnable(true);
    request({{"field", "gain"}, {"value", -33}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, 3, 10000);
    QCOMPARE(response.value("state").toString(), "rejected");
    request({{"field", "deviceId"}, {"value", "arbitrary"}, {"confirmed", true}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, 4, 10000);
    QCOMPARE(response.value("state").toString(), "rejected");
    request({{"field", "gain"}, {"value", 20}, {"confirmed", true}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, 5, 10000);
    QCOMPARE(response.value("state").toString(), "rejected");
    request(valid);
    QTRY_COMPARE_WITH_TIMEOUT(replies, 6, 10000);
    QCOMPARE(response.value("state").toString(), "pending");
    QTRY_COMPARE_WITH_TIMEOUT(generator->gain(), -33.f, 10000);
    service.setControlEnabled(false);
    QVERIFY(!service.generatorEnable());
}

void RemoteIdentityTest::initTestCase()
{
    qmlRegisterType<SourceModel>("SourceModel", 1, 0, "SourceModel");
    qmlRegisterType<Chart::MeterPlot>("OpenForkMeasure", 1, 0, "MeterPlot");
}

void RemoteIdentityTest::createsPersistentPrivateIdentityAndPairingCode()
{
    QTemporaryDir state(QDir(QCoreApplication::applicationDirPath())
                            .filePath(QStringLiteral("remote-state-XXXXXX")));
    QVERIFY(state.isValid());
    const auto identityPath = QDir(state.path()).filePath(QStringLiteral("identity"));

    QSslCertificate certificate;
    QSslKey privateKey;
    QString error;
    QVERIFY2(remote::Identity::loadOrCreate(identityPath, certificate, privateKey, error),
             qPrintable(error));
    QVERIFY(!certificate.isNull());
    QVERIFY(!privateKey.isNull());

    QFile keyFile(QDir(identityPath).filePath(QStringLiteral("remote-identity-key.pem")));
    QVERIFY(keyFile.open(QIODevice::ReadOnly));
    QVERIFY(!(keyFile.permissions() & (QFileDevice::ReadGroup | QFileDevice::WriteGroup |
                                       QFileDevice::ExeGroup | QFileDevice::ReadOther |
                                       QFileDevice::WriteOther | QFileDevice::ExeOther)));
    keyFile.close();

    remote::PairingCode pairing;
    const auto code = remote::Identity::createPairingCode(certificate);
    QVERIFY(!code.isEmpty());
    QVERIFY(remote::Identity::parsePairingCode(code, pairing));
    QCOMPARE(pairing.fingerprint, certificate.digest(QCryptographicHash::Sha256));
    QCOMPARE(pairing.secret.size(), 32);
    QVERIFY(!remote::Identity::parsePairingCode(code + QStringLiteral("x"), pairing));

    QSslCertificate reloadedCertificate;
    QSslKey reloadedKey;
    QVERIFY2(remote::Identity::loadOrCreate(identityPath, reloadedCertificate, reloadedKey, error),
             qPrintable(error));
    QCOMPARE(remote::Identity::fingerprint(reloadedCertificate),
             remote::Identity::fingerprint(certificate));
}

void RemoteIdentityTest::tlsPeerPinAcceptsOnlyThePairedCertificate()
{
    QTemporaryDir state(QDir(QCoreApplication::applicationDirPath())
                            .filePath(QStringLiteral("remote-tls-XXXXXX")));
    QVERIFY(state.isValid());

    QSslCertificate certificate;
    QSslKey privateKey;
    QString error;
    QVERIFY2(remote::Identity::loadOrCreate(state.path(), certificate, privateKey, error),
             qPrintable(error));

    QSslConfiguration serverConfiguration = QSslConfiguration::defaultConfiguration();
    serverConfiguration.setLocalCertificate(certificate);
    serverConfiguration.setPrivateKey(privateKey);
    serverConfiguration.setProtocol(QSsl::TlsV1_2OrLater);
    serverConfiguration.setPeerVerifyMode(QSslSocket::VerifyNone);

    QSslServer server;
    server.setSslConfiguration(serverConfiguration);
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));

    QSslSocket client;
    auto clientConfiguration = QSslConfiguration::defaultConfiguration();
    clientConfiguration.setPeerVerifyMode(QSslSocket::VerifyNone);
    client.setSslConfiguration(clientConfiguration);
    client.connectToHostEncrypted(QStringLiteral("127.0.0.1"), server.serverPort());
    QTRY_VERIFY_WITH_TIMEOUT(client.isEncrypted(), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 10000);

    std::unique_ptr<QSslSocket> peer(qobject_cast<QSslSocket *>(server.nextPendingConnection()));
    QVERIFY(peer);
    const auto pin = certificate.digest(QCryptographicHash::Sha256);
    QVERIFY(remote::Identity::matchesFingerprint(client.peerCertificate(), pin));
    QByteArray wrongPin = pin;
    wrongPin[0] ^= 0x01;
    QVERIFY(!remote::Identity::matchesFingerprint(client.peerCertificate(), wrongPin));

    QByteArray received;
    connect(peer.get(), &QSslSocket::readyRead, peer.get(), [&]() {
        received += peer->readAll();
    });
    QCOMPARE(client.write("authenticated TLS"), qint64(17));
    QVERIFY(client.waitForBytesWritten());
    QTRY_COMPARE_WITH_TIMEOUT(received, QByteArray("authenticated TLS"), 10000);
}

void RemoteIdentityTest::networkRequiresPinnedPeerAndSecret()
{
    QTemporaryDir state(QDir(QCoreApplication::applicationDirPath())
                            .filePath(QStringLiteral("remote-network-XXXXXX")));
    QVERIFY(state.isValid());
    QSslCertificate certificate;
    QSslKey privateKey;
    QString error;
    QVERIFY2(remote::Identity::loadOrCreate(state.path(), certificate, privateKey, error),
             qPrintable(error));
    remote::PairingCode pairing;
    const auto pairingCode = remote::Identity::createPairingCode(certificate);
    QVERIFY(remote::Identity::parsePairingCode(pairingCode, pairing));

    remote::Network server, client;
    QVERIFY(server.configureServer(certificate, privateKey, pairing.secret, 0));
    QVERIFY(server.startTCPServer());
    QVERIFY(server.port() != 0);
    int calls = 0;
    server.setTcpCallback([&](const QHostAddress &&, const QByteArray &&data) {
        ++calls;
        return data;
    });
    auto context = std::make_shared<QObject>();
    int successes = 0, failures = 0;
    auto send = [&]() {
        remote::Network::responseErrorCallbacks callbacks {context,
            [&](const QByteArray &response) {
                QCOMPARE(QJsonDocument::fromJson(response).object().value("message").toString(),
                         QStringLiteral("hello"));
                ++successes;
            }, [&]() { ++failures; }};
        client.sendTCP("{\"message\":\"hello\"}", QStringLiteral("127.0.0.1"), server.port(), callbacks);
    };

    client.setPeerCredentials(pairing.fingerprint, pairing.secret);
    send();
    QTRY_COMPARE_WITH_TIMEOUT(successes, 1, 10000);
    QCOMPARE(calls, 1);

    auto wrongPin = pairing.fingerprint;
    wrongPin[0] ^= 1;
    client.setPeerCredentials(wrongPin, pairing.secret);
    send();
    QTRY_COMPARE_WITH_TIMEOUT(failures, 1, 10000);
    QCOMPARE(calls, 1);

    auto wrongSecret = pairing.secret;
    wrongSecret[0] ^= 1;
    client.setPeerCredentials(pairing.fingerprint, wrongSecret);
    send();
    QTRY_COMPARE_WITH_TIMEOUT(failures, 2, 10000);
    QCOMPARE(calls, 1);

    QTcpSocket plaintext;
    plaintext.connectToHost(QHostAddress::LocalHost, server.port());
    QVERIFY(plaintext.waitForConnected());
    plaintext.write("{\"message\":\"hello\"}");
    plaintext.flush();
    QTest::qWait(100);
    QCOMPARE(calls, 1);
}

void RemoteIdentityTest::pairedObserverReadsServerWorkspaceAndCannotDelete()
{
    QTemporaryDir state(QDir(QCoreApplication::applicationDirPath())
                            .filePath(QStringLiteral("remote-workspace-XXXXXX")));
    QVERIFY(state.isValid());
    QSslCertificate certificate;
    QSslKey privateKey;
    QString error;
    QVERIFY2(remote::Identity::loadOrCreate(QDir(state.path()).filePath("identity"),
                                            certificate, privateKey, error), qPrintable(error));
    remote::PairingCode pairing;
    const auto pairingCode = remote::Identity::createPairingCode(certificate);
    QVERIFY(remote::Identity::parsePairingCode(pairingCode, pairing));

    soundlevel::Workspace workspace(QDir(state.path()).filePath("workspace.sqlite"));
    QVERIFY(workspace.initialize());
    QVERIFY(workspace.createJob("Paired observer test", "custom"));
    const auto jobId = workspace.jobs().first().toMap().value("id").toString();
    const auto sourceId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QVERIFY(workspace.addPoint(jobId, "Point", sourceId,
                               {{"microphone", "Mic"}, {"interface", "Input"}, {"calibrator", "Calibrator"}}));
    QVERIFY(workspace.prepareSession(jobId, "Remote report", "Operator"));
    const auto sessionId = workspace.sessions().first().toMap().value("id").toString();
    soundlevel::WorkerClient worker(QDir(state.path()).filePath("worker"), QString(), {});
    remote::Server service({});
    auto sources = std::make_shared<SourceList>(nullptr, false);
    auto source = std::make_shared<TestRemoteSource>();
    sources->appendItem(Shared::Source(source));
    service.setSourceList(sources);
    service.setMeasurementServices(&workspace, &worker);
    service.setReportStorageDirectory(QDir(state.path()).filePath("reports"));
    remote::Network server, client;
    QVERIFY(server.configureServer(certificate, privateKey, pairing.secret, 0));
    server.setTcpCallback([&service](const QHostAddress &&address, const QByteArray &&data) {
        return service.tcpCallback(std::move(address), std::move(data));
    });
    QVERIFY(server.startTCPServer());
    client.setPeerCredentials(pairing.fingerprint, pairing.secret);

    auto context = std::make_shared<QObject>();
    QJsonObject response;
    int replies = 0, failures = 0;
    auto request = [&](const QJsonObject &object) {
        remote::Network::responseErrorCallbacks callbacks {context,
            [&](const QByteArray &data) { response = QJsonDocument::fromJson(data).object(); ++replies; },
            [&]() { ++failures; }};
        client.sendTCP(QJsonDocument(object).toJson(QJsonDocument::Compact),
                       QStringLiteral("127.0.0.1"), server.port(), callbacks);
    };
    request({{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", "workspaceSnapshot"}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, 1, 10000);
    QCOMPARE(response.value("message").toString(), QStringLiteral("workspaceSnapshot"));
    QCOMPARE(response.value("jobs").toArray().size(), 1);
    QCOMPARE(response.value("jobs").toArray().first().toObject().value("name").toString(),
             QStringLiteral("Paired observer test"));

    request({{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", "requestData"},
             {"uuid", source->uuid().toString()}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, 2, 10000);
    QCOMPARE(response.value("message").toString(), QStringLiteral("sourceData"));
    const auto bin = response.value("ftdata").toArray().first().toArray();
    QCOMPARE(bin.at(0).toDouble(), 1000.0);
    QCOMPARE(bin.at(5).toDouble(), 4.0);
    QCOMPARE(bin.at(6).toDouble(), 0.25);

    request({{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", "command"},
             {"data", QJsonObject{{"name", "deleteSession"}}}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, 3, 10000);
    QCOMPARE(response.value("message").toString(), QStringLiteral("error"));
    QCOMPARE(workspace.jobs().size(), 1);
    const auto commandId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QJsonObject command{{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", "workspaceCommand"},
        {"commandId", commandId}, {"operation", "createJob"},
        {"arguments", QJsonObject{{"name", "Remote job"}, {"profileId", "custom"}}}};
    request(command);
    QTRY_COMPARE_WITH_TIMEOUT(replies, 4, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("denied"));
    QCOMPARE(workspace.jobs().size(), 1);
    service.setControlEnabled(true);
    request(command);
    QTRY_COMPARE_WITH_TIMEOUT(replies, 5, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("completed"));
    QCOMPARE(workspace.jobs().size(), 2);
    request(command);
    QTRY_COMPARE_WITH_TIMEOUT(replies, 6, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("completed"));
    QCOMPARE(workspace.jobs().size(), 2);
    auto reused = command;
    reused["operation"] = "deleteSession";
    request(reused);
    QTRY_COMPARE_WITH_TIMEOUT(replies, 7, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("rejected"));
    reused["commandId"] = QUuid::createUuid().toString(QUuid::WithoutBraces);
    request(reused);
    QTRY_COMPARE_WITH_TIMEOUT(replies, 8, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("rejected"));
    QCOMPARE(workspace.jobs().size(), 2);

    request({{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", "reportBegin"},
             {"sessionId", sessionId}, {"recorded", false}, {"language", "en"}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, 9, 10000);
    QCOMPARE(response.value("message").toString(), QStringLiteral("reportBegin"));
    const auto transfer = response.value("transferId").toString();
    QVERIFY(!QUuid(transfer).isNull());
    const auto files = response.value("files").toArray();
    QCOMPARE(files.size(), 3);
    request({{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", "reportChunk"},
             {"transferId", transfer}, {"name", "../workspace.sqlite"}, {"offset", 0}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, 10, 10000);
    QCOMPARE(response.value("message").toString(), QStringLiteral("error"));
    int expectedReplies = 10;
    for (const auto &value : files) {
        const auto info = value.toObject();
        const auto size = qint64(info.value("size").toDouble());
        QVERIFY(size > 0 && size <= 16 * 1024 * 1024);
        QCryptographicHash hash(QCryptographicHash::Sha256);
        qint64 offset = 0;
        while (offset < size) {
            request({{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", "reportChunk"},
                     {"transferId", transfer}, {"name", info.value("name")}, {"offset", double(offset)}});
            ++expectedReplies;
            QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
            QCOMPARE(response.value("message").toString(), QStringLiteral("reportChunk"));
            QCOMPARE(response.value("offset").toDouble(), double(offset));
            const auto chunk = QByteArray::fromBase64(response.value("data").toString().toLatin1());
            QVERIFY(!chunk.isEmpty() && chunk.size() <= 65536 && offset + chunk.size() <= size);
            hash.addData(chunk);
            offset += chunk.size();
        }
        QCOMPARE(hash.result().toHex(), info.value("sha256").toString().toLatin1());
    }
    request({{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", "reportEnd"}, {"transferId", transfer}});
    ++expectedReplies;
    QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
    QCOMPARE(response.value("message").toString(), QStringLiteral("reportEnd"));
    QCOMPARE(failures, 0);

    remote::Client realClient(nullptr);
    realClient.setDiscoveryEnabled(false);
    realClient.setSourceList(std::make_shared<SourceList>(nullptr, false));
    realClient.connectHost("127.0.0.1", server.port(), pairingCode);
    QTRY_COMPARE_WITH_TIMEOUT(realClient.connectionState(), QStringLiteral("connected"), 10000);
    QSignalSpy exported(&realClient, &remote::Client::reportExportFinished);
    const auto output = QDir(state.path()).filePath("output");
    QVERIFY(QDir().mkpath(output));
    const auto requestId = realClient.exportReport(sessionId, QUrl::fromLocalFile(output), "en", false);
    QVERIFY(!requestId.isEmpty());
    QTRY_COMPARE_WITH_TIMEOUT(exported.size(), 1, 20000);
    const auto arguments = exported.takeFirst();
    QCOMPARE(arguments.at(0).toString(), requestId);
    QVERIFY2(arguments.at(2).toString().isEmpty(), qPrintable(arguments.at(2).toString()));
    const auto saved = arguments.at(1).toUrl().toLocalFile();
    for (const auto *name : {"snapshot.json", "report.pdf", "manifest.json"})
        QVERIFY(QFileInfo::exists(QDir(saved).filePath(QLatin1String(name))));

    remote::Server otherService({});
    auto otherSources = std::make_shared<SourceList>(nullptr, false);
    otherService.setSourceList(otherSources);
    otherService.setMeasurementServices(&workspace, &worker);
    remote::Network otherServer;
    QSslCertificate otherCertificate;
    QSslKey otherKey;
    QVERIFY2(remote::Identity::loadOrCreate(QDir(state.path()).filePath("other-identity"),
                                            otherCertificate, otherKey, error), qPrintable(error));
    remote::PairingCode otherPairing;
    const auto otherCode = remote::Identity::createPairingCode(otherCertificate);
    QVERIFY(remote::Identity::parsePairingCode(otherCode, otherPairing));
    QVERIFY(otherServer.configureServer(otherCertificate, otherKey, otherPairing.secret, 0));
    otherServer.setTcpCallback([&otherService](const QHostAddress &&address, const QByteArray &&data) {
        return otherService.tcpCallback(std::move(address), std::move(data));
    });
    QVERIFY(otherServer.startTCPServer());
    remote::Client manager(nullptr);
    manager.setDiscoveryEnabled(false);
    auto clientSources = std::make_shared<SourceList>(nullptr, false);
    manager.setSourceList(clientSources);
    manager.addHost("127.0.0.1", server.port(), pairingCode);
    manager.addHost("127.0.0.1", otherServer.port(), otherCode);
    QCOMPARE(manager.hosts().size(), 2);
    auto *firstHost = qobject_cast<remote::Client *>(manager.hosts().at(0).value<QObject *>());
    auto *secondHost = qobject_cast<remote::Client *>(manager.hosts().at(1).value<QObject *>());
    QVERIFY(firstHost && secondHost);
    QTRY_COMPARE_WITH_TIMEOUT(firstHost->connectionState(), QStringLiteral("connected"), 10000);
    QTRY_COMPARE_WITH_TIMEOUT(secondHost->connectionState(), QStringLiteral("connected"), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(!firstHost->workspaceSnapshot().value("sessions").toList().isEmpty(), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(!secondHost->workspaceSnapshot().value("sessions").toList().isEmpty(), 10000);

    soundlevel::Workspace localWorkspace(QDir(state.path()).filePath("local-workspace.sqlite"));
    QVERIFY(localWorkspace.initialize());
    QVERIFY(localWorkspace.createJob("Local job", "custom"));
    const auto localJob = localWorkspace.jobs().first().toMap().value("id").toString();
    QVERIFY(localWorkspace.addPoint(localJob, "Local point", sourceId,
        {{"microphone", "Mic"}, {"interface", "Input"}, {"calibrator", "Calibrator"}}));
    QVERIFY(localWorkspace.prepareSession(localJob, "Local session", "Operator"));
    QList<QQmlError> qmlWarnings;
    QQmlEngine engine;
    connect(&engine, &QQmlEngine::warnings, this,
            [&](const QList<QQmlError> &warnings) { qmlWarnings.append(warnings); });
    engine.rootContext()->setContextProperty("remoteClient", &manager);
    engine.rootContext()->setContextProperty("remoteServer", &service);
    engine.rootContext()->setContextProperty("measurementWorkspace", &localWorkspace);
    engine.rootContext()->setContextProperty("measurementWorker", &worker);
    engine.rootContext()->setContextProperty("applicationAppearance", QVariantMap{{"darkMode", false}});
    engine.rootContext()->setContextProperty("sourceList", clientSources.get());
    QQmlComponent remotePane(&engine, QUrl("qrc:/RemoteProperties.qml"));
    QVERIFY2(remotePane.isReady(), qPrintable(remotePane.errorString()));
    std::unique_ptr<QObject> remoteView(remotePane.create());
    QVERIFY2(remoteView, qPrintable(remotePane.errorString()));
    QTRY_COMPARE(countVisual(qobject_cast<QQuickItem *>(remoteView.get()), "remoteHostRow"), 2);
    auto *grant = remoteView->findChild<QObject *>("remoteControlGrant");
    QVERIFY(grant);
    QCOMPARE(grant->property("checked").toBool(), true);
    service.setControlEnabled(false);
    QTRY_COMPARE(grant->property("checked").toBool(), false);
    QTRY_COMPARE_WITH_TIMEOUT(firstHost->workspaceSnapshot().value("controlEnabled").toBool(), false, 10000);

    QQmlComponent windowComponent(&engine, QUrl("qrc:/Measurement/Workspace.qml"));
    QVERIFY2(windowComponent.isReady(), qPrintable(windowComponent.errorString()));
    std::unique_ptr<QObject> firstWindow(windowComponent.createWithInitialProperties(
        {{"remoteHostContext", QVariant::fromValue(static_cast<QObject *>(firstHost))}, {"remoteSessionId", sessionId}}));
    QVERIFY2(firstWindow, qPrintable(windowComponent.errorString()));
    std::unique_ptr<QObject> secondWindow(windowComponent.createWithInitialProperties(
        {{"remoteHostContext", QVariant::fromValue(static_cast<QObject *>(secondHost))}, {"remoteSessionId", sessionId}}));
    QVERIFY2(secondWindow, qPrintable(windowComponent.errorString()));
    QCOMPARE(firstWindow->property("remoteHostContext").value<QObject *>(), firstHost);
    QCOMPARE(secondWindow->property("remoteHostContext").value<QObject *>(), secondHost);
    manager.selectHost(firstHost);
    QCOMPARE(secondWindow->property("remoteHostContext").value<QObject *>(), secondHost);
    auto *firstQuickWindow = qobject_cast<QQuickWindow *>(firstWindow.get());
    auto *secondQuickWindow = qobject_cast<QQuickWindow *>(secondWindow.get());
    QVERIFY(firstQuickWindow && secondQuickWindow);
    firstQuickWindow->show();
    secondQuickWindow->show();
    QTRY_VERIFY_WITH_TIMEOUT(countVisual(firstQuickWindow->contentItem(), "remoteSessionCard") > 0, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(countVisual(secondQuickWindow->contentItem(), "remoteSessionCard") > 0, 10000);
    QCOMPARE(countVisual(firstQuickWindow->contentItem(), "localSessionCard"), 0);
    QCOMPARE(countVisual(secondQuickWindow->contentItem(), "localSessionCard"), 0);
    service.setControlEnabled(true);
    QTRY_COMPARE_WITH_TIMEOUT(firstHost->workspaceSnapshot().value("controlEnabled").toBool(), true, 10000);
    QCOMPARE(secondHost->workspaceSnapshot().value("controlEnabled").toBool(), false);
    const auto screenshots = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
    if (!screenshots.isEmpty()) {
        QVERIFY(QDir().mkpath(screenshots));
        QQuickWindow remoteWindow;
        remoteWindow.resize(900, 650);
        auto *remoteItem = qobject_cast<QQuickItem *>(remoteView.get());
        QVERIFY(remoteItem);
        remoteItem->setParentItem(remoteWindow.contentItem());
        remoteItem->setSize(remoteWindow.size());
        remoteWindow.show();
        QTest::qWait(250);
        QVERIFY(remoteWindow.grabWindow().save(QDir(screenshots).filePath("remote-pairing.png")));
        QVERIFY(firstQuickWindow->grabWindow().save(QDir(screenshots).filePath("remote-host-control.png")));
        QVERIFY(secondQuickWindow->grabWindow().save(QDir(screenshots).filePath("remote-host-readonly.png")));
    }
    auto *remoteReport = findVisual(firstQuickWindow->contentItem(), "remoteReport");
    QVERIFY(remoteReport);
    QVERIFY(QMetaObject::invokeMethod(remoteReport, "clicked"));
    QTRY_VERIFY_WITH_TIMEOUT(firstWindow->findChild<QObject *>("remotePreparationReportDialog"), 5000);
    auto *dialog = firstWindow->findChild<QObject *>("remotePreparationReportDialog");
    QVERIFY(dialog->property("visible").toBool());
    QVERIFY(dialog->setProperty("destination", QUrl::fromLocalFile(output)));
    auto *exportAction = dialog->findChild<QObject *>("exportPreparationReport");
    QVERIFY(exportAction);
    QSignalSpy qmlExport(firstHost, &remote::Client::reportExportFinished);
    QVERIFY(QMetaObject::invokeMethod(exportAction, "clicked"));
    QTRY_COMPARE_WITH_TIMEOUT(qmlExport.size(), 1, 20000);
    QVERIFY2(qmlExport.first().at(2).toString().isEmpty(), qPrintable(qmlExport.first().at(2).toString()));
    QCOMPARE(dialog->property("remoteError").toString(), QString());
    QVERIFY2(qmlWarnings.isEmpty(), qPrintable(qmlWarnings.isEmpty() ? QString() : qmlWarnings.first().toString()));
}

void RemoteIdentityTest::remoteLiveLeqPreservesUnavailableAndSilentValues()
{
    remote::MeasurementItem item;
    item.setLiveLeq({{"A", QJsonObject{{"  1 min", QJsonObject{
        {"db", "-inf"}, {"seconds", 12.5}, {"complete", false},
        {"sampleUtcMs", qint64(1700000000000)},
        {"windowStartUtcMs", qint64(1699999200000)}, {"windowEndUtcMs", qint64(1700001000000)},
        {"minimumEndDb", 82.4}, {"projectedEndDb", 91.3},
        {"windowDb", QJsonValue(QJsonValue::Null)},
        {"windowSeconds", 3.0}, {"windowCovered", true}}}}}});
    const auto value = item.liveLeq(Weighting::A, "  1 min");
    QCOMPARE(value.db, -std::numeric_limits<double>::infinity());
    QCOMPARE(value.seconds, 12.5);
    QVERIFY(!value.complete);
    QCOMPARE(value.sampleUtcMs, qint64(1700000000000));
    QCOMPARE(value.windowStartUtcMs, qint64(1699999200000));
    QCOMPARE(value.windowEndUtcMs, qint64(1700001000000));
    QCOMPARE(value.minimumEndDb, 82.4);
    QCOMPARE(value.projectedEndDb, 91.3);
    QCOMPARE(value.windowSeconds, 3.0);
    QVERIFY(std::isnan(value.windowDb));
    QVERIFY(value.windowCovered);
    QVERIFY(std::isnan(item.liveLeq(Weighting::C, "  1 min").db));
}

void RemoteIdentityTest::remoteDelayUsesSourceSamplesAndRate()
{
    SourceList sources(nullptr, false);
    auto source = std::make_shared<remote::MeasurementItem>();
    sources.appendItem(Shared::Source(source));
    Chart::MeterPlot plot;
    plot.setSourceList(&sources);
    plot.setSource(source->uuid());
    plot.setType("Delay");
    QCOMPARE(plot.value(), QStringLiteral("N/A"));
    source->setSampleRate(48000);
    source->setEstimatedDelta(480);
    QCOMPARE(plot.value(), QStringLiteral("10.0"));
}

void RemoteIdentityTest::reportRejectsCorruptAndOversizedChunks()
{
    QTemporaryDir state(QDir(QCoreApplication::applicationDirPath()).filePath("remote-corrupt-XXXXXX"));
    QVERIFY(state.isValid());
    QSslCertificate certificate;
    QSslKey key;
    QString error;
    QVERIFY2(remote::Identity::loadOrCreate(QDir(state.path()).filePath("identity"), certificate, key, error), qPrintable(error));
    const auto code = remote::Identity::createPairingCode(certificate);
    remote::PairingCode pairing;
    QVERIFY(remote::Identity::parsePairingCode(code, pairing));
    remote::Network server;
    QVERIFY(server.configureServer(certificate, key, pairing.secret, 0));
    const auto nodeId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto transferId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    bool oversized = false;
    server.setTcpCallback([&](const QHostAddress &&, const QByteArray &&data) {
        const auto request = QJsonDocument::fromJson(data).object();
        const auto message = request.value("message").toString();
        QJsonObject result{{"message", message}, {"protocolVersion", remote::PROTOCOL_VERSION}};
        if (message == "hello") {
            result["uuid"] = nodeId;
            result["port"] = server.port();
            result["sources"] = QJsonArray{};
        } else if (message == "workspaceSnapshot") {
            result["sessions"] = QJsonArray{};
        } else if (message == "reportBegin") {
            result["transferId"] = transferId;
            result["reportId"] = QUuid::createUuid().toString(QUuid::WithoutBraces);
            QJsonArray files;
            for (const auto *name : {"snapshot.json", "report.pdf", "manifest.json"})
                files.append(QJsonObject{{"name", QLatin1String(name)}, {"size", oversized ? 65537 : 3},
                                         {"sha256", QString(64, QLatin1Char('0'))}});
            result["files"] = files;
        } else if (message == "reportChunk") {
            result["transferId"] = transferId;
            result["name"] = request.value("name");
            result["offset"] = request.value("offset");
            result["data"] = QString::fromLatin1(QByteArray(oversized ? 65537 : 3, 'x').toBase64());
        }
        return QJsonDocument(result).toJson(QJsonDocument::Compact);
    });
    QVERIFY(server.startTCPServer());
    remote::Client client(nullptr);
    client.setDiscoveryEnabled(false);
    client.setSourceList(std::make_shared<SourceList>(nullptr, false));
    client.connectHost("127.0.0.1", server.port(), code);
    QTRY_COMPARE_WITH_TIMEOUT(client.connectionState(), QStringLiteral("connected"), 10000);
    const auto output = QDir(state.path()).filePath("output");
    QVERIFY(QDir().mkpath(output));
    QSignalSpy finished(&client, &remote::Client::reportExportFinished);
    for (const bool tooLarge : {false, true}) {
        oversized = tooLarge;
        const auto id = client.exportReport(QUuid::createUuid().toString(QUuid::WithoutBraces),
                                            QUrl::fromLocalFile(output), "en", false);
        QVERIFY(!id.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
        const auto result = finished.takeFirst();
        QCOMPARE(result.at(0).toString(), id);
        QVERIFY(!result.at(2).toString().isEmpty());
        QCOMPARE(QDir(output).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size(), 0);
    }
}

void RemoteIdentityTest::recordingContinuesAcrossNetworkLoss()
{
    QTemporaryDir state(QDir(QCoreApplication::applicationDirPath()).filePath("remote-recording-XXXXXX"));
    QVERIFY(state.isValid());
    const auto workerDirectory = QDir(state.path()).filePath("worker");
    soundlevel::WorkerServer workerServer(workerDirectory);
    workerServer.setInputOpener([](const QString &, InputDevice *endpoint, const audio::Format &format) {
        auto *stream = new audio::Stream(format);
        auto *timer = new QTimer(stream);
        auto frame = std::make_shared<quint64>(0);
        const auto start = QDateTime::currentMSecsSinceEpoch();
        endpoint->open(QIODevice::WriteOnly);
        QObject::connect(timer, &QTimer::timeout, stream, [endpoint, frame, start]() {
            float samples[240];
            std::fill(std::begin(samples), std::end(samples), 0.1f);
            const audio::InputTiming timing{*frame, qint64(*frame * 1000000000 / 48000),
                start + qint64(*frame * 1000 / 48000),
                audio::InputTiming::DevicePositionValid | audio::InputTiming::MonotonicTimeValid |
                    audio::InputTiming::UtcTimeValid};
            endpoint->writePacket(reinterpret_cast<const char *>(samples), sizeof(samples), timing);
            *frame += 240;
        });
        QObject::connect(stream, &audio::Stream::closeMe, stream, [stream, timer, endpoint]() {
            timer->stop();
            endpoint->close();
            stream->deleteLater();
        });
        timer->start(5);
        return stream;
    });
    QCOMPARE(workerServer.start(), soundlevel::WorkerServer::StartResult::Started);
    soundlevel::WorkerClient worker(workerDirectory, {}, {});
    worker.connectToWorker(false);
    QTRY_COMPARE_WITH_TIMEOUT(worker.connectionState(), QStringLiteral("ready"), 10000);
    soundlevel::Workspace workspace(QDir(state.path()).filePath("workspace.sqlite"));
    bool sourceChanged = false;
    workspace.setRecordingSourceResolver([&](const QString &, const QJsonObject &, QJsonObject &binding, QString &error) {
        if (sourceChanged) {
            error = "changed";
            return false;
        }
        binding = {{"device", "synthetic"}, {"channel", 0}, {"channels", 1}, {"sampleRate", 48000}};
        return true;
    });
    QVERIFY(workspace.initialize());
    QVERIFY(workspace.createJob("Recording continuity", "custom"));
    const auto jobId = workspace.jobs().first().toMap().value("id").toString();
    QVERIFY(workspace.addPoint(jobId, "Point", QUuid::createUuid().toString(),
        {{"microphone", "Mic"}, {"interface", "Input"}, {"calibrator", "Calibrator"},
         {"sourceSnapshot", QVariantMap{{"gain", 0}}}}));
    QVERIFY(workspace.prepareSession(jobId, "Recording", "Operator"));
    const auto session = workspace.sessions().first().toMap();
    const auto sessionId = session.value("id").toString();
    const auto pointId = session.value("points").toList().first().toMap().value("id").toString();
    QSslCertificate certificate;
    QSslKey key;
    QString error;
    QVERIFY2(remote::Identity::loadOrCreate(QDir(state.path()).filePath("identity"), certificate, key, error), qPrintable(error));
    remote::PairingCode pairing;
    QVERIFY(remote::Identity::parsePairingCode(remote::Identity::createPairingCode(certificate), pairing));
    remote::Server service({});
    service.setSourceList(std::make_shared<SourceList>(nullptr, false));
    service.setMeasurementServices(&workspace, &worker);
    service.setControlEnabled(true);
    remote::Network server, client;
    QVERIFY(server.configureServer(certificate, key, pairing.secret, 0));
    server.setTcpCallback([&service](const QHostAddress &&address, const QByteArray &&data) {
        return service.tcpCallback(std::move(address), std::move(data));
    });
    QVERIFY(server.startTCPServer());
    client.setPeerCredentials(pairing.fingerprint, pairing.secret);
    const auto context = std::make_shared<QObject>();
    QJsonObject response;
    int replies = 0, failures = 0;
    auto send = [&](const QJsonObject &request) {
        remote::Network::responseErrorCallbacks callbacks {context,
            [&](const QByteArray &data) { response = QJsonDocument::fromJson(data).object(); ++replies; },
            [&]() { ++failures; }};
        client.sendTCP(QJsonDocument(request).toJson(QJsonDocument::Compact), "127.0.0.1", server.port(), callbacks);
    };
    auto command = [&](const QString &operation, const QJsonObject &arguments) {
        return QJsonObject{{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", "workspaceCommand"},
            {"commandId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
            {"operation", operation}, {"arguments", arguments}};
    };
    send(command("prepareRecording", {{"sessionId", sessionId}, {"confirmedUnvalidated", true},
         {"pressureScales", QJsonObject{{pointId, 1.0}}}}));
    QTRY_COMPARE_WITH_TIMEOUT(replies, 1, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("completed"));
    send({{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", "workspaceSnapshot"}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, 2, 10000);
    sourceChanged = true;
    send(command("startRecording", {{"sessionId", sessionId}, {"confirmed", true}}));
    QTRY_COMPARE_WITH_TIMEOUT(replies, 3, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("rejected"));
    sourceChanged = false;
    const auto start = command("startRecording", {{"sessionId", sessionId}, {"confirmed", true}});
    send(start);
    QTRY_COMPARE_WITH_TIMEOUT(replies, 4, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("pending"));
    QTRY_COMPARE_WITH_TIMEOUT(worker.recordingFor(sessionId).value("state").toString(), QStringLiteral("recording"), 10000);
    server.stopTCPServer();
    QTest::qWait(500);
    QCOMPARE(worker.recordingFor(sessionId).value("state").toString(), QStringLiteral("recording"));
    QVERIFY(server.startTCPServer());
    send(start);
    QTRY_COMPARE_WITH_TIMEOUT(replies, 5, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("pending"));
    QCOMPARE(worker.recordingFor(sessionId).value("state").toString(), QStringLiteral("recording"));
    QTRY_VERIFY_WITH_TIMEOUT(worker.recordingFor(sessionId).value("fresh").toBool(), 10000);
    send(command("stopRecording", {{"sessionId", sessionId}, {"confirmed", true}}));
    QTRY_COMPARE_WITH_TIMEOUT(replies, 6, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("pending"));
    QTRY_COMPARE_WITH_TIMEOUT(worker.recordingFor(sessionId).value("state").toString(), QStringLiteral("stopped"), 10000);
    QCOMPARE(failures, 0);
}

QTEST_MAIN(RemoteIdentityTest)

#include "tst_remote.moc"
