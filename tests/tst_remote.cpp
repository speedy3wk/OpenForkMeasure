#include <QtTest>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QSslServer>
#include <QSslSocket>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QJSValue>
#include <QQuickWindow>
#include <QQuickItem>
#include <QStandardPaths>
#include <algorithm>

#include "remote/identity.h"
#include "remote/network.h"
#include "remote/tcpreciever.h"
#include "remote/server.h"
#include "remote/remoteclient.h"
#include "remote/items/measurementitem.h"
#include "remote/item.h"
#include "sourcelist.h"
#include "source/measurement.h"
#include "measurement/workspace.h"
#include "measurement/worker/workerclient.h"
#include "measurement/worker/workerserver.h"
#include "audio/stream.h"
#include "inputdevice.h"
#include "model/sourcemodel.h"
#include "chart/meterplot.h"
#include "generator.h"
#include "audio/devicemodel.h"
#include "chart/variablechart.h"
#include "common/settings.h"
#include "common/appearance.h"
#include "common/autosaver.h"
#include "common/notifier.h"
#include "common/workingfolder.h"
#include "common/recentfilesmodel.h"
#include "generator/channelmodel.h"
#include "model/metertablemodel.h"
#include "source/union.h"
#include "source/standardline.h"
#include "source/group.h"
#include "source/filtersource.h"
#include "source/sourcewindowing.h"
#include "source/equalizer.h"
#include "targettrace.h"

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
    void compressedFramesAreRejectedWithoutExpansion();
    void persistentPairingRestartAndRevocation();
    void pairedObserverReadsServerWorkspaceAndCannotDelete();
    void generatorRequiresSeparateGrantAndReportsPending();
    void remoteLiveLeqPreservesUnavailableAndSilentValues();
    void remoteDelayUsesSourceSamplesAndRate();
    void recordingContinuesAcrossNetworkLoss();
    void reportRejectsCorruptAndOversizedChunks();
    void cleanupTestCase();
};

void RemoteIdentityTest::compressedFramesAreRejectedWithoutExpansion()
{
    QTemporaryDir state(QDir(QCoreApplication::applicationDirPath()).filePath("remote-compressed-XXXXXX"));
    QVERIFY(state.isValid());
    QSslCertificate certificate;
    QSslKey key;
    QString error;
    QVERIFY2(remote::Identity::loadOrCreate(state.path(), certificate, key, error), qPrintable(error));
    remote::PairingCode pairing;
    QVERIFY(remote::Identity::parsePairingCode(remote::Identity::createPairingCode(certificate), pairing));
    remote::Network server;
    QVERIFY(server.configureServer(certificate, key, pairing.secret, 0));
    int calls = 0;
    server.setTcpCallback([&](const QHostAddress &&, const QByteArray &&data) {
        ++calls;
        return data;
    });
    QVERIFY(server.startTCPServer());
    QSslSocket client;
    auto config = QSslConfiguration::defaultConfiguration();
    config.setPeerVerifyMode(QSslSocket::VerifyNone);
    client.setSslConfiguration(config);
    client.connectToHostEncrypted("127.0.0.1", server.port());
    QTRY_VERIFY_WITH_TIMEOUT(client.isEncrypted(), 10000);
    auto compressed = qCompress(QByteArray(remote::TCPReciever::MAX_FRAME_SIZE + 1, 'x'));
    QVERIFY(compressed.size() < remote::TCPReciever::MAX_FRAME_SIZE);
    compressed[0] = compressed[1] = compressed[2] = 0;
    compressed[3] = 1;
    const auto header = remote::TCPReciever::makeHeader(compressed);
    QCOMPARE(client.write(header.data(), header.size()), qint64(header.size()));
    QCOMPARE(client.write(compressed), qint64(compressed.size()));
    QTRY_COMPARE_WITH_TIMEOUT(client.state(), QAbstractSocket::UnconnectedState, 10000);
    QCOMPARE(calls, 0);
}

void RemoteIdentityTest::persistentPairingRestartAndRevocation()
{
    QTemporaryDir state(QDir(QCoreApplication::applicationDirPath()).filePath("remote-pairing-XXXXXX"));
    QVERIFY(state.isValid());
    const auto identity = QDir(state.path()).filePath("server");
    const auto clientStore = QDir(state.path()).filePath("client");
    soundlevel::Workspace workspace(QDir(state.path()).filePath("workspace.sqlite"));
    QVERIFY(workspace.initialize());
    soundlevel::WorkerClient worker(QDir(state.path()).filePath("worker"), QString(), {});
    auto sources = std::make_shared<SourceList>(nullptr, false);
    remote::Server server({});
    server.setIdentityDirectory(identity);
    server.setListenPort(0);
    server.setSourceList(sources);
    server.setMeasurementServices(&workspace, &worker);
    QVERIFY2(server.start(), qPrintable(server.lastError()));
    const auto port = server.listenPort();
    const auto originalCode = server.pairingCode();
    QVERIFY(!originalCode.isEmpty());
    {
        remote::Client client(nullptr);
        client.setDiscoveryEnabled(false);
        client.setSourceList(std::make_shared<SourceList>(nullptr, false));
        QVERIFY(client.loadSavedHosts(clientStore));
        client.addHost("127.0.0.1", port, originalCode);
        auto *peer = qobject_cast<remote::Client *>(client.hosts().first().value<QObject *>());
        QVERIFY(peer);
        QTRY_COMPARE_WITH_TIMEOUT(peer->connectionState(), QStringLiteral("connected"), 10000);
        const QFile saved(QDir(clientStore).filePath("client-pairings.json"));
        QVERIFY(saved.exists());
        QVERIFY(!(saved.permissions() & (QFileDevice::ReadGroup | QFileDevice::ReadOther)));
    }
    server.stop();
    server.setListenPort(port);
    QVERIFY2(server.start(), qPrintable(server.lastError()));
    QCOMPARE(server.pairingCode(), originalCode);
    remote::Client client(nullptr);
    client.setDiscoveryEnabled(false);
    client.setSourceList(std::make_shared<SourceList>(nullptr, false));
    QVERIFY(client.loadSavedHosts(clientStore));
    QCOMPARE(client.hosts().size(), 1);
    auto *peer = qobject_cast<remote::Client *>(client.hosts().first().value<QObject *>());
    QVERIFY(peer);
    QTRY_COMPARE_WITH_TIMEOUT(peer->connectionState(), QStringLiteral("connected"), 10000);
    QVERIFY(server.revokePairings());
    const auto replacement = server.pairingCode();
    QVERIFY(replacement != originalCode);
    client.disconnectHost(peer);
    client.reconnectHost(peer);
    QTRY_COMPARE_WITH_TIMEOUT(peer->connectionState(), QStringLiteral("stale"), 10000);
    client.addHost("127.0.0.1", port, replacement);
    QVERIFY(client.lastError().contains("Forget"));
    client.removeHost(peer);
    QCOMPARE(client.hosts().size(), 0);
    client.addHost("127.0.0.1", port, replacement);
    peer = qobject_cast<remote::Client *>(client.hosts().first().value<QObject *>());
    QTRY_COMPARE_WITH_TIMEOUT(peer->connectionState(), QStringLiteral("connected"), 10000);
    server.stop();
    server.setListenPort(port);
    QVERIFY(server.start());
    QCOMPARE(server.pairingCode(), replacement);
    server.stop();
    remote::Server changedServer({});
    changedServer.setIdentityDirectory(QDir(state.path()).filePath("changed-server"));
    changedServer.setListenPort(port);
    changedServer.setSourceList(sources);
    changedServer.setMeasurementServices(&workspace, &worker);
    QVERIFY(changedServer.start());
    client.disconnectHost(peer);
    client.reconnectHost(peer);
    QTRY_COMPARE_WITH_TIMEOUT(peer->connectionState(), QStringLiteral("stale"), 10000);
    client.addHost("127.0.0.1", port, changedServer.pairingCode());
    QVERIFY(client.lastError().contains("Forget"));
    client.removeHost(peer);
    client.addHost("127.0.0.1", port, changedServer.pairingCode());
    peer = qobject_cast<remote::Client *>(client.hosts().first().value<QObject *>());
    QTRY_COMPARE_WITH_TIMEOUT(peer->connectionState(), QStringLiteral("connected"), 10000);
}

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
    const auto workerDirectory = QDir(state.path()).filePath("worker");
    soundlevel::WorkerServer workerServer(workerDirectory);
    QCOMPARE(workerServer.start(), soundlevel::WorkerServer::StartResult::Started);
    soundlevel::WorkerClient worker(workerDirectory, QString(), {});
    worker.connectToWorker(false);
    QTRY_COMPARE_WITH_TIMEOUT(worker.connectionState(), QStringLiteral("ready"), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(worker.status().contains("activeSessions"), 10000);
    auto generator = std::make_shared<Generator>(nullptr);
    remote::Server service(generator);
    auto sources = std::make_shared<SourceList>(nullptr, false);
    auto measurement = std::make_shared<Measurement>(nullptr, false);
    sources->appendItem(Shared::Source(measurement));
    auto stored = std::make_shared<Stored>();
    sources->appendItem(Shared::Source(stored));
    auto filter = std::make_shared<FilterSource>();
    auto composite = std::make_shared<Union>();
    auto otherComposite = std::make_shared<Union>();
    auto window = std::make_shared<Windowing>();
    auto standard = std::make_shared<StandardLine>();
    auto equalizer = std::make_shared<Source::Equalizer>();
    equalizer->setSize(1);
    for (const auto &item : {Shared::Source(filter), Shared::Source(composite), Shared::Source(otherComposite), Shared::Source(window),
                             Shared::Source(standard), Shared::Source(equalizer)})
        sources->appendItem(item);
    service.setSourceList(sources);
    const auto hostOutputId = generator->deviceId();
    audio::DeviceInfo output(hostOutputId, "synthetic");
    output.setName("Host output");
    output.setOutputChannels({"Left", "Right"});
    audio::DeviceInfo input(measurement->deviceId(), "synthetic");
    input.setName("Host input");
    input.setInputChannels({"Mic", "Reference"});
    service.setDeviceListProvider([output, input] { return audio::DeviceInfo::List{output, input}; });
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
    auto request = [&](QJsonObject arguments, const QString &operation = "setGenerator") {
        const QJsonObject message{{"protocolVersion", remote::PROTOCOL_VERSION},
            {"message", "workspaceCommand"}, {"commandId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
            {"operation", operation}, {"arguments", arguments}};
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
    request({{"field", "frequency"}, {"value", -1}, {"confirmed", true}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, 7, 10000);
    QCOMPARE(response.value("state").toString(), "rejected");
    request({{"field", "sweep"}, {"value", QJsonObject{{"start", 2000}, {"end", 1000}}}, {"confirmed", true}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, 8, 10000);
    QCOMPARE(response.value("state").toString(), "rejected");
    request({{"field", "duration"}, {"value", 61}, {"confirmed", true}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, 9, 10000);
    QCOMPARE(response.value("state").toString(), "rejected");
    request({{"field", "frequency"}, {"value", 1234}, {"confirmed", true}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, 10, 10000);
    QCOMPARE(response.value("state").toString(), "pending");
    QTRY_COMPARE_WITH_TIMEOUT(generator->frequency(), 1234, 10000);
    request({{"field", "sweep"}, {"value", QJsonObject{{"start", 100}, {"end", 10000}}}, {"confirmed", true}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, 11, 10000);
    QCOMPARE(response.value("state").toString(), "pending");
    QTRY_COMPARE_WITH_TIMEOUT(generator->startFrequency(), 100, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(generator->endFrequency(), 10000, 10000);
    request({{"field", "duration"}, {"value", 2}, {"confirmed", true}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, 12, 10000);
    QCOMPARE(response.value("state").toString(), "pending");
    QTRY_COMPARE_WITH_TIMEOUT(generator->duration(), 2.f, 10000);
    request({{"field", "evenPolarity"}, {"value", true}, {"confirmed", true}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, 13, 10000);
    QCOMPARE(response.value("state").toString(), "pending");
    QTRY_VERIFY_WITH_TIMEOUT(generator->evenPolarity(), 10000);
    request({{"field", "type"}, {"value", 0}, {"confirmed", true}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, 14, 10000);
    QCOMPARE(response.value("state").toString(), "pending");
    request({{"field", "deviceId"}, {"value", hostOutputId}, {"confirmed", true}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, 15, 10000);
    QCOMPARE(response.value("state").toString(), "pending");
    request({{"field", "channels"}, {"value", QJsonArray{0, 0}}, {"confirmed", true}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, 16, 10000);
    QCOMPARE(response.value("state").toString(), "rejected");
    request({{"field", "channels"}, {"value", QJsonArray{2}}, {"confirmed", true}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, 17, 10000);
    QCOMPARE(response.value("state").toString(), "rejected");
    request({{"field", "channels"}, {"value", QJsonArray{0, 1}}, {"confirmed", true}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, 18, 10000);
    QCOMPARE(response.value("state").toString(), "pending");
    const auto sourceId = measurement->uuid().toString(QUuid::WithoutBraces);
    request({{"sourceId", sourceId}, {"field", "gain"}, {"value", 12}, {"confirmed", true}}, "setSource");
    QTRY_COMPARE_WITH_TIMEOUT(replies, 19, 10000);
    QCOMPARE(response.value("state").toString(), "completed");
    QCOMPARE(measurement->gain(), 12.f);
    request({{"sourceId", sourceId}, {"field", "gain"}, {"value", 91}, {"confirmed", true}}, "setSource");
    QTRY_COMPARE_WITH_TIMEOUT(replies, 20, 10000);
    QCOMPARE(response.value("state").toString(), "rejected");
    request({{"sourceId", sourceId}, {"field", "loadCalibrationFile"}, {"value", "/client/file"}, {"confirmed", true}}, "setSource");
    QTRY_COMPARE_WITH_TIMEOUT(replies, 21, 10000);
    QCOMPARE(response.value("state").toString(), "rejected");
    const auto storedId = stored->uuid().toString(QUuid::WithoutBraces);
    request({{"sourceId", storedId}, {"field", "inverse"}, {"value", true}, {"confirmed", true}}, "setSource");
    QTRY_COMPARE_WITH_TIMEOUT(replies, 22, 10000);
    QCOMPARE(response.value("state").toString(), "completed");
    QVERIFY(stored->inverse());
    request({{"sourceId", storedId}, {"field", "gain"}, {"value", 31}, {"confirmed", true}}, "setSource");
    QTRY_COMPARE_WITH_TIMEOUT(replies, 23, 10000);
    QCOMPARE(response.value("state").toString(), "rejected");
    request({{"sourceId", storedId}, {"field", "save"}, {"value", "/client/file"}, {"confirmed", true}}, "setSource");
    QTRY_COMPARE_WITH_TIMEOUT(replies, 24, 10000);
    QCOMPARE(response.value("state").toString(), "rejected");
    auto sourceCommand = [&](const auto &item, const QString &field, const QJsonValue &value,
                             const QString &expected, int bandIndex = -1) {
        QJsonObject args{{"sourceId", item->uuid().toString(QUuid::WithoutBraces)}, {"field", field},
                         {"value", value}, {"confirmed", true}};
        if (bandIndex >= 0) args.insert("bandIndex", bandIndex);
        const auto expectedReplies = replies + 1;
        request(args, "setSource");
        QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
        QCOMPARE(response.value("state").toString(), expected);
    };
    sourceCommand(filter, "cornerFrequency", 1234, "completed");
    QCOMPARE(filter->cornerFrequency(), 1234.f);
    sourceCommand(filter, "cornerFrequency", -1, "rejected");
    const auto sourceCount = sources->size();
    sourceCommand(filter, "store", QJsonValue(QJsonValue::Null), "completed");
    QCOMPARE(sources->size(), sourceCount + 1);
    sourceCommand(composite, "input", QJsonObject{{"index", 0}, {"sourceId", sourceId}}, "completed");
    QCOMPARE(composite->getSource(0), Shared::Source(measurement));
    sourceCommand(composite, "input", QJsonObject{{"index", 0},
        {"sourceId", composite->uuid().toString(QUuid::WithoutBraces)}}, "rejected");
    sourceCommand(window, "domain", 1, "completed");
    QCOMPARE(window->domain(), Meta::Windowing::Frequency);
    const auto windowId = window->uuid().toString(QUuid::WithoutBraces);
    const auto compositeId = composite->uuid().toString(QUuid::WithoutBraces);
    const auto otherCompositeId = otherComposite->uuid().toString(QUuid::WithoutBraces);
    sourceCommand(window, "input", compositeId, "completed");
    QCOMPARE(window->source(), Shared::Source(composite));
    sourceCommand(window, "input", windowId, "rejected");
    QCOMPARE(window->source(), Shared::Source(composite));
    const bool compositeWasActive = composite->active();
    sourceCommand(composite, "input", QJsonObject{{"index", 0}, {"sourceId", windowId}}, "rejected");
    QCOMPARE(composite->getSource(0), Shared::Source(measurement));
    QCOMPARE(composite->active(), compositeWasActive);
    sourceCommand(otherComposite, "input", QJsonObject{{"index", 0}, {"sourceId", windowId}}, "completed");
    QCOMPARE(otherComposite->getSource(0), Shared::Source(window));
    sourceCommand(window, "input", otherCompositeId, "rejected");
    QCOMPARE(window->source(), Shared::Source(composite));
    sourceCommand(otherComposite, "input", QJsonObject{{"index", 0}, {"sourceId", compositeId}}, "completed");
    sourceCommand(otherComposite, "input", QJsonObject{{"index", 1}, {"sourceId", compositeId}}, "completed");
    sourceCommand(window, "input", otherCompositeId, "completed");
    QCOMPARE(window->source(), Shared::Source(otherComposite));
    sourceCommand(composite, "input", QJsonObject{{"index", 0}, {"sourceId", otherCompositeId}}, "rejected");
    QCOMPARE(composite->getSource(0), Shared::Source(measurement));
    auto oversizedGraph = std::make_shared<Union>();
    oversizedGraph->setCount(8192);
    sources->appendItem(Shared::Source(oversizedGraph));
    sourceCommand(window, "input", oversizedGraph->uuid().toString(QUuid::WithoutBraces), "rejected");
    QCOMPARE(window->source(), Shared::Source(otherComposite));
    sources->removeItem(Shared::Source(oversizedGraph));
    sourceCommand(composite, "input", QJsonObject{{"index", 1},
        {"sourceId", equalizer->uuid().toString(QUuid::WithoutBraces)}}, "completed");
    QCOMPARE(composite->getSource(1), Shared::Source(equalizer));
    sourceCommand(window, "input", QUuid::createUuid().toString(QUuid::WithoutBraces), "rejected");
    sourceCommand(window, "input", sourceId, "completed");
    QCOMPARE(window->source(), Shared::Source(measurement));
    sourceCommand(standard, "loudness", 60, "completed");
    QCOMPARE(standard->loudness(), 60.f);
    sourceCommand(equalizer, "size", 2, "completed");
    QCOMPARE(equalizer->size(), 2u);
    sourceCommand(equalizer, "cornerFrequency", 2345, "completed", 1);
    QCOMPARE(std::dynamic_pointer_cast<FilterSource>(equalizer->sourceList()->get_ref(1))->cornerFrequency(), 2345.f);
    sourceCommand(equalizer, "cornerFrequency", 2345, "rejected", 2);
    sourceCommand(equalizer, "store", QJsonValue(QJsonValue::Null), "rejected", 0);
    const auto snapshotReplies = replies + 1;
    remote::Network::responseErrorCallbacks snapshotCallbacks {context,
        [&](const QByteArray &data) { response = QJsonDocument::fromJson(data).object(); ++replies; }, []() {}};
    client.sendTCP(QJsonDocument(QJsonObject{{"protocolVersion", remote::PROTOCOL_VERSION},
        {"message", "workspaceSnapshot"}}).toJson(QJsonDocument::Compact),
        QStringLiteral("127.0.0.1"), server.port(), snapshotCallbacks);
    QTRY_COMPARE_WITH_TIMEOUT(replies, snapshotReplies, 10000);
    QSet<QString> kinds;
    for (const auto &entry : response.value("analysisSources").toArray()) {
        const auto description = entry.toObject();
        kinds.insert(description.value("kind").toString());
        if (description.value("kind") == "equalizer") {
            const auto bands = description.value("bands").toArray();
            QCOMPARE(bands.size(), 2);
            QCOMPARE(bands.at(1).toObject().value("cornerFrequency").toDouble(), 2345.);
        }
    }
    for (const auto &kind : {"measurement", "stored", "filter", "union", "windowing", "standard", "equalizer"})
        QVERIFY2(kinds.contains(kind), kind);
    QVERIFY(workspace.createJob("Frozen source", "custom"));
    const auto job = workspace.jobs().first().toMap().value("id").toString();
    QVERIFY(workspace.addPoint(job, "Point", sourceId, {{"microphone", "Mic"}, {"interface", "Input"},
        {"calibrator", "Calibrator"}, {"sourceSnapshot", measurement->toJSON().toVariantMap()}}));
    QVERIFY(workspace.prepareSession(job, "Frozen", "Operator"));
    request({{"sourceId", sourceId}, {"field", "gain"}, {"value", 13}, {"confirmed", true}}, "setSource");
    QTRY_COMPARE_WITH_TIMEOUT(replies, snapshotReplies + 1, 10000);
    QCOMPARE(response.value("state").toString(), "rejected");
    QCOMPARE(measurement->gain(), 12.f);
    service.setControlEnabled(false);
    QVERIFY(!service.generatorEnable());
}

void RemoteIdentityTest::initTestCase()
{
    QCoreApplication::setOrganizationName("OpenForkMeasureTests");
    QCoreApplication::setApplicationName("RemoteTests-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
    QStandardPaths::setTestModeEnabled(true);
    qmlRegisterType<SourceModel>("SourceModel", 1, 0, "SourceModel");
    qmlRegisterUncreatableType<SourceList>("SourceModel", 1, 0, "SourceList", "Fixture only");
    qmlRegisterType<Chart::VariableChart>("OpenForkMeasure", 1, 0, "VariableChart");
    qmlRegisterType<audio::DeviceModel>("Audio", 1, 0, "DeviceModel");
    qmlRegisterType<Measurement>("Measurement", 1, 0, "Measurement");
    qmlRegisterUncreatableMetaObject(Filter::staticMetaObject, "Measurement", 1, 0, "FilterFrequency", "Enums only");
    qmlRegisterType<Union>("OpenForkMeasure", 1, 0, "UnionSource");
    qmlRegisterType<Stored>("Stored", 1, 0, "Stored");
    qmlRegisterType<StandardLine>("StandardLine", 1, 0, "StandardLine");
    qmlRegisterUncreatableType<Shared::Source>("OpenForkMeasure", 1, 0, "sourceShared", "Fixture only");
    qmlRegisterType<Settings>("Settings", 1, 0, "Settings");
    qmlRegisterType<Appearance>("OpenForkMeasure", 1, 0, "Appearance");
    qmlRegisterType<Notifier>("OpenForkMeasure", 1, 0, "Notifier");
    qmlRegisterType<Chart::MeterPlot>("OpenForkMeasure", 1, 0, "MeterPlot");
    qmlRegisterType<Source::Group>("OpenForkMeasure", 1, 0, "SourceGroup");
    qmlRegisterType<RecentFilesModel>("OpenForkMeasureModule", 1, 0, "RecentFilesModel");
    qmlRegisterType<GeneratorChannelModel>("OpenForkMeasureModule", 1, 0, "GeneratorChannelModel");
    qmlRegisterType<MeterTableModel>("OpenForkMeasureModule", 1, 0, "MeterTableModel");
    qmlRegisterType<FilterSource>("OpenForkMeasureModule", 1, 0, "FilterSource");
    qmlRegisterType<Windowing>("OpenForkMeasureModule", 1, 0, "Windowing");
}

void RemoteIdentityTest::cleanupTestCase()
{
    Settings settings;
    settings.flush();
    const auto path = workingfolder::settingsFilePath();
    QFile::remove(path);
    QDir().rmdir(QFileInfo(path).absolutePath());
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
    auto generatorFixture = std::make_shared<Generator>(nullptr);
    remote::Server service(generatorFixture);
    auto sources = std::make_shared<SourceList>(nullptr, false);
    auto source = std::make_shared<TestRemoteSource>();
    sources->appendItem(Shared::Source(source));
    auto measurement = std::make_shared<Measurement>(nullptr, false);
    sources->appendItem(Shared::Source(measurement));
    auto equalizerFixture = std::make_shared<Source::Equalizer>();
    equalizerFixture->setSize(1);
    sources->appendItem(Shared::Source(equalizerFixture));
    auto unionFixture = std::make_shared<Union>();
    auto windowFixture = std::make_shared<Windowing>();
    sources->appendItem(Shared::Source(unionFixture));
    sources->appendItem(Shared::Source(windowFixture));
    audio::DeviceInfo outputFixture(generatorFixture->deviceId(), "synthetic");
    outputFixture.setName("Synthetic host output");
    outputFixture.setOutputChannels({"Host left", "Host right"});
    service.setDeviceListProvider([outputFixture] { return audio::DeviceInfo::List{outputFixture}; });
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
    QVERIFY(response.value("profileTemplatesAvailable").toBool());
    QCOMPARE(response.value("metricCatalog").toArray(), QJsonArray::fromVariantList(workspace.metricCatalog()));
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
    QCOMPARE(response.value("state").toString(), QStringLiteral("denied"));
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
    request({{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", "reportChunk"},
             {"transferId", transfer}, {"name", "event-audio/event-example.wav"}, {"offset", 0}});
    ++expectedReplies;
    QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
    QCOMPARE(response.value("message").toString(), QStringLiteral("error"));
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
    request({{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", "reportBegin"},
             {"sessionId", sessionId}, {"recorded", false}, {"language", "en"},
             {"includeEventAudio", true}});
    ++expectedReplies;
    QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
    QCOMPARE(response.value("message").toString(), QStringLiteral("error"));
    QVERIFY(response.value("string").toString().contains("only on the measurement host"));
    QCOMPARE(failures, 0);

    const auto frozenProfile = workspace.sessions().first().toMap().value("profile").toMap();
    const auto profileCount = workspace.profiles().size();
    const auto sendPlanningCommand = [&](const QString &operation, const QJsonObject &arguments) {
        request({{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", "workspaceCommand"},
                 {"commandId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                 {"operation", operation}, {"arguments", arguments}});
        ++expectedReplies;
    };
    sendPlanningCommand("saveProfile", {{"name", "Remote template"}, {"assessmentRules", QJsonArray{}},
                                       {"rationale", ""}, {"profileId", 42}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
    QCOMPARE(response.value("state").toString(), "rejected");
    QCOMPARE(workspace.profiles().size(), profileCount);
    service.setControlEnabled(false);
    sendPlanningCommand("saveProfile", {{"name", "Remote template"}, {"assessmentRules", QJsonArray{}},
                                       {"rationale", ""}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
    QCOMPARE(response.value("state").toString(), "denied");
    service.setControlEnabled(true);
    sendPlanningCommand("saveProfile", {{"name", "Remote template"}, {"assessmentRules", QJsonArray{}},
                                       {"rationale", ""}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
    QCOMPARE(response.value("state").toString(), "completed");
    QCOMPARE(workspace.profiles().size(), profileCount + 1);
    const auto templateId = workspace.profiles().last().toMap().value("id").toString();
    sendPlanningCommand("updateJobProfile", {{"jobId", jobId}, {"profileId", templateId}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
    QCOMPARE(response.value("state").toString(), "completed");
    QCOMPARE(workspace.jobs().first().toMap().value("profile").toMap().value("templateId").toString(), templateId);
    QCOMPARE(workspace.sessions().first().toMap().value("profile").toMap(), frozenProfile);
    sendPlanningCommand("deleteProfile", {{"profileId", templateId}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
    QCOMPARE(response.value("state").toString(), "completed");
    QCOMPARE(workspace.profiles().size(), profileCount);
    QCOMPARE(workspace.jobs().first().toMap().value("profile").toMap().value("templateId").toString(), templateId);
    for (const auto &operation : {QString("deleteJob"), QString("deleteSession")}) {
        sendPlanningCommand(operation, {{"jobId", jobId}, {"sessionId", sessionId}});
        QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
        QCOMPARE(response.value("state").toString(), "denied");
        QCOMPARE(workspace.jobs().size(), 2);
        QCOMPARE(workspace.sessions().size(), 1);
    }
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
    otherSources->appendItem(Shared::Source(source));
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
    QTRY_VERIFY_WITH_TIMEOUT(clientSources->size() >= 3, 10000);
    QList<std::shared_ptr<remote::Item>> reusedSourceItems;
    for (const auto &item : *clientSources) {
        const auto remoteItem = std::dynamic_pointer_cast<remote::Item>(item);
        if (remoteItem && remoteItem->sourceId() == source->uuid())
            reusedSourceItems.append(remoteItem);
    }
    QCOMPARE(reusedSourceItems.size(), 2);
    QVERIFY(reusedSourceItems[0]->serverId() != reusedSourceItems[1]->serverId());
    QVERIFY(reusedSourceItems[0]->uuid() != reusedSourceItems[1]->uuid());
    soundlevel::Workspace otherWorkspace(QDir(state.path()).filePath("other-workspace.sqlite"));
    QVERIFY(otherWorkspace.initialize());
    QVERIFY(otherWorkspace.createJob("Other host job", "custom"));
    const auto otherJob = otherWorkspace.jobs().first().toMap().value("id").toString();
    QVERIFY(otherWorkspace.addPoint(otherJob, "Other point", sourceId,
        {{"microphone", "Mic"}, {"interface", "Input"}, {"calibrator", "Calibrator"}}));
    QVERIFY(otherWorkspace.prepareSession(otherJob, "Other host session", "Operator"));
    const auto otherSession = otherWorkspace.sessions().first().toMap().value("id").toString();
    QVERIFY(otherSession != sessionId);
    otherService.setMeasurementServices(&otherWorkspace, &worker);
    QTRY_COMPARE_WITH_TIMEOUT(secondHost->workspaceSnapshot().value("sessions").toList().first().toMap().value("id").toString(),
                              otherSession, 10000);

    soundlevel::Workspace localWorkspace(QDir(state.path()).filePath("local-workspace.sqlite"));
    QVERIFY(localWorkspace.initialize());
    QVERIFY(localWorkspace.createJob("Local job", "custom"));
    const auto localJob = localWorkspace.jobs().first().toMap().value("id").toString();
    QVERIFY(localWorkspace.addPoint(localJob, "Local point", sourceId,
        {{"microphone", "Mic"}, {"interface", "Input"}, {"calibrator", "Calibrator"}}));
    QVERIFY(localWorkspace.prepareSession(localJob, "Local session", "Operator"));
    Settings settings("remote-main");
    Appearance appearance(&settings);
    AutoSaver autoSaver(settings.getGroup("autosaver"), clientSources);
    autoSaver.stop();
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
    engine.rootContext()->setContextProperty("appVersion", "Test");
    engine.rootContext()->setContextProperty("applicationSettings", &settings);
    engine.rootContext()->setContextProperty("generatorModel", generatorFixture.get());
    engine.rootContext()->setContextProperty("targetTraceModel", TargetTrace::getInstance());
    engine.rootContext()->setContextProperty("notifier", Notifier::getInstance());
    engine.rootContext()->setContextProperty("autoSaver", &autoSaver);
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
    manager.selectHost(firstHost);
    auto *generatorToggle = remoteView->findChild<QObject *>("remoteGeneratorToggle");
    QVERIFY(generatorToggle);
    QVERIFY(!generatorToggle->property("enabled").toBool());
    auto *generatorDevice = remoteView->findChild<QObject *>("remoteGeneratorDevice");
    QVERIFY(generatorDevice && !generatorDevice->property("enabled").toBool());
    QTRY_VERIFY_WITH_TIMEOUT(!firstHost->workspaceSnapshot().value("generator").toMap()
        .value("devices").toList().isEmpty(), 10000);
    QTRY_COMPARE_WITH_TIMEOUT(firstHost->workspaceSnapshot().value("generator").toMap()
        .value("devices").toList().first().toMap().value("name").toString(), QStringLiteral("Synthetic host output"), 10000);

    QQmlComponent windowComponent(&engine, QUrl("qrc:/Measurement/Workspace.qml"));
    QVERIFY2(windowComponent.isReady(), qPrintable(windowComponent.errorString()));
    std::unique_ptr<QObject> firstWindow(windowComponent.createWithInitialProperties(
        {{"remoteHostContext", QVariant::fromValue(static_cast<QObject *>(firstHost))}, {"remoteSessionId", sessionId}}));
    QVERIFY2(firstWindow, qPrintable(windowComponent.errorString()));
    std::unique_ptr<QObject> secondWindow(windowComponent.createWithInitialProperties(
        {{"remoteHostContext", QVariant::fromValue(static_cast<QObject *>(secondHost))}, {"remoteSessionId", otherSession}}));
    QVERIFY2(secondWindow, qPrintable(windowComponent.errorString()));
    QCOMPARE(firstWindow->property("remoteHostContext").value<QObject *>(), firstHost);
    QCOMPARE(secondWindow->property("remoteHostContext").value<QObject *>(), secondHost);
    QCOMPARE(secondWindow->property("remoteSessionId").toString(), otherSession);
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
    service.setGeneratorEnable(true);
    QTRY_VERIFY_WITH_TIMEOUT(generatorDevice->property("enabled").toBool(), 10000);
    std::shared_ptr<remote::MeasurementItem> remoteMeasurement;
    for (const auto &entry : *clientSources) {
        auto item = std::dynamic_pointer_cast<remote::MeasurementItem>(entry);
        if (item && item->serverIdentity() == firstHost->serverId())
            remoteMeasurement = item;
    }
    QVERIFY(remoteMeasurement);
    QQmlComponent sourceComponent(&engine, QUrl("qrc:/source/RemoteItemProperties.qml"));
    QVERIFY2(sourceComponent.isReady(), qPrintable(sourceComponent.errorString()));
    std::unique_ptr<QObject> sourceView(sourceComponent.createWithInitialProperties(
        {{"dataObject", QVariant::fromValue(Shared::Source(remoteMeasurement))}}));
    QVERIFY2(sourceView, qPrintable(sourceComponent.errorString()));
    QQuickWindow sourceWindow;
    auto *sourceItem = qobject_cast<QQuickItem *>(sourceView.get());
    QVERIFY(sourceItem);
    sourceItem->setParentItem(sourceWindow.contentItem());
    sourceItem->setSize(QSizeF(900, 300));
    sourceWindow.resize(900, 300);
    sourceWindow.show();
    auto *sourceApply = sourceView->findChild<QObject *>("remoteSourceApply");
    QVERIFY(sourceApply);
    QTRY_VERIFY_WITH_TIMEOUT(sourceApply->property("enabled").toBool(), 10000);
    auto *sourceValue = sourceView->findChild<QObject *>("remoteSourceValue");
    QVERIFY(sourceValue && sourceValue->setProperty("text", "Changed remotely"));
    QVERIFY(QMetaObject::invokeMethod(sourceApply, "clicked"));
    auto *sourceConfirmation = sourceView->findChild<QObject *>("remoteSourceConfirmation");
    QVERIFY(sourceConfirmation);
    QTRY_VERIFY(sourceConfirmation->property("visible").toBool());
    QVERIFY(QMetaObject::invokeMethod(sourceConfirmation, "accept"));
    QTRY_VERIFY_WITH_TIMEOUT(sourceView->property("message").toString().contains("worker status"), 10000);
    QCOMPARE(measurement->name(), QStringLiteral("Measurement"));
    service.setControlEnabled(false);
    QTRY_VERIFY_WITH_TIMEOUT(!sourceApply->property("enabled").toBool(), 10000);
    service.setControlEnabled(true);
    QTRY_VERIFY_WITH_TIMEOUT(sourceApply->property("enabled").toBool(), 10000);
    std::shared_ptr<remote::Item> remoteEqualizer;
    QTRY_VERIFY_WITH_TIMEOUT(([&] {
        for (const auto &entry : *clientSources) {
            const auto candidate = std::dynamic_pointer_cast<remote::Item>(entry);
            if (candidate && candidate->serverIdentity() == firstHost->serverId() &&
                candidate->sourceIdentity() == equalizerFixture->uuid().toString(QUuid::WithoutBraces))
                remoteEqualizer = candidate;
        }
        return bool(remoteEqualizer);
    })(), 10000);
    QVERIFY(sourceView->setProperty("dataObject", QVariant::fromValue(Shared::Source(remoteEqualizer))));
    QTRY_VERIFY_WITH_TIMEOUT(sourceView->property("source").toMap().value("kind").toString() == "equalizer", 10000);
    auto *controlChoice = sourceView->findChild<QObject *>("remoteSourceControl");
    QVERIFY(controlChoice && controlChoice->setProperty("currentIndex", 10));
    QTRY_VERIFY(sourceApply->property("enabled").toBool());
    std::shared_ptr<remote::Item> remoteUnion;
    QTRY_VERIFY_WITH_TIMEOUT(([&] {
        for (const auto &entry : *clientSources) {
            const auto candidate = std::dynamic_pointer_cast<remote::Item>(entry);
            if (candidate && candidate->serverIdentity() == firstHost->serverId() &&
                candidate->sourceIdentity() == unionFixture->uuid().toString(QUuid::WithoutBraces))
                remoteUnion = candidate;
        }
        return bool(remoteUnion);
    })(), 10000);
    QVERIFY(sourceView->setProperty("dataObject", QVariant::fromValue(Shared::Source(remoteUnion))));
    QTRY_VERIFY_WITH_TIMEOUT(sourceView->property("source").toMap().value("kind").toString() == "union", 10000);
    QTRY_VERIFY_WITH_TIMEOUT(([&] {
        const auto options = sourceView->property("sourceOptions").value<QJSValue>().toVariant().toList();
        return std::any_of(options.begin(), options.end(), [&](const QVariant &option) {
            return option.toMap().value("uuid").toString() == windowFixture->uuid().toString(QUuid::WithoutBraces);
        });
    })(), 10000);
    QVERIFY(sourceView->setProperty("dataObject", QVariant::fromValue(Shared::Source(remoteEqualizer))));
    QTRY_VERIFY_WITH_TIMEOUT(sourceView->property("source").toMap().value("kind").toString() == "equalizer", 10000);
    QVERIFY(controlChoice->setProperty("currentIndex", 10));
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
        for (const bool dark : {false, true}) {
            engine.rootContext()->setContextProperty("applicationAppearance", QVariantMap{{"darkMode", dark}});
            sourceWindow.setColor(dark ? QColor("#1b1b1b") : QColor("white"));
            QTest::qWait(250);
            const auto suffix = dark ? "dark" : "light";
            QVERIFY(remoteWindow.grabWindow().save(QDir(screenshots).filePath(QString("remote-pairing-%1.png").arg(suffix))));
            QVERIFY(firstQuickWindow->grabWindow().save(QDir(screenshots).filePath(QString("remote-host-control-%1.png").arg(suffix))));
            QVERIFY(secondQuickWindow->grabWindow().save(QDir(screenshots).filePath(QString("remote-host-readonly-%1.png").arg(suffix))));
            QVERIFY(sourceWindow.grabWindow().save(QDir(screenshots).filePath(QString("remote-source-control-%1.png").arg(suffix))));
            service.setControlEnabled(false);
            QTRY_VERIFY_WITH_TIMEOUT(!sourceApply->property("enabled").toBool(), 10000);
            QTest::qWait(100);
            QVERIFY(sourceWindow.grabWindow().save(QDir(screenshots).filePath(QString("remote-source-readonly-%1.png").arg(suffix))));
            service.setControlEnabled(true);
            QTRY_VERIFY_WITH_TIMEOUT(sourceApply->property("enabled").toBool(), 10000);
        }
    }
    sourceItem->setParentItem(nullptr);
    std::unique_ptr<QObject> mainWindow(windowComponent.create());
    QVERIFY2(mainWindow, qPrintable(windowComponent.errorString()));
    auto *mainQuickWindow = qobject_cast<QQuickWindow *>(mainWindow.get());
    QVERIFY(mainQuickWindow);
    mainQuickWindow->show();
    auto *mainPane = mainWindow->findChild<QObject *>("measurementWorkspacePane");
    QVERIFY(mainPane);
    QTRY_COMPARE_WITH_TIMEOUT(countVisual(mainQuickWindow->contentItem(), "remoteSidebarSession"), 2, 10000);
    auto *sidebarEntry = findVisual(mainQuickWindow->contentItem(), "remoteSidebarSession");
    QVERIFY(sidebarEntry && QMetaObject::invokeMethod(sidebarEntry, "clicked"));
    QTRY_COMPARE(mainPane->property("currentRemoteSessionId").toString(), sessionId);
    QCOMPARE(mainPane->property("remoteBackend").value<QObject *>(), firstHost);
    manager.selectHost(secondHost);
    QCOMPARE(firstWindow->property("remoteHostContext").value<QObject *>(), firstHost);
    QCOMPARE(firstWindow->property("remoteSessionId").toString(), sessionId);
    QCOMPARE(secondWindow->property("remoteHostContext").value<QObject *>(), secondHost);
    QCOMPARE(secondWindow->property("remoteSessionId").toString(), otherSession);
    QVERIFY(mainWindow->setProperty("page", "overview"));
    auto *remoteNew = findVisual(mainQuickWindow->contentItem(), "newRemoteMeasurement");
    QVERIFY(remoteNew);
    QVERIFY(QMetaObject::invokeMethod(remoteNew, "clicked"));
    auto *prepareDialog = mainWindow->findChild<QObject *>("prepareDialog");
    QVERIFY(prepareDialog);
    QTRY_VERIFY(prepareDialog->property("visible").toBool());
    QVERIFY(QMetaObject::invokeMethod(prepareDialog, "close"));
    auto *newJobButton = mainWindow->findChild<QObject *>("newMeasurementJob");
    QVERIFY(newJobButton && QMetaObject::invokeMethod(newJobButton, "clicked"));
    auto *jobDialog = mainWindow->findChild<QObject *>("newMeasurementJobDialog");
    QVERIFY(jobDialog);
    QTRY_VERIFY(jobDialog->property("visible").toBool());
    QVERIFY(mainWindow->findChild<QObject *>("measurementJobName")->setProperty("text", "Remote UI job"));
    auto *profile = mainWindow->findChild<QObject *>("measurementJobProfile");
    QVERIFY(profile);
    const auto profiles = firstHost->workspaceSnapshot().value("profiles").toList();
    int customIndex = -1;
    for (int i = 0; i < profiles.size(); ++i)
        if (profiles[i].toMap().value("id").toString() == "custom")
            customIndex = i;
    QVERIFY(customIndex >= 0);
    QVERIFY(profile->setProperty("currentIndex", customIndex));
    auto *createJob = mainWindow->findChild<QObject *>("createMeasurementJob");
    QTRY_VERIFY(createJob && createJob->property("enabled").toBool());
    QVERIFY(QMetaObject::invokeMethod(createJob, "clicked"));
    QTRY_VERIFY_WITH_TIMEOUT(!jobDialog->property("visible").toBool(), 10000);
    auto *pointDialog = mainWindow->findChild<QObject *>("audiencePointDialog");
    QVERIFY(pointDialog);
    QTRY_VERIFY_WITH_TIMEOUT(pointDialog->property("visible").toBool(), 10000);
    QVERIFY(mainWindow->findChild<QObject *>("remotePointName")->setProperty("text", "Remote point"));
    QVERIFY(mainWindow->findChild<QObject *>("remotePointMicrophone")->setProperty("text", "Mic"));
    QVERIFY(mainWindow->findChild<QObject *>("remotePointInterface")->setProperty("text", "Input"));
    QVERIFY(mainWindow->findChild<QObject *>("remotePointCalibrator")->setProperty("text", "Calibrator"));
    auto *pointSource = mainWindow->findChild<QObject *>("remotePointSource");
    QVERIFY(pointSource);
    QVERIFY(pointSource->setProperty("currentIndex", 0));
    auto *savePoint = mainWindow->findChild<QObject *>("saveAudienceLocations");
    QTRY_VERIFY(savePoint && savePoint->property("enabled").toBool());
    QVERIFY(QMetaObject::invokeMethod(savePoint, "clicked"));
    QTRY_VERIFY_WITH_TIMEOUT(!pointDialog->property("visible").toBool(), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(prepareDialog->property("visible").toBool(), 10000);
    QVERIFY(mainWindow->findChild<QObject *>("measurementName")->setProperty("text", "Remote UI session"));
    QVERIFY(mainWindow->findChild<QObject *>("operatorName")->setProperty("text", "Operator"));
    auto *confirmPreparation = mainWindow->findChild<QObject *>("confirmPreparation");
    QTRY_VERIFY(confirmPreparation && confirmPreparation->property("enabled").toBool());
    QVERIFY(QMetaObject::invokeMethod(confirmPreparation, "clicked"));
    QTRY_VERIFY_WITH_TIMEOUT(!prepareDialog->property("visible").toBool(), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(mainPane->property("remoteSelectedSession").toMap().value("name").toString() == "Remote UI session", 10000);
    auto *externalToggle = findVisual(mainQuickWindow->contentItem(), "showExternalChecks");
    QTRY_VERIFY_WITH_TIMEOUT(externalToggle, 10000);
    QVERIFY(externalToggle->setProperty("checked", true));
    auto *externalAction = findVisual(mainQuickWindow->contentItem(), "externalPreCheck");
    QVERIFY(externalAction && QMetaObject::invokeMethod(externalAction, "clicked"));
    auto *checkDialog = mainWindow->findChild<QObject *>("checkDialog");
    QVERIFY(checkDialog);
    QTRY_VERIFY(checkDialog->property("visible").toBool());
    QTest::qWait(6000);
    auto *observedUtc = checkDialog->findChild<QObject *>("observedUtc");
    QVERIFY(observedUtc && observedUtc->setProperty("text", QDateTime::currentDateTimeUtc().addSecs(-5).toString(Qt::ISODateWithMs)));
    for (const auto &field : QList<QPair<const char *, const char *>>{
             {"checkOperator", "Operator"}, {"measuredDb", "94"}, {"durationSeconds", "5"},
             {"stabilityDb", "0.2"}, {"evidenceReference", "External instrument record"}}) {
        auto *input = checkDialog->findChild<QObject *>(field.first);
        QVERIFY(input && input->setProperty("text", field.second));
    }
    auto *saveCheck = checkDialog->findChild<QObject *>("saveExternalCheck");
    QTRY_VERIFY(saveCheck && saveCheck->property("enabled").toBool());
    QVERIFY(QMetaObject::invokeMethod(saveCheck, "clicked"));
    QTRY_VERIFY_WITH_TIMEOUT(!checkDialog->property("visible").toBool(), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(!mainPane->property("remoteSelectedSession").toMap().value("points").toList()
        .first().toMap().value("checks").toList().isEmpty(), 10000);
    auto *guidedAction = findVisual(mainQuickWindow->contentItem(), "capturedPreCheck");
    QVERIFY(guidedAction && QMetaObject::invokeMethod(guidedAction, "clicked"));
    auto *guidedDialog = mainWindow->findChild<QObject *>("capturedCheckDialog");
    QVERIFY(guidedDialog);
    QTRY_VERIFY(guidedDialog->property("visible").toBool());
    auto *guidedStart = guidedDialog->findChild<QObject *>("startAcousticCheck");
    QVERIFY(guidedStart);
    QVERIFY(!guidedStart->property("enabled").toBool());
    QVERIFY(QMetaObject::invokeMethod(guidedDialog, "close"));
    QVERIFY2(qmlWarnings.isEmpty(), qPrintable(qmlWarnings.isEmpty() ? QString() : qmlWarnings.first().toString()));
    otherService.setMeasurementServices(&workspace, &worker);
    QTRY_COMPARE_WITH_TIMEOUT(secondHost->workspaceSnapshot().value("sessions").toList().first().toMap().value("id").toString(),
                              sessionId, 10000);
    engine.rootContext()->setContextProperty("applicationAppearance", &appearance);
    QQmlComponent appComponent(&engine, QUrl("qrc:/main.qml"));
    QVERIFY2(appComponent.isReady(), qPrintable(appComponent.errorString()));
    std::unique_ptr<QObject> app(appComponent.create());
    QVERIFY2(app, qPrintable(appComponent.errorString()));
    auto *appWindow = qobject_cast<QQuickWindow *>(app.get());
    QVERIFY(appWindow);
    appWindow->resize(1100, 760);
    appWindow->show();
    auto *measurementsMode = app->findChild<QObject *>("measurementsMode");
    auto *analysisMode = app->findChild<QObject *>("analysisMode");
    auto *appPane = app->findChild<QObject *>("measurementWorkspacePane");
    QVERIFY(measurementsMode && analysisMode && appPane);
    QVERIFY(QMetaObject::invokeMethod(measurementsMode, "clicked"));
    QTRY_VERIFY(appPane->property("visible").toBool());
    QTRY_VERIFY_WITH_TIMEOUT(countVisual(appWindow->contentItem(), "remoteSidebarSession") >= 2, 10000);
    QVERIFY(QMetaObject::invokeMethod(appPane, "selectRemoteSession",
        Q_ARG(QVariant, QVariant::fromValue(static_cast<QObject *>(firstHost))), Q_ARG(QVariant, sessionId)));
    QTRY_COMPARE(appPane->property("remoteBackend").value<QObject *>(), firstHost);
    auto *hostStatus = app->findChild<QObject *>("remoteContextStatus");
    QVERIFY(hostStatus);
    QTRY_VERIFY(hostStatus->property("text").toString().contains("control granted"));
    QVERIFY(QMetaObject::invokeMethod(app.get(), "openRemoteMeasurementWindow",
        Q_ARG(QVariant, QVariant::fromValue(static_cast<QObject *>(firstHost))), Q_ARG(QVariant, sessionId)));
    QVERIFY(QMetaObject::invokeMethod(app.get(), "openRemoteMeasurementWindow",
        Q_ARG(QVariant, QVariant::fromValue(static_cast<QObject *>(secondHost))), Q_ARG(QVariant, sessionId)));
    auto windows = app->property("soundLevelWindows").value<QJSValue>();
    QCOMPARE(windows.property("length").toInt(), 2);
    auto *pinnedFirst = windows.property(0).toQObject();
    auto *pinnedSecond = windows.property(1).toQObject();
    QVERIFY(pinnedFirst && pinnedSecond);
    QCOMPARE(pinnedFirst->property("remoteHostContext").value<QObject *>(), firstHost);
    QCOMPARE(pinnedSecond->property("remoteHostContext").value<QObject *>(), secondHost);
    QCOMPARE(pinnedFirst->property("remoteSessionId").toString(), sessionId);
    QCOMPARE(pinnedSecond->property("remoteSessionId").toString(), sessionId);
    QVERIFY(QMetaObject::invokeMethod(appPane, "selectRemoteSession",
        Q_ARG(QVariant, QVariant::fromValue(static_cast<QObject *>(secondHost))), Q_ARG(QVariant, sessionId)));
    QTRY_COMPARE(appPane->property("remoteBackend").value<QObject *>(), secondHost);
    QTRY_VERIFY(hostStatus->property("text").toString().contains("read-only"));
    auto *deleteButton = app->findChild<QObject *>("deleteMeasurement");
    QVERIFY(deleteButton && !deleteButton->property("visible").toBool());
    QCOMPARE(pinnedFirst->property("remoteHostContext").value<QObject *>(), firstHost);
    QCOMPARE(pinnedSecond->property("remoteHostContext").value<QObject *>(), secondHost);
    QVERIFY(QMetaObject::invokeMethod(analysisMode, "clicked"));
    QTRY_VERIFY(!appPane->property("visible").toBool());
    QVERIFY(QMetaObject::invokeMethod(measurementsMode, "clicked"));
    QTRY_VERIFY(appPane->property("visible").toBool());
    const auto mainScreenshots = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
    if (!mainScreenshots.isEmpty()) {
        for (const bool dark : {false, true}) {
            appearance.setDarkMode(dark);
            QTest::qWait(250);
            QVERIFY(appWindow->grabWindow().save(QDir(mainScreenshots).filePath(
                QString("remote-main-%1.png").arg(dark ? "dark" : "light"))));
        }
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
    bool traversal = false;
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
                files.append(QJsonObject{{"name", traversal && QByteArray(name) == "snapshot.json" ?
                                                   QStringLiteral("../escape.json") : QString::fromLatin1(name)}, {"size", oversized ? 65537 : 3},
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
    oversized = false;
    traversal = true;
    const auto id = client.exportReport(QUuid::createUuid().toString(QUuid::WithoutBraces),
                                        QUrl::fromLocalFile(output), "en", false);
    QVERIFY(!id.isEmpty());
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
    QVERIFY(!finished.takeFirst().at(2).toString().isEmpty());
    QVERIFY(!QFileInfo::exists(QDir(state.path()).filePath("escape.json")));
    QCOMPARE(QDir(output).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size(), 0);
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
    const auto pairingCode = remote::Identity::createPairingCode(certificate);
    QVERIFY(remote::Identity::parsePairingCode(pairingCode, pairing));
    auto generator = std::make_shared<Generator>(nullptr);
    remote::Server service(generator);
    service.setSourceList(std::make_shared<SourceList>(nullptr, false));
    service.setMeasurementServices(&workspace, &worker);
    service.setControlEnabled(true);
    service.setGeneratorEnable(true);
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
    send(command("captureCheck", {{"pointId", pointId}, {"phase", "pre"}, {"referenceDb", 94},
         {"frequencyHz", 1000}, {"durationSeconds", 3}, {"confirmed", true}}));
    QTRY_COMPARE_WITH_TIMEOUT(replies, 1, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("pending"));
    const auto checkId = response.value("result").toObject().value("checkSessionId").toString();
    QVERIFY(!QUuid(checkId).isNull());
    QTRY_COMPARE_WITH_TIMEOUT(worker.recordingFor(checkId).value("state").toString(), QStringLiteral("stopped"), 15000);
    QTRY_VERIFY_WITH_TIMEOUT(worker.recordingFor(checkId).value("fresh").toBool(), 10000);
    send(command("inspectCapturedCheck", {{"pointId", pointId}, {"checkSessionId", checkId}}));
    QTRY_COMPARE_WITH_TIMEOUT(replies, 2, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("completed"));
    const auto digest = response.value("result").toObject().value("digest").toString();
    QVERIFY(!digest.isEmpty());
    send(command("recordCapturedCheck", {{"pointId", pointId}, {"checkSessionId", checkId},
         {"expectedDigest", digest}, {"documentation", QJsonObject{
             {"operatorName", "Operator"}, {"calibrator", "Calibrator"},
             {"evidenceReference", "Synthetic check"}, {"confirmedForThisMeasurement", true},
             {"observedUtc", worker.recordingFor(checkId).value("startedUtc").toString()}}}}));
    QTRY_COMPARE_WITH_TIMEOUT(replies, 3, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("completed"));
    replies = 0;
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
    QTRY_VERIFY_WITH_TIMEOUT(worker.status().value("activeSessions").toInt() > 0, 10000);
    send(command("setGenerator", {{"field", "gain"}, {"value", -33}, {"confirmed", true}}));
    QTRY_COMPARE_WITH_TIMEOUT(replies, 5, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("rejected"));
    QCOMPARE(generator->gain(), -6.f);
    replies = 4;
    {
        remote::Client manager(nullptr);
        manager.setDiscoveryEnabled(false);
        auto clientSources = std::make_shared<SourceList>(nullptr, false);
        manager.setSourceList(clientSources);
        manager.addHost("127.0.0.1", server.port(), pairingCode);
        QCOMPARE(manager.hosts().size(), 1);
        auto *host = qobject_cast<remote::Client *>(manager.hosts().first().value<QObject *>());
        QVERIFY(host);
        QTRY_COMPARE_WITH_TIMEOUT(host->connectionState(), QStringLiteral("connected"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(host->workspaceSnapshot().value("recordings").toMap()
            .value(sessionId).toMap().value("state").toString() == "recording", 10000);
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("remoteClient", &manager);
        engine.rootContext()->setContextProperty("remoteServer", &service);
        engine.rootContext()->setContextProperty("measurementWorkspace", &workspace);
        engine.rootContext()->setContextProperty("measurementWorker", &worker);
        engine.rootContext()->setContextProperty("sourceList", clientSources.get());
        engine.rootContext()->setContextProperty("applicationAppearance", QVariantMap{{"darkMode", false}});
        QQmlComponent component(&engine, QUrl("qrc:/Measurement/Workspace.qml"));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> window(component.createWithInitialProperties(
            {{"remoteHostContext", QVariant::fromValue(static_cast<QObject *>(host))},
             {"remoteSessionId", sessionId}}));
        QVERIFY2(window, qPrintable(component.errorString()));
        auto *quickWindow = qobject_cast<QQuickWindow *>(window.get());
        QVERIFY(quickWindow);
        quickWindow->show();
        auto *dashboard = findVisual(quickWindow->contentItem(), "measurementDashboard");
        QVERIFY(dashboard);
        QTRY_VERIFY_WITH_TIMEOUT(dashboard->property("current").toBool(), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(dashboard->property("duration").toDouble() >= 2.0, 10000);
        const auto recording = dashboard->property("recording").toMap();
        QCOMPARE(recording.value("sessionId").toString(), sessionId);
        QVERIFY(!recording.value("points").toList().isEmpty());
        const auto screenshots = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
        if (!screenshots.isEmpty()) {
            for (const bool dark : {false, true}) {
                engine.rootContext()->setContextProperty("applicationAppearance", QVariantMap{{"darkMode", dark}});
                QTest::qWait(250);
                QVERIFY(quickWindow->grabWindow().save(QDir(screenshots).filePath(
                    QString("remote-recording-%1.png").arg(dark ? "dark" : "light"))));
            }
        }
    }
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
    QTRY_VERIFY_WITH_TIMEOUT(worker.recordingFor(sessionId).value("fresh").toBool(), 10000);
    send(command("importRecordedSession", {{"sessionId", sessionId}}));
    QTRY_COMPARE_WITH_TIMEOUT(replies, 7, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("completed"));
    {
        remote::Client manager(nullptr);
        manager.setDiscoveryEnabled(false);
        auto clientSources = std::make_shared<SourceList>(nullptr, false);
        manager.setSourceList(clientSources);
        manager.addHost("127.0.0.1", server.port(), pairingCode);
        auto *host = qobject_cast<remote::Client *>(manager.hosts().first().value<QObject *>());
        QVERIFY(host);
        QTRY_COMPARE_WITH_TIMEOUT(host->connectionState(), QStringLiteral("connected"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!host->workspaceSnapshot().value("sessions").toList().isEmpty(), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(host->workspaceSnapshot().value("sessions").toList().first().toMap().value("state").toString(),
                                  QStringLiteral("recorded"), 10000);
        Settings settings("remote-history");
        Appearance appearance(&settings);
        AutoSaver autoSaver(settings.getGroup("autosaver"), clientSources);
        autoSaver.stop();
        QQmlEngine engine;
        auto *context = engine.rootContext();
        context->setContextProperty("remoteClient", &manager);
        context->setContextProperty("remoteServer", &service);
        context->setContextProperty("measurementWorkspace", &workspace);
        context->setContextProperty("measurementWorker", &worker);
        context->setContextProperty("sourceList", clientSources.get());
        context->setContextProperty("applicationAppearance", &appearance);
        context->setContextProperty("applicationSettings", &settings);
        context->setContextProperty("appVersion", "Test");
        context->setContextProperty("generatorModel", generator.get());
        context->setContextProperty("targetTraceModel", TargetTrace::getInstance());
        context->setContextProperty("notifier", Notifier::getInstance());
        context->setContextProperty("autoSaver", &autoSaver);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this,
                [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        QQmlComponent component(&engine, QUrl("qrc:/main.qml"));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> window(component.create());
        QVERIFY2(window, qPrintable(component.errorString()));
        auto *quickWindow = qobject_cast<QQuickWindow *>(window.get());
        QVERIFY(quickWindow);
        quickWindow->resize(1100, 760);
        quickWindow->show();
        auto *mode = window->findChild<QObject *>("measurementsMode");
        auto *pane = window->findChild<QObject *>("measurementWorkspacePane");
        QVERIFY(mode && pane && QMetaObject::invokeMethod(mode, "clicked"));
        QVERIFY(QMetaObject::invokeMethod(pane, "selectRemoteSession",
            Q_ARG(QVariant, QVariant::fromValue(static_cast<QObject *>(host))), Q_ARG(QVariant, sessionId)));
        QTRY_COMPARE(pane->property("page").toString(), QStringLiteral("history"));
        auto *dashboard = findVisual(quickWindow->contentItem(), "measurementDashboard");
        QVERIFY(dashboard);
        QTRY_VERIFY_WITH_TIMEOUT(!dashboard->property("archiveTimeline").toList().isEmpty(), 15000);
        const auto intervals = dashboard->property("archiveTimeline").toList();
        QVERIFY(std::count_if(intervals.cbegin(), intervals.cend(), [](const QVariant &entry) {
            const auto point = entry.toMap();
            return point.value("leqADb").metaType().id() == QMetaType::Double &&
                   point.value("valid", true).toBool() &&
                   std::isfinite(point.value("leqADb").toDouble());
        }) >= 2);
        auto *timeline = findVisual(quickWindow->contentItem(), "measurementTimeline");
        QVERIFY(timeline && timeline->isVisible());
        const auto screenshots = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
        if (!screenshots.isEmpty()) {
            for (const bool dark : {false, true}) {
                appearance.setDarkMode(dark);
                QTest::qWait(250);
                QVERIFY(quickWindow->grabWindow().save(QDir(screenshots).filePath(
                    QString("remote-main-history-%1.png").arg(dark ? "dark" : "light"))));
            }
        }
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    const QVariantList eventRules{QVariantMap{{"id", "peak"}, {"metric", "sampledPeakCDb"},
        {"comparison", "less-or-equal"}, {"limitDb", 50.0}}};
    QVERIFY(workspace.createJob("Remote event boundary", "custom", eventRules, "Synthetic threshold"));
    QString eventJob;
    for (const auto &entry : workspace.jobs()) {
        const auto job = entry.toMap();
        if (job.value("name").toString() == "Remote event boundary")
            eventJob = job.value("id").toString();
    }
    QVERIFY(!eventJob.isEmpty());
    QVERIFY(workspace.addPoint(eventJob, "Event point", QUuid::createUuid().toString(),
        {{"microphone", "Mic"}, {"interface", "Input"}, {"calibrator", "Calibrator"},
         {"sourceSnapshot", QVariantMap{{"gain", 0}}}}));
    QVERIFY(workspace.prepareSession(eventJob, "Event recording", "Operator"));
    QVariantMap eventSession;
    for (const auto &entry : workspace.sessions())
        if (entry.toMap().value("jobId").toString() == eventJob)
            eventSession = entry.toMap();
    const auto eventSessionId = eventSession.value("id").toString();
    const auto eventPoints = eventSession.value("points").toList();
    QVERIFY(!eventSessionId.isEmpty() && !eventPoints.isEmpty());
    const auto eventPointId = eventPoints.first().toMap().value("id").toString();
    QVERIFY(!eventPointId.isEmpty());
    const auto eventRequest = workspace.prepareRecording(
        eventSessionId, {{eventPointId, 1.0}}, true, 1, true, 1024 * 1024);
    QVERIFY2(!eventRequest.isEmpty(), qPrintable(workspace.lastError()));
    QVERIFY(worker.startRecording(eventRequest));
    QTRY_COMPARE_WITH_TIMEOUT(worker.recordingFor(eventSessionId).value("state").toString(),
                              QStringLiteral("recording"), 10000);
    QTest::qWait(300);
    QVERIFY(worker.stopRecording(eventSessionId));
    QTRY_COMPARE_WITH_TIMEOUT(worker.recordingFor(eventSessionId).value("state").toString(),
                              QStringLiteral("stopped"), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(worker.recordingFor(eventSessionId).value("fresh").toBool(), 10000);
    QVERIFY2(workspace.importRecordedSession(eventSessionId,
        worker.recordingFor(eventSessionId).value("directory").toString()), qPrintable(workspace.lastError()));

    int boundaryReplies = replies;
    send({{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", "workspaceSnapshot"}});
    ++boundaryReplies;
    QTRY_COMPARE_WITH_TIMEOUT(replies, boundaryReplies, 10000);
    QJsonObject remoteSession;
    for (const auto &entry : response.value("sessions").toArray())
        if (entry.toObject().value("id") == eventSessionId)
            remoteSession = entry.toObject();
    const auto evidence = remoteSession.value("recordingEvidence").toObject();
    QVERIFY(!evidence.contains("directory"));
    const auto eventPoint = evidence.value("points").toArray().first().toObject();
    const auto clips = eventPoint.value("eventAudio").toObject().value("clips").toArray();
    QCOMPARE(clips.size(), 1);
    const auto clip = clips.first().toObject();
    const auto audioName = clip.value("audioFile").toString();
    QVERIFY(audioName.endsWith(".wav"));
    QVERIFY(!clip.contains("audioPath") && !clip.contains("metadataPath"));
    QVERIFY(!clip.contains("samples") && !clip.contains("audioBytes") && !clip.contains("data"));

    send({{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", "reportBegin"},
          {"sessionId", eventSessionId}, {"recorded", true}, {"language", "en"}});
    ++boundaryReplies;
    QTRY_COMPARE_WITH_TIMEOUT(replies, boundaryReplies, 10000);
    QCOMPARE(response.value("message").toString(), QStringLiteral("reportBegin"));
    const auto eventTransfer = response.value("transferId").toString();
    QCOMPARE(response.value("files").toArray().size(), 3);
    for (const auto &name : {audioName, "event-audio/" + eventPointId + "/" + audioName}) {
        send({{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", "reportChunk"},
              {"transferId", eventTransfer}, {"name", name}, {"offset", 0}});
        ++boundaryReplies;
        QTRY_COMPARE_WITH_TIMEOUT(replies, boundaryReplies, 10000);
        QCOMPARE(response.value("message").toString(), QStringLiteral("error"));
    }
    send({{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", "reportEnd"},
          {"transferId", eventTransfer}});
    ++boundaryReplies;
    QTRY_COMPARE_WITH_TIMEOUT(replies, boundaryReplies, 10000);
    QCOMPARE(response.value("message").toString(), QStringLiteral("reportEnd"));
    send({{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", "reportBegin"},
          {"sessionId", eventSessionId}, {"recorded", true}, {"language", "en"},
          {"eventClips", QJsonArray{clip.value("id")}}});
    ++boundaryReplies;
    QTRY_COMPARE_WITH_TIMEOUT(replies, boundaryReplies, 10000);
    QCOMPARE(response.value("message").toString(), QStringLiteral("error"));
    send(command("playEventAudio", {{"sessionId", eventSessionId}, {"pointId", eventPointId},
                                    {"clipId", clip.value("id")}}));
    ++boundaryReplies;
    QTRY_COMPARE_WITH_TIMEOUT(replies, boundaryReplies, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("rejected"));
    QCOMPARE(failures, 0);
}

QTEST_MAIN(RemoteIdentityTest)

#include "tst_remote.moc"
