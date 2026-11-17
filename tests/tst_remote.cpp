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
#include <QPointer>
#include <QQuickWindow>
#include <QQuickItem>
#include <QStandardPaths>
#include <QThread>
#include <algorithm>
#include <utility>

#include "remote/identity.h"
#include "remote/network.h"
#include "remote/tcpreciever.h"
#include "remote/server.h"
#include "remote/remoteclient.h"
#include "remote/items/measurementitem.h"
#include "remote/item.h"
#include "sourcelist.h"
#include "source/measurement.h"
#include "workspace/workspace.h"
#include "workspace/workspaceproxy.h"
#include "worker/workerclient.h"
#include "worker/workerserver.h"
#include "audio/stream.h"
#include "inputdevice.h"
#include "model/sourcemodel.h"
#include "chart/meterplot.h"
#include "generator.h"
#include "audio/devicemodel.h"
#include "chart/variablechart.h"
#include "chart/pianokeyboard.h"
#include "chart/viewlayout.h"
#include "common/settings.h"
#include "common/qmlservices.h"
#include "common/appearance.h"
#include "common/autosaver.h"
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
#include "common/shortcutregistry.h"
#include "testqmlservices.h"

static void provideTestAppearance(bool darkMode)
{
    static auto *settings = new Settings("qmlTest/appearance");
    static auto *appearance = new Appearance(settings);
    appearance->setDarkMode(darkMode);
    qmlservices::provide(appearance);
}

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
    void remoteSnapshotCreatesDefaultJobOnce();
    void pairedObserverReadsServerWorkspaceAndCannotDelete();
    void generatorRequiresSeparateGrantAndReportsPending();
    void remoteLiveLeqPreservesUnavailableAndSilentValues();
    void remoteTimelinePreservesSamplesAndWeightings();
    void remoteDelayUsesSourceSamplesAndRate();
    void recordingContinuesAcrossNetworkLoss();
    void reportRejectsCorruptAndOversizedChunks();
    void proxyImmediateFailuresAreQueued();
    void remoteCommandFailureSurfacesAndClears();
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
    static ShortcutRegistry shortcutRegistry(nullptr);
    ShortcutRegistry::setInstance(&shortcutRegistry);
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

void RemoteIdentityTest::remoteSnapshotCreatesDefaultJobOnce()
{
    QTemporaryDir directory;
    soundlevel::Workspace workspace(directory.filePath("workspace.sqlite"));
    soundlevel::WorkerClient worker(directory.filePath("worker"), {}, {});
    remote::Server service({});
    service.setSourceList(std::make_shared<SourceList>(nullptr, false));
    service.setMeasurementServices(&workspace, &worker);
    service.setDeviceListProvider([] { return audio::DeviceInfo::List{}; });
    const auto request = QJsonDocument(QJsonObject{{"protocolVersion", remote::PROTOCOL_VERSION},
        {"message", "workspaceSnapshot"}}).toJson(QJsonDocument::Compact);
    const auto snapshot = [&]() {
        return QJsonDocument::fromJson(service.tcpCallback(QHostAddress(QHostAddress::LocalHost),
                                                           QByteArray(request))).object();
    };
    auto jobs = snapshot().value("jobs").toArray();
    QCOMPARE(jobs.size(), 1);
    const auto first = jobs.first().toObject();
    QCOMPARE(first.value("name").toString(), QString("General"));
    QVERIFY(first.value("points").toArray().isEmpty());
    QVERIFY(first.value("profile").toObject().value("assessmentRules").toArray().isEmpty());
    const auto id = first.value("id").toString();
    QVERIFY(workspace.renameJob(id, "Renamed"));
    QCOMPARE(snapshot().value("jobs").toArray().first().toObject().value("name").toString(), QString("Renamed"));
    QVERIFY(workspace.deleteJob(id));
    service.setMeasurementServices(&workspace, &worker);
    QVERIFY(snapshot().value("jobs").toArray().isEmpty());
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
    service.setControlEnabled(false);
    sendPlanningCommand("renameJob", {{"jobId", jobId}, {"name", "Remote rename"}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
    QCOMPARE(response.value("state").toString(), "denied");
    QCOMPARE(workspace.jobs().first().toMap().value("name").toString(), QString("Paired observer test"));
    service.setControlEnabled(true);
    sendPlanningCommand("renameJob", {{"jobId", jobId}, {"name", ""}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
    QCOMPARE(response.value("state").toString(), "rejected");
    sendPlanningCommand("renameJob", {{"jobId", jobId}, {"name", "Remote rename"}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
    QCOMPARE(response.value("state").toString(), "completed");
    QCOMPARE(workspace.jobs().first().toMap().value("name").toString(), QString("Remote rename"));
    QCOMPARE(workspace.sessions().first().toMap().value("profile").toMap(), frozenProfile);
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
    provideTestQmlServices();
    QQmlEngine engine;
    connect(&engine, &QQmlEngine::warnings, this,
            [&](const QList<QQmlError> &warnings) { qmlWarnings.append(warnings); });
    qmlservices::provide(&manager);
    qmlservices::provide(&service);
    qmlservices::provide(&localWorkspace);
    qmlservices::provide(&worker);
    provideTestAppearance(false);
    qmlservices::provide(clientSources.get());

    qmlservices::provide(&settings);
    qmlservices::provide(generatorFixture.get());
    qmlservices::provide(TargetTrace::getInstance());
    qmlservices::provide(&autoSaver);
    QQmlComponent remotePane(&engine, "OpenForkMeasure.Remote", "RemoteProperties");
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

    QQmlComponent windowComponent(&engine, "OpenForkMeasure.Measurement", "Workspace");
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
    QTRY_COMPARE(firstWindow->property("page").toString(), QString("preparation"));
    QTRY_COMPARE(secondWindow->property("page").toString(), QString("preparation"));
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
    QQmlComponent sourceComponent(&engine, "OpenForkMeasure.Source", "RemoteItemProperties");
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
            provideTestAppearance(dark);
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
    mainQuickWindow->setMinimumWidth(300);
    mainQuickWindow->resize(400, 700);
    QTRY_VERIFY(mainPane->property("compactNavigation").toBool());
    QTRY_COMPARE_WITH_TIMEOUT(countVisual(mainQuickWindow->contentItem(), "remoteSessionCard"), 2, 10000);
    auto *compactRemoteCard = findVisual(mainQuickWindow->contentItem(), "remoteSessionCard");
    auto *compactOpen = findVisual(compactRemoteCard, "openRemoteSession");
    QVERIFY(compactOpen && compactOpen->isVisible());
    for (const auto *name : {"openRemoteSession", "remoteSessionWindow", "remoteReport"}) {
        auto *action = findVisual(compactRemoteCard, name);
        QVERIFY(action && action->isVisible());
        const auto origin = action->mapToScene(QPointF());
        QVERIFY2(origin.x() >= 0 && origin.x() + action->width() <= mainQuickWindow->width(),
                 qPrintable(QString("%1 extends beyond the compact viewport").arg(name)));
    }
    auto *compactStart = findVisual(compactRemoteCard, "remoteStart");
    auto *compactStop = findVisual(compactRemoteCard, "remoteStop");
    QVERIFY(compactStart && compactStop);
    QVERIFY(!compactStart->isVisible());
    QVERIFY(!compactStop->isVisible());
    const auto compactScreenshots = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
    if (!compactScreenshots.isEmpty()) {
        QTest::qWait(150);
        QVERIFY(mainQuickWindow->grabWindow().save(QDir(compactScreenshots).filePath("remote-overview-compact.png")));
    }
    QVERIFY(QMetaObject::invokeMethod(compactOpen, "clicked"));
    QTRY_COMPARE(mainPane->property("currentRemoteSessionId").toString(), sessionId);
    QCOMPARE(mainWindow->property("page").toString(), QString("preparation"));
    QVERIFY(mainWindow->setProperty("page", "overview"));
    auto *compactNew = findVisual(mainQuickWindow->contentItem(), "newRemoteMeasurementCompact");
    QVERIFY(compactNew && compactNew->isVisible() && compactNew->isEnabled());
    mainQuickWindow->resize(1100, 700);
    QVERIFY(QMetaObject::invokeMethod(mainPane, "selectSession", Q_ARG(QVariant, QVariant(QString()))));
    QVERIFY(mainWindow->setProperty("page", "overview"));
    QTRY_COMPARE_WITH_TIMEOUT(countVisual(mainQuickWindow->contentItem(), "remoteSidebarSession"), 2, 10000);
    auto *sidebarEntry = findVisual(mainQuickWindow->contentItem(), "remoteSidebarSession");
    QVERIFY(sidebarEntry && QMetaObject::invokeMethod(sidebarEntry, "clicked"));
    QTRY_COMPARE(mainPane->property("currentRemoteSessionId").toString(), sessionId);
    QCOMPARE(mainWindow->property("page").toString(), QString("preparation"));
    QCOMPARE(mainPane->property("remoteBackend").value<QObject *>(), firstHost);
    manager.selectHost(secondHost);
    QCOMPARE(firstWindow->property("remoteHostContext").value<QObject *>(), firstHost);
    QCOMPARE(firstWindow->property("remoteSessionId").toString(), sessionId);
    QCOMPARE(secondWindow->property("remoteHostContext").value<QObject *>(), secondHost);
    QCOMPARE(secondWindow->property("remoteSessionId").toString(), otherSession);
    QVERIFY(mainWindow->setProperty("page", "overview"));
    auto *remoteNew = findVisual(mainQuickWindow->contentItem(), "newRemoteMeasurement");
    QVERIFY(remoteNew);
    const auto secondJobId = workspace.jobs().last().toMap().value("id").toString();
    QVERIFY(secondJobId != jobId);
    QVERIFY(QMetaObject::invokeMethod(mainPane, "selectJob", Q_ARG(QVariant, secondJobId)));
    QVERIFY(QMetaObject::invokeMethod(remoteNew, "clicked"));
    auto *pointForSelectedJob = mainWindow->findChild<QObject *>("audiencePointDialog");
    QVERIFY(pointForSelectedJob);
    QTRY_VERIFY(pointForSelectedJob->property("visible").toBool());
    QCOMPARE(mainPane->property("contextJobId").toString(), secondJobId);
    QVERIFY(QMetaObject::invokeMethod(pointForSelectedJob, "close"));
    QVERIFY(QMetaObject::invokeMethod(mainPane, "selectRemoteSession",
        Q_ARG(QVariant, QVariant::fromValue(static_cast<QObject *>(firstHost))), Q_ARG(QVariant, sessionId)));
    QVERIFY(QMetaObject::invokeMethod(remoteNew, "clicked"));
    QTRY_COMPARE(mainPane->property("currentRemoteSessionId").toString(), sessionId);
    QCOMPARE(mainWindow->property("page").toString(), QString("preparation"));
    auto *prepareDialog = mainWindow->findChild<QObject *>("prepareDialog");
    QVERIFY(prepareDialog);
    QVERIFY(!prepareDialog->property("visible").toBool());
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
    QTRY_VERIFY_WITH_TIMEOUT([&] {
        for (const auto &job : firstHost->workspaceSnapshot().value("jobs").toList())
            if (job.toMap().value("name").toString() == "Remote UI job")
                return job.toMap().value("points").toList().size() == 1;
        return false;
    }(), 10000);
    QCOMPARE(mainWindow->property("page").toString(), QString("setup"));
    QVERIFY(!prepareDialog->property("visible").toBool());
    QTRY_VERIFY_WITH_TIMEOUT(remoteNew->isEnabled(), 10000);
    QVERIFY(QMetaObject::invokeMethod(remoteNew, "clicked"));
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
    qmlservices::provide(&appearance);
    QQmlComponent appComponent(&engine, "OpenForkMeasure.App", "Main");
    QVERIFY2(appComponent.isReady(), qPrintable(appComponent.errorString()));
    // The offscreen software renderer cannot render Metal series from the remote sources.
    SourceList analysisSources(nullptr, false);
    QQmlContext appContext(engine.rootContext());
    qmlservices::provide(&analysisSources);
    std::unique_ptr<QObject> app(appComponent.createWithInitialProperties(
        {{"measurementMode", true}}, &appContext));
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

void RemoteIdentityTest::remoteTimelinePreservesSamplesAndWeightings()
{
    remote::MeasurementItem item;
    const QJsonObject first{
        {"firstSample", "1440000"}, {"sampleCount", "48000"}, {"utcStartMs", qint64(1700000000000)},
        {"aAvailable", true}, {"aEnergy", 24000.0}, {"cAvailable", true}, {"cEnergy", 96000.0},
        {"valid", true}, {"gapBefore", false}
    };
    auto later = first;
    later["firstSample"] = QStringLiteral("1584000");
    item.setTimeline({first, later}, 48000);

    const auto snapshot = item.timelineSnapshot();
    QVERIFY(snapshot);
    const auto &timeline = snapshot->intervals;
    QCOMPARE(timeline.size(), std::size_t(2));
    QCOMPARE(timeline.front().firstSample, quint64(1440000));
    QCOMPARE(timeline.front().sampleCount, quint64(48000));
    QCOMPARE(timeline.front().utcStartMs, qint64(1700000000000));
    QVERIFY(timeline.front().a.available);
    QCOMPARE(timeline.front().a.sumSquaredFullScale, 24000.0);
    QVERIFY(timeline.front().c.available);
    QCOMPARE(timeline.front().c.sumSquaredFullScale, 96000.0);
    QVERIFY(timeline.back().quality & soundlevel::EnergyInterval::GapBefore);

    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Invalid remote measurement timeline:.*Out-of-order"));
    item.setTimeline({later, first}, 48000);
    QVERIFY(item.timelineSnapshot()->intervals.empty());
    QCOMPARE(snapshot->intervals.size(), std::size_t(2));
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

void RemoteIdentityTest::proxyImmediateFailuresAreQueued()
{
    QTemporaryDir directory;
    soundlevel::Workspace workspace(directory.filePath("workspace.sqlite"));
    QVERIFY(workspace.initialize());
    workspace.setInputChannelNamer([](const QString &, int channel) {
        return QString("Local mic %1").arg(channel + 1);
    });
    soundlevel::WorkerClient worker(directory.filePath("worker"), {}, {});
    remote::Client host(nullptr);
    host.setDiscoveryEnabled(false);
    soundlevel::WorkspaceProxy proxy;
    proxy.setLocalWorkspace(&workspace);
    proxy.setLocalWorker(&worker);
    const QVariantMap source{{"dataChanel", 1}, {"deviceName", "USB Audio"}};
    QCOMPARE(proxy.inputChannelName(source), QString::fromUtf8("Local mic 2 · USB Audio"));
    proxy.setRemoteHost(&host);
    QCOMPARE(proxy.inputChannelName(source), QString::fromUtf8("Input 2 · USB Audio"));

    QSignalSpy commands(&proxy, &soundlevel::WorkspaceProxy::commandFinished);
    QVERIFY(!proxy.renameJob("missing", "First"));
    const auto firstId = proxy.lastRequestId();
    QCOMPARE(commands.size(), 0);
    QTRY_COMPARE(commands.size(), 1);
    QCOMPARE(commands.takeFirst().at(0).toString(), firstId);
    QVERIFY(!proxy.renameJob("missing", "Retry"));
    const auto secondId = proxy.lastRequestId();
    QVERIFY(secondId != firstId);
    QCOMPARE(commands.size(), 0);
    QTRY_COMPARE(commands.size(), 1);
    auto reply = commands.takeFirst();
    QCOMPARE(reply.at(0).toString(), secondId);
    QCOMPARE(reply.at(2).toString(), QString("unavailable"));
    QVERIFY(!reply.at(3).toString().isEmpty());
    QVERIFY(!proxy.deleteJob("missing"));
    const auto deniedId = proxy.lastRequestId();
    QCOMPARE(commands.size(), 0);
    QTRY_COMPARE(commands.size(), 1);
    reply = commands.takeFirst();
    QCOMPARE(reply.at(0).toString(), deniedId);
    QCOMPARE(reply.at(2).toString(), QString("denied"));

    QSignalSpy timelines(&proxy, &soundlevel::WorkspaceProxy::recordingTimelineFinished);
    const auto timelineId = proxy.recordingTimeline("session", "point", 0, 10, 360);
    QCOMPARE(timelines.size(), 0);
    QTRY_COMPARE(timelines.size(), 1);
    QCOMPARE(timelines.first().at(0).toString(), timelineId);
    QVERIFY(!timelines.first().at(3).toMap().value("error").toString().isEmpty());
    QSignalSpy reports(&proxy, &soundlevel::WorkspaceProxy::reportExportFinished);
    const auto reportId = proxy.exportReport("session", QUrl::fromLocalFile(directory.path()), "en", false);
    QCOMPARE(reports.size(), 0);
    QTRY_COMPARE(reports.size(), 1);
    QCOMPARE(reports.first().at(0).toString(), reportId);
    QVERIFY(!reports.first().at(2).toString().isEmpty());

    proxy.clearError();
    const auto profile = workspace.profiles().first().toMap();
    const QVariantMap point{{"leqADb", 93.0}, {"sampledPeakCDb", 120.0}};
    const auto expected = workspace.previewProfile(profile, point, true);
    QVERIFY(!expected.value("rules").toList().isEmpty());
    QCOMPARE(proxy.previewProfile(profile, point, true), expected);
    QVERIFY(proxy.lastError().isEmpty());

    provideTestQmlServices();
    qmlservices::provide(&workspace);
    qmlservices::provide(&worker);
    provideTestAppearance(false);
    QQmlEngine engine;
    QSignalSpy warnings(&engine, &QQmlEngine::warnings);
    QQmlComponent component(&engine, "OpenForkMeasure.Measurement", "PreparationPane");
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> pane(component.createWithInitialProperties({{"backend", QVariant::fromValue(&proxy)}}));
    QVERIFY2(pane, qPrintable(component.errorString()));
    const QVariant args = QVariantMap{{"jobId", "missing"}, {"name", "Retry"}};
    for (int attempt = 0; attempt < 2; ++attempt) {
        QVERIFY(QMetaObject::invokeMethod(pane.get(), "runCommand",
            Q_ARG(QString, QString("renameJob")), Q_ARG(QVariant, args)));
        QVERIFY(!pane->property("pendingRequestId").toString().isEmpty());
        QTRY_VERIFY(pane->property("pendingRequestId").toString().isEmpty());
    }
    QVERIFY(warnings.isEmpty());

    soundlevel::WorkspaceProxy unavailable;
    QSignalSpy initialization(&unavailable, &soundlevel::WorkspaceProxy::commandFinished);
    QVERIFY(!unavailable.initialize());
    QCOMPARE(initialization.size(), 0);
    QTRY_COMPARE(initialization.size(), 1);
    QCOMPARE(initialization.first().at(2).toString(), QString("failed"));
    QVERIFY(!initialization.first().at(3).toString().isEmpty());
}

void RemoteIdentityTest::remoteCommandFailureSurfacesAndClears()
{
    // A failed remote command must reach the user through the workspace error,
    // and a later command must clear it. This covers the QML dispatch path that
    // the other remote tests never exercise.
    QTemporaryDir state(QDir(QCoreApplication::applicationDirPath()).filePath("remote-command-error-XXXXXX"));
    QVERIFY(state.isValid());
    const auto workerDirectory = QDir(state.path()).filePath("worker");
    soundlevel::WorkerServer workerServer(workerDirectory);
    QCOMPARE(workerServer.start(), soundlevel::WorkerServer::StartResult::Started);
    soundlevel::WorkerClient worker(workerDirectory, {}, {});
    worker.connectToWorker(false);
    QTRY_COMPARE_WITH_TIMEOUT(worker.connectionState(), QStringLiteral("ready"), 10000);
    soundlevel::Workspace workspace(QDir(state.path()).filePath("workspace.sqlite"));
    QVERIFY(workspace.initialize());
    QVERIFY(workspace.createJob("Remote error", "custom"));
    const auto jobId = workspace.jobs().first().toMap().value("id").toString();
    QVERIFY(workspace.addPoint(jobId, "Point", QUuid::createUuid().toString(),
        {{"microphone", "Mic"}, {"interface", "Input"}, {"calibrator", "Calibrator"},
         {"sourceSnapshot", QVariantMap{{"gain", 0}}}}));
    QVERIFY(workspace.prepareSession(jobId, "Session", "Operator"));
    const auto sessionId = workspace.sessions().first().toMap().value("id").toString();

    QSslCertificate certificate;
    QSslKey key;
    QString error;
    QVERIFY2(remote::Identity::loadOrCreate(QDir(state.path()).filePath("identity"), certificate, key, error),
             qPrintable(error));
    const auto pairingCode = remote::Identity::createPairingCode(certificate);
    remote::PairingCode pairing;
    QVERIFY(remote::Identity::parsePairingCode(pairingCode, pairing));
    auto generator = std::make_shared<Generator>(nullptr);
    remote::Server service(generator);
    service.setSourceList(std::make_shared<SourceList>(nullptr, false));
    service.setMeasurementServices(&workspace, &worker);
    service.setControlEnabled(true);
    remote::Network server, client;
    QVERIFY(server.configureServer(certificate, key, pairing.secret, 0));
    // Reject every renameJob so the QML error path is exercised.
    server.setTcpCallback([&](const QHostAddress &&address, const QByteArray &&data) {
        const auto request = QJsonDocument::fromJson(data).object();
        if (request.value("message") == "workspaceCommand" &&
            request.value("operation") == "renameJob") {
            return QJsonDocument(QJsonObject{{"message", "workspaceCommandResult"},
                {"protocolVersion", remote::PROTOCOL_VERSION},
                {"commandId", request.value("commandId")},
                {"operation", "renameJob"}, {"state", "rejected"},
                {"error", "The job name is not allowed."}}).toJson(QJsonDocument::Compact);
        }
        return service.tcpCallback(std::move(address), std::move(data));
    });
    QVERIFY(server.startTCPServer());
    client.setPeerCredentials(pairing.fingerprint, pairing.secret);

    remote::Client manager(nullptr);
    manager.setDiscoveryEnabled(false);
    auto clientSources = std::make_shared<SourceList>(nullptr, false);
    manager.setSourceList(clientSources);
    manager.addHost("127.0.0.1", server.port(), pairingCode);
    auto *host = qobject_cast<remote::Client *>(manager.hosts().first().value<QObject *>());
    QVERIFY(host);
    QTRY_COMPARE_WITH_TIMEOUT(host->connectionState(), QString("connected"), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(!host->workspaceSnapshot().value("sessions").toList().isEmpty(), 10000);

    soundlevel::WorkspaceProxy transition;
    transition.setLocalWorkspace(&workspace);
    transition.setLocalWorker(&worker);
    transition.setRemoteHost(host);
    QSignalSpy transitionCommands(&transition, &soundlevel::WorkspaceProxy::commandFinished);
    QSignalSpy transitionTimelines(&transition, &soundlevel::WorkspaceProxy::recordingTimelineFinished);
    QSignalSpy transitionReports(&transition, &soundlevel::WorkspaceProxy::reportExportFinished);
    QVERIFY(transition.renameJob(jobId, "Pending"));
    const auto pendingCommand = transition.lastRequestId();
    const auto pointId = workspace.sessions().first().toMap().value("points").toList().first().toMap()
                             .value("id").toString();
    const auto pendingTimeline = transition.recordingTimeline(sessionId, pointId, 0, 10, 360);
    const auto pendingReport = transition.exportReport(sessionId, QUrl::fromLocalFile(state.path()), "en", false);
    QCOMPARE(transitionCommands.size(), 0);
    QCOMPARE(transitionTimelines.size(), 0);
    QCOMPARE(transitionReports.size(), 0);
    transition.setRemoteHost(nullptr);
    QCOMPARE(transitionCommands.size(), 1);
    QCOMPARE(transitionCommands.first().at(0).toString(), pendingCommand);
    QCOMPARE(transitionCommands.first().at(2).toString(), QString("unknown"));
    QVERIFY(transitionCommands.first().at(3).toString().contains("original host"));
    QCOMPARE(transitionTimelines.size(), 1);
    QCOMPARE(transitionTimelines.first().at(0).toString(), pendingTimeline);
    QCOMPARE(transitionTimelines.first().at(1).toString(), sessionId);
    QCOMPARE(transitionTimelines.first().at(2).toString(), pointId);
    QVERIFY(!transitionTimelines.first().at(3).toMap().value("error").toString().isEmpty());
    QCOMPARE(transitionReports.size(), 1);
    QCOMPARE(transitionReports.first().at(0).toString(), pendingReport);
    QVERIFY(!transitionReports.first().at(2).toString().isEmpty());

    provideTestQmlServices();
    QQmlEngine engine;
    qmlservices::provide(&manager);
    qmlservices::provide(&service);
    qmlservices::provide(&workspace);
    qmlservices::provide(&worker);
    qmlservices::provide(clientSources.get());
    provideTestAppearance(false);
    QQmlComponent component(&engine, "OpenForkMeasure.Measurement", "Workspace");
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> window(component.createWithInitialProperties(
        {{"remoteHostContext", QVariant::fromValue(static_cast<QObject *>(host))},
         {"remoteSessionId", sessionId}}));
    QVERIFY2(window, qPrintable(component.errorString()));
    auto *quickWindow = qobject_cast<QQuickWindow *>(window.get());
    QVERIFY(quickWindow);
    quickWindow->show();
    QVERIFY(QTest::qWaitForWindowExposed(quickWindow));

    auto *preparation = window->findChild<QObject *>("preparationPane");
    QVERIFY(preparation);
    QVERIFY(preparation->property("measurementWorkspace").value<QObject *>());

    {
        QQmlComponent setupComponent(&engine, "OpenForkMeasure.Measurement", "PreparationPane");
        QVERIFY2(setupComponent.isReady(), qPrintable(setupComponent.errorString()));
        std::unique_ptr<QObject> setup(setupComponent.createWithInitialProperties({
            {"backend", preparation->property("measurementWorkspace")},
            {"selectedJobId", jobId}
        }));
        QVERIFY2(setup, qPrintable(setupComponent.errorString()));
        auto *setupItem = qobject_cast<QQuickItem *>(setup.get());
        QVERIFY(setupItem);
        setupItem->setParentItem(quickWindow->contentItem());
        QTRY_VERIFY(setup->property("jobEditable").toBool());
        const auto jobPointId = workspace.jobs().first().toMap().value("points").toList()
                                    .first().toMap().value("id").toString();
        QObject *edit = nullptr;
        QObject *remove = nullptr;
        QTRY_VERIFY((edit = findVisual(setupItem, "editMeasurementPoint-" + jobPointId)) &&
                    (remove = findVisual(setupItem, "deleteMeasurementPoint-" + jobPointId)));
        QVERIFY(!edit->property("enabled").toBool());
        QVERIFY(!remove->property("enabled").toBool());
        auto *backend = qobject_cast<soundlevel::WorkspaceProxy *>(
            preparation->property("measurementWorkspace").value<QObject *>());
        QVERIFY(backend);
        QSignalSpy denied(backend, &soundlevel::WorkspaceProxy::commandFinished);
        QVERIFY(!backend->updatePoint(jobId, jobPointId, "Remote edit", {}, {}));
        QVERIFY(!backend->deletePoint(jobId, jobPointId));
        QTRY_COMPARE(denied.size(), 2);
        for (const auto &reply : denied) {
            QCOMPARE(reply.at(2).toString(), QString("denied"));
            QVERIFY(reply.at(3).toString().contains("measurement host"));
        }
    }

    // Issue a command the server rejects, then confirm the error is visible.
    QVERIFY(QMetaObject::invokeMethod(preparation, "runCommand",
        Q_ARG(QString, QString("renameJob")),
        Q_ARG(QVariant, (QVariantMap{{"jobId", jobId}, {"name", "Rejected"}}))));
    auto *workspaceBackend = preparation->property("measurementWorkspace").value<QObject *>();
    QVERIFY(workspaceBackend);
    QTRY_VERIFY_WITH_TIMEOUT(!workspaceBackend->property("lastError").toString().isEmpty(), 10000);
    QVERIFY(workspaceBackend->property("lastError").toString().contains("not allowed"));

    // A second command must clear the previous error before it completes.
    QVERIFY(QMetaObject::invokeMethod(preparation, "runCommand",
        Q_ARG(QString, QString("renameJob")),
        Q_ARG(QVariant, (QVariantMap{{"jobId", jobId}, {"name", "Rejected again"}}))));
    QTRY_VERIFY_WITH_TIMEOUT(workspaceBackend->property("lastError").toString().isEmpty() ||
                             !workspaceBackend->property("lastError").toString().contains("not allowed"), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(preparation->property("pendingRequestId").toString().isEmpty(), 10000);
    QTest::qWait(100);
    QCOMPARE(transitionCommands.size(), 1);
    QCOMPARE(transitionTimelines.size(), 1);
    QCOMPARE(transitionReports.size(), 1);

    auto *profile = window->findChild<QObject *>("measurementProfileDialog");
    QVERIFY(profile);
    const QVariant job = workspace.jobs().first().toMap();
    QVERIFY(QMetaObject::invokeMethod(profile, "openFor", Q_ARG(QVariant, job), Q_ARG(QVariant, QVariant())));
    QTRY_VERIFY(profile->property("visible").toBool());
    QVERIFY(profile->setProperty("pendingRequestId", "old-profile-request"));
    QVERIFY(preparation->setProperty("awaitRemotePoint", true));
    remote::Client otherHost(nullptr);
    otherHost.setDiscoveryEnabled(false);
    QVERIFY(window->setProperty("remoteHostContext", QVariant::fromValue(static_cast<QObject *>(&otherHost))));
    QTRY_VERIFY(!profile->property("visible").toBool());
    QVERIFY(profile->property("pendingRequestId").toString().isEmpty());
    QVERIFY(!preparation->property("awaitRemotePoint").toBool());
    window.reset();

    transition.setRemoteHost(host);
    transitionCommands.clear();
    QVERIFY(transition.renameJob(jobId, "Before host removal"));
    const auto removedHostCommand = transition.lastRequestId();
    manager.removeHost(host);
    QTRY_VERIFY(transition.remoteHost() == nullptr);
    QTRY_COMPARE(transitionCommands.size(), 1);
    QCOMPARE(transitionCommands.first().at(0).toString(), removedHostCommand);
    QCOMPARE(transitionCommands.first().at(2).toString(), QString("unknown"));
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
    enum class StopReply { Normal, Pending, Invalid };
    auto simulatedStopReply = StopReply::Normal;
    bool simulateStoppedStatus = false;
    bool simulateUnavailableWorker = false;
    bool simulateStaleStatus = false;
    int simulatedClockOffsetSeconds = 0;
    int delayNextSnapshotMs = 0;
    server.setTcpCallback([&](const QHostAddress &&address, const QByteArray &&data) {
        const auto request = QJsonDocument::fromJson(data).object();
        if (request.value("message") == "workspaceCommand" &&
            request.value("operation") == "stopRecording" &&
            request.value("arguments").toObject().value("sessionId").toString() == sessionId &&
            simulatedStopReply != StopReply::Normal) {
            const auto reply = std::exchange(simulatedStopReply, StopReply::Normal);
            if (reply == StopReply::Invalid)
                return QByteArray("{}");
            return QJsonDocument(QJsonObject{{"message", "workspaceCommandResult"},
                {"protocolVersion", remote::PROTOCOL_VERSION}, {"commandId", request.value("commandId")},
                {"operation", "stopRecording"}, {"state", "pending"}}).toJson(QJsonDocument::Compact);
        }
        auto result = service.tcpCallback(std::move(address), std::move(data));
        if (request.value("message") == "workspaceSnapshot" &&
            (simulateStoppedStatus || simulateUnavailableWorker || simulateStaleStatus || simulatedClockOffsetSeconds)) {
            auto snapshot = QJsonDocument::fromJson(result).object();
            if (simulateStoppedStatus || simulateStaleStatus || simulatedClockOffsetSeconds) {
                auto recordings = snapshot.value("recordings").toObject();
                auto recording = recordings.value(sessionId).toObject();
                if (simulateStoppedStatus) {
                    recording["state"] = "stopped";
                    recording["pendingCommand"] = "";
                }
                if (simulateStaleStatus) {
                    recording["statusAgeMs"] = 5000;
                    recording["lastUpdateUtc"] = QDateTime::currentDateTimeUtc().addSecs(600).toString(Qt::ISODateWithMs);
                }
                else if (simulatedClockOffsetSeconds)
                    recording["lastUpdateUtc"] = QDateTime::fromString(
                        recording.value("lastUpdateUtc").toString(), Qt::ISODateWithMs)
                        .addSecs(simulatedClockOffsetSeconds).toString(Qt::ISODateWithMs);
                recordings[sessionId] = recording;
                snapshot["recordings"] = recordings;
            }
            if (simulateUnavailableWorker)
                snapshot["workerState"] = "disconnected";
            result = QJsonDocument(snapshot).toJson(QJsonDocument::Compact);
        }
        if (request.value("message") == "workspaceSnapshot" && delayNextSnapshotMs > 0)
            QThread::msleep(std::exchange(delayNextSnapshotMs, 0));
        return result;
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
    {
        remote::Client manager(nullptr);
        manager.setDiscoveryEnabled(false);
        auto clientSources = std::make_shared<SourceList>(nullptr, false);
        manager.setSourceList(clientSources);
        manager.addHost("127.0.0.1", server.port(), pairingCode);
        auto *host = qobject_cast<remote::Client *>(manager.hosts().first().value<QObject *>());
        QVERIFY(host);
        QTRY_COMPARE_WITH_TIMEOUT(host->connectionState(), QString("connected"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!host->workspaceSnapshot().value("sessions").toList().isEmpty(), 10000);
        const auto remotePoint = host->workspaceSnapshot().value("sessions").toList().first().toMap()
                                     .value("points").toList().first();
        provideTestQmlServices();
        QQmlEngine engine;
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this,
                [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        qmlservices::provide(&manager);
        qmlservices::provide(&service);
        qmlservices::provide(&workspace);
        qmlservices::provide(&worker);
        qmlservices::provide(clientSources.get());
        provideTestAppearance(false);
        QQmlComponent component(&engine, "OpenForkMeasure.Measurement", "Workspace");
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> window(component.createWithInitialProperties(
            {{"remoteHostContext", QVariant::fromValue(static_cast<QObject *>(host))},
             {"remoteSessionId", sessionId}}));
        QVERIFY2(window, qPrintable(component.errorString()));
        auto *quickWindow = qobject_cast<QQuickWindow *>(window.get());
        QVERIFY(quickWindow);
        quickWindow->show();
        auto *calibration = window->findChild<QObject *>("capturedCheckDialog");
        auto *location = window->findChild<QObject *>("guidedLocationCorrection");
        QVERIFY(calibration && location);
        QVERIFY(QMetaObject::invokeMethod(calibration, "openFor",
            Q_ARG(QVariant, remotePoint), Q_ARG(QString, QString("pre"))));
        auto *duration = calibration->findChild<QObject *>("acousticDuration");
        auto *startCheck = calibration->findChild<QObject *>("startAcousticCheck");
        auto *stopCheck = calibration->findChild<QObject *>("stopAcousticCheck");
        QVERIFY(duration && startCheck && stopCheck);
        QVERIFY(duration->setProperty("value", 30));
        QTRY_VERIFY_WITH_TIMEOUT(startCheck->property("enabled").toBool(), 10000);
        QVERIFY(QMetaObject::invokeMethod(startCheck, "clicked"));
        QTRY_VERIFY_WITH_TIMEOUT(!calibration->property("operationId").toString().isEmpty(), 10000);
        const auto calibrationId = calibration->property("operationId").toString();
        QTRY_VERIFY_WITH_TIMEOUT(stopCheck->property("enabled").toBool(), 10000);
        QSignalSpy commandReplies(host, &remote::Client::workspaceCommandFinished);
        QVERIFY(QMetaObject::invokeMethod(stopCheck, "clicked"));
        // The proxy owns the remote command id, so the pane only tracks its own
        // request id; the reply itself still has to arrive as pending.
        QVERIFY(!calibration->property("pendingRequestId").toString().isEmpty());
        QVERIFY(!stopCheck->property("enabled").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(!commandReplies.isEmpty(), 10000);
        QCOMPARE(commandReplies.first().at(1).toMap().value("state").toString(), QString("pending"));
        QVERIFY(calibration->property("inspectionError").toString().isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(worker.recordingFor(calibrationId).value("state").toString(), QString("stopped"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!calibration->property("busy").toBool(), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(calibration->property("inspectionError").toString().contains("selected duration"), 10000);
        QVERIFY(!calibration->property("preview").toMap().contains("digest"));
        QTRY_COMPARE_WITH_TIMEOUT(worker.status().value("activeSessions").toInt(), 0, 10000);
        QTRY_VERIFY_WITH_TIMEOUT(startCheck->property("enabled").toBool(), 10000);
        QVERIFY(duration->setProperty("value", 3));
        QVERIFY(QMetaObject::invokeMethod(startCheck, "clicked"));
        QTRY_VERIFY_WITH_TIMEOUT(!calibration->property("operationId").toString().isEmpty() &&
                                 calibration->property("operationId").toString() != calibrationId, 10000);
        QTRY_VERIFY_WITH_TIMEOUT(calibration->property("preview").toMap().contains("digest"), 15000);
        auto *saveCheck = calibration->findChild<QObject *>("saveCapturedCheck");
        QVERIFY(saveCheck);
        QTRY_VERIFY_WITH_TIMEOUT(saveCheck->property("enabled").toBool(), 10000);
        QVERIFY(QMetaObject::invokeMethod(saveCheck, "clicked"));
        QTRY_VERIFY_WITH_TIMEOUT(!calibration->property("visible").toBool(), 10000);
        QCOMPARE(workspace.sessions().first().toMap().value("points").toList().first().toMap()
                     .value("checks").toList().size(), 1);

        QVERIFY(QMetaObject::invokeMethod(location, "openFor", Q_ARG(QVariant, remotePoint)));
        auto *unchanged = location->findChild<QObject *>("locationSignalUnchanged");
        auto *startLocation = location->findChild<QObject *>("startLocationCheck");
        auto *stopLocation = location->findChild<QObject *>("stopLocationCheck");
        QVERIFY(unchanged && startLocation && stopLocation);
        QVERIFY(unchanged->setProperty("checked", true));
        QTRY_VERIFY_WITH_TIMEOUT(startLocation->property("enabled").toBool(), 10000);
        QVERIFY(QMetaObject::invokeMethod(startLocation, "clicked"));
        QTRY_VERIFY_WITH_TIMEOUT(!location->property("operationId").toString().isEmpty(), 10000);
        const auto locationId = location->property("operationId").toString();
        QTRY_VERIFY_WITH_TIMEOUT(stopLocation->property("enabled").toBool(), 10000);
        commandReplies.clear();
        QVERIFY(QMetaObject::invokeMethod(stopLocation, "clicked"));
        QVERIFY(!location->property("pendingRequestId").toString().isEmpty());
        QVERIFY(!stopLocation->property("enabled").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(!commandReplies.isEmpty(), 10000);
        QCOMPARE(commandReplies.first().at(1).toMap().value("state").toString(), QString("pending"));
        // The early stop may already have been inspected; then only the short-capture message is acceptable.
        const auto locationError = location->property("error").toString();
        QVERIFY2(locationError.isEmpty() || locationError.contains("shorter than 20 seconds"), qPrintable(locationError));
        QTRY_COMPARE_WITH_TIMEOUT(worker.recordingFor(locationId).value("state").toString(), QString("stopped"), 10000);
        const auto locationScreenshots = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
        if (!locationScreenshots.isEmpty()) {
            QTest::qWait(1500);
            QVERIFY(quickWindow->grabWindow().save(QDir(locationScreenshots).filePath("location-check.png")));
        }
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }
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
        provideTestQmlServices();
        QQmlEngine engine;
        QList<QQmlError> qmlWarnings;
        connect(&engine, &QQmlEngine::warnings, this,
                [&](const QList<QQmlError> &warnings) { qmlWarnings.append(warnings); });
        qmlservices::provide(&manager);
        qmlservices::provide(&service);
        qmlservices::provide(&workspace);
        qmlservices::provide(&worker);
        qmlservices::provide(clientSources.get());
        provideTestAppearance(false);
        QQmlComponent component(&engine, "OpenForkMeasure.Measurement", "Workspace");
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
        QCOMPARE(window->property("page").toString(), QString("live"));
        QVERIFY(window->setProperty("page", "overview"));
        auto *remoteStop = findVisual(quickWindow->contentItem(), "remoteStop");
        auto *remoteStart = findVisual(quickWindow->contentItem(), "remoteStart");
        QVERIFY(remoteStop && remoteStart);
        QTRY_VERIFY(remoteStop->isVisible() && remoteStop->isEnabled());
        QVERIFY(!remoteStart->isVisible());
        QVERIFY(window->setProperty("page", "live"));
        const auto screenshots = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
        if (!screenshots.isEmpty()) {
            for (const bool dark : {false, true}) {
                provideTestAppearance(dark);
                QTest::qWait(250);
                QVERIFY(quickWindow->grabWindow().save(QDir(screenshots).filePath(
                    QString("remote-recording-%1.png").arg(dark ? "dark" : "light"))));
            }
        }

        std::unique_ptr<QObject> navigationWindow(component.create());
        QVERIFY2(navigationWindow, qPrintable(component.errorString()));
        auto *navigationQuickWindow = qobject_cast<QQuickWindow *>(navigationWindow.get());
        QVERIFY(navigationQuickWindow);
        navigationQuickWindow->show();
        auto *pane = navigationWindow->findChild<QObject *>("measurementWorkspacePane");
        QVERIFY(pane);
        QVERIFY(QMetaObject::invokeMethod(pane, "selectRemoteSession",
            Q_ARG(QVariant, QVariant::fromValue(static_cast<QObject *>(host))), Q_ARG(QVariant, sessionId)));
        QVERIFY(pane->setProperty("page", "overview"));
        remoteStop = findVisual(navigationQuickWindow->contentItem(), "remoteStop");
        QVERIFY(remoteStop && remoteStop->isEnabled());
        auto *calibration = navigationWindow->findChild<QObject *>("capturedCheckDialog");
        auto *location = navigationWindow->findChild<QObject *>("guidedLocationCorrection");
        QVERIFY(calibration && location);
        QVERIFY(calibration->setProperty("operationId", sessionId));
        QVERIFY(location->setProperty("operationId", sessionId));
        for (const int offset : {-600, 600}) {
            simulatedClockOffsetSeconds = offset;
            QTRY_VERIFY_WITH_TIMEOUT(qAbs(QDateTime::fromString(host->workspaceSnapshot().value("recordings").toMap()
                .value(sessionId).toMap().value("lastUpdateUtc").toString(), Qt::ISODateWithMs)
                .secsTo(QDateTime::currentDateTimeUtc()) + offset) < 10, 10000);
            QTRY_VERIFY_WITH_TIMEOUT(dashboard->property("current").toBool(), 3000);
            QTRY_VERIFY(calibration->property("captureFresh").toBool());
            QTRY_VERIFY(location->property("fresh").toBool());
            remoteStop = findVisual(navigationQuickWindow->contentItem(), "remoteStop");
            QVERIFY(remoteStop && remoteStop->isEnabled());
        }
        QVERIFY(calibration->setProperty("operationId", ""));
        QVERIFY(location->setProperty("operationId", ""));
        simulatedClockOffsetSeconds = 0;
        QTRY_VERIFY_WITH_TIMEOUT(qAbs(QDateTime::fromString(host->workspaceSnapshot().value("recordings").toMap()
            .value(sessionId).toMap().value("lastUpdateUtc").toString(), Qt::ISODateWithMs)
            .secsTo(QDateTime::currentDateTimeUtc())) < 5, 10000);
        bool invalidatedOnReconnect = false;
        const auto reconnectCheck = connect(host, &remote::Client::connectionStateChanged, this, [&]() {
            if (host->connectionState() == "connected")
                invalidatedOnReconnect = host->recordingStatusAgeMs(sessionId) < 0;
        });
        manager.reconnectHost(host);
        QTRY_COMPARE_WITH_TIMEOUT(host->connectionState(), QString("connected"), 10000);
        QVERIFY(invalidatedOnReconnect);
        disconnect(reconnectCheck);
        QTRY_VERIFY_WITH_TIMEOUT(host->recordingStatusAgeMs(sessionId) >= 0, 10000);
        QSignalSpy snapshots(host, &remote::Client::workspaceSnapshotChanged);
        delayNextSnapshotMs = 750;
        QTRY_VERIFY_WITH_TIMEOUT(!snapshots.isEmpty(), 10000);
        const auto hostAge = host->workspaceSnapshot().value("recordings").toMap().value(sessionId)
                                 .toMap().value("statusAgeMs").toLongLong();
        QVERIFY(hostAge >= 0 && hostAge < 4000);
        QVERIFY(host->recordingStatusAgeMs(sessionId) >= hostAge + 700);
        QCOMPARE(host->recordingStatusAgeMs("missing"), qint64(-1));
        remoteStop = findVisual(navigationQuickWindow->contentItem(), "remoteStop");
        QVERIFY(remoteStop && remoteStop->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(remoteStop, "clicked"));
        auto *remoteCard = findVisual(navigationQuickWindow->contentItem(), "remoteSessionCard");
        QVERIFY(remoteCard);
        auto *confirmation = remoteCard->findChild<QObject *>("remoteRecordingConfirmation");
        QPointer<QObject> openConfirmation(confirmation);
        QVERIFY(openConfirmation && openConfirmation->property("visible").toBool());
        simulateStaleStatus = true;
        QTRY_VERIFY_WITH_TIMEOUT(findVisual(navigationQuickWindow->contentItem(), "remoteStop") &&
            !findVisual(navigationQuickWindow->contentItem(), "remoteStop")->isEnabled(), 10000);
        QTest::qWait(100);
        QVERIFY2(openConfirmation && openConfirmation->property("visible").toBool(),
                 "Remote confirmation must remain open across workspace snapshots");
        QVERIFY(QMetaObject::invokeMethod(openConfirmation.data(), "accept"));
        QVERIFY(host->recordingCommands().value(sessionId).toMap().isEmpty());
        QVERIFY(host->workspaceCommand("stopRecording", {{"sessionId", sessionId}, {"confirmed", true}}).isEmpty());
        QCOMPARE(worker.recordingFor(sessionId).value("state").toString(), QString("recording"));
        simulateStaleStatus = false;
        QTRY_VERIFY_WITH_TIMEOUT(findVisual(navigationQuickWindow->contentItem(), "remoteStop") &&
            findVisual(navigationQuickWindow->contentItem(), "remoteStop")->isEnabled(), 10000);

        remoteStop = findVisual(navigationQuickWindow->contentItem(), "remoteStop");
        QVERIFY(QMetaObject::invokeMethod(remoteStop, "clicked"));
        remoteCard = findVisual(navigationQuickWindow->contentItem(), "remoteSessionCard");
        QVERIFY(remoteCard);
        confirmation = remoteCard->findChild<QObject *>("remoteRecordingConfirmation");
        openConfirmation = confirmation;
        QVERIFY(openConfirmation && openConfirmation->property("visible").toBool());
        simulateUnavailableWorker = true;
        QTRY_COMPARE_WITH_TIMEOUT(host->workspaceSnapshot().value("workerState").toString(),
                                  QString("disconnected"), 10000);
        QTest::qWait(100);
        QVERIFY(openConfirmation && openConfirmation->property("visible").toBool());
        remoteStop = findVisual(navigationQuickWindow->contentItem(), "remoteStop");
        QVERIFY(remoteStop && !remoteStop->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(openConfirmation.data(), "accept"));
        QVERIFY(host->recordingCommands().value(sessionId).toMap().isEmpty());
        simulateUnavailableWorker = false;
        QTRY_VERIFY_WITH_TIMEOUT(findVisual(navigationQuickWindow->contentItem(), "remoteStop") &&
            findVisual(navigationQuickWindow->contentItem(), "remoteStop")->isEnabled(), 10000);

        simulatedStopReply = StopReply::Pending;
        remoteStop = findVisual(navigationQuickWindow->contentItem(), "remoteStop");
        QVERIFY(QMetaObject::invokeMethod(remoteStop, "clicked"));
        remoteCard = findVisual(navigationQuickWindow->contentItem(), "remoteSessionCard");
        QVERIFY(remoteCard);
        confirmation = remoteCard->findChild<QObject *>("remoteRecordingConfirmation");
        QVERIFY(confirmation && QMetaObject::invokeMethod(confirmation, "accept"));
        QCOMPARE(host->recordingCommands().value(sessionId).toMap().value("state").toString(), QString("sending"));
        QVERIFY(host->workspaceCommand("stopRecording", {{"sessionId", sessionId}, {"confirmed", true}}).isEmpty());
        auto *pinnedStop = findVisual(dashboard, "stopSessionRecording");
        QVERIFY(pinnedStop && !pinnedStop->isEnabled());
        host->workspaceSnapshotChanged();
        QCOMPARE(host->recordingCommands().value(sessionId).toMap().value("state").toString(), QString("sending"));
        QVERIFY(QMetaObject::invokeMethod(pane, "selectSession", Q_ARG(QVariant, sessionId)));
        QTRY_COMPARE_WITH_TIMEOUT(host->recordingCommands().value(sessionId).toMap().value("state").toString(),
                                  QString("pending"), 10000);
        snapshots.clear();
        QTRY_VERIFY_WITH_TIMEOUT(!snapshots.isEmpty(), 10000);
        QVERIFY(QMetaObject::invokeMethod(pane, "selectRemoteSession",
            Q_ARG(QVariant, QVariant::fromValue(static_cast<QObject *>(host))), Q_ARG(QVariant, sessionId)));
        QVERIFY(pane->setProperty("page", "overview"));
        remoteCard = findVisual(navigationQuickWindow->contentItem(), "remoteSessionCard");
        QVERIFY(remoteCard);
        QCOMPARE(remoteCard->property("commandState").toString(), QString("pending"));
        QVERIFY(remoteCard->property("waitingForWorker").toBool());
        remoteStop = findVisual(navigationQuickWindow->contentItem(), "remoteStop");
        QVERIFY(remoteStop && !remoteStop->isEnabled());

        simulateUnavailableWorker = true;
        QTRY_COMPARE_WITH_TIMEOUT(host->recordingCommands().value(sessionId).toMap().value("state").toString(),
                                  QString("unknown"), 10000);
        QVERIFY(!host->acknowledgeUnknownRecordingCommand(sessionId));
        manager.disconnectHost(host);
        QCOMPARE(host->connectionState(), QString("offline"));
        QCOMPARE(host->recordingCommands().value(sessionId).toMap().value("state").toString(), QString("unknown"));
        QVERIFY(!host->acknowledgeUnknownRecordingCommand(sessionId));
        simulateUnavailableWorker = false;
        manager.reconnectHost(host);
        QTRY_COMPARE_WITH_TIMEOUT(host->connectionState(), QString("connected"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(host->recordingCommands().value(sessionId).toMap().value("reviewable").toBool(), 10000);
        QCOMPARE(host->recordingCommands().value(sessionId).toMap().value("state").toString(), QString("unknown"));

        simulateStoppedStatus = true;
        simulateStaleStatus = true;
        QTRY_COMPARE_WITH_TIMEOUT(host->workspaceSnapshot().value("recordings").toMap().value(sessionId)
                                      .toMap().value("state").toString(), QString("stopped"), 10000);
        QCOMPARE(host->recordingCommands().value(sessionId).toMap().value("state").toString(), QString("unknown"));
        simulateStaleStatus = false;
        QTRY_COMPARE_WITH_TIMEOUT(host->recordingCommands().value(sessionId).toMap().value("state").toString(),
                                  QString("confirmed"), 10000);
        QVERIFY(!host->recordingCommands().value(sessionId).toMap().value("busy").toBool());
        simulateStoppedStatus = false;
        QTRY_COMPARE_WITH_TIMEOUT(host->workspaceSnapshot().value("recordings").toMap().value(sessionId)
                                      .toMap().value("state").toString(), QString("recording"), 10000);
        remoteStop = findVisual(navigationQuickWindow->contentItem(), "remoteStop");
        QVERIFY(remoteStop && remoteStop->isEnabled());

        simulatedStopReply = StopReply::Invalid;
        QVERIFY(QMetaObject::invokeMethod(remoteStop, "clicked"));
        remoteCard = findVisual(navigationQuickWindow->contentItem(), "remoteSessionCard");
        QVERIFY(remoteCard);
        confirmation = remoteCard->findChild<QObject *>("remoteRecordingConfirmation");
        QVERIFY(confirmation && QMetaObject::invokeMethod(confirmation, "accept"));
        simulateUnavailableWorker = true;
        QVERIFY(QMetaObject::invokeMethod(pane, "selectSession", Q_ARG(QVariant, sessionId)));
        QTRY_COMPARE_WITH_TIMEOUT(host->recordingCommands().value(sessionId).toMap().value("state").toString(),
                                  QString("unknown"), 10000);
        QVERIFY(!host->acknowledgeUnknownRecordingCommand(sessionId));
        QVERIFY(QMetaObject::invokeMethod(pane, "selectRemoteSession",
            Q_ARG(QVariant, QVariant::fromValue(static_cast<QObject *>(host))), Q_ARG(QVariant, sessionId)));
        QVERIFY(pane->setProperty("page", "overview"));
        remoteCard = findVisual(navigationQuickWindow->contentItem(), "remoteSessionCard");
        QVERIFY(remoteCard);
        QCOMPARE(remoteCard->property("commandState").toString(), QString("unknown"));
        QVERIFY(remoteCard->property("commandMessage").toString().contains("Invalid command response"));
        QVERIFY(remoteCard->property("waitingForWorker").toBool());
        remoteStop = findVisual(navigationQuickWindow->contentItem(), "remoteStop");
        QVERIFY(remoteStop && !remoteStop->isEnabled());
        QVERIFY(pane->setProperty("page", "live"));
        auto *review = findVisual(navigationQuickWindow->contentItem(), "reviewUnconfirmedRemoteCommand");
        QVERIFY(review);
        QTRY_VERIFY(review->isVisible() && !review->isEnabled());
        simulateUnavailableWorker = false;
        QTRY_VERIFY_WITH_TIMEOUT(review->isEnabled(), 10000);
        QVERIFY(QMetaObject::invokeMethod(review, "clicked"));
        auto *retryConfirmation = navigationWindow->findChild<QObject *>("remoteRetryConfirmation");
        QVERIFY(retryConfirmation);
        QVERIFY(QMetaObject::invokeMethod(pane, "selectSession", Q_ARG(QVariant, sessionId)));
        QVERIFY(QMetaObject::invokeMethod(retryConfirmation, "accept"));
        QCOMPARE(host->recordingCommands().value(sessionId).toMap().value("state").toString(), QString("unknown"));
        QVERIFY(QMetaObject::invokeMethod(pane, "selectRemoteSession",
            Q_ARG(QVariant, QVariant::fromValue(static_cast<QObject *>(host))), Q_ARG(QVariant, sessionId)));
        QTRY_VERIFY(review->isVisible() && review->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(review, "clicked"));
        QTest::keyClick(navigationQuickWindow, Qt::Key_Escape);
        QTRY_VERIFY(!retryConfirmation->property("visible").toBool());
        QCOMPARE(host->recordingCommands().value(sessionId).toMap().value("state").toString(), QString("unknown"));
        QVERIFY(QMetaObject::invokeMethod(review, "clicked"));
        const auto originalSize = navigationQuickWindow->size();
        const auto originalFont = navigationWindow->property("font").value<QFont>();
        auto largeFont = originalFont;
        largeFont.setPixelSize(22);
        QVERIFY(navigationWindow->setProperty("font", largeFont));
        navigationQuickWindow->resize(600, 540);
        auto *confirmAction = retryConfirmation->findChild<QQuickItem *>("confirmAction");
        QVERIFY(confirmAction);
        QTRY_VERIFY(confirmAction->isVisible() && confirmAction->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(confirmAction->mapToScene(QPointF()).x() + confirmAction->width() <= navigationQuickWindow->width() &&
                                 confirmAction->mapToScene(QPointF()).y() + confirmAction->height() <= navigationQuickWindow->height(),
                                 5000);
        const auto confirmOrigin = confirmAction->mapToScene(QPointF());
        QVERIFY(confirmOrigin.x() >= 0 && confirmOrigin.y() >= 0);
        QVERIFY(confirmOrigin.x() + confirmAction->width() <= navigationQuickWindow->width() &&
                confirmOrigin.y() + confirmAction->height() <= navigationQuickWindow->height());
        if (!screenshots.isEmpty()) {
            for (const bool dark : {false, true}) {
                provideTestAppearance(dark);
                QTest::qWait(250);
                QVERIFY(navigationQuickWindow->grabWindow().save(QDir(screenshots).filePath(
                    QString("remote-review-%1.png").arg(dark ? "dark" : "light"))));
            }
        }
        QVERIFY(QMetaObject::invokeMethod(retryConfirmation, "accept"));
        QVERIFY(navigationWindow->setProperty("font", originalFont));
        navigationQuickWindow->resize(originalSize);
        QCOMPARE(host->recordingCommands().value(sessionId).toMap().value("state").toString(), QString("acknowledged"));
        QVERIFY(!host->recordingCommands().value(sessionId).toMap().value("busy").toBool());
        QCOMPARE(worker.recordingFor(sessionId).value("state").toString(), QString("recording"));
        auto *navigationDashboard = findVisual(navigationQuickWindow->contentItem(), "measurementDashboard");
        QVERIFY(navigationDashboard);
        auto *dashboardStop = findVisual(navigationDashboard, "stopSessionRecording");
        QVERIFY(dashboardStop && dashboardStop->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(dashboardStop, "clicked"));
        auto *stopConfirmation = navigationWindow->findChild<QObject *>("dashboardStopConfirmation");
        QVERIFY(stopConfirmation);
        QVERIFY(QMetaObject::invokeMethod(pane, "selectSession", Q_ARG(QVariant, sessionId)));
        QVERIFY(QMetaObject::invokeMethod(stopConfirmation, "accept"));
        QTest::qWait(300);
        QCOMPARE(worker.recordingFor(sessionId).value("state").toString(), QString("recording"));
        QCOMPARE(host->recordingCommands().value(sessionId).toMap().value("state").toString(), QString("acknowledged"));
        QVERIFY(QMetaObject::invokeMethod(pane, "selectRemoteSession",
            Q_ARG(QVariant, QVariant::fromValue(static_cast<QObject *>(host))), Q_ARG(QVariant, sessionId)));
        QTRY_VERIFY(dashboardStop->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(dashboardStop, "clicked"));
        simulateStaleStatus = true;
        QTRY_VERIFY_WITH_TIMEOUT(!navigationDashboard->property("current").toBool(), 10000);
        QVERIFY(!dashboardStop->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(stopConfirmation, "accept"));
        QCOMPARE(host->recordingCommands().value(sessionId).toMap().value("state").toString(), QString("acknowledged"));
        simulateStaleStatus = false;
        QTRY_VERIFY_WITH_TIMEOUT(navigationDashboard->property("current").toBool(), 10000);
        QVERIFY2(qmlWarnings.isEmpty(), qPrintable(qmlWarnings.isEmpty() ? QString() : qmlWarnings.first().toString()));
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
        provideTestQmlServices();
        QQmlEngine engine;
        qmlservices::provide(&manager);
        qmlservices::provide(&service);
        qmlservices::provide(&workspace);
        qmlservices::provide(&worker);
        qmlservices::provide(clientSources.get());
        qmlservices::provide(&appearance);
        qmlservices::provide(&settings);

        qmlservices::provide(generator.get());
        qmlservices::provide(TargetTrace::getInstance());
        qmlservices::provide(&autoSaver);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this,
                [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        QQmlComponent standalone(&engine, "OpenForkMeasure.Measurement", "Workspace");
        QVERIFY2(standalone.isReady(), qPrintable(standalone.errorString()));
        std::unique_ptr<QObject> historyWindow(standalone.createWithInitialProperties(
            {{"remoteHostContext", QVariant::fromValue(static_cast<QObject *>(host))},
             {"remoteSessionId", sessionId}}));
        QVERIFY2(historyWindow, qPrintable(standalone.errorString()));
        auto *historyQuickWindow = qobject_cast<QQuickWindow *>(historyWindow.get());
        QVERIFY(historyQuickWindow);
        historyQuickWindow->show();
        QTRY_COMPARE(historyWindow->property("page").toString(), QString("history"));
        QVERIFY(historyWindow->setProperty("page", "preparation"));
        QQuickItem *openHistory = nullptr;
        QTRY_VERIFY((openHistory = findVisual(historyQuickWindow->contentItem(), "sessionRecording")) &&
                    openHistory->isVisible());
        QCOMPARE(openHistory->property("text").toString(), QString("Open History"));
        QVERIFY(QMetaObject::invokeMethod(openHistory, "clicked"));
        QTRY_COMPARE(historyWindow->property("page").toString(), QString("history"));
        historyWindow.reset();
        QQmlComponent component(&engine, "OpenForkMeasure.App", "Main");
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
        QVERIFY(pane->setProperty("page", "events"));
        auto *review = findVisual(quickWindow->contentItem(), "eventReview");
        auto *boundary = findVisual(quickWindow->contentItem(), "eventReviewBoundary");
        QVERIFY(review && boundary);
        QTRY_VERIFY(review->isVisible());
        QVERIFY(boundary->property("text").toString().contains("locally"));
        QVERIFY(!review->property("localRecording").toBool());
        QVERIFY(review->property("clips").toList().isEmpty());
        auto *remotePlay = findVisual(quickWindow->contentItem(), "playEventAudio");
        QVERIFY(remotePlay && !remotePlay->isVisible());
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
    int boundaryReplies = replies;
    const QJsonObject recordingArguments{{"sessionId", eventSessionId}, {"confirmedUnvalidated", true},
        {"pressureScales", QJsonObject{{eventPointId, 1.0}}}};
    const QList<QJsonObject> invalidAudioOptions{
        {{"eventAudioEnabled", true}},
        {{"eventAudioEnabled", "true"}, {"eventAudioBudgetBytes", 1024 * 1024}},
        {{"eventAudioEnabled", true}, {"eventAudioBudgetBytes", "1048576"}},
        {{"eventAudioEnabled", true}, {"eventAudioBudgetBytes", 47}},
        {{"eventAudioEnabled", true}, {"eventAudioBudgetBytes", 48.5}},
        {{"eventAudioEnabled", true}, {"eventAudioBudgetBytes", 1e16}}};
    for (const auto &options : invalidAudioOptions) {
        auto arguments = recordingArguments;
        for (auto it = options.begin(); it != options.end(); ++it)
            arguments.insert(it.key(), it.value());
        send(command("prepareRecording", arguments));
        ++boundaryReplies;
        QTRY_COMPARE_WITH_TIMEOUT(replies, boundaryReplies, 10000);
        QCOMPARE(response.value("state").toString(), QString("rejected"));
        QVERIFY(response.value("error").toString().contains("event-audio"));
        QCOMPARE(workspace.sessions().last().toMap().value("state").toString(), QString("preparing"));
    }
    auto audioArguments = recordingArguments;
    audioArguments.insert("eventAudioEnabled", true);
    audioArguments.insert("eventAudioBudgetBytes", 1024 * 1024);
    service.setControlEnabled(false);
    send(command("prepareRecording", audioArguments));
    ++boundaryReplies;
    QTRY_COMPARE_WITH_TIMEOUT(replies, boundaryReplies, 10000);
    QCOMPARE(response.value("state").toString(), QString("denied"));
    service.setControlEnabled(true);
    send(command("prepareRecording", audioArguments));
    ++boundaryReplies;
    QTRY_COMPARE_WITH_TIMEOUT(replies, boundaryReplies, 10000);
    QCOMPARE(response.value("state").toString(), QString("completed"));
    const auto eventRequest = workspace.recordingRequest(eventSessionId);
    QVERIFY2(!eventRequest.isEmpty(), qPrintable(workspace.lastError()));
    QCOMPARE(eventRequest.value("eventAudio").toMap().value("enabled").toBool(), true);
    QCOMPARE(eventRequest.value("eventAudio").toMap().value("budgetBytes").toString(), QString("1048576"));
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
