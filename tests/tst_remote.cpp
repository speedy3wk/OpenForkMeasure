#include <QtTest>
#include <QDir>
#include <QFile>
#include <QFileInfo>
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
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>
#include <algorithm>
#include <atomic>
#include <utility>

#include "remote/identity.h"
#include "assessment/assessment.h"
#include "remote/network.h"
#include "remote/tcpreceiver.h"
#include "remote/server.h"
#include "remote/remoteclient.h"
#include "remote/items/inputitem.h"
#include "remote/item.h"
#include "source/sourcelist.h"
#include "source/inputsource.h"
#include "workspace/workspace.h"
#include "workspacejson.h"
#include "control/host.h"
#include "worker/workerclient.h"
#include "worker/workerserver.h"
#include "audio/stream.h"
#include "audio/inputdevice.h"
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
#include "common/appfonts.h"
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
#include "model/targettrace.h"
#include "common/shortcutregistry.h"
#include "exportedreport.h"
#include "testisolation.h"
#include "testqmlservices.h"
#include "testqmlhelpers.h"

using TestQmlHelpers::MeasurementPage;

static void provideTestAppearance(bool darkMode)
{
    static auto* settings = new Settings("qmlTest/appearance");
    static auto* appearance = new Appearance(settings);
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

static int countVisual(QQuickItem* item, const QString& name)
{
    if (!item)
        return 0;
    int count = item->objectName() == name ? 1 : 0;
    for (auto* child : item->childItems())
        count += countVisual(child, name);
    return count;
}

static QQuickItem* findVisual(QQuickItem* item, const QString& name)
{
    if (!item)
        return nullptr;
    if (item->objectName() == name)
        return item;
    for (auto* child : item->childItems()) {
        if (auto* match = findVisual(child, name))
            return match;
    }

    return nullptr;
}

static control::Commands* attachHostCommands(remote::Server& server, workspace::Workspace* workspace,
                                             worker::WorkerClient* worker, std::shared_ptr<SourceList> sources = {},
                                             std::shared_ptr<Generator> generator = {})
{
    auto* commands = new control::Commands(workspace, worker, std::move(sources), std::move(generator), &server);
    server.setHostCommands(commands);
    return commands;
}

static void setSyntheticWorkerInput(worker::WorkerServer& server, const std::function<float()>& level,
                                    int intervalMs = 5, int framesPerPacket = 240)
{
    server.setInputOpener(
        [level, intervalMs, framesPerPacket](const QString&, InputDevice* endpoint, const audio::Format& format) {
            const auto amplitude = level();
            if (amplitude <= 0)
                return static_cast<audio::Stream*>(nullptr);
            auto* stream = new audio::Stream(format);
            auto* timer = new QTimer(stream);
            auto frame = std::make_shared<quint64>(0);
            auto seed = std::make_shared<quint32>(0x12345678);
            auto samples = std::make_shared<std::vector<float>>(std::size_t(framesPerPacket));
            const auto start = QDateTime::currentMSecsSinceEpoch();
            endpoint->open(QIODevice::WriteOnly);
            QObject::connect(timer, &QTimer::timeout, stream,
                             [endpoint, frame, seed, start, amplitude, samples, rate = format.sampleRate]() {
                                 for (auto& sample : *samples) {
                                     *seed = *seed * 1664525u + 1013904223u;
                                     const auto noise = float((*seed >> 8) & 0x00ffffffu) / 8388607.5f - 1.0f;
                                     sample = noise * amplitude;
                                 }
                                 const audio::InputTiming timing{
                                     *frame, qint64(*frame * 1000000000 / rate), start + qint64(*frame * 1000 / rate),
                                     audio::InputTiming::DevicePositionValid | audio::InputTiming::MonotonicTimeValid |
                                         audio::InputTiming::UtcTimeValid};
                                 endpoint->writePacket(reinterpret_cast<const char*>(samples->data()),
                                                       qint64(samples->size() * sizeof(float)), timing);
                                 *frame += samples->size();
                             });
            QObject::connect(stream, &audio::Stream::closeMe, stream, [stream, timer, endpoint]() {
                timer->stop();
                endpoint->close();
                stream->deleteLater();
            });
            timer->start(intervalMs);
            return stream;
        });
}

// A measurement host with one prepared measurement. `hold()` keeps every asynchronous export in its staging
// phase until `release()`, so a test can observe the pending state and act meanwhile.
struct ReportHost {
    QTemporaryDir state{QDir(QCoreApplication::applicationDirPath()).filePath("remote-report-host-XXXXXX")};
    QSslCertificate certificate;
    QSslKey key;
    remote::PairingCode pairing;
    QString code;
    workspace::Workspace workspace{QDir(state.path()).filePath("workspace.sqlite")};
    worker::WorkerClient worker{QDir(state.path()).filePath("worker"), QString(), {}};
    std::shared_ptr<Generator> generator = std::make_shared<Generator>(nullptr);
    remote::Server service{generator};
    remote::Network server, client;
    std::shared_ptr<QObject> context = std::make_shared<QObject>();
    QString measurementId;
    QString reports = QDir(state.path()).filePath("reports");
    QSemaphore gate;
    std::atomic<QThread*> stagingThread{nullptr};
    std::atomic<int> stagingStarted{0};
    QJsonObject response;
    int replies = 0;
    int failures = 0;

    bool open()
    {
        QString error;
        if (!state.isValid() ||
            !remote::Identity::loadOrCreate(QDir(state.path()).filePath("identity"), certificate, key, error))
            return false;
        code = remote::Identity::createPairingCode(certificate);
        if (!remote::Identity::parsePairingCode(code, pairing) || !workspace.initialize() ||
            !workspace.createJob("Report host", "custom"))
            return false;
        const auto jobId = testsupport::jobJson(workspace).first().toMap().value("id").toString();
        if (!workspace.addPoint(jobId, "Point", QUuid::createUuid().toString(QUuid::WithoutBraces),
                                {{"microphone", "Mic"}, {"interface", "Input"}, {"calibrator", "Calibrator"}}) ||
            !workspace.prepareMeasurement(jobId, "Report host measurement", "Operator"))
            return false;
        measurementId = testsupport::measurementJson(workspace).first().toMap().value("id").toString();
        auto sources = std::make_shared<SourceList>(nullptr, false);
        service.setSourceList(sources);
        attachHostCommands(service, &workspace, &worker, sources, generator);
        service.setWorkspaceServices(&workspace, &worker);
        service.setReportStorageDirectory(reports);
        server.setTcpCallback([this](const QHostAddress&& address, const QByteArray&& data) {
            return service.tcpCallback(std::move(address), std::move(data));
        });
        client.setPeerCredentials(pairing.fingerprint, pairing.secret);
        return server.configureServer(certificate, key, pairing.secret, 0) && server.startTCPServer();
    }

    void hold()
    {
        workspace.setExportStagingHook([this]() {
            stagingThread = QThread::currentThread();
            ++stagingStarted;
            gate.acquire();
        });
    }
    void release() { gate.release(); }

    QJsonObject beginRequest() const
    {
        return {{"protocolVersion", remote::PROTOCOL_VERSION},
                {"message", "reportBegin"},
                {"measurementId", measurementId},
                {"recorded", false},
                {"language", "en"}};
    }
    static QJsonObject transferRequest(const QString& message, const QString& transferId)
    {
        return {{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", message}, {"transferId", transferId}};
    }

    // Sends one request through the paired network; false when no reply arrived.
    bool ask(const QJsonObject& request, int timeoutMs = 10000)
    {
        const int before = replies + failures;
        remote::Network::responseErrorCallbacks callbacks{context,
                                                          [this](const QByteArray& data) {
                                                              response = QJsonDocument::fromJson(data).object();
                                                              ++replies;
                                                          },
                                                          [this]() { ++failures; }};
        client.sendTCP(QJsonDocument(request).toJson(QJsonDocument::Compact), QStringLiteral("127.0.0.1"),
                       server.port(), callbacks);
        QElapsedTimer timer;
        timer.start();
        while (replies + failures == before && timer.elapsed() < timeoutMs)
            QTest::qWait(5);
        return replies + failures > before && failures == 0;
    }

    // Polls reportStatus until the transfer leaves the pending state.
    bool settle(const QString& transferId, int timeoutMs = 20000)
    {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < timeoutMs) {
            if (!ask(transferRequest("reportStatus", transferId)))
                return false;
            if (response.value("state").toString() != "pending")
                return true;
            QTest::qWait(20);
        }
        return false;
    }

    // The report exports recorded in the host's journal; -1 when it cannot be read.
    int journaledReports() const
    {
        const auto connection = QUuid::createUuid().toString();
        int count = -1;
        {
            auto database = QSqlDatabase::addDatabase("QSQLITE", connection);
            database.setDatabaseName(QDir(state.path()).filePath("workspace.sqlite"));
            QSqlQuery query(database);
            if (database.open() && query.exec("SELECT COUNT(*) FROM events WHERE kind='measurement-report-exported'") &&
                query.next())
                count = query.value(0).toInt();
        }
        QSqlDatabase::removeDatabase(connection);
        return count;
    }

    // The folders left in the host's report storage, published or hidden staging folders alike.
    QStringList storedFolders() const
    {
        return QDir(reports).entryList(QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot, QDir::Name);
    }
};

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
    void workspaceSnapshotTransportsRecordingImportStatus();
    void pairedObserverReadsServerWorkspaceAndCannotDelete();
    void generatorRequiresSeparateGrantAndReportsPending();
    void remoteLiveLeqPreservesUnavailableAndSilentValues();
    void remoteTimelinePreservesSamplesAndWeightings();
    void remoteDelayUsesSourceSamplesAndRate();
    void checkCaptureOwnershipIsBounded();
    void locationCaptureUsesHostCommands();
    void recordingContinuesAcrossNetworkLoss();
    void reportRejectsCorruptAndOversizedChunks();
    void reportExportRunsOnTheLowPriorityPoolAndKeepsTheHostResponsive();
    void reportTransferIsPolledDownloadedAndReleased();
    void reportFailureAndBusyAreReported();
    void reportTransfersExpireWithoutLeaking();
    void unpairedPeerCannotPollReportStatus();
    void clientPollsCancelsAndGivesUp();
    void proxyImmediateFailuresAreQueued();
    void hostCommandsUseOneImplementation();
    void hostProxyCompletesLocalAndRemoteCommands();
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
    server.setTcpCallback([&](const QHostAddress&&, const QByteArray&& data) {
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
    auto compressed = qCompress(QByteArray(remote::TCPReceiver::MAX_FRAME_SIZE + 1, 'x'));
    QVERIFY(compressed.size() < remote::TCPReceiver::MAX_FRAME_SIZE);
    compressed[0] = compressed[1] = compressed[2] = 0;
    compressed[3] = 1;
    const auto header = remote::TCPReceiver::makeHeader(compressed);
    QCOMPARE(client.write(header.data(), header.size()), qint64(header.size()));
    QCOMPARE(client.write(compressed), qint64(compressed.size()));
    QTRY_COMPARE_WITH_TIMEOUT(client.state(), QAbstractSocket::UnconnectedState, 10000);
    QCOMPARE(calls, 0);
}

void RemoteIdentityTest::workspaceSnapshotTransportsRecordingImportStatus()
{
    workspace::RecordingImportStatus failed;
    failed.measurementId = QStringLiteral("measurement-id");
    failed.state = QStringLiteral("failed");
    failed.error = QStringLiteral("Archive verification failed.");
    workspace::RecordingImports imports;
    imports.entries.append(failed);
    imports.count = static_cast<int>(imports.entries.size());

    remote::WorkspaceSnapshot snapshot;
    snapshot.updateFromJson({{"protocolVersion", remote::PROTOCOL_VERSION}, {"recordingImports", imports.toJson()}});
    const auto status = snapshot.recordingImports().forMeasurement("measurement-id");
    QCOMPARE(status.stateValue(), RecordingImportState::Failed);
    QCOMPARE(status.error, QStringLiteral("Archive verification failed."));
}

void RemoteIdentityTest::persistentPairingRestartAndRevocation()
{
    QTemporaryDir state(QDir(QCoreApplication::applicationDirPath()).filePath("remote-pairing-XXXXXX"));
    QVERIFY(state.isValid());
    const auto identity = QDir(state.path()).filePath("server");
    const auto clientStore = QDir(state.path()).filePath("client");
    workspace::Workspace workspace(QDir(state.path()).filePath("workspace.sqlite"));
    QVERIFY(workspace.initialize());
    worker::WorkerClient worker(QDir(state.path()).filePath("worker"), QString(), {});
    auto sources = std::make_shared<SourceList>(nullptr, false);
    remote::Server server({});
    server.setListenAddress(QHostAddress::LocalHost);
    server.setIdentityDirectory(identity);
    server.setListenPort(0);
    server.setSourceList(sources);
    attachHostCommands(server, &workspace, &worker, sources);
    server.setWorkspaceServices(&workspace, &worker);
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
        auto* peer = qobject_cast<remote::Client*>(client.hosts().first().value<QObject*>());
        QVERIFY(peer);
        QTRY_COMPARE_WITH_TIMEOUT(peer->connectionState(), QStringLiteral("connected"), 10000);
        const QFile saved(QDir(clientStore).filePath("client-pairings.json"));
        QVERIFY(saved.exists());
#ifdef Q_OS_WIN
        QVERIFY(remote::Identity::hasOwnerOnlyPermissions(saved.fileName()));
#else
        QVERIFY(!(saved.permissions() & (QFileDevice::ReadGroup | QFileDevice::ReadOther)));
#endif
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
    auto* peer = qobject_cast<remote::Client*>(client.hosts().first().value<QObject*>());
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
    peer = qobject_cast<remote::Client*>(client.hosts().first().value<QObject*>());
    QTRY_COMPARE_WITH_TIMEOUT(peer->connectionState(), QStringLiteral("connected"), 10000);
    server.stop();
    server.setListenPort(port);
    QVERIFY(server.start());
    QCOMPARE(server.pairingCode(), replacement);
    server.stop();
    remote::Server changedServer({});
    changedServer.setListenAddress(QHostAddress::LocalHost);
    changedServer.setIdentityDirectory(QDir(state.path()).filePath("changed-server"));
    changedServer.setListenPort(port);
    changedServer.setSourceList(sources);
    attachHostCommands(changedServer, &workspace, &worker, sources);
    changedServer.setWorkspaceServices(&workspace, &worker);
    QVERIFY(changedServer.start());
    client.disconnectHost(peer);
    client.reconnectHost(peer);
    QTRY_COMPARE_WITH_TIMEOUT(peer->connectionState(), QStringLiteral("stale"), 10000);
    client.addHost("127.0.0.1", port, changedServer.pairingCode());
    QVERIFY(client.lastError().contains("Forget"));
    client.removeHost(peer);
    client.addHost("127.0.0.1", port, changedServer.pairingCode());
    peer = qobject_cast<remote::Client*>(client.hosts().first().value<QObject*>());
    QTRY_COMPARE_WITH_TIMEOUT(peer->connectionState(), QStringLiteral("connected"), 10000);
}

void RemoteIdentityTest::generatorRequiresSeparateGrantAndReportsPending()
{
    QTemporaryDir state(QDir(QCoreApplication::applicationDirPath()).filePath("remote-generator-XXXXXX"));
    QVERIFY(state.isValid());
    QSslCertificate certificate;
    QSslKey privateKey;
    QString error;
    QVERIFY2(remote::Identity::loadOrCreate(QDir(state.path()).filePath("identity"), certificate, privateKey, error),
             qPrintable(error));
    remote::PairingCode pairing;
    QVERIFY(remote::Identity::parsePairingCode(remote::Identity::createPairingCode(certificate), pairing));
    workspace::Workspace workspace(QDir(state.path()).filePath("workspace.sqlite"));
    QVERIFY(workspace.initialize());
    const auto workerDirectory = QDir(state.path()).filePath("worker");
    worker::WorkerServer workerServer(workerDirectory);
    QCOMPARE(workerServer.start(), worker::WorkerServer::StartResult::Started);
    worker::WorkerClient worker(workerDirectory, QString(), {});
    worker.connectToWorker(false);
    QTRY_COMPARE_WITH_TIMEOUT(worker.connectionState(), QStringLiteral("ready"), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(worker.statusSnapshot().hasActiveMeasurements, 10000);
    auto generator = std::make_shared<Generator>(nullptr);
    remote::Server service(generator);
    auto sources = std::make_shared<SourceList>(nullptr, false);
    auto inputSource = std::make_shared<InputSource>(nullptr, false);
    sources->appendItem(Shared::Source(inputSource));
    auto stored = std::make_shared<Stored>();
    sources->appendItem(Shared::Source(stored));
    auto filter = std::make_shared<FilterSource>();
    auto composite = std::make_shared<Union>();
    auto otherComposite = std::make_shared<Union>();
    auto window = std::make_shared<Windowing>();
    auto standard = std::make_shared<StandardLine>();
    auto equalizer = std::make_shared<Source::Equalizer>();
    equalizer->setSize(1);
    for (const auto& item : {Shared::Source(filter), Shared::Source(composite), Shared::Source(otherComposite),
                             Shared::Source(window), Shared::Source(standard), Shared::Source(equalizer)})
        sources->appendItem(item);
    service.setSourceList(sources);
    const auto hostOutputId = generator->deviceId();
    audio::DeviceInfo output(hostOutputId, "synthetic");
    output.setName("Host output");
    output.setOutputChannels({"Left", "Right"});
    audio::DeviceInfo input(inputSource->deviceId(), "synthetic");
    input.setName("Host input");
    input.setInputChannels({"Mic", "Reference"});
    auto* commands = attachHostCommands(service, &workspace, &worker, sources, generator);
    commands->setDeviceListProvider([output, input] { return audio::DeviceInfo::List{output, input}; });
    service.setWorkspaceServices(&workspace, &worker);
    remote::Network server, client;
    QVERIFY(server.configureServer(certificate, privateKey, pairing.secret, 0));
    server.setTcpCallback([&service](const QHostAddress&& address, const QByteArray&& data) {
        return service.tcpCallback(std::move(address), std::move(data));
    });
    QVERIFY(server.startTCPServer());
    client.setPeerCredentials(pairing.fingerprint, pairing.secret);
    auto context = std::make_shared<QObject>();
    QJsonObject response;
    int replies = 0;
    auto request = [&](QJsonObject arguments, const QString& operation = "setGenerator") {
        const QJsonObject message{{"protocolVersion", remote::PROTOCOL_VERSION},
                                  {"message", "command"},
                                  {"commandId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                                  {"operation", operation},
                                  {"arguments", arguments}};
        remote::Network::responseErrorCallbacks callbacks{context,
                                                          [&](const QByteArray& data) {
                                                              response = QJsonDocument::fromJson(data).object();
                                                              ++replies;
                                                          },
                                                          []() {}};
        client.sendTCP(QJsonDocument(message).toJson(QJsonDocument::Compact), QStringLiteral("127.0.0.1"),
                       server.port(), callbacks);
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
    const auto sourceId = inputSource->uuid().toString(QUuid::WithoutBraces);
    request({{"sourceId", sourceId}, {"field", "gain"}, {"value", 12}, {"confirmed", true}}, "setSource");
    QTRY_COMPARE_WITH_TIMEOUT(replies, 19, 10000);
    QCOMPARE(response.value("state").toString(), "completed");
    QCOMPARE(inputSource->gain(), 12.f);
    request({{"sourceId", sourceId}, {"field", "gain"}, {"value", 91}, {"confirmed", true}}, "setSource");
    QTRY_COMPARE_WITH_TIMEOUT(replies, 20, 10000);
    QCOMPARE(response.value("state").toString(), "rejected");
    request({{"sourceId", sourceId}, {"field", "loadCalibrationFile"}, {"value", "/client/file"}, {"confirmed", true}},
            "setSource");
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
    auto sourceCommand = [&](const auto& item, const QString& field, const QJsonValue& value, const QString& expected,
                             int bandIndex = -1) {
        QJsonObject args{{"sourceId", item->uuid().toString(QUuid::WithoutBraces)},
                         {"field", field},
                         {"value", value},
                         {"confirmed", true}};
        if (bandIndex >= 0)
            args.insert("bandIndex", bandIndex);
        const auto expectedReplies = replies + 1;
        request(args, "setSource");
        QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
        QCOMPARE(response.value("state").toString(), expected);
    };
    sourceCommand(filter, "cornerFrequency", 1234, "completed");
    QCOMPARE(filter->cornerFrequency(), 1234.f);
    sourceCommand(filter, "cornerFrequency", -1, "rejected");
    const auto storedSourceCount = sources->size();
    sourceCommand(filter, "store", QJsonValue(QJsonValue::Null), "completed");
    QCOMPARE(sources->size(), storedSourceCount + 1);
    sourceCommand(composite, "input", QJsonObject{{"index", 0}, {"sourceId", sourceId}}, "completed");
    QCOMPARE(composite->getSource(0), Shared::Source(inputSource));
    sourceCommand(composite, "input",
                  QJsonObject{{"index", 0}, {"sourceId", composite->uuid().toString(QUuid::WithoutBraces)}},
                  "rejected");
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
    QCOMPARE(composite->getSource(0), Shared::Source(inputSource));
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
    QCOMPARE(composite->getSource(0), Shared::Source(inputSource));
    auto oversizedGraph = std::make_shared<Union>();
    oversizedGraph->setCount(8192);
    sources->appendItem(Shared::Source(oversizedGraph));
    sourceCommand(window, "input", oversizedGraph->uuid().toString(QUuid::WithoutBraces), "rejected");
    QCOMPARE(window->source(), Shared::Source(otherComposite));
    sources->removeItem(Shared::Source(oversizedGraph));
    sourceCommand(composite, "input",
                  QJsonObject{{"index", 1}, {"sourceId", equalizer->uuid().toString(QUuid::WithoutBraces)}},
                  "completed");
    QCOMPARE(composite->getSource(1), Shared::Source(equalizer));
    sourceCommand(window, "input", QUuid::createUuid().toString(QUuid::WithoutBraces), "rejected");
    sourceCommand(window, "input", sourceId, "completed");
    QCOMPARE(window->source(), Shared::Source(inputSource));
    sourceCommand(standard, "loudness", 60, "completed");
    QCOMPARE(standard->loudness(), 60.f);
    sourceCommand(equalizer, "size", 2, "completed");
    QCOMPARE(equalizer->size(), 2u);
    sourceCommand(equalizer, "cornerFrequency", 2345, "completed", 1);
    QCOMPARE(std::dynamic_pointer_cast<FilterSource>(equalizer->sourceList()->get_ref(1))->cornerFrequency(), 2345.f);
    sourceCommand(equalizer, "cornerFrequency", 2345, "rejected", 2);
    sourceCommand(equalizer, "store", QJsonValue(QJsonValue::Null), "rejected", 0);
    const auto snapshotReplies = replies + 1;
    remote::Network::responseErrorCallbacks snapshotCallbacks{context,
                                                              [&](const QByteArray& data) {
                                                                  response = QJsonDocument::fromJson(data).object();
                                                                  ++replies;
                                                              },
                                                              []() {}};
    client.sendTCP(
        QJsonDocument(QJsonObject{{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", "workspaceSnapshot"}})
            .toJson(QJsonDocument::Compact),
        QStringLiteral("127.0.0.1"), server.port(), snapshotCallbacks);
    QTRY_COMPARE_WITH_TIMEOUT(replies, snapshotReplies, 10000);
    QSet<QString> kinds;
    for (const auto& entry : response.value("analysisSources").toArray()) {
        const auto description = entry.toObject();
        kinds.insert(description.value("kind").toString());
        if (description.value("kind") == "equalizer") {
            const auto bands = description.value("bands").toArray();
            QCOMPARE(bands.size(), 2);
            QCOMPARE(bands.at(1).toObject().value("cornerFrequency").toDouble(), 2345.);
        }
    }
    for (const auto& kind : {"input", "stored", "filter", "union", "windowing", "standard", "equalizer"})
        QVERIFY2(kinds.contains(kind), kind);

    service.setIdentityDirectory(QDir(state.path()).filePath("client-command-server"));
    service.setListenAddress(QHostAddress::LocalHost);
    service.setListenPort(0);
    QVERIFY2(service.start(), qPrintable(service.lastError()));
    {
        remote::Client manager(nullptr);
        manager.setDiscoveryEnabled(false);
        auto clientSources = std::make_shared<SourceList>(nullptr, false);
        manager.setSourceList(clientSources);
        manager.addHost("127.0.0.1", service.listenPort(), service.pairingCode());
        auto* host = qobject_cast<remote::Client*>(manager.hosts().first().value<QObject*>());
        QVERIFY(host);
        QTRY_VERIFY2_WITH_TIMEOUT(host->connectionState() == QStringLiteral("connected"), qPrintable(host->lastError()),
                                  10000);
        QTRY_VERIFY_WITH_TIMEOUT(host->workspaceSnapshotView()->controlEnabled(), 10000);
        const auto findRemoteInput = [&]() {
            for (const auto& source : *clientSources) {
                const auto item = std::dynamic_pointer_cast<remote::InputItem>(source);
                if (item && item->sourceId() == inputSource->uuid())
                    return item;
            }
            return std::shared_ptr<remote::InputItem>{};
        };
        QTRY_VERIFY_WITH_TIMEOUT(findRemoteInput(), 10000);
        auto* remoteInput = findRemoteInput().get();
        QVERIFY(remoteInput);

        QSignalSpy commandReplies(host, &remote::Client::commandFinished);
        remoteInput->resetAverage();
        QTRY_COMPARE_WITH_TIMEOUT(commandReplies.count(), 1, 10000);
        QCOMPARE(commandReplies.first().at(1).toMap().value("state").toString(), QStringLiteral("completed"));

        const auto sourceCount = sources->size();
        QVERIFY(!remoteInput->store());
        QTRY_COMPARE_WITH_TIMEOUT(commandReplies.count(), 2, 10000);
        QCOMPARE(commandReplies.at(1).at(1).toMap().value("state").toString(), QStringLiteral("completed"));
        QTRY_COMPARE_WITH_TIMEOUT(sources->size(), static_cast<qsizetype>(sourceCount + 1), 10000);

        remoteInput->applyAutoGain(94 - 140);
        QTRY_COMPARE_WITH_TIMEOUT(commandReplies.count(), 3, 10000);
        const auto autoGainReply = commandReplies.at(2).at(1).toMap();
        QCOMPARE(autoGainReply.value("state").toString(), QStringLiteral("rejected"));
        QVERIFY(autoGainReply.value("error").toString().contains("settle"));
        QVERIFY(inputSource->configurationError().contains("settle"));
    }

    QVERIFY(workspace.createJob("Frozen source", "custom"));
    const auto job = testsupport::jobJson(workspace).first().toMap().value("id").toString();
    QVERIFY(workspace.addPoint(job, "Point", sourceId,
                               {{"microphone", "Mic"},
                                {"interface", "Input"},
                                {"calibrator", "Calibrator"},
                                {"sourceSnapshot", inputSource->toJSON()}}));
    QVERIFY(workspace.prepareMeasurement(job, "Frozen", "Operator"));
    request({{"sourceId", sourceId}, {"field", "gain"}, {"value", 13}, {"confirmed", true}}, "setSource");
    QTRY_COMPARE_WITH_TIMEOUT(replies, snapshotReplies + 1, 10000);
    QCOMPARE(response.value("state").toString(), "rejected");
    QCOMPARE(inputSource->gain(), 12.f);
    service.setControlEnabled(false);
    QVERIFY(!service.generatorEnable());
}

void RemoteIdentityTest::initTestCase()
{
    QVERIFY(appfonts::install());
    testisolation::isolateAppData(testisolation::uniqueName("RemoteTests"));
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
    QTemporaryDir state(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("remote-state-XXXXXX")));
    QVERIFY(state.isValid());
    const auto identityPath = QDir(state.path()).filePath(QStringLiteral("identity"));

    QSslCertificate certificate;
    QSslKey privateKey;
    QString error;
    QVERIFY2(remote::Identity::loadOrCreate(identityPath, certificate, privateKey, error), qPrintable(error));
    QVERIFY(!certificate.isNull());
    QVERIFY(!privateKey.isNull());

    QFile keyFile(QDir(identityPath).filePath(QStringLiteral("remote-identity-key.pem")));
    QVERIFY(keyFile.open(QIODevice::ReadOnly));
#ifdef Q_OS_WIN
    QVERIFY(remote::Identity::hasOwnerOnlyPermissions(keyFile.fileName()));
#else
    QVERIFY(!(keyFile.permissions() & (QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup |
                                       QFileDevice::ReadOther | QFileDevice::WriteOther | QFileDevice::ExeOther)));
#endif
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
    QVERIFY2(remote::Identity::loadOrCreate(identityPath, reloadedCertificate, reloadedKey, error), qPrintable(error));
    QCOMPARE(remote::Identity::fingerprint(reloadedCertificate), remote::Identity::fingerprint(certificate));
}

void RemoteIdentityTest::tlsPeerPinAcceptsOnlyThePairedCertificate()
{
    QTemporaryDir state(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("remote-tls-XXXXXX")));
    QVERIFY(state.isValid());

    QSslCertificate certificate;
    QSslKey privateKey;
    QString error;
    QVERIFY2(remote::Identity::loadOrCreate(state.path(), certificate, privateKey, error), qPrintable(error));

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

    std::unique_ptr<QSslSocket> peer(qobject_cast<QSslSocket*>(server.nextPendingConnection()));
    QVERIFY(peer);
    const auto pin = certificate.digest(QCryptographicHash::Sha256);
    QVERIFY(remote::Identity::matchesFingerprint(client.peerCertificate(), pin));
    QByteArray wrongPin = pin;
    wrongPin[0] ^= 0x01;
    QVERIFY(!remote::Identity::matchesFingerprint(client.peerCertificate(), wrongPin));

    QByteArray received;
    connect(peer.get(), &QSslSocket::readyRead, peer.get(), [&]() { received += peer->readAll(); });
    QCOMPARE(client.write("authenticated TLS"), qint64(17));
    QVERIFY(client.waitForBytesWritten());
    QTRY_COMPARE_WITH_TIMEOUT(received, QByteArray("authenticated TLS"), 10000);
}

void RemoteIdentityTest::networkRequiresPinnedPeerAndSecret()
{
    QTemporaryDir state(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("remote-network-XXXXXX")));
    QVERIFY(state.isValid());
    QSslCertificate certificate;
    QSslKey privateKey;
    QString error;
    QVERIFY2(remote::Identity::loadOrCreate(state.path(), certificate, privateKey, error), qPrintable(error));
    remote::PairingCode pairing;
    const auto pairingCode = remote::Identity::createPairingCode(certificate);
    QVERIFY(remote::Identity::parsePairingCode(pairingCode, pairing));

    remote::Network server, client;
    QVERIFY(server.configureServer(certificate, privateKey, pairing.secret, 0));
    QVERIFY(server.startTCPServer());
    QVERIFY(server.port() != 0);
    int calls = 0;
    server.setTcpCallback([&](const QHostAddress&&, const QByteArray&& data) {
        ++calls;
        return data;
    });
    auto context = std::make_shared<QObject>();
    int successes = 0, failures = 0;
    auto send = [&]() {
        remote::Network::responseErrorCallbacks callbacks{
            context,
            [&](const QByteArray& response) {
                QCOMPARE(QJsonDocument::fromJson(response).object().value("message").toString(),
                         QStringLiteral("hello"));
                ++successes;
            },
            [&]() { ++failures; }};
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
    workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
    worker::WorkerClient worker(directory.filePath("worker"), {}, {});
    remote::Server unavailable({});
    unavailable.setSourceList(std::make_shared<SourceList>(nullptr, false));
    unavailable.setControlEnabled(true);
    unavailable.setWorkspaceServices(&workspace, &worker);
    const auto unavailableReply = QJsonDocument::fromJson(unavailable.tcpCallback(
        QHostAddress(QHostAddress::LocalHost),
        QJsonDocument(QJsonObject{{"protocolVersion", remote::PROTOCOL_VERSION},
                                  {"message", "command"},
                                  {"commandId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                                  {"operation", "renameJob"},
                                  {"arguments", QJsonObject{}}})
            .toJson(QJsonDocument::Compact)));
    QCOMPARE(unavailableReply.object().value("state").toString(), QStringLiteral("unavailable"));
    remote::Server service({});
    auto sources = std::make_shared<SourceList>(nullptr, false);
    service.setSourceList(sources);
    auto* commands = attachHostCommands(service, &workspace, &worker, sources);
    service.setWorkspaceServices(&workspace, &worker);
    commands->setDeviceListProvider([] { return audio::DeviceInfo::List{}; });
    const auto request =
        QJsonDocument(QJsonObject{{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", "workspaceSnapshot"}})
            .toJson(QJsonDocument::Compact);
    const auto snapshot = [&]() {
        return QJsonDocument::fromJson(service.tcpCallback(QHostAddress(QHostAddress::LocalHost), QByteArray(request)))
            .object();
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
    QVERIFY(snapshot().value("jobs").toArray().isEmpty());
}

void RemoteIdentityTest::pairedObserverReadsServerWorkspaceAndCannotDelete()
{
    QTemporaryDir state(
        QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("remote-workspace-XXXXXX")));
    QVERIFY(state.isValid());
    QSslCertificate certificate;
    QSslKey privateKey;
    QString error;
    QVERIFY2(remote::Identity::loadOrCreate(QDir(state.path()).filePath("identity"), certificate, privateKey, error),
             qPrintable(error));
    remote::PairingCode pairing;
    const auto pairingCode = remote::Identity::createPairingCode(certificate);
    QVERIFY(remote::Identity::parsePairingCode(pairingCode, pairing));

    workspace::Workspace workspace(QDir(state.path()).filePath("workspace.sqlite"));
    QVERIFY(workspace.initialize());
    QVERIFY(workspace.createJob("Paired observer test", "custom"));
    const auto jobId = testsupport::jobJson(workspace).first().toMap().value("id").toString();
    const auto sourceId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QVERIFY(workspace.addPoint(jobId, "Point", sourceId,
                               {{"microphone", "Mic"}, {"interface", "Input"}, {"calibrator", "Calibrator"}}));
    QVERIFY(workspace.prepareMeasurement(jobId, "Remote report", "Operator"));
    const auto measurementId = testsupport::measurementJson(workspace).first().toMap().value("id").toString();
    worker::WorkerClient worker(QDir(state.path()).filePath("worker"), QString(), {});
    auto generatorFixture = std::make_shared<Generator>(nullptr);
    remote::Server service(generatorFixture);
    auto sources = std::make_shared<SourceList>(nullptr, false);
    auto source = std::make_shared<TestRemoteSource>();
    sources->appendItem(Shared::Source(source));
    auto inputSource = std::make_shared<InputSource>(nullptr, false);
    sources->appendItem(Shared::Source(inputSource));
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
    service.setSourceList(sources);
    auto* commands = attachHostCommands(service, &workspace, &worker, sources, generatorFixture);
    commands->setDeviceListProvider([outputFixture] { return audio::DeviceInfo::List{outputFixture}; });
    service.setWorkspaceServices(&workspace, &worker);
    service.setReportStorageDirectory(QDir(state.path()).filePath("reports"));
    remote::Network server, client;
    QVERIFY(server.configureServer(certificate, privateKey, pairing.secret, 0));
    server.setTcpCallback([&service](const QHostAddress&& address, const QByteArray&& data) {
        return service.tcpCallback(std::move(address), std::move(data));
    });
    QVERIFY(server.startTCPServer());
    client.setPeerCredentials(pairing.fingerprint, pairing.secret);

    auto context = std::make_shared<QObject>();
    QJsonObject response;
    int replies = 0, failures = 0;
    auto request = [&](const QJsonObject& object) {
        remote::Network::responseErrorCallbacks callbacks{context,
                                                          [&](const QByteArray& data) {
                                                              response = QJsonDocument::fromJson(data).object();
                                                              ++replies;
                                                          },
                                                          [&]() { ++failures; }};
        client.sendTCP(QJsonDocument(object).toJson(QJsonDocument::Compact), QStringLiteral("127.0.0.1"), server.port(),
                       callbacks);
    };
    request({{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", "workspaceSnapshot"}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, 1, 10000);
    QCOMPARE(response.value("message").toString(), QStringLiteral("workspaceSnapshot"));
    QVERIFY(response.value("profileTemplatesAvailable").toBool());
    QCOMPARE(response.value("metricCatalog").toArray(), assessment::metricCatalog());
    QCOMPARE(response.value("jobs").toArray().size(), 1);
    QCOMPARE(response.value("jobs").toArray().first().toObject().value("name").toString(),
             QStringLiteral("Paired observer test"));
    QCOMPARE(response.value("reportLayouts").toArray(), workspace.reportLayoutDetails());
    QCOMPARE(response.value("reportLayouts").toArray().first().toObject().value("id").toString(), QString("default"));

    request({{"protocolVersion", remote::PROTOCOL_VERSION},
             {"message", "requestData"},
             {"uuid", source->uuid().toString()}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, 2, 10000);
    QCOMPARE(response.value("message").toString(), QStringLiteral("sourceData"));
    const auto bin = response.value("ftdata").toArray().first().toArray();
    QCOMPARE(bin.at(0).toDouble(), 1000.0);
    QCOMPARE(bin.at(5).toDouble(), 4.0);
    QCOMPARE(bin.at(6).toDouble(), 0.25);

    request({{"protocolVersion", remote::PROTOCOL_VERSION},
             {"message", "command"},
             {"data", QJsonObject{{"name", "deleteMeasurement"}}}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, 3, 10000);
    QCOMPARE(response.value("message").toString(), QStringLiteral("commandResult"));
    QCOMPARE(response.value("state").toString(), QStringLiteral("denied"));
    QCOMPARE(testsupport::jobJson(workspace).size(), 1);
    const auto commandId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QJsonObject command{{"protocolVersion", remote::PROTOCOL_VERSION},
                              {"message", "command"},
                              {"commandId", commandId},
                              {"operation", "createJob"},
                              {"arguments", QJsonObject{{"name", "Remote job"}, {"profileId", "custom"}}}};
    request(command);
    QTRY_COMPARE_WITH_TIMEOUT(replies, 4, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("denied"));
    QCOMPARE(testsupport::jobJson(workspace).size(), 1);
    service.setControlEnabled(true);
    request(command);
    QTRY_COMPARE_WITH_TIMEOUT(replies, 5, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("completed"));
    QCOMPARE(testsupport::jobJson(workspace).size(), 2);
    request(command);
    QTRY_COMPARE_WITH_TIMEOUT(replies, 6, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("completed"));
    QCOMPARE(testsupport::jobJson(workspace).size(), 2);
    auto reused = command;
    reused["operation"] = "deleteMeasurement";
    request(reused);
    QTRY_COMPARE_WITH_TIMEOUT(replies, 7, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("rejected"));
    reused["commandId"] = QUuid::createUuid().toString(QUuid::WithoutBraces);
    request(reused);
    QTRY_COMPARE_WITH_TIMEOUT(replies, 8, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("denied"));
    QCOMPARE(testsupport::jobJson(workspace).size(), 2);

    request({{"protocolVersion", remote::PROTOCOL_VERSION},
             {"message", "reportBegin"},
             {"measurementId", measurementId},
             {"recorded", false},
             {"language", "en"}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, 9, 10000);
    QCOMPARE(response.value("message").toString(), QStringLiteral("reportBegin"));
    QCOMPARE(response.value("state").toString(), QStringLiteral("pending"));
    const auto transfer = response.value("transferId").toString();
    QVERIFY(!QUuid(transfer).isNull());
    QVERIFY(!response.contains("files"));
    QJsonArray files;
    int statusReplies = 9;
    while (files.isEmpty()) {
        request({{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", "reportStatus"}, {"transferId", transfer}});
        ++statusReplies;
        QTRY_COMPARE_WITH_TIMEOUT(replies, statusReplies, 10000);
        QCOMPARE(response.value("message").toString(), QStringLiteral("reportStatus"));
        const auto transferState = response.value("state").toString();
        QVERIFY2(transferState == "pending" || transferState == "ready", qPrintable(transferState));
        if (transferState == "ready")
            files = response.value("files").toArray();
        else
            QTest::qWait(50);
    }
    QCOMPARE(files.size(), 3);
    request({{"protocolVersion", remote::PROTOCOL_VERSION},
             {"message", "reportChunk"},
             {"transferId", transfer},
             {"name", "../workspace.sqlite"},
             {"offset", 0}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, statusReplies + 1, 10000);
    QCOMPARE(response.value("message").toString(), QStringLiteral("error"));
    int expectedReplies = statusReplies + 1;
    request({{"protocolVersion", remote::PROTOCOL_VERSION},
             {"message", "reportChunk"},
             {"transferId", transfer},
             {"name", "event-audio/event-example.wav"},
             {"offset", 0}});
    ++expectedReplies;
    QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
    QCOMPARE(response.value("message").toString(), QStringLiteral("error"));
    for (const auto& value : files) {
        const auto info = value.toObject();
        const auto size = qint64(info.value("size").toDouble());
        QVERIFY(size > 0 && size <= 16 * 1024 * 1024);
        QCryptographicHash hash(QCryptographicHash::Sha256);
        qint64 offset = 0;
        while (offset < size) {
            request({{"protocolVersion", remote::PROTOCOL_VERSION},
                     {"message", "reportChunk"},
                     {"transferId", transfer},
                     {"name", info.value("name")},
                     {"offset", double(offset)}});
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
    request({{"protocolVersion", remote::PROTOCOL_VERSION},
             {"message", "reportBegin"},
             {"measurementId", measurementId},
             {"recorded", false},
             {"language", "en"},
             {"includeEventAudio", true}});
    ++expectedReplies;
    QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
    QCOMPARE(response.value("message").toString(), QStringLiteral("error"));
    QVERIFY(response.value("string").toString().contains("only on the measurement host"));
    QCOMPARE(failures, 0);

    const auto frozenProfile = testsupport::measurementJson(workspace).first().toMap().value("profile").toMap();
    const auto profileCount = testsupport::profileJson(workspace).size();
    const auto sendPlanningCommand = [&](const QString& operation, const QJsonObject& arguments) {
        request({{"protocolVersion", remote::PROTOCOL_VERSION},
                 {"message", "command"},
                 {"commandId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                 {"operation", operation},
                 {"arguments", arguments}});
        ++expectedReplies;
    };
    service.setControlEnabled(false);
    sendPlanningCommand("renameJob", {{"jobId", jobId}, {"name", "Remote rename"}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
    QCOMPARE(response.value("state").toString(), "denied");
    QCOMPARE(testsupport::jobJson(workspace).first().toMap().value("name").toString(), QString("Paired observer test"));
    service.setControlEnabled(true);
    sendPlanningCommand("renameJob", {{"jobId", jobId}, {"name", ""}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
    QCOMPARE(response.value("state").toString(), "rejected");
    sendPlanningCommand("renameJob", {{"jobId", jobId}, {"name", "Remote rename"}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
    QCOMPARE(response.value("state").toString(), "completed");
    QCOMPARE(testsupport::jobJson(workspace).first().toMap().value("name").toString(), QString("Remote rename"));
    sendPlanningCommand("updateJobDetails", {{"jobId", jobId}, {"venue", "Remote hall"}, {"client", "Remote client"}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
    QCOMPARE(response.value("state").toString(), "completed");
    QCOMPARE(testsupport::jobJson(workspace).first().toMap().value("venue").toString(), QString("Remote hall"));
    QCOMPARE(testsupport::jobJson(workspace).first().toMap().value("client").toString(), QString("Remote client"));
    QCOMPARE(testsupport::measurementJson(workspace).first().toMap().value("profile").toMap(), frozenProfile);
    sendPlanningCommand(
        "saveProfile",
        {{"name", "Remote template"}, {"assessmentRules", QJsonArray{}}, {"rationale", ""}, {"profileId", 42}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
    QCOMPARE(response.value("state").toString(), "rejected");
    QCOMPARE(testsupport::profileJson(workspace).size(), profileCount);
    service.setControlEnabled(false);
    sendPlanningCommand("saveProfile",
                        {{"name", "Remote template"}, {"assessmentRules", QJsonArray{}}, {"rationale", ""}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
    QCOMPARE(response.value("state").toString(), "denied");
    service.setControlEnabled(true);
    sendPlanningCommand("saveProfile",
                        {{"name", "Remote template"}, {"assessmentRules", QJsonArray{}}, {"rationale", ""}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
    QCOMPARE(response.value("state").toString(), "completed");
    QCOMPARE(testsupport::profileJson(workspace).size(), profileCount + 1);
    const auto templateId = testsupport::profileJson(workspace).last().toMap().value("id").toString();
    sendPlanningCommand("updateJobProfile", {{"jobId", jobId}, {"profileId", templateId}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
    QCOMPARE(response.value("state").toString(), "completed");
    QCOMPARE(testsupport::jobJson(workspace).first().toMap().value("profile").toMap().value("templateId").toString(),
             templateId);
    QCOMPARE(testsupport::measurementJson(workspace).first().toMap().value("profile").toMap(), frozenProfile);
    sendPlanningCommand("deleteProfile", {{"profileId", templateId}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
    QCOMPARE(response.value("state").toString(), "completed");
    QCOMPARE(testsupport::profileJson(workspace).size(), profileCount);
    QCOMPARE(testsupport::jobJson(workspace).first().toMap().value("profile").toMap().value("templateId").toString(),
             templateId);
    for (const auto& operation : {QString("deleteJob"), QString("deleteMeasurement")}) {
        sendPlanningCommand(operation, {{"jobId", jobId}, {"measurementId", measurementId}});
        QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
        QCOMPARE(response.value("state").toString(), "denied");
        QCOMPARE(testsupport::jobJson(workspace).size(), 2);
        QCOMPARE(testsupport::measurementJson(workspace).size(), 1);
    }
    // Report layouts are listed to a remote client but changed and deleted only on the host.
    const auto layoutId = workspace.saveReportLayout(
        {{"schema", 1},
         {"name", "Remote layout"},
         {"sections", QJsonArray{QJsonObject{{"id", "integrity"}}, QJsonObject{{"id", "summary"}},
                                 QJsonObject{{"id", "metadata"}}}}});
    QVERIFY2(!layoutId.isEmpty(), qPrintable(workspace.lastError()));
    for (const auto& operation : {QString("deleteReportLayout"), QString("saveReportLayout")}) {
        sendPlanningCommand(operation, {{"layoutId", layoutId}, {"layout", QJsonObject{{"name", "Remote"}}}});
        QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
        QCOMPARE(response.value("state").toString(), "denied");
        QCOMPARE(workspace.reportLayouts().size(), 2);
        QCOMPARE(workspace.reportLayout(layoutId).value("name").toString(), QString("Remote layout"));
    }
    request({{"protocolVersion", remote::PROTOCOL_VERSION},
             {"message", "reportBegin"},
             {"measurementId", measurementId},
             {"recorded", false},
             {"language", "en"},
             {"layoutId", 7}});
    ++expectedReplies;
    QTRY_COMPARE_WITH_TIMEOUT(replies, expectedReplies, 10000);
    QCOMPARE(response.value("message").toString(), QStringLiteral("error"));
    QCOMPARE(failures, 0);

    remote::Client realClient(nullptr);
    realClient.setDiscoveryEnabled(false);
    realClient.setSourceList(std::make_shared<SourceList>(nullptr, false));
    realClient.connectHost("127.0.0.1", server.port(), pairingCode);
    QTRY_COMPARE_WITH_TIMEOUT(realClient.connectionState(), QStringLiteral("connected"), 10000);
    QSignalSpy exported(&realClient, &remote::Client::reportExportFinished);
    const auto output = QDir(state.path()).filePath("output");
    QVERIFY(QDir().mkpath(output));
    const auto requestId = realClient.exportReport(measurementId, QUrl::fromLocalFile(output), "en", false);
    QVERIFY(!requestId.isEmpty());
    QTRY_COMPARE_WITH_TIMEOUT(exported.size(), 1, 20000);
    const auto arguments = exported.takeFirst();
    QCOMPARE(arguments.at(0).toString(), requestId);
    const auto downloaded = arguments.at(1).toMap();
    QVERIFY2(downloaded.value("error").toString().isEmpty(), qPrintable(downloaded.value("error").toString()));
    const auto saved = downloaded.value("directory").toUrl().toLocalFile();
    QCOMPARE(exportedreport::folders(output), QStringList{QFileInfo(saved).fileName()});
    QVERIFY(!exportedreport::snapshotPath(saved).isEmpty());
    QCOMPARE(downloaded.value("pdf").toUrl().toLocalFile(), exportedreport::pdfPath(saved));
    QVERIFY(QFileInfo::exists(exportedreport::pdfPath(saved)));
    QVERIFY(QFileInfo::exists(QDir(saved).filePath("manifest.json")));
    const auto savedManifest = QJsonDocument::fromJson(exportedreport::readAll(QDir(saved).filePath("manifest.json")))
                                   .object()
                                   .value("rendering")
                                   .toObject();
    QCOMPARE(savedManifest.value("layoutId").toString(), QString("default"));

    // The host renders the chosen layout and records it in the manifest it sends.
    const auto layoutRequest =
        realClient.exportReport(measurementId, QUrl::fromLocalFile(output), "en", false, layoutId);
    QVERIFY(!layoutRequest.isEmpty());
    QTRY_COMPARE_WITH_TIMEOUT(exported.size(), 1, 20000);
    const auto layoutExport = exported.takeFirst().at(1).toMap();
    QVERIFY2(layoutExport.value("error").toString().isEmpty(), qPrintable(layoutExport.value("error").toString()));
    const auto layoutManifest =
        QJsonDocument::fromJson(
            exportedreport::readAll(
                QDir(layoutExport.value("directory").toUrl().toLocalFile()).filePath("manifest.json")))
            .object()
            .value("rendering")
            .toObject();
    QCOMPARE(layoutManifest.value("layoutId").toString(), layoutId);
    QCOMPARE(layoutManifest.value("layoutSha256").toString(),
             workspace.reportLayout(layoutId).value("sha256").toString());
    const auto missingLayout =
        realClient.exportReport(measurementId, QUrl::fromLocalFile(output), "en", false, "missing");
    QVERIFY(!missingLayout.isEmpty());
    QTRY_COMPARE_WITH_TIMEOUT(exported.size(), 1, 20000);
    QVERIFY(!exported.takeFirst().at(1).toMap().value("error").toString().isEmpty());
    QVERIFY(realClient.exportReport(measurementId, QUrl::fromLocalFile(output), "en", false, QString()).isEmpty());

    remote::Server otherService({});
    auto otherSources = std::make_shared<SourceList>(nullptr, false);
    otherSources->appendItem(Shared::Source(source));
    otherService.setSourceList(otherSources);
    attachHostCommands(otherService, &workspace, &worker, otherSources);
    otherService.setWorkspaceServices(&workspace, &worker);
    remote::Network otherServer;
    QSslCertificate otherCertificate;
    QSslKey otherKey;
    QVERIFY2(remote::Identity::loadOrCreate(QDir(state.path()).filePath("other-identity"), otherCertificate, otherKey,
                                            error),
             qPrintable(error));
    remote::PairingCode otherPairing;
    const auto otherCode = remote::Identity::createPairingCode(otherCertificate);
    QVERIFY(remote::Identity::parsePairingCode(otherCode, otherPairing));
    QVERIFY(otherServer.configureServer(otherCertificate, otherKey, otherPairing.secret, 0));
    otherServer.setTcpCallback([&otherService](const QHostAddress&& address, const QByteArray&& data) {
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
    auto* firstHost = qobject_cast<remote::Client*>(manager.hosts().at(0).value<QObject*>());
    auto* secondHost = qobject_cast<remote::Client*>(manager.hosts().at(1).value<QObject*>());
    QVERIFY(firstHost && secondHost);
    QTRY_COMPARE_WITH_TIMEOUT(firstHost->connectionState(), QStringLiteral("connected"), 10000);
    QTRY_COMPARE_WITH_TIMEOUT(secondHost->connectionState(), QStringLiteral("connected"), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(!firstHost->workspaceSnapshotView()->measurementObjects().isEmpty(), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(!secondHost->workspaceSnapshotView()->measurementObjects().isEmpty(), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(clientSources->size() >= 3, 10000);
    QList<std::shared_ptr<remote::Item>> reusedSourceItems;
    for (const auto& item : *clientSources) {
        const auto remoteItem = std::dynamic_pointer_cast<remote::Item>(item);
        if (remoteItem && remoteItem->sourceId() == source->uuid())
            reusedSourceItems.append(remoteItem);
    }
    QCOMPARE(reusedSourceItems.size(), 2);
    QVERIFY(reusedSourceItems[0]->serverId() != reusedSourceItems[1]->serverId());
    QVERIFY(reusedSourceItems[0]->uuid() != reusedSourceItems[1]->uuid());
    workspace::Workspace otherWorkspace(QDir(state.path()).filePath("other-workspace.sqlite"));
    QVERIFY(otherWorkspace.initialize());
    QVERIFY(otherWorkspace.createJob("Other host job", "custom"));
    const auto otherJob = testsupport::jobJson(otherWorkspace).first().toMap().value("id").toString();
    QVERIFY(otherWorkspace.addPoint(otherJob, "Other point", sourceId,
                                    {{"microphone", "Mic"}, {"interface", "Input"}, {"calibrator", "Calibrator"}}));
    QVERIFY(otherWorkspace.prepareMeasurement(otherJob, "Other host measurement", "Operator"));
    const auto otherMeasurement = testsupport::measurementJson(otherWorkspace).first().toMap().value("id").toString();
    QVERIFY(otherMeasurement != measurementId);
    attachHostCommands(otherService, &otherWorkspace, &worker, otherSources);
    otherService.setWorkspaceServices(&otherWorkspace, &worker);
    QTRY_COMPARE_WITH_TIMEOUT(secondHost->workspaceSnapshotView()->measurementObjects().first()->id(), otherMeasurement,
                              10000);

    workspace::Workspace localWorkspace(QDir(state.path()).filePath("local-workspace.sqlite"));
    QVERIFY(localWorkspace.initialize());
    QVERIFY(localWorkspace.createJob("Local job", "custom"));
    const auto localJob = testsupport::jobJson(localWorkspace).first().toMap().value("id").toString();
    QVERIFY(localWorkspace.addPoint(localJob, "Local point", sourceId,
                                    {{"microphone", "Mic"}, {"interface", "Input"}, {"calibrator", "Calibrator"}}));
    QVERIFY(localWorkspace.prepareMeasurement(localJob, "Local measurement", "Operator"));
    Settings settings("remote-main");
    Appearance appearance(&settings);
    AutoSaver autoSaver(settings.getGroup("autosaver"), clientSources);
    autoSaver.stop();
    QList<QQmlError> qmlWarnings;
    provideTestQmlServices();
    QQmlEngine engine;
    connect(&engine, &QQmlEngine::warnings, this,
            [&](const QList<QQmlError>& warnings) { qmlWarnings.append(warnings); });
    qmlservices::provide(&manager);
    qmlservices::provide(&service);
    qmlservices::provide(&localWorkspace);
    qmlservices::provide(&worker);
    provideTestHostCommands(&workspace, &worker);
    provideTestAppearance(false);
    qmlservices::provide(clientSources.get());

    qmlservices::provide(&settings);
    qmlservices::provide(generatorFixture.get());
    qmlservices::provide(TargetTrace::getInstance());
    qmlservices::provide(&autoSaver);
    QQmlComponent remotePane(&engine, "OpenForkMeasure.Remote", "RemoteProperties");
    QVERIFY2(remotePane.isReady(), qPrintable(remotePane.errorString()));
    QQuickWindow remotePanelWindow;
    std::unique_ptr<QObject> remoteView(remotePane.create());
    QVERIFY2(remoteView, qPrintable(remotePane.errorString()));
    QTRY_COMPARE(countVisual(qobject_cast<QQuickItem*>(remoteView.get()), "remoteHostRow"), 2);
    // The port field mirrors the server and is locked while it listens.
    auto* portField = remoteView->findChild<QObject*>("remoteServerPort");
    QVERIFY(portField);
    QCOMPARE(portField->property("value").toInt(), int(service.port()));
    QCOMPARE(portField->property("displayText").toString(), QString::number(service.port()));
    QCOMPARE(portField->property("enabled").toBool(), !service.active());
    auto* grant = remoteView->findChild<QObject*>("remoteControlGrant");
    QVERIFY(grant);
    QCOMPARE(grant->property("checked").toBool(), true);
    service.setControlEnabled(false);
    QTRY_COMPARE(grant->property("checked").toBool(), false);
    QTRY_COMPARE_WITH_TIMEOUT(firstHost->workspaceSnapshotView()->controlEnabled(), false, 10000);
    manager.selectHost(firstHost);
    auto* generatorToggle = remoteView->findChild<QObject*>("remoteGeneratorToggle");
    QVERIFY(generatorToggle);
    QVERIFY(!generatorToggle->property("enabled").toBool());
    auto* generatorDevice = remoteView->findChild<QObject*>("remoteGeneratorDevice");
    QVERIFY(generatorDevice && !generatorDevice->property("enabled").toBool());
    QTRY_VERIFY_WITH_TIMEOUT(!firstHost->workspaceSnapshotView()->generator().devices.isEmpty(), 10000);
    QTRY_COMPARE_WITH_TIMEOUT(firstHost->workspaceSnapshotView()->generator().devices.first().name,
                              QStringLiteral("Synthetic host output"), 10000);

    QQmlComponent windowComponent(&engine, "OpenForkMeasure.Measurements", "MeasurementsWindow");
    QVERIFY2(windowComponent.isReady(), qPrintable(windowComponent.errorString()));
    std::unique_ptr<QObject> firstWindow(windowComponent.createWithInitialProperties(
        {{"remoteHostContext", QVariant::fromValue(static_cast<QObject*>(firstHost))},
         {"remoteMeasurementId", measurementId}}));
    QVERIFY2(firstWindow, qPrintable(windowComponent.errorString()));
    std::unique_ptr<QObject> secondWindow(windowComponent.createWithInitialProperties(
        {{"remoteHostContext", QVariant::fromValue(static_cast<QObject*>(secondHost))},
         {"remoteMeasurementId", otherMeasurement}}));
    QVERIFY2(secondWindow, qPrintable(windowComponent.errorString()));
    QCOMPARE(firstWindow->property("remoteHostContext").value<QObject*>(), firstHost);
    QCOMPARE(secondWindow->property("remoteHostContext").value<QObject*>(), secondHost);
    QCOMPARE(secondWindow->property("remoteMeasurementId").toString(), otherMeasurement);
    manager.selectHost(firstHost);
    QCOMPARE(secondWindow->property("remoteHostContext").value<QObject*>(), secondHost);
    auto* firstQuickWindow = qobject_cast<QQuickWindow*>(firstWindow.get());
    auto* secondQuickWindow = qobject_cast<QQuickWindow*>(secondWindow.get());
    QVERIFY(firstQuickWindow && secondQuickWindow);
    firstQuickWindow->show();
    secondQuickWindow->show();
    QTRY_COMPARE(firstWindow->property("page").toInt(), static_cast<int>(MeasurementPage::Summary));
    QTRY_COMPARE(secondWindow->property("page").toInt(), static_cast<int>(MeasurementPage::Summary));
    QTRY_VERIFY_WITH_TIMEOUT(countVisual(firstQuickWindow->contentItem(), "remoteMeasurementCard") > 0, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(countVisual(secondQuickWindow->contentItem(), "remoteMeasurementCard") > 0, 10000);
    QCOMPARE(countVisual(firstQuickWindow->contentItem(), "localMeasurementCard"), 0);
    QCOMPARE(countVisual(secondQuickWindow->contentItem(), "localMeasurementCard"), 0);
    service.setControlEnabled(true);
    QTRY_COMPARE_WITH_TIMEOUT(firstHost->workspaceSnapshotView()->controlEnabled(), true, 10000);
    QCOMPARE(secondHost->workspaceSnapshotView()->controlEnabled(), false);
    service.setGeneratorEnable(true);
    QTRY_VERIFY_WITH_TIMEOUT(generatorDevice->property("enabled").toBool(), 10000);
    auto* remotePanel = qobject_cast<QQuickItem*>(remoteView.get());
    auto* remoteScroll = remoteView->findChild<QQuickItem*>("remotePropertiesScroll");
    auto* sweep = remoteView->findChild<QQuickItem*>("remoteGeneratorSetSweep");
    QVERIFY(remotePanel && remoteScroll && sweep);
    remotePanel->setParentItem(remotePanelWindow.contentItem());
    remotePanelWindow.resize(320, 420);
    remotePanel->setSize(remotePanelWindow.size());
    remotePanelWindow.show();
    QTRY_VERIFY(remotePanelWindow.isExposed());
    QTRY_VERIFY(sweep->isVisible());
    QTRY_VERIFY(sweep->y() > 0);
    QTRY_VERIFY(sweep->mapRectToItem(remotePanel, sweep->boundingRect()).right() <= remotePanel->width());
    QTRY_COMPARE(remoteScroll->property("contentWidth").toReal(), remoteScroll->property("availableWidth").toReal());
    QTRY_VERIFY(remoteScroll->property("contentHeight").toReal() > remotePanel->height());
    remotePanelWindow.hide();
    std::shared_ptr<remote::InputItem> remoteMeasurement;
    for (const auto& entry : *clientSources) {
        auto item = std::dynamic_pointer_cast<remote::InputItem>(entry);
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
    auto* sourceItem = qobject_cast<QQuickItem*>(sourceView.get());
    QVERIFY(sourceItem);
    sourceItem->setParentItem(sourceWindow.contentItem());
    sourceItem->setSize(QSizeF(900, 300));
    sourceWindow.resize(900, 300);
    sourceWindow.show();
    auto* sourceApply = sourceView->findChild<QObject*>("remoteSourceApply");
    QVERIFY(sourceApply);
    QTRY_VERIFY_WITH_TIMEOUT(sourceApply->property("enabled").toBool(), 10000);
    auto* sourceValue = sourceView->findChild<QObject*>("remoteSourceValue");
    QVERIFY(sourceValue && sourceValue->setProperty("text", "Changed remotely"));
    QVERIFY(QMetaObject::invokeMethod(sourceApply, "clicked"));
    auto* sourceConfirmation = sourceView->findChild<QObject*>("remoteSourceConfirmation");
    QVERIFY(sourceConfirmation);
    QTRY_VERIFY(sourceConfirmation->property("visible").toBool());
    QVERIFY(QMetaObject::invokeMethod(sourceConfirmation, "accept"));
    QTRY_VERIFY_WITH_TIMEOUT(sourceView->property("message").toString().contains("worker status"), 10000);
    QCOMPARE(inputSource->name(), QStringLiteral("Input"));
    service.setControlEnabled(false);
    QTRY_VERIFY_WITH_TIMEOUT(!sourceApply->property("enabled").toBool(), 10000);
    service.setControlEnabled(true);
    QTRY_VERIFY_WITH_TIMEOUT(sourceApply->property("enabled").toBool(), 10000);
    std::shared_ptr<remote::Item> remoteEqualizer;
    QTRY_VERIFY_WITH_TIMEOUT(([&] {
                                 for (const auto& entry : *clientSources) {
                                     const auto candidate = std::dynamic_pointer_cast<remote::Item>(entry);
                                     if (candidate && candidate->serverIdentity() == firstHost->serverId() &&
                                         candidate->sourceIdentity() ==
                                             equalizerFixture->uuid().toString(QUuid::WithoutBraces))
                                         remoteEqualizer = candidate;
                                 }
                                 return bool(remoteEqualizer);
                             })(),
                             10000);
    QVERIFY(sourceView->setProperty("dataObject", QVariant::fromValue(Shared::Source(remoteEqualizer))));
    QTRY_VERIFY_WITH_TIMEOUT(sourceView->property("source").value<remote::SourceDescription>().kind == "equalizer",
                             10000);
    auto* controlChoice = sourceView->findChild<QObject*>("remoteSourceControl");
    QVERIFY(controlChoice && controlChoice->setProperty("currentIndex", 10));
    QTRY_VERIFY(sourceApply->property("enabled").toBool());
    std::shared_ptr<remote::Item> remoteUnion;
    QTRY_VERIFY_WITH_TIMEOUT(([&] {
                                 for (const auto& entry : *clientSources) {
                                     const auto candidate = std::dynamic_pointer_cast<remote::Item>(entry);
                                     if (candidate && candidate->serverIdentity() == firstHost->serverId() &&
                                         candidate->sourceIdentity() ==
                                             unionFixture->uuid().toString(QUuid::WithoutBraces))
                                         remoteUnion = candidate;
                                 }
                                 return bool(remoteUnion);
                             })(),
                             10000);
    QVERIFY(sourceView->setProperty("dataObject", QVariant::fromValue(Shared::Source(remoteUnion))));
    QTRY_VERIFY_WITH_TIMEOUT(sourceView->property("source").value<remote::SourceDescription>().kind == "union", 10000);
    QTRY_VERIFY_WITH_TIMEOUT(
        ([&] {
            const auto options = sourceView->property("sourceOptions").value<QJSValue>().toVariant().toList();
            return std::any_of(options.begin(), options.end(), [&](const QVariant& option) {
                return option.toMap().value("uuid").toString() == windowFixture->uuid().toString(QUuid::WithoutBraces);
            });
        })(),
        10000);
    QVERIFY(sourceView->setProperty("dataObject", QVariant::fromValue(Shared::Source(remoteEqualizer))));
    QTRY_VERIFY_WITH_TIMEOUT(sourceView->property("source").value<remote::SourceDescription>().kind == "equalizer",
                             10000);
    QVERIFY(controlChoice->setProperty("currentIndex", 10));
    const auto screenshots = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
    if (!screenshots.isEmpty()) {
        QVERIFY(QDir().mkpath(screenshots));
        QQuickWindow remoteWindow;
        remoteWindow.resize(900, 650);
        auto* remoteItem = qobject_cast<QQuickItem*>(remoteView.get());
        QVERIFY(remoteItem);
        remoteItem->setParentItem(remoteWindow.contentItem());
        remoteItem->setSize(remoteWindow.size());
        remoteWindow.show();
        QTest::qWait(250);
        for (const bool dark : {false, true}) {
            provideTestAppearance(dark);
            provideTestTheme(engine, dark);
            sourceWindow.setColor(dark ? QColor("#1b1b1b") : QColor("white"));
            QTest::qWait(250);
            const auto suffix = dark ? "dark" : "light";
            QVERIFY(remoteWindow.grabWindow().save(
                QDir(screenshots).filePath(QString("remote-pairing-%1.png").arg(suffix))));
            QVERIFY(firstQuickWindow->grabWindow().save(
                QDir(screenshots).filePath(QString("remote-host-control-%1.png").arg(suffix))));
            QVERIFY(secondQuickWindow->grabWindow().save(
                QDir(screenshots).filePath(QString("remote-host-readonly-%1.png").arg(suffix))));
            QVERIFY(sourceWindow.grabWindow().save(
                QDir(screenshots).filePath(QString("remote-source-control-%1.png").arg(suffix))));
            service.setControlEnabled(false);
            QTRY_VERIFY_WITH_TIMEOUT(!sourceApply->property("enabled").toBool(), 10000);
            QTest::qWait(100);
            QVERIFY(sourceWindow.grabWindow().save(
                QDir(screenshots).filePath(QString("remote-source-readonly-%1.png").arg(suffix))));
            service.setControlEnabled(true);
            QTRY_VERIFY_WITH_TIMEOUT(sourceApply->property("enabled").toBool(), 10000);
        }
    }
    sourceItem->setParentItem(nullptr);
    std::unique_ptr<QObject> mainWindow(windowComponent.create());
    QVERIFY2(mainWindow, qPrintable(windowComponent.errorString()));
    auto* mainQuickWindow = qobject_cast<QQuickWindow*>(mainWindow.get());
    QVERIFY(mainQuickWindow);
    mainQuickWindow->show();
    auto* mainPane = mainWindow->findChild<QObject*>("measurementsView");
    QVERIFY(mainPane);
    mainQuickWindow->setMinimumWidth(300);
    mainQuickWindow->resize(400, 700);
    QTRY_VERIFY(mainPane->property("compactNavigation").toBool());
    QTRY_COMPARE_WITH_TIMEOUT(countVisual(mainQuickWindow->contentItem(), "remoteMeasurementCard"), 2, 10000);
    auto* compactRemoteCard = findVisual(mainQuickWindow->contentItem(), "remoteMeasurementCard");
    auto* compactOpen = findVisual(compactRemoteCard, "openRemoteMeasurement");
    QVERIFY(compactOpen && compactOpen->isVisible());
    for (const auto* name : {"openRemoteMeasurement", "remoteMeasurementWindow", "remoteReport"}) {
        auto* action = findVisual(compactRemoteCard, name);
        QVERIFY(action && action->isVisible());
        const auto origin = action->mapToScene(QPointF());
        QVERIFY2(origin.x() >= 0 && origin.x() + action->width() <= mainQuickWindow->width(),
                 qPrintable(QString("%1 extends beyond the compact viewport").arg(name)));
    }
    auto* compactStart = findVisual(compactRemoteCard, "remoteStart");
    auto* compactStop = findVisual(compactRemoteCard, "remoteStop");
    QVERIFY(compactStart && compactStop);
    QVERIFY(!compactStart->isVisible());
    QVERIFY(!compactStop->isVisible());
    const auto compactScreenshots = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
    if (!compactScreenshots.isEmpty()) {
        QTest::qWait(150);
        QVERIFY(mainQuickWindow->grabWindow().save(QDir(compactScreenshots).filePath("remote-overview-compact.png")));
    }
    QVERIFY(QMetaObject::invokeMethod(compactOpen, "clicked"));
    QTRY_COMPARE(mainPane->property("currentRemoteMeasurementId").toString(), measurementId);
    QCOMPARE(mainWindow->property("page").toInt(), static_cast<int>(MeasurementPage::Summary));
    QVERIFY(mainWindow->setProperty("page", static_cast<int>(MeasurementPage::Overview)));
    auto* compactNew = findVisual(mainQuickWindow->contentItem(), "newRemoteMeasurementCompact");
    QVERIFY(compactNew && compactNew->isVisible() && compactNew->isEnabled());
    mainQuickWindow->resize(1100, 700);
    QVERIFY(QMetaObject::invokeMethod(mainPane, "selectMeasurement", Q_ARG(QVariant, QVariant(QString()))));
    QVERIFY(mainWindow->setProperty("page", static_cast<int>(MeasurementPage::Overview)));
    QTRY_COMPARE_WITH_TIMEOUT(countVisual(mainQuickWindow->contentItem(), "remoteSidebarMeasurement"), 2, 10000);
    auto* sidebarEntry = findVisual(mainQuickWindow->contentItem(), "remoteSidebarMeasurement");
    QVERIFY(sidebarEntry && QMetaObject::invokeMethod(sidebarEntry, "clicked"));
    QTRY_COMPARE(mainPane->property("currentRemoteMeasurementId").toString(), measurementId);
    QCOMPARE(mainWindow->property("page").toInt(), static_cast<int>(MeasurementPage::Summary));
    QCOMPARE(mainPane->property("remoteBackend").value<QObject*>(), firstHost);
    manager.selectHost(secondHost);
    QCOMPARE(firstWindow->property("remoteHostContext").value<QObject*>(), firstHost);
    QCOMPARE(firstWindow->property("remoteMeasurementId").toString(), measurementId);
    QCOMPARE(secondWindow->property("remoteHostContext").value<QObject*>(), secondHost);
    QCOMPARE(secondWindow->property("remoteMeasurementId").toString(), otherMeasurement);
    QVERIFY(mainWindow->setProperty("page", static_cast<int>(MeasurementPage::Overview)));
    auto* remoteNew = findVisual(mainQuickWindow->contentItem(), "newRemoteMeasurement");
    QVERIFY(remoteNew);
    const auto secondJobId = testsupport::jobJson(workspace).last().toMap().value("id").toString();
    QVERIFY(secondJobId != jobId);
    QVERIFY(QMetaObject::invokeMethod(mainPane, "selectJob", Q_ARG(QVariant, secondJobId)));
    QVERIFY(QMetaObject::invokeMethod(remoteNew, "clicked"));
    auto* pointForSelectedJob = mainWindow->findChild<QObject*>("audiencePointDialog");
    QVERIFY(pointForSelectedJob);
    QTRY_VERIFY(pointForSelectedJob->property("visible").toBool());
    QCOMPARE(mainPane->property("contextJobId").toString(), secondJobId);
    QVERIFY(QMetaObject::invokeMethod(pointForSelectedJob, "close"));
    QVERIFY(QMetaObject::invokeMethod(mainPane, "selectRemoteMeasurement",
                                      Q_ARG(QVariant, QVariant::fromValue(static_cast<QObject*>(firstHost))),
                                      Q_ARG(QVariant, measurementId)));
    QVERIFY(QMetaObject::invokeMethod(remoteNew, "clicked"));
    QTRY_COMPARE(mainPane->property("currentRemoteMeasurementId").toString(), measurementId);
    QCOMPARE(mainWindow->property("page").toInt(), static_cast<int>(MeasurementPage::Summary));
    auto* prepareDialog = mainWindow->findChild<QObject*>("prepareDialog");
    QVERIFY(prepareDialog);
    QVERIFY(!prepareDialog->property("visible").toBool());
    auto* newJobButton = mainWindow->findChild<QObject*>("newMeasurementJob");
    QVERIFY(newJobButton && QMetaObject::invokeMethod(newJobButton, "clicked"));
    auto* jobDialog = mainWindow->findChild<QObject*>("newMeasurementJobDialog");
    QVERIFY(jobDialog);
    QTRY_VERIFY(jobDialog->property("visible").toBool());
    QVERIFY(mainWindow->findChild<QObject*>("measurementJobName")->setProperty("text", "Remote UI job"));
    auto* profile = mainWindow->findChild<QObject*>("measurementJobProfile");
    QVERIFY(profile);
    const auto& profiles = firstHost->workspaceSnapshotView()->profiles();
    int customIndex = -1;
    for (int i = 0; i < profiles.size(); ++i)
        if (profiles[i].id == "custom")
            customIndex = i;
    QVERIFY(customIndex >= 0);
    QVERIFY(profile->setProperty("currentIndex", customIndex));
    auto* createJob = mainWindow->findChild<QObject*>("createMeasurementJob");
    QTRY_VERIFY(createJob && createJob->property("enabled").toBool());
    QVERIFY(QMetaObject::invokeMethod(createJob, "clicked"));
    QTRY_VERIFY_WITH_TIMEOUT(!jobDialog->property("visible").toBool(), 10000);
    auto* pointDialog = mainWindow->findChild<QObject*>("audiencePointDialog");
    QVERIFY(pointDialog);
    QTRY_VERIFY_WITH_TIMEOUT(pointDialog->property("visible").toBool(), 10000);
    QVERIFY(mainWindow->findChild<QObject*>("remotePointName")->setProperty("text", "Remote point"));
    QVERIFY(mainWindow->findChild<QObject*>("remotePointMicrophone")->setProperty("text", "Mic"));
    QVERIFY(mainWindow->findChild<QObject*>("remotePointInterface")->setProperty("text", "Input"));
    QVERIFY(mainWindow->findChild<QObject*>("remotePointCalibrator")->setProperty("text", "Calibrator"));
    auto* pointSource = mainWindow->findChild<QObject*>("remotePointSource");
    QVERIFY(pointSource);
    QVERIFY(pointSource->setProperty("currentIndex", 0));
    auto* savePoint = mainWindow->findChild<QObject*>("saveAudienceLocations");
    QTRY_VERIFY_WITH_TIMEOUT(firstHost->connectionState() == QString("connected") && savePoint &&
                                 savePoint->property("enabled").toBool(),
                             10000);
    auto* setupPane = mainWindow->findChild<QObject*>("setupPane");
    QVERIFY(setupPane);
    auto* setupHost = setupPane->property("backend").value<control::Host*>();
    QVERIFY(setupHost);
    QSignalSpy pointCommands(setupHost, &control::Host::commandFinished);
    QVERIFY(QMetaObject::invokeMethod(savePoint, "clicked"));
    QTRY_COMPARE(pointCommands.size(), 1);
    QCOMPARE(pointCommands.first().at(2).toString(), QString("completed"));
    QTRY_VERIFY_WITH_TIMEOUT(!pointDialog->property("visible").toBool(), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(
        [&] {
            for (const auto& job : firstHost->workspaceSnapshotView()->jobs())
                if (job.name == "Remote UI job")
                    return job.points.size() == 1;
            return false;
        }(),
        10000);
    QCOMPARE(mainWindow->property("page").toInt(), static_cast<int>(MeasurementPage::Setup));
    QVERIFY(!prepareDialog->property("visible").toBool());
    QTRY_VERIFY_WITH_TIMEOUT(remoteNew->isEnabled(), 10000);
    QVERIFY(QMetaObject::invokeMethod(remoteNew, "clicked"));
    QTRY_VERIFY_WITH_TIMEOUT(prepareDialog->property("visible").toBool(), 10000);
    QVERIFY(mainWindow->findChild<QObject*>("measurementName")->setProperty("text", "Remote UI measurement"));
    QVERIFY(mainWindow->findChild<QObject*>("operatorName")->setProperty("text", "Operator"));
    auto* confirmPreparation = mainWindow->findChild<QObject*>("confirmPreparation");
    QTRY_VERIFY(confirmPreparation && confirmPreparation->property("enabled").toBool());
    QVERIFY(QMetaObject::invokeMethod(confirmPreparation, "clicked"));
    QTRY_VERIFY_WITH_TIMEOUT(!prepareDialog->property("visible").toBool(), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(
        [&] {
            const auto* measurement = qobject_cast<workspace::Measurement*>(
                mainPane->property("remoteSelectedMeasurement").value<QObject*>());
            return measurement && measurement->name() == "Remote UI measurement";
        }(),
        10000);
    QTRY_VERIFY_WITH_TIMEOUT(findVisual(mainQuickWindow->contentItem(), "capturedPreCheck"), 10000);
    auto* guidedAction = findVisual(mainQuickWindow->contentItem(), "capturedPreCheck");
    QVERIFY(guidedAction && QMetaObject::invokeMethod(guidedAction, "clicked"));
    auto* guidedDialog = mainWindow->findChild<QObject*>("capturedCheckDialog");
    QVERIFY(guidedDialog);
    QTRY_VERIFY(guidedDialog->property("visible").toBool());
    auto* guidedStart = guidedDialog->findChild<QObject*>("startAcousticCheck");
    QVERIFY(guidedStart);
    QVERIFY(!guidedStart->property("enabled").toBool());
    QVERIFY(QMetaObject::invokeMethod(guidedDialog, "close"));
    QVERIFY2(qmlWarnings.isEmpty(), qPrintable(qmlWarnings.isEmpty() ? QString() : qmlWarnings.first().toString()));
    attachHostCommands(otherService, &workspace, &worker, otherSources);
    otherService.setWorkspaceServices(&workspace, &worker);
    QTRY_COMPARE_WITH_TIMEOUT(secondHost->workspaceSnapshotView()->measurementObjects().first()->id(), measurementId,
                              10000);
    qmlservices::provide(&appearance);
    QQmlComponent appComponent(&engine, "OpenForkMeasure.App", "Main");
    QVERIFY2(appComponent.isReady(), qPrintable(appComponent.errorString()));
    // The offscreen software renderer cannot render Metal series from the remote sources.
    SourceList analysisSources(nullptr, false);
    QQmlContext appContext(engine.rootContext());
    qmlservices::provide(&analysisSources);
    std::unique_ptr<QObject> app(appComponent.createWithInitialProperties({{"measurementsMode", true}}, &appContext));
    QVERIFY2(app, qPrintable(appComponent.errorString()));
    auto* appWindow = qobject_cast<QQuickWindow*>(app.get());
    QVERIFY(appWindow);
    appWindow->resize(1100, 760);
    appWindow->show();
    auto* measurementsMode = app->findChild<QObject*>("measurementsMode");
    auto* analysisMode = app->findChild<QObject*>("analysisMode");
    auto* appPane = app->findChild<QObject*>("measurementsView");
    QVERIFY(measurementsMode && analysisMode && appPane);
    QVERIFY(QMetaObject::invokeMethod(measurementsMode, "clicked"));
    QTRY_VERIFY(appPane->property("visible").toBool());
    QTRY_VERIFY_WITH_TIMEOUT(countVisual(appWindow->contentItem(), "remoteSidebarMeasurement") >= 2, 10000);
    QVERIFY(QMetaObject::invokeMethod(appPane, "selectRemoteMeasurement",
                                      Q_ARG(QVariant, QVariant::fromValue(static_cast<QObject*>(firstHost))),
                                      Q_ARG(QVariant, measurementId)));
    QTRY_COMPARE(appPane->property("remoteBackend").value<QObject*>(), firstHost);
    auto* hostStatus = app->findChild<QObject*>("remoteContextStatus");
    QVERIFY(hostStatus);
    QTRY_VERIFY(hostStatus->property("text").toString().contains("control granted"));
    QVERIFY(QMetaObject::invokeMethod(app.get(), "openRemoteMeasurementsWindow",
                                      Q_ARG(QVariant, QVariant::fromValue(static_cast<QObject*>(firstHost))),
                                      Q_ARG(QVariant, measurementId)));
    QVERIFY(QMetaObject::invokeMethod(app.get(), "openRemoteMeasurementsWindow",
                                      Q_ARG(QVariant, QVariant::fromValue(static_cast<QObject*>(secondHost))),
                                      Q_ARG(QVariant, measurementId)));
    auto windows = app->property("measurementsWindows").value<QJSValue>();
    QCOMPARE(windows.property("length").toInt(), 2);
    auto* pinnedFirst = windows.property(0).toQObject();
    auto* pinnedSecond = windows.property(1).toQObject();
    QVERIFY(pinnedFirst && pinnedSecond);
    QCOMPARE(pinnedFirst->property("remoteHostContext").value<QObject*>(), firstHost);
    QCOMPARE(pinnedSecond->property("remoteHostContext").value<QObject*>(), secondHost);
    QCOMPARE(pinnedFirst->property("remoteMeasurementId").toString(), measurementId);
    QCOMPARE(pinnedSecond->property("remoteMeasurementId").toString(), measurementId);
    QVERIFY(QMetaObject::invokeMethod(appPane, "selectRemoteMeasurement",
                                      Q_ARG(QVariant, QVariant::fromValue(static_cast<QObject*>(secondHost))),
                                      Q_ARG(QVariant, measurementId)));
    QTRY_COMPARE(appPane->property("remoteBackend").value<QObject*>(), secondHost);
    QTRY_VERIFY(hostStatus->property("text").toString().contains("read-only"));
    auto* deleteButton = app->findChild<QObject*>("deleteMeasurement");
    QVERIFY(deleteButton && !deleteButton->property("visible").toBool());
    QCOMPARE(pinnedFirst->property("remoteHostContext").value<QObject*>(), firstHost);
    QCOMPARE(pinnedSecond->property("remoteHostContext").value<QObject*>(), secondHost);
    QVERIFY(QMetaObject::invokeMethod(analysisMode, "clicked"));
    QTRY_VERIFY(!appPane->property("visible").toBool());
    QVERIFY(QMetaObject::invokeMethod(measurementsMode, "clicked"));
    QTRY_VERIFY(appPane->property("visible").toBool());
    const auto mainScreenshots = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
    if (!mainScreenshots.isEmpty()) {
        for (const bool dark : {false, true}) {
            appearance.setDarkMode(dark);
            QTest::qWait(250);
            QVERIFY(appWindow->grabWindow().save(
                QDir(mainScreenshots).filePath(QString("remote-main-%1.png").arg(dark ? "dark" : "light"))));
        }
    }
    auto* remoteReport = findVisual(firstQuickWindow->contentItem(), "remoteReport");
    QVERIFY(remoteReport);
    QVERIFY(QMetaObject::invokeMethod(remoteReport, "clicked"));
    QTRY_VERIFY_WITH_TIMEOUT(firstWindow->findChild<QObject*>("remoteMeasurementReportDialog"), 5000);
    auto* dialog = firstWindow->findChild<QObject*>("remoteMeasurementReportDialog");
    QVERIFY(dialog->property("visible").toBool());
    QVERIFY(dialog->setProperty("destination", QUrl::fromLocalFile(output)));
    auto* exportAction = dialog->findChild<QObject*>("exportStart");
    QVERIFY(exportAction);
    QSignalSpy qmlExport(firstHost, &remote::Client::reportExportFinished);
    QVERIFY(QMetaObject::invokeMethod(exportAction, "clicked"));
    QTRY_COMPARE_WITH_TIMEOUT(qmlExport.size(), 1, 20000);
    const auto qmlResult = qmlExport.first().at(1).toMap();
    QVERIFY2(qmlResult.value("error").toString().isEmpty(), qPrintable(qmlResult.value("error").toString()));
    QVERIFY(!dialog->property("exporting").toBool());
    QCOMPARE(dialog->findChild<QObject*>("measurementReportFileName")->property("text").toString(),
             QFileInfo(qmlResult.value("pdf").toUrl().toLocalFile()).fileName());
    QCOMPARE(dialog->property("remoteError").toString(), QString());
    QVERIFY2(qmlWarnings.isEmpty(), qPrintable(qmlWarnings.isEmpty() ? QString() : qmlWarnings.first().toString()));
}

void RemoteIdentityTest::remoteLiveLeqPreservesUnavailableAndSilentValues()
{
    remote::InputItem item;
    item.setLiveLeq({{"A", QJsonObject{{"  1 min", QJsonObject{{"db", "-inf"},
                                                               {"seconds", 12.5},
                                                               {"complete", false},
                                                               {"sampleUtcMs", qint64(1700000000000)},
                                                               {"windowStartUtcMs", qint64(1699999200000)},
                                                               {"windowEndUtcMs", qint64(1700001000000)},
                                                               {"minimumEndDb", 82.4},
                                                               {"projectedEndDb", 91.3},
                                                               {"windowDb", QJsonValue(QJsonValue::Null)},
                                                               {"windowSeconds", 3.0},
                                                               {"windowCovered", true}}}}}});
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
    remote::InputItem item;
    const QJsonObject first{{"firstSample", "1440000"}, {"sampleCount", "48000"}, {"utcStartMs", qint64(1700000000000)},
                            {"aAvailable", true},       {"aEnergy", 24000.0},     {"cAvailable", true},
                            {"cEnergy", 96000.0},       {"valid", true},          {"gapBefore", false}};
    auto later = first;
    later["firstSample"] = QStringLiteral("1584000");
    item.setTimeline({first, later}, 48000);

    const auto snapshot = item.timelineSnapshot();
    QVERIFY(snapshot);
    const auto& timeline = snapshot->intervals;
    QCOMPARE(timeline.size(), std::size_t(2));
    QCOMPARE(timeline.front().firstSample, quint64(1440000));
    QCOMPARE(timeline.front().sampleCount, quint64(48000));
    QCOMPARE(timeline.front().utcStartMs, qint64(1700000000000));
    QVERIFY(timeline.front().a.available);
    QCOMPARE(timeline.front().a.sumSquaredFullScale, 24000.0);
    QVERIFY(timeline.front().c.available);
    QCOMPARE(timeline.front().c.sumSquaredFullScale, 96000.0);
    QVERIFY(timeline.back().quality & math::EnergyInterval::GapBefore);

    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Invalid remote measurement timeline:.*Out-of-order"));
    item.setTimeline({later, first}, 48000);
    QVERIFY(item.timelineSnapshot()->intervals.empty());
    QCOMPARE(snapshot->intervals.size(), std::size_t(2));
}

void RemoteIdentityTest::remoteDelayUsesSourceSamplesAndRate()
{
    SourceList sources(nullptr, false);
    auto source = std::make_shared<remote::InputItem>();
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

void RemoteIdentityTest::hostCommandsUseOneImplementation()
{
    QTemporaryDir directory;
    auto sources = std::make_shared<SourceList>(nullptr, false);
    workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
    QVERIFY(workspace.initialize());
    worker::WorkerClient worker(directory.filePath("worker"), {}, {});
    control::Commands hostCommands(&workspace, &worker, sources, std::make_shared<Generator>(nullptr));
    QVERIFY(workspace.createJob("Original", "custom"));
    const auto jobId = testsupport::jobJson(workspace).first().toMap().value("id").toString();
    const QJsonObject rename{{"jobId", jobId}, {"name", "Renamed"}};
    QCOMPARE(hostCommands.execute("renameJob", rename, control::Origin::Local).state, CommandState::Completed);
    QCOMPARE(hostCommands.execute("renameJob", rename, control::Origin::Remote).state, CommandState::Completed);
    QCOMPARE(hostCommands.execute("startSourceAcousticCheck", {}, control::Origin::Remote).state, CommandState::Denied);
    QCOMPARE(hostCommands.execute("deleteJob", QJsonObject{{"jobId", jobId}}, control::Origin::Remote).state,
             CommandState::Denied);
    QCOMPARE(hostCommands.execute("deleteJob", QJsonObject{{"jobId", jobId}}, control::Origin::Local).state,
             CommandState::Completed);

    control::Host proxy(&workspace, &worker, &hostCommands, sources.get());
    QSignalSpy finished(&proxy, &control::Host::commandFinished);
    const auto requestId = proxy.call(
        "stopRecording", {{"measurementId", QUuid::createUuid().toString(QUuid::WithoutBraces)}, {"confirmed", true}});
    QTRY_COMPARE(finished.size(), 1);
    QCOMPARE(finished.first().at(0).toString(), requestId);
    QCOMPARE(finished.first().at(2).toString(), QString("failed"));
    QVERIFY(proxy.lastError().contains("fresh recording status"));
}

void RemoteIdentityTest::proxyImmediateFailuresAreQueued()
{
    QTemporaryDir directory;
    workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
    QVERIFY(workspace.initialize());
    workspace.setInputChannelNamer(
        [](const QString&, int channel) { return QString("Local mic %1").arg(channel + 1); });
    worker::WorkerClient worker(directory.filePath("worker"), {}, {});
    remote::Client host(nullptr);
    host.setDiscoveryEnabled(false);
    auto sources = std::make_shared<SourceList>(nullptr, false);
    control::Commands hostCommands(&workspace, &worker, sources, std::make_shared<Generator>(nullptr));
    control::Host localProxy(&workspace, &worker, &hostCommands, sources.get());
    control::Host proxy(&host);
    const auto source = workspace::SourceSnapshot::fromJson({{"dataChanel", 1}, {"deviceName", "USB Audio"}});
    QCOMPARE(localProxy.inputChannelName(source), QString::fromUtf8("Local mic 2 · USB Audio"));
    QCOMPARE(proxy.inputChannelName(source), QString::fromUtf8("Input 2 · USB Audio"));

    QSignalSpy commands(&proxy, &control::Host::commandFinished);
    const auto firstId = proxy.call("renameJob", {{"jobId", "missing"}, {"name", "First"}});
    QCOMPARE(commands.size(), 0);
    QTRY_COMPARE(commands.size(), 1);
    QCOMPARE(commands.takeFirst().at(0).toString(), firstId);
    const auto secondId = proxy.call("renameJob", {{"jobId", "missing"}, {"name", "Retry"}});
    QVERIFY(secondId != firstId);
    QCOMPARE(commands.size(), 0);
    QTRY_COMPARE(commands.size(), 1);
    auto reply = commands.takeFirst();
    QCOMPARE(reply.at(0).toString(), secondId);
    QCOMPARE(reply.at(2).toString(), QString("unavailable"));
    QVERIFY(!reply.at(3).toString().isEmpty());
    const auto deniedId = proxy.call("deleteJob", {{"jobId", "missing"}});
    QCOMPARE(commands.size(), 0);
    QTRY_COMPARE(commands.size(), 1);
    reply = commands.takeFirst();
    QCOMPARE(reply.at(0).toString(), deniedId);
    QCOMPARE(reply.at(2).toString(), QString("denied"));
    // Report layouts are managed on the host: the proxy refuses to change them for a remote host.
    commands.clear();
    const auto deleteLayoutId =
        proxy.call("deleteReportLayout", {{"layoutId", QUuid::createUuid().toString(QUuid::WithoutBraces)}});
    const auto saveLayoutId = proxy.call("saveReportLayout", {{"layout", QVariantMap{{"name", QString("Remote")}}}});
    QVERIFY(!deleteLayoutId.isEmpty());
    QVERIFY(!saveLayoutId.isEmpty());
    QTRY_COMPARE(commands.size(), 2);
    QCOMPARE(commands.at(0).at(2).toString(), QString("denied"));
    QCOMPARE(commands.at(1).at(2).toString(), QString("denied"));
    QVERIFY(proxy.reportLayouts().isEmpty());
    QVERIFY(proxy.reportLayout("default").isEmpty());
    QCOMPARE(workspace.reportLayouts().size(), 1);

    QSignalSpy timelines(&proxy, &control::Host::recordingTimelineFinished);
    const auto timelineId = proxy.recordingTimeline("measurement", "point", 0, 10, 360);
    QCOMPARE(timelines.size(), 0);
    QTRY_COMPARE(timelines.size(), 1);
    QCOMPARE(timelines.first().at(0).toString(), timelineId);
    QVERIFY(!timelines.first().at(3).toJsonObject().value("error").toString().isEmpty());
    QSignalSpy reports(&proxy, &control::Host::reportExportFinished);
    const auto reportId = proxy.exportReport("measurement", QUrl::fromLocalFile(directory.path()), "en", false);
    QCOMPARE(reports.size(), 0);
    QTRY_COMPARE(reports.size(), 1);
    QCOMPARE(reports.first().at(0).toString(), reportId);
    QVERIFY(!reports.first().at(1).toMap().value("error").toString().isEmpty());
    reports.clear();
    const auto eventExportId =
        proxy.exportEventAudio("measurement", QUrl::fromLocalFile(directory.path()),
                               {QVariantMap{{"measurementPointId", "point"}, {"clipId", "clip"}}});
    QTRY_COMPARE(reports.size(), 1);
    QCOMPARE(reports.first().at(0).toString(), eventExportId);
    QVERIFY(reports.first().at(1).toMap().value("error").toString().contains("measurement host"));
    QVERIFY(proxy.exportableEventClips("measurement").toMap().value("clips").toList().isEmpty());

    qmlservices::provide(&workspace);
    proxy.clearError();
    const auto profile = workspace.profileEntries().first();
    const QJsonObject point{{"leqADb", 93.0}, {"sampledPeakCDb", 120.0}};
    const auto expected = workspace.previewProfile(profile, point, true);
    QVERIFY(!expected.value("rules").toArray().isEmpty());
    QCOMPARE(proxy.previewProfileAtLocation(profile, point, {}, true), expected);
    QVERIFY(proxy.lastError().isEmpty());

    provideTestQmlServices();
    qmlservices::provide(&workspace);
    qmlservices::provide(&worker);
    provideTestHostCommands(&workspace, &worker);
    provideTestAppearance(false);
    QQmlEngine engine;
    QSignalSpy warnings(&engine, &QQmlEngine::warnings);
    QQmlComponent component(&engine, "OpenForkMeasure.Measurements", "SetupPane");
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> pane(component.createWithInitialProperties({{"backend", QVariant::fromValue(&proxy)}}));
    QVERIFY2(pane, qPrintable(component.errorString()));
    const QVariant args = QVariantMap{{"jobId", "missing"}, {"name", "Retry"}};
    QSignalSpy paneCommands(&proxy, &control::Host::commandFinished);
    for (int attempt = 0; attempt < 2; ++attempt) {
        QVERIFY(QMetaObject::invokeMethod(pane.get(), "runCommand", Q_ARG(QString, QString("renameJob")),
                                          Q_ARG(QVariant, args)));
        QTRY_COMPARE(paneCommands.size(), attempt + 1);
    }
    QVERIFY(warnings.isEmpty());

    control::Host unavailable(nullptr, nullptr, nullptr, nullptr);
    QVERIFY(!unavailable.initialize());
    QVERIFY(unavailable.lastError().contains("unavailable"));
}

void RemoteIdentityTest::hostProxyCompletesLocalAndRemoteCommands()
{
    QTemporaryDir state(QDir(QCoreApplication::applicationDirPath()).filePath("host-proxy-command-XXXXXX"));
    QVERIFY(state.isValid());
    workspace::Workspace workspace(QDir(state.path()).filePath("workspace.sqlite"));
    QVERIFY(workspace.initialize());
    worker::WorkerClient worker(QDir(state.path()).filePath("worker"), {}, {});
    auto sources = std::make_shared<SourceList>(nullptr, false);
    auto generator = std::make_shared<Generator>(nullptr);
    control::Commands commands(&workspace, &worker, sources, generator);

    QSslCertificate certificate;
    QSslKey key;
    QString error;
    QVERIFY2(remote::Identity::loadOrCreate(QDir(state.path()).filePath("identity"), certificate, key, error),
             qPrintable(error));
    const auto pairingCode = remote::Identity::createPairingCode(certificate);
    remote::PairingCode pairing;
    QVERIFY(remote::Identity::parsePairingCode(pairingCode, pairing));
    remote::Network server;
    QVERIFY(server.configureServer(certificate, key, pairing.secret, 0));
    remote::Server service(generator);
    service.setSourceList(sources);
    attachHostCommands(service, &workspace, &worker, sources, generator);
    service.setWorkspaceServices(&workspace, &worker);
    service.setControlEnabled(true);
    server.setTcpCallback([&service](const QHostAddress&& address, const QByteArray&& data) {
        return service.tcpCallback(std::move(address), std::move(data));
    });
    QVERIFY(server.startTCPServer());

    remote::Client client(nullptr);
    client.setDiscoveryEnabled(false);
    client.setSourceList(std::make_shared<SourceList>(nullptr, false));
    client.connectHost("127.0.0.1", server.port(), pairingCode);
    QTRY_COMPARE_WITH_TIMEOUT(client.connectionState(), QStringLiteral("connected"), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(client.workspaceSnapshotView()->controlEnabled(), 10000);

    control::Host local(&workspace, &worker, &commands, sources.get());
    QSignalSpy localFinished(&local, &control::Host::commandFinished);
    QVERIFY(workspace.createJob("Original", "custom"));
    const auto jobId = testsupport::jobJson(workspace).first().toMap().value("id").toString();
    const auto localId = local.call("renameJob", {{"jobId", jobId}, {"name", QStringLiteral("Local rename")}});
    QVERIFY(local.isPending(localId));
    QVERIFY(local.busy());
    QCOMPARE(local.pendingCount(), 1);
    QTRY_COMPARE(localFinished.size(), 1);
    QCOMPARE(localFinished.first().at(0).toString(), localId);
    QCOMPARE(localFinished.first().at(2).toString(), QStringLiteral("completed"));
    QVERIFY(!local.isPending(localId));
    QVERIFY(!local.busy());
    QCOMPARE(local.pendingCount(), 0);

    control::Host remoteProxy(&client);
    QSignalSpy remoteFinished(&remoteProxy, &control::Host::commandFinished);
    const auto remoteId = remoteProxy.call("renameJob", {{"jobId", jobId}, {"name", QStringLiteral("Remote rename")}});
    QVERIFY(remoteProxy.isPending(remoteId));
    QVERIFY(remoteProxy.busy());
    QCOMPARE(remoteProxy.pendingCount(), 1);
    QTRY_COMPARE_WITH_TIMEOUT(remoteFinished.size(), 1, 10000);
    QCOMPARE(remoteFinished.first().at(0).toString(), remoteId);
    QCOMPARE(remoteFinished.first().at(1).toString(), QStringLiteral("renameJob"));
    QCOMPARE(remoteFinished.first().at(2).toString(), QStringLiteral("completed"));
    QVERIFY(!remoteProxy.isPending(remoteId));
    QVERIFY(!remoteProxy.busy());
    QCOMPARE(remoteProxy.pendingCount(), 0);
}

void RemoteIdentityTest::remoteCommandFailureSurfacesAndClears()
{
    // A failed remote command must reach the user through the workspace error,
    // and a later command must clear it. This covers the QML dispatch path that
    // the other remote tests never exercise.
    QTemporaryDir state(QDir(QCoreApplication::applicationDirPath()).filePath("remote-command-error-XXXXXX"));
    QVERIFY(state.isValid());
    const auto workerDirectory = QDir(state.path()).filePath("worker");
    worker::WorkerServer workerServer(workerDirectory);
    QCOMPARE(workerServer.start(), worker::WorkerServer::StartResult::Started);
    worker::WorkerClient worker(workerDirectory, {}, {});
    worker.connectToWorker(false);
    QTRY_COMPARE_WITH_TIMEOUT(worker.connectionState(), QStringLiteral("ready"), 10000);
    workspace::Workspace workspace(QDir(state.path()).filePath("workspace.sqlite"));
    QVERIFY(workspace.initialize());
    QVERIFY(workspace.createJob("Remote error", "custom"));
    const auto jobId = testsupport::jobJson(workspace).first().toMap().value("id").toString();
    QVERIFY(workspace.addPoint(jobId, "Point", QUuid::createUuid().toString(),
                               {{"microphone", "Mic"},
                                {"interface", "Input"},
                                {"calibrator", "Calibrator"},
                                {"sourceSnapshot", QJsonObject{{"gain", 0}}}}));
    QVERIFY(workspace.prepareMeasurement(jobId, "Measurement", "Operator"));
    const auto measurementId = testsupport::measurementJson(workspace).first().toMap().value("id").toString();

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
    auto serviceSources = std::make_shared<SourceList>(nullptr, false);
    service.setSourceList(serviceSources);
    attachHostCommands(service, &workspace, &worker, serviceSources, generator);
    service.setWorkspaceServices(&workspace, &worker);
    service.setControlEnabled(true);
    remote::Network server, client;
    QVERIFY(server.configureServer(certificate, key, pairing.secret, 0));
    // Reject every renameJob so the QML error path is exercised.
    server.setTcpCallback([&](const QHostAddress&& address, const QByteArray&& data) {
        const auto request = QJsonDocument::fromJson(data).object();
        if (request.value("message") == "command" && request.value("operation") == "renameJob") {
            return QJsonDocument(QJsonObject{{"message", "commandResult"},
                                             {"protocolVersion", remote::PROTOCOL_VERSION},
                                             {"commandId", request.value("commandId")},
                                             {"operation", "renameJob"},
                                             {"state", "rejected"},
                                             {"error", "The job name is not allowed."}})
                .toJson(QJsonDocument::Compact);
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
    auto* host = qobject_cast<remote::Client*>(manager.hosts().first().value<QObject*>());
    QVERIFY(host);
    QTRY_COMPARE_WITH_TIMEOUT(host->connectionState(), QString("connected"), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(!host->workspaceSnapshotView()->measurementObjects().isEmpty(), 10000);

    control::Host transition(host);
    QSignalSpy transitionCommands(&transition, &control::Host::commandFinished);

    provideTestQmlServices();
    QQmlEngine engine;
    qmlservices::provide(&manager);
    qmlservices::provide(&service);
    qmlservices::provide(&workspace);
    qmlservices::provide(&worker);
    provideTestHostCommands(&workspace, &worker);
    qmlservices::provide(clientSources.get());
    provideTestAppearance(false);
    QQmlComponent component(&engine, "OpenForkMeasure.Measurements", "MeasurementsWindow");
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    std::unique_ptr<QObject> window(
        component.createWithInitialProperties({{"remoteHostContext", QVariant::fromValue(static_cast<QObject*>(host))},
                                               {"remoteMeasurementId", measurementId}}));
    QVERIFY2(window, qPrintable(component.errorString()));
    auto* quickWindow = qobject_cast<QQuickWindow*>(window.get());
    QVERIFY(quickWindow);
    quickWindow->show();
    QVERIFY(QTest::qWaitForWindowExposed(quickWindow));

    auto* preparation = window->findChild<QObject*>("setupPane");
    QVERIFY(preparation);
    QVERIFY(preparation->property("measurementWorkspace").value<QObject*>());

    {
        QQmlComponent setupComponent(&engine, "OpenForkMeasure.Measurements", "SetupPane");
        QVERIFY2(setupComponent.isReady(), qPrintable(setupComponent.errorString()));
        std::unique_ptr<QObject> setup(setupComponent.createWithInitialProperties(
            {{"backend", preparation->property("measurementWorkspace")}, {"selectedJobId", jobId}}));
        QVERIFY2(setup, qPrintable(setupComponent.errorString()));
        auto* setupItem = qobject_cast<QQuickItem*>(setup.get());
        QVERIFY(setupItem);
        setupItem->setParentItem(quickWindow->contentItem());
        QTRY_VERIFY(setup->property("jobEditable").toBool());
        const auto jobPointId = testsupport::jobJson(workspace)
                                    .first()
                                    .toMap()
                                    .value("points")
                                    .toList()
                                    .first()
                                    .toMap()
                                    .value("id")
                                    .toString();
        QObject* edit = nullptr;
        QObject* remove = nullptr;
        QTRY_VERIFY((edit = findVisual(setupItem, "editMeasurementPoint-" + jobPointId)) &&
                    (remove = findVisual(setupItem, "deleteMeasurementPoint-" + jobPointId)));
        QVERIFY(!edit->property("enabled").toBool());
        QVERIFY(!remove->property("enabled").toBool());
        auto* backend = qobject_cast<control::Host*>(preparation->property("measurementWorkspace").value<QObject*>());
        QVERIFY(backend);
        QSignalSpy denied(backend, &control::Host::commandFinished);
        QVERIFY(!backend
                     ->call("updatePoint", {{"jobId", jobId},
                                            {"jobPointId", jobPointId},
                                            {"name", QString("Remote edit")},
                                            {"sourceId", QString()},
                                            {"chain", QVariantMap{}}})
                     .isEmpty());
        QVERIFY(!backend->call("deletePoint", {{"jobId", jobId}, {"jobPointId", jobPointId}}).isEmpty());
        QTRY_COMPARE(denied.size(), 2);
        for (const auto& reply : denied) {
            QCOMPARE(reply.at(2).toString(), QString("denied"));
            QVERIFY(reply.at(3).toString().contains("not permitted remotely"));
        }
    }

    // Issue a command the server rejects, then confirm the error is visible.
    QVERIFY(QMetaObject::invokeMethod(preparation, "runCommand", Q_ARG(QString, QString("renameJob")),
                                      Q_ARG(QVariant, (QVariantMap{{"jobId", jobId}, {"name", "Rejected"}}))));
    auto* workspaceBackend = preparation->property("measurementWorkspace").value<QObject*>();
    QVERIFY(workspaceBackend);
    QTRY_VERIFY_WITH_TIMEOUT(!workspaceBackend->property("lastError").toString().isEmpty(), 10000);
    QVERIFY(workspaceBackend->property("lastError").toString().contains("not allowed"));

    // A second command must clear the previous error before it completes.
    QVERIFY(QMetaObject::invokeMethod(preparation, "runCommand", Q_ARG(QString, QString("renameJob")),
                                      Q_ARG(QVariant, (QVariantMap{{"jobId", jobId}, {"name", "Rejected again"}}))));
    QTRY_VERIFY_WITH_TIMEOUT(workspaceBackend->property("lastError").toString().isEmpty() ||
                                 !workspaceBackend->property("lastError").toString().contains("not allowed"),
                             10000);
    QTest::qWait(100);
    QCOMPARE(transitionCommands.size(), 0);

    auto* profile = window->findChild<QObject*>("measurementProfileDialog");
    QVERIFY(profile);
    const QVariant job = testsupport::jobJson(workspace).first().toMap();
    QVERIFY(QMetaObject::invokeMethod(profile, "openFor", Q_ARG(QVariant, job), Q_ARG(QVariant, QVariant())));
    QTRY_VERIFY(profile->property("visible").toBool());
    QVERIFY(preparation->setProperty("awaitRemotePoint", true));
    remote::Client otherHost(nullptr);
    otherHost.setDiscoveryEnabled(false);
    QVERIFY(window->setProperty("remoteHostContext", QVariant::fromValue(static_cast<QObject*>(&otherHost))));
    QTRY_VERIFY(!profile->property("visible").toBool());
    QVERIFY(!preparation->property("awaitRemotePoint").toBool());
    window.reset();

    transitionCommands.clear();
    const auto removedHostCommand =
        transition.call("renameJob", {{"jobId", jobId}, {"name", QString("Before host removal")}});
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
    QVERIFY2(remote::Identity::loadOrCreate(QDir(state.path()).filePath("identity"), certificate, key, error),
             qPrintable(error));
    const auto code = remote::Identity::createPairingCode(certificate);
    remote::PairingCode pairing;
    QVERIFY(remote::Identity::parsePairingCode(code, pairing));
    remote::Network server;
    QVERIFY(server.configureServer(certificate, key, pairing.secret, 0));
    const auto nodeId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto transferId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    bool oversized = false;
    bool traversal = false;
    bool badFolder = false;
    server.setTcpCallback([&](const QHostAddress&&, const QByteArray&& data) {
        const auto request = QJsonDocument::fromJson(data).object();
        const auto message = request.value("message").toString();
        QJsonObject result{{"message", message}, {"protocolVersion", remote::PROTOCOL_VERSION}};
        if (message == "hello") {
            result["uuid"] = nodeId;
            result["port"] = server.port();
            result["sources"] = QJsonArray{};
        } else if (message == "workspaceSnapshot") {
            result["measurements"] = QJsonArray{};
        } else if (message == "reportBegin") {
            result["transferId"] = transferId;
            result["state"] = "pending";
        } else if (message == "reportStatus") {
            result["transferId"] = transferId;
            result["state"] = "ready";
            result["reportId"] = QUuid::createUuid().toString(QUuid::WithoutBraces);
            result["folder"] = badFolder ? QStringLiteral("../escape") : QStringLiteral("Job_Point_20261124-1155Z");
            QJsonArray files;
            for (const auto* name : {"Job_Point_20261124-1155Z.json", "Job_Point_20261124-1155Z.pdf", "manifest.json"})
                files.append(QJsonObject{
                    {"name", traversal && QByteArray(name).endsWith(".json") && !QByteArray(name).startsWith("manifest")
                                 ? QStringLiteral("../escape.json")
                                 : QString::fromLatin1(name)},
                    {"size", oversized ? 65537 : 3},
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
        QVERIFY(!result.at(1).toMap().value("error").toString().isEmpty());
        QCOMPARE(QDir(output).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size(), 0);
    }
    oversized = false;
    badFolder = true;
    const auto badFolderId = client.exportReport(QUuid::createUuid().toString(QUuid::WithoutBraces),
                                                 QUrl::fromLocalFile(output), "en", false);
    QVERIFY(!badFolderId.isEmpty());
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
    QVERIFY(!finished.takeFirst().at(1).toMap().value("error").toString().isEmpty());
    QCOMPARE(QDir(output).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size(), 0);
    badFolder = false;
    traversal = true;
    const auto id = client.exportReport(QUuid::createUuid().toString(QUuid::WithoutBraces), QUrl::fromLocalFile(output),
                                        "en", false);
    QVERIFY(!id.isEmpty());
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
    QVERIFY(!finished.takeFirst().at(1).toMap().value("error").toString().isEmpty());
    QVERIFY(!QFileInfo::exists(QDir(state.path()).filePath("escape.json")));
    QCOMPARE(QDir(output).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size(), 0);
}

void RemoteIdentityTest::reportExportRunsOnTheLowPriorityPoolAndKeepsTheHostResponsive()
{
    ReportHost host;
    QVERIFY(host.open());
    host.hold();
    QVERIFY(host.ask(host.beginRequest()));
    QCOMPARE(host.response.value("message").toString(), QStringLiteral("reportBegin"));
    QCOMPARE(host.response.value("state").toString(), QStringLiteral("pending"));
    const auto transferId = host.response.value("transferId").toString();
    QVERIFY(!QUuid(transferId).isNull());
    QVERIFY(!host.response.contains("files") && !host.response.contains("reportId"));
    QTRY_COMPARE_WITH_TIMEOUT(host.stagingStarted.load(), 1, 10000);
    QVERIFY(host.workspace.reportExportRunning());

    // The export is held in its staging phase: the host still answers other requests and reports pending.
    QElapsedTimer timer;
    timer.start();
    QVERIFY(host.ask({{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", "workspaceSnapshot"}}));
    QCOMPARE(host.response.value("message").toString(), QStringLiteral("workspaceSnapshot"));
    QVERIFY(host.ask(ReportHost::transferRequest("reportStatus", transferId)));
    QCOMPARE(host.response.value("message").toString(), QStringLiteral("reportStatus"));
    QCOMPARE(host.response.value("state").toString(), QStringLiteral("pending"));
    QVERIFY2(timer.elapsed() < 5000, qPrintable(QString::number(timer.elapsed())));

    // The staging thread is the Workspace's single low-priority pool thread.
    QVERIFY(host.stagingThread.load() != nullptr);
    QVERIFY(host.stagingThread.load() != QThread::currentThread());
    QCOMPARE(host.stagingThread.load()->priority(), QThread::LowPriority);

    host.release();
    QVERIFY(host.settle(transferId));
    QCOMPARE(host.response.value("state").toString(), QStringLiteral("ready"));
    QVERIFY(!QUuid(host.response.value("reportId").toString()).isNull());
    QVERIFY(!host.response.value("folder").toString().isEmpty());
    QCOMPARE(host.response.value("files").toArray().size(), 3);
    QVERIFY(!host.workspace.reportExportRunning());
}

void RemoteIdentityTest::reportTransferIsPolledDownloadedAndReleased()
{
    ReportHost host;
    QVERIFY(host.open());
    QVERIFY(host.ask(host.beginRequest()));
    const auto transferId = host.response.value("transferId").toString();
    QVERIFY(host.settle(transferId));
    QCOMPARE(host.response.value("state").toString(), QStringLiteral("ready"));
    const auto files = host.response.value("files").toArray();
    const auto folder = host.response.value("folder").toString();
    QCOMPARE(files.size(), 3);
    QCOMPARE(host.storedFolders(), QStringList{folder});

    // The chunks of a ready transfer are unchanged, and a repeated status answers the same payload.
    const auto first = files.first().toObject();
    QVERIFY(host.ask({{"protocolVersion", remote::PROTOCOL_VERSION},
                      {"message", "reportChunk"},
                      {"transferId", transferId},
                      {"name", first.value("name")},
                      {"offset", 0}}));
    QCOMPARE(host.response.value("message").toString(), QStringLiteral("reportChunk"));
    QVERIFY(!QByteArray::fromBase64(host.response.value("data").toString().toLatin1()).isEmpty());
    QVERIFY(host.ask(ReportHost::transferRequest("reportStatus", transferId)));
    QCOMPARE(host.response.value("files").toArray(), files);

    QVERIFY(host.ask(ReportHost::transferRequest("reportEnd", transferId)));
    QCOMPARE(host.response.value("message").toString(), QStringLiteral("reportEnd"));
    QVERIFY(host.storedFolders().isEmpty());
    QVERIFY(host.ask(ReportHost::transferRequest("reportStatus", transferId)));
    QCOMPARE(host.response.value("message").toString(), QStringLiteral("error"));
    QVERIFY(host.ask(ReportHost::transferRequest("reportStatus", QUuid::createUuid().toString(QUuid::WithoutBraces))));
    QCOMPARE(host.response.value("message").toString(), QStringLiteral("error"));
    QVERIFY(host.ask({{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", "reportStatus"}}));
    QCOMPARE(host.response.value("message").toString(), QStringLiteral("error"));
}

void RemoteIdentityTest::reportFailureAndBusyAreReported()
{
    ReportHost host;
    QVERIFY(host.open());
    host.hold();
    QVERIFY(host.ask(host.beginRequest()));
    const auto transferId = host.response.value("transferId").toString();
    QTRY_COMPARE_WITH_TIMEOUT(host.stagingStarted.load(), 1, 10000);

    // One export at a time: a second begin is refused, a chunk of the pending transfer is not served.
    QVERIFY(host.ask(host.beginRequest()));
    QCOMPARE(host.response.value("message").toString(), QStringLiteral("error"));
    QVERIFY2(host.response.value("string").toString().contains("busy"),
             qPrintable(host.response.value("string").toString()));
    QVERIFY(host.ask({{"protocolVersion", remote::PROTOCOL_VERSION},
                      {"message", "reportChunk"},
                      {"transferId", transferId},
                      {"name", "manifest.json"},
                      {"offset", 0}}));
    QCOMPARE(host.response.value("message").toString(), QStringLiteral("error"));

    // Losing the staging folder makes the staging phase fail; the error reaches the poller and nothing stays.
    for (const auto& name : host.storedFolders())
        QVERIFY(QDir(QDir(host.reports).filePath(name)).removeRecursively());
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Cannot write report file"));
    host.release();
    QVERIFY(host.settle(transferId));
    QCOMPARE(host.response.value("state").toString(), QStringLiteral("failed"));
    QVERIFY(!host.response.value("error").toString().isEmpty());
    QVERIFY(!host.response.contains("files"));
    QVERIFY(host.storedFolders().isEmpty());
    QVERIFY(host.ask(ReportHost::transferRequest("reportEnd", transferId)));
    QCOMPARE(host.response.value("message").toString(), QStringLiteral("reportEnd"));
    QVERIFY(host.ask(ReportHost::transferRequest("reportStatus", transferId)));
    QCOMPARE(host.response.value("message").toString(), QStringLiteral("error"));

    // The host accepts the next export once the failed one is over.
    host.workspace.setExportStagingHook({});
    QVERIFY(host.ask(host.beginRequest()));
    QCOMPARE(host.response.value("state").toString(), QStringLiteral("pending"));
    QVERIFY(host.settle(host.response.value("transferId").toString()));
    QCOMPARE(host.response.value("state").toString(), QStringLiteral("ready"));
}

void RemoteIdentityTest::reportTransfersExpireWithoutLeaking()
{
    ReportHost host;
    QVERIFY(host.open());
    host.service.setReportTransferLifetime(400);

    // A finished transfer nobody collects is removed with its folder once it expired.
    QVERIFY(host.ask(host.beginRequest()));
    QVERIFY(host.settle(host.response.value("transferId").toString()));
    QCOMPARE(host.response.value("state").toString(), QStringLiteral("ready"));
    QCOMPARE(host.storedFolders().size(), 1);
    QTest::qWait(600);
    QVERIFY(host.ask(ReportHost::transferRequest("reportStatus", QUuid::createUuid().toString(QUuid::WithoutBraces))));
    QVERIFY(host.storedFolders().isEmpty());

    // reportEnd of a pending transfer only releases the entry: the export completes on its own, stays
    // journaled and its folder is removed because nobody is waiting for it.
    host.hold();
    QVERIFY(host.ask(host.beginRequest()));
    const auto ended = host.response.value("transferId").toString();
    QTRY_COMPARE_WITH_TIMEOUT(host.stagingStarted.load(), 1, 10000);
    QVERIFY(host.ask(ReportHost::transferRequest("reportEnd", ended)));
    QCOMPARE(host.response.value("message").toString(), QStringLiteral("reportEnd"));
    QVERIFY(host.ask(ReportHost::transferRequest("reportStatus", ended)));
    QCOMPARE(host.response.value("message").toString(), QStringLiteral("error"));
    host.release();
    QTRY_VERIFY_WITH_TIMEOUT(!host.workspace.reportExportRunning(), 20000);
    QVERIFY(host.storedFolders().isEmpty());
    QCOMPARE(host.journaledReports(), 2);

    // A pending transfer nobody polls expires; the finished export is removed as well.
    QVERIFY(host.ask(host.beginRequest()));
    const auto abandoned = host.response.value("transferId").toString();
    QTRY_COMPARE_WITH_TIMEOUT(host.stagingStarted.load(), 2, 10000);
    QTest::qWait(600);
    QVERIFY(host.ask(ReportHost::transferRequest("reportStatus", abandoned)));
    QCOMPARE(host.response.value("message").toString(), QStringLiteral("error"));
    host.release();
    QTRY_VERIFY_WITH_TIMEOUT(!host.workspace.reportExportRunning(), 20000);
    QVERIFY(host.storedFolders().isEmpty());
    QCOMPARE(host.journaledReports(), 3);
    host.workspace.setExportStagingHook({});
    QVERIFY(host.ask(host.beginRequest()));
    QVERIFY(host.settle(host.response.value("transferId").toString()));
    QCOMPARE(host.response.value("state").toString(), QStringLiteral("ready"));
}

void RemoteIdentityTest::unpairedPeerCannotPollReportStatus()
{
    ReportHost host;
    QVERIFY(host.open());
    host.hold();
    QVERIFY(host.ask(host.beginRequest()));
    const auto transferId = host.response.value("transferId").toString();

    // A peer with the right certificate pin but a wrong secret gets no answer at all.
    remote::Network intruder;
    intruder.setPeerCredentials(host.pairing.fingerprint, QByteArray(32, 'x'));
    int answers = 0, refused = 0;
    remote::Network::responseErrorCallbacks callbacks{host.context, [&answers](const QByteArray&) { ++answers; },
                                                      [&refused]() { ++refused; }};
    intruder.sendTCP(
        QJsonDocument(ReportHost::transferRequest("reportStatus", transferId)).toJson(QJsonDocument::Compact),
        QStringLiteral("127.0.0.1"), host.server.port(), callbacks);
    QTRY_COMPARE_WITH_TIMEOUT(refused, 1, 10000);
    QCOMPARE(answers, 0);
    host.release();
    QVERIFY(host.settle(transferId));
    QCOMPARE(host.response.value("state").toString(), QStringLiteral("ready"));
}

void RemoteIdentityTest::clientPollsCancelsAndGivesUp()
{
    ReportHost host;
    QVERIFY(host.open());
    remote::Client client(nullptr);
    client.setDiscoveryEnabled(false);
    client.setSourceList(std::make_shared<SourceList>(nullptr, false));
    client.connectHost("127.0.0.1", host.server.port(), host.code);
    QTRY_COMPARE_WITH_TIMEOUT(client.connectionState(), QStringLiteral("connected"), 10000);
    const auto output = QDir(host.state.path()).filePath("output");
    QVERIFY(QDir().mkpath(output));
    QSignalSpy finished(&client, &remote::Client::reportExportFinished);
    const auto start = [&]() {
        return client.exportReport(host.measurementId, QUrl::fromLocalFile(output), "en", false);
    };

    // The client polls while the host stages, downloads when it is ready and leaves nothing on the host.
    host.hold();
    auto id = start();
    QVERIFY(!id.isEmpty());
    QTRY_COMPARE_WITH_TIMEOUT(host.stagingStarted.load(), 1, 10000);
    QTest::qWait(700);
    QCOMPARE(finished.size(), 0);
    host.release();
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 20000);
    auto result = finished.takeFirst();
    QCOMPARE(result.at(0).toString(), id);
    QVERIFY2(result.at(1).toMap().value("error").toString().isEmpty(),
             qPrintable(result.at(1).toMap().value("error").toString()));
    QVERIFY(QFileInfo::exists(result.at(1).toMap().value("pdf").toUrl().toLocalFile()));
    QCOMPARE(exportedreport::folders(output).size(), 1);
    QTRY_VERIFY_WITH_TIMEOUT(host.storedFolders().isEmpty(), 10000);

    // A busy host is reported to the user.
    host.hold();
    QVERIFY(host.ask(host.beginRequest()));
    const auto busyTransfer = host.response.value("transferId").toString();
    QTRY_COMPARE_WITH_TIMEOUT(host.stagingStarted.load(), 2, 10000);
    id = start();
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
    result = finished.takeFirst();
    QVERIFY2(result.at(1).toMap().value("error").toString().contains("busy"),
             qPrintable(result.at(1).toMap().value("error").toString()));
    host.release();
    QVERIFY(host.settle(busyTransfer));
    QVERIFY(host.ask(ReportHost::transferRequest("reportEnd", busyTransfer)));
    QVERIFY(host.storedFolders().isEmpty());

    // Cancelling stops the client at once; the host export completes and its folder is released.
    id = start();
    QTRY_COMPARE_WITH_TIMEOUT(host.stagingStarted.load(), 3, 10000);
    QVERIFY(client.cancelReportExport(id));
    QVERIFY(!client.cancelReportExport(id));
    QCOMPARE(finished.size(), 1);
    result = finished.takeFirst();
    QCOMPARE(result.at(0).toString(), id);
    QVERIFY(!result.at(1).toMap().value("error").toString().isEmpty());
    host.release();
    QTRY_VERIFY_WITH_TIMEOUT(!host.workspace.reportExportRunning(), 20000);
    QTRY_VERIFY_WITH_TIMEOUT(host.storedFolders().isEmpty(), 10000);
    QCOMPARE(exportedreport::folders(output).size(), 1);

    // The client gives up when the host does not finish within its waiting limit.
    client.setReportWaitLimit(1000);
    id = start();
    QTRY_COMPARE_WITH_TIMEOUT(host.stagingStarted.load(), 4, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
    result = finished.takeFirst();
    QCOMPARE(result.at(0).toString(), id);
    QVERIFY(result.at(1).toMap().value("error").toString().contains("in time"));
    host.release();
    QTRY_VERIFY_WITH_TIMEOUT(!host.workspace.reportExportRunning(), 20000);
    QTRY_VERIFY_WITH_TIMEOUT(host.storedFolders().isEmpty(), 10000);
    client.setReportWaitLimit(10 * 60 * 1000);

    // Dropping the connection ends a pending export on the client; the host removes the unclaimed folder
    // when the transfer expires.
    host.service.setReportTransferLifetime(500);
    id = start();
    QTRY_COMPARE_WITH_TIMEOUT(host.stagingStarted.load(), 5, 10000);
    client.stop();
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
    QVERIFY(!finished.takeFirst().at(1).toMap().value("error").toString().isEmpty());
    host.release();
    QTRY_VERIFY_WITH_TIMEOUT(!host.workspace.reportExportRunning(), 20000);
    QTest::qWait(700);
    QVERIFY(host.ask(ReportHost::transferRequest("reportStatus", QUuid::createUuid().toString(QUuid::WithoutBraces))));
    QVERIFY(host.storedFolders().isEmpty());
    QCOMPARE(exportedreport::folders(output).size(), 1);
    QCOMPARE(host.journaledReports(), 5);
}

void RemoteIdentityTest::checkCaptureOwnershipIsBounded()
{
    QTemporaryDir state;
    QVERIFY(state.isValid());
    worker::WorkerServer server(QDir(state.path()).filePath("worker"));
    auto failNextStart = std::make_shared<std::atomic_bool>(false);
    setSyntheticWorkerInput(server, [failNextStart]() { return failNextStart->exchange(false) ? 0.0f : 0.1f; }, 1);
    QCOMPARE(server.start(), worker::WorkerServer::StartResult::Started);

    worker::WorkerClient worker(QDir(state.path()).filePath("worker"), {}, {});
    worker.connectToWorker(false);
    QTRY_COMPARE_WITH_TIMEOUT(worker.connectionState(), QStringLiteral("ready"), 10000);

    workspace::Workspace workspace(QDir(state.path()).filePath("workspace.sqlite"));
    workspace.setRecordingSourceResolver([](const QString&, const QJsonObject&, QJsonObject& binding, QString&) {
        binding = {{"device", "synthetic"}, {"channel", 0}, {"channels", 1}, {"sampleRate", 48000}};
        return true;
    });
    QVERIFY(workspace.initialize());
    QVERIFY(workspace.createJob("Check capacity", "custom"));
    const auto jobId = testsupport::jobJson(workspace).first().toMap().value("id").toString();
    const auto sourceId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QJsonObject sourceSnapshot{{"gain", 0}, {"dataChannel", 1}};
    for (int index = 0; index < 9; ++index)
        QVERIFY(workspace.addPoint(jobId, QString("Point %1").arg(index + 1), sourceId,
                                   {{"microphone", "Mic"},
                                    {"interface", "Input"},
                                    {"calibrator", "Calibrator"},
                                    {"sourceSnapshot", sourceSnapshot}}));
    QVERIFY(workspace.prepareMeasurement(jobId, "Check capacity", "Operator"));
    const auto points = testsupport::measurementJson(workspace).first().toMap().value("points").toList();
    QCOMPARE(points.size(), 9);
    auto sources = std::make_shared<SourceList>(nullptr, false);
    control::Commands commands(&workspace, &worker, sources, std::make_shared<Generator>(nullptr));

    const auto startCheck = [&](int index) {
        return commands.execute("captureCheck",
                                {{"measurementPointId", points.at(index).toMap().value("id").toString()},
                                 {"phase", "pre"},
                                 {"referenceDb", 94},
                                 {"frequencyHz", 1000},
                                 {"durationSeconds", 3},
                                 {"confirmed", true}},
                                control::Origin::Local);
    };
    QStringList captureIds;
    for (int batchStart = 0; batchStart < 8; batchStart += 4) {
        const auto firstCapture = captureIds.size();
        for (int index = batchStart; index < batchStart + 4; ++index) {
            const auto started = startCheck(index);
            QCOMPARE(started.state, CommandState::Pending);
            const auto captureId = started.result.value("captureId").toString();
            QVERIFY(!QUuid(captureId).isNull());
            captureIds.append(captureId);
        }
        const auto batchIsComplete = [&]() {
            for (auto index = firstCapture; index < captureIds.size(); ++index) {
                const auto recording = worker.recordingFor(captureIds.at(index));
                if (recording.state != QStringLiteral("stopped") || !recording.fresh)
                    return false;
            }
            return true;
        };
        QTRY_VERIFY_WITH_TIMEOUT(batchIsComplete(), 20000);
    }
    QCOMPARE(commands.checkSnapshots().size(), 8);
    const auto full = startCheck(8);
    QCOMPARE(full.state, CommandState::Failed);
    QVERIFY(full.error.contains("Too many pending check captures"));

    const auto retry = startCheck(0);
    QCOMPARE(retry.state, CommandState::Pending);
    const auto retryId = retry.result.value("captureId").toString();
    QVERIFY(!QUuid(retryId).isNull());
    captureIds.append(retryId);
    QCOMPARE(commands.checkSnapshots().size(), 8);

    const auto releasedId = captureIds.at(1);
    QCOMPARE(commands.execute("releaseCheckCapture", {{"captureId", releasedId}}, control::Origin::Local).state,
             CommandState::Completed);
    QTRY_COMPARE_WITH_TIMEOUT(commands.checkSnapshots().size(), 7, 10000);
    const auto archiveDirectory = worker.recordingFor(releasedId).directory;
    QVERIFY(!archiveDirectory.isEmpty());
    QVERIFY(QFileInfo::exists(QDir(archiveDirectory).filePath("measurement.json")));

    const auto newSubject = startCheck(8);
    QCOMPARE(newSubject.state, CommandState::Pending);
    const auto newSubjectId = newSubject.result.value("captureId").toString();
    captureIds.append(newSubjectId);
    QCOMPARE(commands.checkSnapshots().size(), 8);

    for (const auto& captureId : std::as_const(captureIds))
        QCOMPARE(commands.execute("releaseCheckCapture", {{"captureId", captureId}}, control::Origin::Local).state,
                 CommandState::Completed);
    QTRY_VERIFY_WITH_TIMEOUT(worker.recordingFor(retryId).state == QStringLiteral("recording"), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(worker.recordingFor(newSubjectId).state == QStringLiteral("recording"), 10000);
    QVERIFY(worker.stopRecording(retryId));
    QVERIFY(worker.stopRecording(newSubjectId));
    QTRY_COMPARE_WITH_TIMEOUT(commands.checkSnapshots().size(), 0, 10000);
    failNextStart->store(true);
    const auto failedStart = startCheck(8);
    QCOMPARE(failedStart.state, CommandState::Pending);
    const auto failedId = failedStart.result.value("captureId").toString();
    QTRY_VERIFY_WITH_TIMEOUT(worker.recordingFor(failedId).state == QStringLiteral("failed") ||
                                 worker.recordingFor(failedId).state == QStringLiteral("incomplete"),
                             10000);
    QTRY_COMPARE_WITH_TIMEOUT(commands.checkSnapshots().size(), 0, 10000);
}

void RemoteIdentityTest::locationCaptureUsesHostCommands()
{
    QTemporaryDir state;
    QVERIFY(state.isValid());
    worker::WorkerServer server(QDir(state.path()).filePath("worker"));
    auto captureIndex = std::make_shared<std::atomic_int>(0);
    setSyntheticWorkerInput(
        server, [captureIndex]() { return captureIndex->fetch_add(1) == 0 ? 0.1f : 0.14f; }, 80, 3840);
    QCOMPARE(server.start(), worker::WorkerServer::StartResult::Started);

    worker::WorkerClient worker(QDir(state.path()).filePath("worker"), {}, {});
    worker.connectToWorker(false);
    QTRY_COMPARE_WITH_TIMEOUT(worker.connectionState(), QStringLiteral("ready"), 10000);

    workspace::Workspace workspace(QDir(state.path()).filePath("workspace.sqlite"));
    QJsonObject source{{"gain", 0}, {"dataChannel", 1}};
    workspace.setRecordingSourceResolver(
        [&](const QString&, const QJsonObject& expected, QJsonObject& binding, QString& error) {
            if (expected != source) {
                error = "The source changed.";
                return false;
            }
            binding = {{"device", "synthetic"}, {"channel", 0}, {"channels", 1}, {"sampleRate", 48000}};
            return true;
        });
    workspace.setLocationAdjuster([&](const QString&, const QJsonObject& expected, const QJsonObject& correction,
                                      QJsonObject& updated, QString& error) {
        if (expected != source) {
            error = "The source changed.";
            return false;
        }
        source["locationCorrection"] = correction;
        updated = source;
        return true;
    });
    QVERIFY(workspace.initialize());
    QVERIFY(workspace.createJob("Location Host flow", "custom"));
    const auto jobId = testsupport::jobJson(workspace).first().toMap().value("id").toString();
    const auto sourceId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QVERIFY(workspace.addPoint(
        jobId, "Monitoring", sourceId,
        {{"microphone", "Mic"}, {"interface", "Input"}, {"calibrator", "Calibrator"}, {"sourceSnapshot", source}}));
    QVERIFY(workspace.prepareMeasurement(jobId, "Location Host flow", "Operator"));
    const auto measurementPointId = testsupport::measurementJson(workspace)
                                        .first()
                                        .toMap()
                                        .value("points")
                                        .toList()
                                        .first()
                                        .toMap()
                                        .value("id")
                                        .toString();

    auto sources = std::make_shared<SourceList>(nullptr, false);
    control::Commands commands(&workspace, &worker, sources, std::make_shared<Generator>(nullptr));
    control::Host host(&workspace, &worker, &commands, sources.get());
    QSignalSpy finished(&host, &control::Host::commandFinished);
    const QJsonObject signal{{"kind", "external-pink-noise"}, {"unchangedConfirmed", true}};
    const auto captureAt = [&](const QString& position, const QString& baselineId, const QString& name,
                               QString& captureId) {
        const auto previous = finished.size();
        const auto requestId = host.call("captureLocation", {{"measurementPointId", measurementPointId},
                                                             {"position", position},
                                                             {"locationName", name},
                                                             {"durationSeconds", 15},
                                                             {"signalSettings", signal},
                                                             {"baselineId", baselineId},
                                                             {"confirmed", true}});
        QVERIFY(!requestId.isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(finished.size() > previous, 10000);
        QCOMPARE(finished.at(previous).at(0).toString(), requestId);
        QCOMPARE(finished.at(previous).at(2).toString(), QStringLiteral("pending"));
        captureId = finished.at(previous).at(4).toMap().value("captureId").toString();
        QVERIFY(!QUuid(captureId).isNull());
        QTRY_COMPARE_WITH_TIMEOUT(worker.recordingFor(captureId).state, QStringLiteral("stopped"), 120000);
        QTRY_VERIFY_WITH_TIMEOUT(worker.recordingFor(captureId).fresh, 10000);
    };
    const auto inspectAt = [&](const QString& captureId, QVariantMap& result) {
        const auto previous = finished.size();
        const auto requestId =
            host.call("inspectLocation", {{"measurementPointId", measurementPointId}, {"captureId", captureId}});
        QVERIFY(!requestId.isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(finished.size() > previous, 10000);
        QCOMPARE(finished.at(previous).at(0).toString(), requestId);
        QCOMPARE(finished.at(previous).at(2).toString(), QStringLiteral("completed"));
        result = finished.at(previous).at(4).toMap();
    };

    QString baselineId;
    captureAt("measurement", {}, "Monitoring", baselineId);
    QVariantMap baseline;
    inspectAt(baselineId, baseline);
    QCOMPARE(baseline.value("captureId").toString(), baselineId);
    QString targetId;
    captureAt("target", baselineId, "Audience", targetId);
    QVariantMap target;
    inspectAt(targetId, target);
    QCOMPARE(target.value("captureId").toString(), targetId);

    const auto previous = finished.size();
    const auto applyId = host.call("applyLocation", {{"measurementPointId", measurementPointId},
                                                     {"baselineId", baselineId},
                                                     {"targetId", targetId},
                                                     {"confirmed", true}});
    QVERIFY(!applyId.isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(finished.size() > previous, 10000);
    QCOMPARE(finished.at(previous).at(0).toString(), applyId);
    QCOMPARE(finished.at(previous).at(2).toString(), QStringLiteral("completed"));
    QCOMPARE(finished.at(previous).at(4).toMap().value("id").metaType().id(), QMetaType::QString);
    QVERIFY(!source.value("locationCorrection").toObject().isEmpty());
    QVERIFY(commands.checkSnapshots().isEmpty());
    QVERIFY(QFileInfo::exists(QDir(worker.recordingFor(baselineId).directory).filePath("measurement.json")));
}

void RemoteIdentityTest::recordingContinuesAcrossNetworkLoss()
{
    QTemporaryDir state(QDir(QCoreApplication::applicationDirPath()).filePath("remote-recording-XXXXXX"));
    QVERIFY(state.isValid());
    const auto workerDirectory = QDir(state.path()).filePath("worker");
    worker::WorkerServer workerServer(workerDirectory);
    workerServer.setInputOpener([](const QString&, InputDevice* endpoint, const audio::Format& format) {
        auto* stream = new audio::Stream(format);
        auto* timer = new QTimer(stream);
        auto frame = std::make_shared<quint64>(0);
        auto samples = std::make_shared<std::vector<float>>(3840, 0.1f);
        const auto start = QDateTime::currentMSecsSinceEpoch();
        endpoint->open(QIODevice::WriteOnly);
        QObject::connect(timer, &QTimer::timeout, stream, [endpoint, frame, start, samples]() {
            const audio::InputTiming timing{
                *frame, qint64(*frame * 1000000000 / 48000), start + qint64(*frame * 1000 / 48000),
                audio::InputTiming::DevicePositionValid | audio::InputTiming::MonotonicTimeValid |
                    audio::InputTiming::UtcTimeValid};
            endpoint->writePacket(reinterpret_cast<const char*>(samples->data()),
                                  qint64(samples->size() * sizeof(float)), timing);
            *frame += samples->size();
        });
        QObject::connect(stream, &audio::Stream::closeMe, stream, [stream, timer, endpoint]() {
            timer->stop();
            endpoint->close();
            stream->deleteLater();
        });
        timer->start(80);
        return stream;
    });
    QCOMPARE(workerServer.start(), worker::WorkerServer::StartResult::Started);
    worker::WorkerClient worker(workerDirectory, {}, {});
    worker.connectToWorker(false);
    QTRY_COMPARE_WITH_TIMEOUT(worker.connectionState(), QStringLiteral("ready"), 10000);
    workspace::Workspace workspace(QDir(state.path()).filePath("workspace.sqlite"));
    bool sourceChanged = false;
    workspace.setRecordingSourceResolver([&](const QString&, const QJsonObject&, QJsonObject& binding, QString& error) {
        if (sourceChanged) {
            error = "changed";
            return false;
        }
        binding = {{"device", "synthetic"}, {"channel", 0}, {"channels", 1}, {"sampleRate", 48000}};
        return true;
    });
    workspace.setAcousticGainAdjuster([](const QString&, const QJsonObject& original, double gainDb,
                                         const std::optional<QJsonObject>&, QJsonObject& updated, QString&) {
        updated = original;
        updated["gain"] = gainDb;
        return true;
    });
    QVERIFY(workspace.initialize());
    QVERIFY(workspace.createJob("Recording continuity", "custom"));
    const auto jobId = testsupport::jobJson(workspace).first().toMap().value("id").toString();
    QVERIFY(workspace.addPoint(jobId, "Point", QUuid::createUuid().toString(),
                               {{"microphone", "Mic"},
                                {"interface", "Input"},
                                {"calibrator", "Calibrator"},
                                {"sourceSnapshot", QJsonObject{{"gain", 0}}}}));
    QVERIFY(workspace.prepareMeasurement(jobId, "Recording", "Operator"));
    const auto measurement = testsupport::measurementJson(workspace).first().toMap();
    const auto measurementId = measurement.value("id").toString();
    const auto measurementPointId = measurement.value("points").toList().first().toMap().value("id").toString();
    QSslCertificate certificate;
    QSslKey key;
    QString error;
    QVERIFY2(remote::Identity::loadOrCreate(QDir(state.path()).filePath("identity"), certificate, key, error),
             qPrintable(error));
    remote::PairingCode pairing;
    const auto pairingCode = remote::Identity::createPairingCode(certificate);
    QVERIFY(remote::Identity::parsePairingCode(pairingCode, pairing));
    auto generator = std::make_shared<Generator>(nullptr);
    remote::Server service(generator);
    auto serviceSources = std::make_shared<SourceList>(nullptr, false);
    service.setSourceList(serviceSources);
    attachHostCommands(service, &workspace, &worker, serviceSources, generator);
    service.setWorkspaceServices(&workspace, &worker);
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
    server.setTcpCallback([&](const QHostAddress&& address, const QByteArray&& data) {
        const auto request = QJsonDocument::fromJson(data).object();
        if (request.value("message") == "command" && request.value("operation") == "stopRecording" &&
            request.value("arguments").toObject().value("measurementId").toString() == measurementId &&
            simulatedStopReply != StopReply::Normal) {
            const auto reply = std::exchange(simulatedStopReply, StopReply::Normal);
            if (reply == StopReply::Invalid)
                return QByteArray("{}");
            return QJsonDocument(QJsonObject{{"message", "commandResult"},
                                             {"protocolVersion", remote::PROTOCOL_VERSION},
                                             {"commandId", request.value("commandId")},
                                             {"operation", "stopRecording"},
                                             {"state", "pending"}})
                .toJson(QJsonDocument::Compact);
        }
        auto result = service.tcpCallback(std::move(address), std::move(data));
        if (request.value("message") == "workspaceSnapshot" && (simulateStoppedStatus || simulateUnavailableWorker ||
                                                                simulateStaleStatus || simulatedClockOffsetSeconds)) {
            auto snapshot = QJsonDocument::fromJson(result).object();
            if (simulateStoppedStatus || simulateStaleStatus || simulatedClockOffsetSeconds) {
                auto recordings = snapshot.value("recordings").toObject();
                auto recording = recordings.value(measurementId).toObject();
                if (simulateStoppedStatus) {
                    recording["state"] = "stopped";
                    recording["pendingCommand"] = "";
                }
                if (simulateStaleStatus) {
                    recording["statusAgeMs"] = 5000;
                    recording["lastUpdateUtc"] =
                        QDateTime::currentDateTimeUtc().addSecs(600).toString(Qt::ISODateWithMs);
                } else if (simulatedClockOffsetSeconds)
                    recording["lastUpdateUtc"] =
                        QDateTime::fromString(recording.value("lastUpdateUtc").toString(), Qt::ISODateWithMs)
                            .addSecs(simulatedClockOffsetSeconds)
                            .toString(Qt::ISODateWithMs);
                recordings[measurementId] = recording;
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
    auto send = [&](const QJsonObject& request) {
        remote::Network::responseErrorCallbacks callbacks{context,
                                                          [&](const QByteArray& data) {
                                                              response = QJsonDocument::fromJson(data).object();
                                                              ++replies;
                                                          },
                                                          [&]() { ++failures; }};
        client.sendTCP(QJsonDocument(request).toJson(QJsonDocument::Compact), "127.0.0.1", server.port(), callbacks);
    };
    auto command = [&](const QString& operation, const QJsonObject& arguments) {
        return QJsonObject{{"protocolVersion", remote::PROTOCOL_VERSION},
                           {"message", "command"},
                           {"commandId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                           {"operation", operation},
                           {"arguments", arguments}};
    };
    {
        remote::Client manager(nullptr);
        manager.setDiscoveryEnabled(false);
        auto clientSources = std::make_shared<SourceList>(nullptr, false);
        manager.setSourceList(clientSources);
        manager.addHost("127.0.0.1", server.port(), pairingCode);
        auto* host = qobject_cast<remote::Client*>(manager.hosts().first().value<QObject*>());
        QVERIFY(host);
        QTRY_COMPARE_WITH_TIMEOUT(host->connectionState(), QString("connected"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!host->workspaceSnapshotView()->measurementObjects().isEmpty(), 10000);
        const auto remotePoint = host->workspaceSnapshotView()->measurementObjects().first()->points().first();
        provideTestQmlServices();
        QQmlEngine engine;
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError>& errors) { warnings.append(errors); });
        qmlservices::provide(&manager);
        qmlservices::provide(&service);
        qmlservices::provide(&workspace);
        qmlservices::provide(&worker);
        provideTestHostCommands(&workspace, &worker);
        qmlservices::provide(clientSources.get());
        provideTestAppearance(false);
        QQmlComponent component(&engine, "OpenForkMeasure.Measurements", "MeasurementsWindow");
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> window(component.createWithInitialProperties(
            {{"remoteHostContext", QVariant::fromValue(static_cast<QObject*>(host))},
             {"remoteMeasurementId", measurementId}}));
        QVERIFY2(window, qPrintable(component.errorString()));
        auto* quickWindow = qobject_cast<QQuickWindow*>(window.get());
        QVERIFY(quickWindow);
        quickWindow->show();
        auto* calibration = window->findChild<QObject*>("capturedCheckDialog");
        auto* location = window->findChild<QObject*>("guidedLocationCorrection");
        QVERIFY(calibration && location);
        QVERIFY(QMetaObject::invokeMethod(calibration, "openFor", Q_ARG(workspace::MeasurementPoint, remotePoint),
                                          Q_ARG(QString, QString("pre"))));
        auto* duration = calibration->findChild<QObject*>("acousticDuration");
        auto* startCheck = calibration->findChild<QObject*>("startAcousticCheck");
        auto* stopCheck = calibration->findChild<QObject*>("stopAcousticCheck");
        QVERIFY(duration && startCheck && stopCheck);
        QVERIFY(duration->setProperty("value", 30));
        QTRY_VERIFY_WITH_TIMEOUT(startCheck->property("enabled").toBool(), 10000);
        QVERIFY(QMetaObject::invokeMethod(startCheck, "clicked"));
        QTRY_VERIFY_WITH_TIMEOUT(!calibration->property("operationId").toString().isEmpty(), 10000);
        const auto calibrationId = calibration->property("operationId").toString();
        QTRY_VERIFY_WITH_TIMEOUT(stopCheck->property("enabled").toBool(), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!worker.recordingFor(calibrationId).points.isEmpty() &&
                                     worker.recordingFor(calibrationId).points.first().committedFrameCount.value_or(0) >
                                         0,
                                 10000);
        QSignalSpy commandReplies(host, &remote::Client::commandFinished);
        QVERIFY(QMetaObject::invokeMethod(stopCheck, "clicked"));
        // The proxy owns the remote command id, so the pane only tracks its own
        // request id; the reply itself still has to arrive as pending.
        QVERIFY(!calibration->property("pendingRequestId").toString().isEmpty());
        QVERIFY(!stopCheck->property("enabled").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(!commandReplies.isEmpty(), 10000);
        QCOMPARE(commandReplies.first().at(1).toMap().value("state").toString(), QString("pending"));
        QVERIFY(calibration->property("inspectionError").toString().isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(worker.recordingFor(calibrationId).state, QString("stopped"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!calibration->property("busy").toBool(), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(calibration->property("inspectionError").toString().contains("selected duration"),
                                 10000);
        QVERIFY(!calibration->property("preview").toMap().contains("digest"));
        QTRY_COMPARE_WITH_TIMEOUT(worker.statusSnapshot().activeMeasurements, 0, 10000);
        QTRY_VERIFY_WITH_TIMEOUT(startCheck->property("enabled").toBool(), 10000);
        QVERIFY(duration->setProperty("value", 3));
        QVERIFY(QMetaObject::invokeMethod(startCheck, "clicked"));
        QTRY_VERIFY_WITH_TIMEOUT(!calibration->property("operationId").toString().isEmpty() &&
                                     calibration->property("operationId").toString() != calibrationId,
                                 10000);
        QTRY_VERIFY_WITH_TIMEOUT(calibration->property("preview").toMap().contains("digest"), 15000);
        auto* saveCheck = calibration->findChild<QObject*>("saveCapturedCheck");
        QVERIFY(saveCheck);
        QTRY_VERIFY_WITH_TIMEOUT(saveCheck->property("enabled").toBool(), 10000);
        QVERIFY(QMetaObject::invokeMethod(saveCheck, "clicked"));
        QTRY_VERIFY_WITH_TIMEOUT(!calibration->property("visible").toBool(), 10000);
        QCOMPARE(testsupport::measurementJson(workspace)
                     .first()
                     .toMap()
                     .value("points")
                     .toList()
                     .first()
                     .toMap()
                     .value("checks")
                     .toList()
                     .size(),
                 1);

        QVERIFY(QMetaObject::invokeMethod(location, "openFor", Q_ARG(workspace::MeasurementPoint, remotePoint)));
        auto* unchanged = location->findChild<QObject*>("locationSignalUnchanged");
        auto* startLocation = location->findChild<QObject*>("startLocationCheck");
        auto* stopLocation = location->findChild<QObject*>("stopLocationCheck");
        QVERIFY(unchanged && startLocation && stopLocation);
        QVERIFY(unchanged->setProperty("checked", true));
        QTRY_VERIFY_WITH_TIMEOUT(startLocation->property("enabled").toBool(), 10000);
        QVERIFY(QMetaObject::invokeMethod(startLocation, "clicked"));
        QTRY_VERIFY_WITH_TIMEOUT(!location->property("operationId").toString().isEmpty(), 10000);
        const auto locationId = location->property("operationId").toString();
        QTRY_VERIFY_WITH_TIMEOUT(stopLocation->property("enabled").toBool(), 10000);
        send(command("captureLocation",
                     {{"measurementPointId", remotePoint.id},
                      {"position", "measurement"},
                      {"locationName", remotePoint.snapshot.name},
                      {"durationSeconds", 15},
                      {"signalSettings", QJsonObject{{"kind", "external-pink-noise"}, {"unchangedConfirmed", true}}},
                      {"confirmed", true}}));
        QTRY_COMPARE_WITH_TIMEOUT(replies, 1, 10000);
        QCOMPARE(response.value("state").toString(), QStringLiteral("rejected"));
        QVERIFY(response.value("error").toString().contains("already pending"));
        commandReplies.clear();
        QVERIFY(QMetaObject::invokeMethod(stopLocation, "clicked"));
        QVERIFY(!location->property("pendingRequestId").toString().isEmpty());
        QVERIFY(!stopLocation->property("enabled").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(!commandReplies.isEmpty(), 10000);
        QCOMPARE(commandReplies.first().at(1).toMap().value("state").toString(), QString("pending"));
        // The early stop may already have been inspected; then only the short-capture message is acceptable.
        const auto locationError = location->property("error").toString();
        QVERIFY2(locationError.isEmpty() || locationError.contains("shorter than 20 seconds"),
                 qPrintable(locationError));
        QTRY_COMPARE_WITH_TIMEOUT(worker.recordingFor(locationId).state, QString("stopped"), 10000);
        const auto locationScreenshots = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
        if (!locationScreenshots.isEmpty()) {
            QTest::qWait(1500);
            QVERIFY(quickWindow->grabWindow().save(QDir(locationScreenshots).filePath("location-check.png")));
        }
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }
    replies = 0;
    send(command("captureLocation",
                 {{"measurementPointId", measurementPointId},
                  {"position", "measurement"},
                  {"locationName", "FOH"},
                  {"durationSeconds", 15},
                  {"signalSettings", QJsonObject{{"kind", "external-pink-noise"}, {"unchangedConfirmed", true}}},
                  {"confirmed", false}}));
    QTRY_COMPARE_WITH_TIMEOUT(replies, 1, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("rejected"));
    QVERIFY(response.value("error").toString().contains("explicit confirmation"));
    replies = 0;
    send(command("captureCheck", {{"measurementPointId", measurementPointId},
                                  {"phase", "pre"},
                                  {"referenceDb", 94},
                                  {"frequencyHz", 1000},
                                  {"durationSeconds", 3},
                                  {"confirmed", false}}));
    QTRY_COMPARE_WITH_TIMEOUT(replies, 1, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("rejected"));
    QVERIFY(response.value("error").toString().contains("explicit confirmation"));
    send(command("captureCheck", {{"measurementPointId", measurementPointId},
                                  {"phase", "pre"},
                                  {"referenceDb", 94},
                                  {"frequencyHz", 1000},
                                  {"durationSeconds", 3.5},
                                  {"confirmed", true}}));
    QTRY_COMPARE_WITH_TIMEOUT(replies, 2, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("rejected"));
    QVERIFY(response.value("error").toString().contains("whole-second duration"));
    send(command("captureCheck", {{"measurementPointId", measurementPointId},
                                  {"phase", "pre"},
                                  {"referenceDb", 94},
                                  {"frequencyHz", 1000},
                                  {"durationSeconds", 3},
                                  {"confirmed", true}}));
    QTRY_COMPARE_WITH_TIMEOUT(replies, 3, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("pending"));
    const auto checkId = response.value("result").toObject().value("captureId").toString();
    QVERIFY(!QUuid(checkId).isNull());
    send(command("captureCheck", {{"measurementPointId", measurementPointId},
                                  {"phase", "pre"},
                                  {"referenceDb", 94},
                                  {"frequencyHz", 1000},
                                  {"durationSeconds", 3},
                                  {"confirmed", true}}));
    QTRY_COMPARE_WITH_TIMEOUT(replies, 4, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("rejected"));
    QVERIFY(response.value("error").toString().contains("already pending"));
    QTRY_COMPARE_WITH_TIMEOUT(worker.recordingFor(checkId).state, QStringLiteral("stopped"), 15000);
    QTRY_VERIFY_WITH_TIMEOUT(worker.recordingFor(checkId).fresh, 10000);
    worker.disconnectFromWorker();
    QTRY_VERIFY_WITH_TIMEOUT(worker.connectionState() != QStringLiteral("ready"), 10000);
    send(command("inspectCapturedCheck", {{"measurementPointId", measurementPointId}, {"captureId", checkId}}));
    QTRY_COMPARE_WITH_TIMEOUT(replies, 5, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("rejected"));
    QVERIFY(response.value("error").toString().contains("fresh, completed check capture"));
    worker.connectToWorker(false);
    QTRY_COMPARE_WITH_TIMEOUT(worker.connectionState(), QStringLiteral("ready"), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(worker.recordingFor(checkId).fresh, 10000);
    send(command("inspectCapturedCheck", {{"measurementPointId", measurementPointId},
                                          {"captureId", QUuid::createUuid().toString(QUuid::WithoutBraces)}}));
    QTRY_COMPARE_WITH_TIMEOUT(replies, 6, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("rejected"));
    QVERIFY(response.value("error").toString().contains("fresh, completed check capture"));
    send(command("inspectCapturedCheck", {{"measurementPointId", measurementPointId}, {"captureId", checkId}}));
    QTRY_COMPARE_WITH_TIMEOUT(replies, 7, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("completed"));
    const auto digest = response.value("result").toObject().value("digest").toString();
    QVERIFY(!digest.isEmpty());
    send(command("recordCapturedCheck", {{"measurementPointId", measurementPointId},
                                         {"captureId", checkId},
                                         {"expectedDigest", digest},
                                         {"applyGain", true}}));
    QTRY_COMPARE_WITH_TIMEOUT(replies, 8, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("completed"));
    QCOMPARE(response.value("result").toObject().value("id").toString(), measurementId);
    QVERIFY(std::abs(response.value("result")
                         .toObject()
                         .value("points")
                         .toArray()
                         .first()
                         .toObject()
                         .value("snapshot")
                         .toObject()
                         .value("chain")
                         .toObject()
                         .value("sourceSnapshot")
                         .toObject()
                         .value("gain")
                         .toDouble()) > 0.1);
    replies = 0;
    send(command("prepareRecording", {{"measurementId", measurementId}, {"confirmedUnvalidated", true}}));
    QTRY_COMPARE_WITH_TIMEOUT(replies, 1, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("rejected"));
    QVERIFY(response.value("error").toString().contains("repeat the captured pre-check"));
    replies = 0;
    send(command("captureCheck", {{"measurementPointId", measurementPointId},
                                  {"phase", "pre"},
                                  {"referenceDb", 94},
                                  {"frequencyHz", 1000},
                                  {"durationSeconds", 3},
                                  {"confirmed", true}}));
    QTRY_COMPARE_WITH_TIMEOUT(replies, 1, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("pending"));
    const auto followupCheckId = response.value("result").toObject().value("captureId").toString();
    QTRY_COMPARE_WITH_TIMEOUT(worker.recordingFor(followupCheckId).state, QStringLiteral("stopped"), 15000);
    QTRY_VERIFY_WITH_TIMEOUT(worker.recordingFor(followupCheckId).fresh, 10000);
    replies = 0;
    send(command("inspectCapturedCheck", {{"measurementPointId", measurementPointId}, {"captureId", followupCheckId}}));
    QTRY_COMPARE_WITH_TIMEOUT(replies, 1, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("completed"));
    const auto followupDigest = response.value("result").toObject().value("digest").toString();
    send(command("recordCapturedCheck", {{"measurementPointId", measurementPointId},
                                         {"captureId", followupCheckId},
                                         {"expectedDigest", followupDigest}}));
    QTRY_COMPARE_WITH_TIMEOUT(replies, 2, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("completed"));
    replies = 0;
    send(command("prepareRecording", {{"measurementId", measurementId}, {"confirmedUnvalidated", true}}));
    QTRY_COMPARE_WITH_TIMEOUT(replies, 1, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("completed"));
    send({{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", "workspaceSnapshot"}});
    QTRY_COMPARE_WITH_TIMEOUT(replies, 2, 10000);
    sourceChanged = true;
    send(command("startRecording", {{"measurementId", measurementId}, {"confirmed", true}}));
    QTRY_COMPARE_WITH_TIMEOUT(replies, 3, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("rejected"));
    sourceChanged = false;
    const auto start = command("startRecording", {{"measurementId", measurementId}, {"confirmed", true}});
    send(start);
    QTRY_COMPARE_WITH_TIMEOUT(replies, 4, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("pending"));
    QTRY_COMPARE_WITH_TIMEOUT(worker.recordingFor(measurementId).state, QStringLiteral("recording"), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(worker.statusSnapshot().activeMeasurements > 0, 10000);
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
        auto* host = qobject_cast<remote::Client*>(manager.hosts().first().value<QObject*>());
        QVERIFY(host);
        QTRY_COMPARE_WITH_TIMEOUT(host->connectionState(), QStringLiteral("connected"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(
            host->workspaceSnapshotView()->recordings().forMeasurement(measurementId).state == "recording", 10000);
        provideTestQmlServices();
        QQmlEngine engine;
        QList<QQmlError> qmlWarnings;
        connect(&engine, &QQmlEngine::warnings, this,
                [&](const QList<QQmlError>& warnings) { qmlWarnings.append(warnings); });
        qmlservices::provide(&manager);
        qmlservices::provide(&service);
        qmlservices::provide(&workspace);
        qmlservices::provide(&worker);
        provideTestHostCommands(&workspace, &worker);
        qmlservices::provide(clientSources.get());
        provideTestAppearance(false);
        QQmlComponent component(&engine, "OpenForkMeasure.Measurements", "MeasurementsWindow");
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> window(component.createWithInitialProperties(
            {{"remoteHostContext", QVariant::fromValue(static_cast<QObject*>(host))},
             {"remoteMeasurementId", measurementId}}));
        QVERIFY2(window, qPrintable(component.errorString()));
        auto* quickWindow = qobject_cast<QQuickWindow*>(window.get());
        QVERIFY(quickWindow);
        quickWindow->show();
        auto* dashboard = findVisual(quickWindow->contentItem(), "measurementDashboard");
        QVERIFY(dashboard);
        QTRY_VERIFY_WITH_TIMEOUT(dashboard->property("current").toBool(), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(dashboard->property("duration").toDouble() >= 2.0, 10000);
        const auto recording = dashboard->property("recording").value<workspace::Recording>();
        QCOMPARE(recording.measurementId, measurementId);
        QVERIFY(!recording.points.isEmpty());
        QCOMPARE(window->property("page").toInt(), static_cast<int>(MeasurementPage::Live));
        QVERIFY(window->setProperty("page", static_cast<int>(MeasurementPage::Overview)));
        auto* remoteStop = findVisual(quickWindow->contentItem(), "remoteStop");
        auto* remoteStart = findVisual(quickWindow->contentItem(), "remoteStart");
        QVERIFY(remoteStop && remoteStart);
        QTRY_VERIFY(remoteStop->isVisible() && remoteStop->isEnabled());
        QVERIFY(!remoteStart->isVisible());
        QVERIFY(window->setProperty("page", static_cast<int>(MeasurementPage::Live)));
        const auto screenshots = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
        if (!screenshots.isEmpty()) {
            for (const bool dark : {false, true}) {
                provideTestAppearance(dark);
                provideTestTheme(engine, dark);
                QTest::qWait(250);
                QVERIFY(quickWindow->grabWindow().save(
                    QDir(screenshots).filePath(QString("remote-recording-%1.png").arg(dark ? "dark" : "light"))));
            }
        }

        std::unique_ptr<QObject> navigationWindow(component.create());
        QVERIFY2(navigationWindow, qPrintable(component.errorString()));
        auto* navigationQuickWindow = qobject_cast<QQuickWindow*>(navigationWindow.get());
        QVERIFY(navigationQuickWindow);
        navigationQuickWindow->show();
        auto* pane = navigationWindow->findChild<QObject*>("measurementsView");
        QVERIFY(pane);
        QVERIFY(QMetaObject::invokeMethod(pane, "selectRemoteMeasurement",
                                          Q_ARG(QVariant, QVariant::fromValue(static_cast<QObject*>(host))),
                                          Q_ARG(QVariant, measurementId)));
        QVERIFY(pane->setProperty("page", static_cast<int>(MeasurementPage::Overview)));
        remoteStop = findVisual(navigationQuickWindow->contentItem(), "remoteStop");
        QVERIFY(remoteStop && remoteStop->isEnabled());
        auto* calibration = navigationWindow->findChild<QObject*>("capturedCheckDialog");
        auto* location = navigationWindow->findChild<QObject*>("guidedLocationCorrection");
        QVERIFY(calibration && location);
        QVERIFY(calibration->setProperty("operationId", measurementId));
        QVERIFY(location->setProperty("operationId", measurementId));
        for (const int offset : {-600, 600}) {
            simulatedClockOffsetSeconds = offset;
            QTRY_VERIFY_WITH_TIMEOUT(
                qAbs(QDateTime::fromString(
                         host->workspaceSnapshotView()->recordings().forMeasurement(measurementId).lastUpdateUtc,
                         Qt::ISODateWithMs)
                         .secsTo(QDateTime::currentDateTimeUtc()) +
                     offset) < 10,
                10000);
            QTRY_VERIFY_WITH_TIMEOUT(dashboard->property("current").toBool(), 3000);
            QTRY_VERIFY(calibration->property("captureFresh").toBool());
            QTRY_VERIFY(location->property("fresh").toBool());
            remoteStop = findVisual(navigationQuickWindow->contentItem(), "remoteStop");
            QVERIFY(remoteStop && remoteStop->isEnabled());
        }
        QVERIFY(calibration->setProperty("operationId", ""));
        QVERIFY(location->setProperty("operationId", ""));
        simulatedClockOffsetSeconds = 0;
        QTRY_VERIFY_WITH_TIMEOUT(
            qAbs(QDateTime::fromString(
                     host->workspaceSnapshotView()->recordings().forMeasurement(measurementId).lastUpdateUtc,
                     Qt::ISODateWithMs)
                     .secsTo(QDateTime::currentDateTimeUtc())) < 5,
            10000);
        bool invalidatedOnReconnect = false;
        const auto reconnectCheck = connect(host, &remote::Client::connectionStateChanged, this, [&]() {
            if (host->connectionState() == "connected")
                invalidatedOnReconnect = host->recordingStatusAgeMs(measurementId) < 0;
        });
        manager.reconnectHost(host);
        QTRY_COMPARE_WITH_TIMEOUT(host->connectionState(), QString("connected"), 10000);
        QVERIFY(invalidatedOnReconnect);
        disconnect(reconnectCheck);
        QTRY_VERIFY_WITH_TIMEOUT(host->recordingStatusAgeMs(measurementId) >= 0, 10000);
        QSignalSpy snapshots(host, &remote::Client::workspaceSnapshotChanged);
        delayNextSnapshotMs = 750;
        QTRY_VERIFY_WITH_TIMEOUT(!snapshots.isEmpty(), 10000);
        const auto hostAge = host->workspaceSnapshotView()->recordings().forMeasurement(measurementId).statusAgeMs;
        QVERIFY(hostAge >= 0 && hostAge < 4000);
        QVERIFY(host->recordingStatusAgeMs(measurementId) >= hostAge + 700);
        QCOMPARE(host->recordingStatusAgeMs("missing"), qint64(-1));
        remoteStop = findVisual(navigationQuickWindow->contentItem(), "remoteStop");
        QVERIFY(remoteStop && remoteStop->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(remoteStop, "clicked"));
        auto* remoteCard = findVisual(navigationQuickWindow->contentItem(), "remoteMeasurementCard");
        QVERIFY(remoteCard);
        auto* confirmation = remoteCard->findChild<QObject*>("remoteRecordingConfirmation");
        QPointer<QObject> openConfirmation(confirmation);
        QVERIFY(openConfirmation && openConfirmation->property("visible").toBool());
        simulateStaleStatus = true;
        QTRY_VERIFY_WITH_TIMEOUT(findVisual(navigationQuickWindow->contentItem(), "remoteStop") &&
                                     !findVisual(navigationQuickWindow->contentItem(), "remoteStop")->isEnabled(),
                                 10000);
        QTest::qWait(100);
        QVERIFY2(openConfirmation && openConfirmation->property("visible").toBool(),
                 "Remote confirmation must remain open across workspace snapshots");
        QVERIFY(QMetaObject::invokeMethod(openConfirmation.data(), "accept"));
        QVERIFY(host->host()->recordingCommands().forMeasurement(measurementId).id.isEmpty());
        QCOMPARE(worker.recordingFor(measurementId).state, QString("recording"));
        simulateStaleStatus = false;
        QTRY_VERIFY_WITH_TIMEOUT(findVisual(navigationQuickWindow->contentItem(), "remoteStop") &&
                                     findVisual(navigationQuickWindow->contentItem(), "remoteStop")->isEnabled(),
                                 10000);

        remoteStop = findVisual(navigationQuickWindow->contentItem(), "remoteStop");
        QVERIFY(QMetaObject::invokeMethod(remoteStop, "clicked"));
        remoteCard = findVisual(navigationQuickWindow->contentItem(), "remoteMeasurementCard");
        QVERIFY(remoteCard);
        confirmation = remoteCard->findChild<QObject*>("remoteRecordingConfirmation");
        openConfirmation = confirmation;
        QVERIFY(openConfirmation && openConfirmation->property("visible").toBool());
        simulateUnavailableWorker = true;
        QTRY_COMPARE_WITH_TIMEOUT(host->workspaceSnapshotView()->workerState(), QString("disconnected"), 10000);
        QTest::qWait(100);
        QVERIFY(openConfirmation && openConfirmation->property("visible").toBool());
        remoteStop = findVisual(navigationQuickWindow->contentItem(), "remoteStop");
        QVERIFY(remoteStop && !remoteStop->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(openConfirmation.data(), "accept"));
        QVERIFY(host->host()->recordingCommands().forMeasurement(measurementId).id.isEmpty());
        simulateUnavailableWorker = false;
        QTRY_VERIFY_WITH_TIMEOUT(findVisual(navigationQuickWindow->contentItem(), "remoteStop") &&
                                     findVisual(navigationQuickWindow->contentItem(), "remoteStop")->isEnabled(),
                                 10000);

        simulatedStopReply = StopReply::Pending;
        remoteStop = findVisual(navigationQuickWindow->contentItem(), "remoteStop");
        QVERIFY(QMetaObject::invokeMethod(remoteStop, "clicked"));
        remoteCard = findVisual(navigationQuickWindow->contentItem(), "remoteMeasurementCard");
        QVERIFY(remoteCard);
        confirmation = remoteCard->findChild<QObject*>("remoteRecordingConfirmation");
        QVERIFY(confirmation && QMetaObject::invokeMethod(confirmation, "accept"));
        QCOMPARE(host->host()->recordingCommands().forMeasurement(measurementId).state, QString("sending"));
        auto* pinnedStop = findVisual(dashboard, "stopMeasurementRecording");
        QVERIFY(pinnedStop && !pinnedStop->isEnabled());
        host->workspaceSnapshotChanged();
        QCOMPARE(host->host()->recordingCommands().forMeasurement(measurementId).state, QString("sending"));
        QVERIFY(QMetaObject::invokeMethod(pane, "selectMeasurement", Q_ARG(QVariant, measurementId)));
        QTRY_COMPARE_WITH_TIMEOUT(host->host()->recordingCommands().forMeasurement(measurementId).state,
                                  QString("pending"), 10000);
        snapshots.clear();
        QTRY_VERIFY_WITH_TIMEOUT(!snapshots.isEmpty(), 10000);
        QVERIFY(QMetaObject::invokeMethod(pane, "selectRemoteMeasurement",
                                          Q_ARG(QVariant, QVariant::fromValue(static_cast<QObject*>(host))),
                                          Q_ARG(QVariant, measurementId)));
        QVERIFY(pane->setProperty("page", static_cast<int>(MeasurementPage::Overview)));
        remoteCard = findVisual(navigationQuickWindow->contentItem(), "remoteMeasurementCard");
        QVERIFY(remoteCard);
        QCOMPARE(remoteCard->property("commandState").toInt(), static_cast<int>(RecordingCommandState::Pending));
        QVERIFY(remoteCard->property("waitingForWorker").toBool());
        remoteStop = findVisual(navigationQuickWindow->contentItem(), "remoteStop");
        QVERIFY(remoteStop && !remoteStop->isEnabled());

        simulateUnavailableWorker = true;
        QTRY_COMPARE_WITH_TIMEOUT(host->host()->recordingCommands().forMeasurement(measurementId).state,
                                  QString("unknown"), 10000);
        QVERIFY(!host->host()->acknowledgeUnknownRecordingCommand(measurementId));
        manager.disconnectHost(host);
        QCOMPARE(host->connectionState(), QString("offline"));
        QCOMPARE(host->host()->recordingCommands().forMeasurement(measurementId).state, QString("unknown"));
        QVERIFY(!host->host()->acknowledgeUnknownRecordingCommand(measurementId));
        QCOMPARE(host->host()->pendingCount(), 1);
        simulateUnavailableWorker = false;
        manager.reconnectHost(host);
        QTRY_COMPARE_WITH_TIMEOUT(host->connectionState(), QString("connected"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(host->host()->recordingCommands().forMeasurement(measurementId).reviewable, 10000);
        QCOMPARE(host->host()->recordingCommands().forMeasurement(measurementId).state, QString("unknown"));

        simulateStoppedStatus = true;
        simulateStaleStatus = true;
        QTRY_COMPARE_WITH_TIMEOUT(host->workspaceSnapshotView()->recordings().forMeasurement(measurementId).state,
                                  QString("stopped"), 10000);
        QCOMPARE(host->host()->recordingCommands().forMeasurement(measurementId).state, QString("unknown"));
        simulateStaleStatus = false;
        QSignalSpy pendingCountChanges(host->host(), &control::Host::pendingCountChanged);
        QTRY_COMPARE_WITH_TIMEOUT(host->host()->recordingCommands().forMeasurement(measurementId).state,
                                  QString("confirmed"), 10000);
        QVERIFY(!host->host()->recordingCommands().forMeasurement(measurementId).busy);
        QCOMPARE(host->host()->pendingCount(), 0);
        QCOMPARE(pendingCountChanges.size(), 1);
        simulateStoppedStatus = false;
        QTRY_COMPARE_WITH_TIMEOUT(host->workspaceSnapshotView()->recordings().forMeasurement(measurementId).state,
                                  QString("recording"), 10000);
        remoteStop = findVisual(navigationQuickWindow->contentItem(), "remoteStop");
        QVERIFY(remoteStop && remoteStop->isEnabled());

        simulatedStopReply = StopReply::Invalid;
        QVERIFY(QMetaObject::invokeMethod(remoteStop, "clicked"));
        remoteCard = findVisual(navigationQuickWindow->contentItem(), "remoteMeasurementCard");
        QVERIFY(remoteCard);
        confirmation = remoteCard->findChild<QObject*>("remoteRecordingConfirmation");
        QVERIFY(confirmation && QMetaObject::invokeMethod(confirmation, "accept"));
        simulateUnavailableWorker = true;
        QVERIFY(QMetaObject::invokeMethod(pane, "selectMeasurement", Q_ARG(QVariant, measurementId)));
        QTRY_COMPARE_WITH_TIMEOUT(host->host()->recordingCommands().forMeasurement(measurementId).state,
                                  QString("unknown"), 10000);
        QVERIFY(!host->host()->acknowledgeUnknownRecordingCommand(measurementId));
        QVERIFY(QMetaObject::invokeMethod(pane, "selectRemoteMeasurement",
                                          Q_ARG(QVariant, QVariant::fromValue(static_cast<QObject*>(host))),
                                          Q_ARG(QVariant, measurementId)));
        QVERIFY(pane->setProperty("page", static_cast<int>(MeasurementPage::Overview)));
        remoteCard = findVisual(navigationQuickWindow->contentItem(), "remoteMeasurementCard");
        QVERIFY(remoteCard);
        QCOMPARE(remoteCard->property("commandState").toInt(), static_cast<int>(RecordingCommandState::Unknown));
        QVERIFY(remoteCard->property("commandMessage").toString().contains("Invalid command response"));
        QVERIFY(remoteCard->property("waitingForWorker").toBool());
        remoteStop = findVisual(navigationQuickWindow->contentItem(), "remoteStop");
        QVERIFY(remoteStop && !remoteStop->isEnabled());
        QVERIFY(pane->setProperty("page", static_cast<int>(MeasurementPage::Live)));
        auto* review = findVisual(navigationQuickWindow->contentItem(), "reviewUnconfirmedRemoteCommand");
        QVERIFY(review);
        QTRY_VERIFY(review->isVisible() && !review->isEnabled());
        simulateUnavailableWorker = false;
        QTRY_VERIFY_WITH_TIMEOUT(review->isEnabled(), 10000);
        QVERIFY(QMetaObject::invokeMethod(review, "clicked"));
        auto* retryConfirmation = navigationWindow->findChild<QObject*>("remoteRetryConfirmation");
        QVERIFY(retryConfirmation);
        QVERIFY(QMetaObject::invokeMethod(pane, "selectMeasurement", Q_ARG(QVariant, measurementId)));
        QVERIFY(QMetaObject::invokeMethod(retryConfirmation, "accept"));
        QCOMPARE(host->host()->recordingCommands().forMeasurement(measurementId).state, QString("unknown"));
        QVERIFY(QMetaObject::invokeMethod(pane, "selectRemoteMeasurement",
                                          Q_ARG(QVariant, QVariant::fromValue(static_cast<QObject*>(host))),
                                          Q_ARG(QVariant, measurementId)));
        QTRY_VERIFY(review->isVisible() && review->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(review, "clicked"));
        QTest::keyClick(navigationQuickWindow, Qt::Key_Escape);
        QTRY_VERIFY(!retryConfirmation->property("visible").toBool());
        QCOMPARE(host->host()->recordingCommands().forMeasurement(measurementId).state, QString("unknown"));
        QVERIFY(QMetaObject::invokeMethod(review, "clicked"));
        const auto originalSize = navigationQuickWindow->size();
        const auto originalFont = navigationWindow->property("font").value<QFont>();
        auto largeFont = originalFont;
        largeFont.setPixelSize(22);
        QVERIFY(navigationWindow->setProperty("font", largeFont));
        navigationQuickWindow->resize(600, 540);
        auto* confirmAction = retryConfirmation->findChild<QQuickItem*>("confirmAction");
        QVERIFY(confirmAction);
        QTRY_VERIFY(confirmAction->isVisible() && confirmAction->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(
            confirmAction->mapToScene(QPointF()).x() + confirmAction->width() <= navigationQuickWindow->width() &&
                confirmAction->mapToScene(QPointF()).y() + confirmAction->height() <= navigationQuickWindow->height(),
            5000);
        const auto confirmOrigin = confirmAction->mapToScene(QPointF());
        QVERIFY(confirmOrigin.x() >= 0 && confirmOrigin.y() >= 0);
        QVERIFY(confirmOrigin.x() + confirmAction->width() <= navigationQuickWindow->width() &&
                confirmOrigin.y() + confirmAction->height() <= navigationQuickWindow->height());
        if (!screenshots.isEmpty()) {
            for (const bool dark : {false, true}) {
                provideTestAppearance(dark);
                provideTestTheme(engine, dark);
                QTest::qWait(250);
                QVERIFY(navigationQuickWindow->grabWindow().save(
                    QDir(screenshots).filePath(QString("remote-review-%1.png").arg(dark ? "dark" : "light"))));
            }
        }
        QTRY_VERIFY_WITH_TIMEOUT(
            host->hasFreshWorkspaceSnapshot() && host->host()->workerState() == QStringLiteral("ready"), 10000);
        QVERIFY(QMetaObject::invokeMethod(retryConfirmation, "accept"));
        QTRY_COMPARE_WITH_TIMEOUT(host->host()->recordingCommands().forMeasurement(measurementId).state,
                                  QString("acknowledged"), 10000);
        QVERIFY(navigationWindow->setProperty("font", originalFont));
        navigationQuickWindow->resize(originalSize);
        QVERIFY(!host->host()->recordingCommands().forMeasurement(measurementId).busy);
        QCOMPARE(worker.recordingFor(measurementId).state, QString("recording"));
        auto* navigationDashboard = findVisual(navigationQuickWindow->contentItem(), "measurementDashboard");
        QVERIFY(navigationDashboard);
        auto* dashboardStop = findVisual(navigationDashboard, "stopMeasurementRecording");
        QVERIFY(dashboardStop);
        QTRY_VERIFY_WITH_TIMEOUT(dashboardStop->isEnabled(), 10000);
        QVERIFY(QMetaObject::invokeMethod(dashboardStop, "clicked"));
        auto* stopConfirmation = navigationWindow->findChild<QObject*>("dashboardStopConfirmation");
        QVERIFY(stopConfirmation);
        QVERIFY(QMetaObject::invokeMethod(pane, "selectMeasurement", Q_ARG(QVariant, measurementId)));
        QVERIFY(QMetaObject::invokeMethod(stopConfirmation, "accept"));
        QTest::qWait(300);
        QCOMPARE(worker.recordingFor(measurementId).state, QString("recording"));
        QCOMPARE(host->host()->recordingCommands().forMeasurement(measurementId).state, QString("acknowledged"));
        QVERIFY(QMetaObject::invokeMethod(pane, "selectRemoteMeasurement",
                                          Q_ARG(QVariant, QVariant::fromValue(static_cast<QObject*>(host))),
                                          Q_ARG(QVariant, measurementId)));
        QTRY_VERIFY(dashboardStop->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(dashboardStop, "clicked"));
        simulateStaleStatus = true;
        QTRY_VERIFY_WITH_TIMEOUT(!navigationDashboard->property("current").toBool(), 10000);
        QVERIFY(!dashboardStop->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(stopConfirmation, "accept"));
        QCOMPARE(host->host()->recordingCommands().forMeasurement(measurementId).state, QString("acknowledged"));
        simulateStaleStatus = false;
        QTRY_VERIFY_WITH_TIMEOUT(navigationDashboard->property("current").toBool(), 10000);
        QVERIFY2(qmlWarnings.isEmpty(), qPrintable(qmlWarnings.isEmpty() ? QString() : qmlWarnings.first().toString()));
    }
    server.stopTCPServer();
    QTest::qWait(500);
    QCOMPARE(worker.recordingFor(measurementId).state, QStringLiteral("recording"));
    QVERIFY(server.startTCPServer());
    send(start);
    QTRY_COMPARE_WITH_TIMEOUT(replies, 5, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("pending"));
    QCOMPARE(worker.recordingFor(measurementId).state, QStringLiteral("recording"));
    QTRY_VERIFY_WITH_TIMEOUT(worker.recordingFor(measurementId).fresh, 10000);
    send(command("stopRecording", {{"measurementId", measurementId}, {"confirmed", true}}));
    QTRY_COMPARE_WITH_TIMEOUT(replies, 6, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("pending"));
    QTRY_COMPARE_WITH_TIMEOUT(worker.recordingFor(measurementId).state, QStringLiteral("stopped"), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(worker.recordingFor(measurementId).fresh, 10000);
    send(command("importRecordedMeasurement", {{"measurementId", measurementId}}));
    QTRY_COMPARE_WITH_TIMEOUT(replies, 7, 10000);
    const QStringList importStates{QStringLiteral("pending"), QStringLiteral("completed")};
    QVERIFY(importStates.contains(response.value("state").toString()));
    {
        remote::Client manager(nullptr);
        manager.setDiscoveryEnabled(false);
        auto clientSources = std::make_shared<SourceList>(nullptr, false);
        manager.setSourceList(clientSources);
        manager.addHost("127.0.0.1", server.port(), pairingCode);
        auto* host = qobject_cast<remote::Client*>(manager.hosts().first().value<QObject*>());
        QVERIFY(host);
        QTRY_COMPARE_WITH_TIMEOUT(host->connectionState(), QStringLiteral("connected"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!host->workspaceSnapshotView()->measurementObjects().isEmpty(), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(host->workspaceSnapshotView()->measurementObjects().first()->state(),
                                  QStringLiteral("recorded"), 10000);
        QCOMPARE(host->workspaceSnapshotView()->recordingImports().count, 0);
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
        provideTestHostCommands(&workspace, &worker);
        qmlservices::provide(clientSources.get());
        qmlservices::provide(&appearance);
        qmlservices::provide(&settings);

        qmlservices::provide(generator.get());
        qmlservices::provide(TargetTrace::getInstance());
        qmlservices::provide(&autoSaver);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError>& errors) { warnings.append(errors); });
        QQmlComponent standalone(&engine, "OpenForkMeasure.Measurements", "MeasurementsWindow");
        QVERIFY2(standalone.isReady(), qPrintable(standalone.errorString()));
        std::unique_ptr<QObject> historyWindow(standalone.createWithInitialProperties(
            {{"remoteHostContext", QVariant::fromValue(static_cast<QObject*>(host))},
             {"remoteMeasurementId", measurementId}}));
        QVERIFY2(historyWindow, qPrintable(standalone.errorString()));
        auto* historyQuickWindow = qobject_cast<QQuickWindow*>(historyWindow.get());
        QVERIFY(historyQuickWindow);
        historyQuickWindow->show();
        QTRY_COMPARE(historyWindow->property("page").toInt(), static_cast<int>(MeasurementPage::History));
        QVERIFY(historyWindow->setProperty("page", static_cast<int>(MeasurementPage::Summary)));
        QQuickItem* openHistory = nullptr;
        QTRY_VERIFY((openHistory = findVisual(historyQuickWindow->contentItem(), "measurementRecording")) &&
                    openHistory->isVisible());
        QCOMPARE(openHistory->property("text").toString(), QString("Open History"));
        QVERIFY(QMetaObject::invokeMethod(openHistory, "clicked"));
        QTRY_COMPARE(historyWindow->property("page").toInt(), static_cast<int>(MeasurementPage::History));
        historyWindow.reset();
        QQmlComponent component(&engine, "OpenForkMeasure.App", "Main");
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> window(component.create());
        QVERIFY2(window, qPrintable(component.errorString()));
        auto* quickWindow = qobject_cast<QQuickWindow*>(window.get());
        QVERIFY(quickWindow);
        quickWindow->resize(1100, 760);
        quickWindow->show();
        auto* mode = window->findChild<QObject*>("measurementsMode");
        auto* pane = window->findChild<QObject*>("measurementsView");
        QVERIFY(mode && pane && QMetaObject::invokeMethod(mode, "clicked"));
        QVERIFY(QMetaObject::invokeMethod(pane, "selectRemoteMeasurement",
                                          Q_ARG(QVariant, QVariant::fromValue(static_cast<QObject*>(host))),
                                          Q_ARG(QVariant, measurementId)));
        QTRY_COMPARE(pane->property("page").toInt(), static_cast<int>(MeasurementPage::History));
        auto* dashboard = findVisual(quickWindow->contentItem(), "measurementDashboard");
        QVERIFY(dashboard);
        QTRY_VERIFY_WITH_TIMEOUT(!dashboard->property("archiveTimeline").toList().isEmpty(), 15000);
        const auto intervals = dashboard->property("archiveTimeline").toList();
        QVERIFY(std::count_if(intervals.cbegin(), intervals.cend(), [](const QVariant& entry) {
                    const auto point = entry.toMap();
                    return point.value("leqADb").metaType().id() == QMetaType::Double &&
                           point.value("valid", true).toBool() && std::isfinite(point.value("leqADb").toDouble());
                }) >= 2);
        auto* timeline = findVisual(quickWindow->contentItem(), "measurementTimeline");
        QVERIFY(timeline && timeline->isVisible());
        const auto screenshots = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
        if (!screenshots.isEmpty()) {
            for (const bool dark : {false, true}) {
                appearance.setDarkMode(dark);
                QTest::qWait(250);
                QVERIFY(quickWindow->grabWindow().save(
                    QDir(screenshots).filePath(QString("remote-main-history-%1.png").arg(dark ? "dark" : "light"))));
            }
        }
        QVERIFY(pane->setProperty("page", static_cast<int>(MeasurementPage::Events)));
        auto* review = findVisual(quickWindow->contentItem(), "eventReview");
        auto* boundary = findVisual(quickWindow->contentItem(), "eventReviewBoundary");
        QVERIFY(review && boundary);
        QTRY_VERIFY(review->isVisible());
        QVERIFY(boundary->property("text").toString().contains("locally"));
        QVERIFY(!review->property("localRecording").toBool());
        QVERIFY(review->property("clips").toList().isEmpty());
        auto* remotePlay = findVisual(quickWindow->contentItem(), "playEventAudio");
        QVERIFY(remotePlay && !remotePlay->isVisible());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    const QJsonArray eventRules{
        QJsonObject{{"id", "peak"}, {"metric", "sampledPeakCDb"}, {"comparison", "less-or-equal"}, {"limitDb", 50.0}}};
    QVERIFY(workspace.createJob("Remote event boundary", "custom", eventRules, "Synthetic threshold"));
    QString eventJob;
    for (const auto& entry : testsupport::jobJson(workspace)) {
        const auto job = entry.toMap();
        if (job.value("name").toString() == "Remote event boundary")
            eventJob = job.value("id").toString();
    }
    QVERIFY(!eventJob.isEmpty());
    QVERIFY(workspace.addPoint(eventJob, "Event point", QUuid::createUuid().toString(),
                               {{"microphone", "Mic"},
                                {"interface", "Input"},
                                {"calibrator", "Calibrator"},
                                {"sourceSnapshot", QJsonObject{{"gain", 0}}}}));
    QVERIFY(workspace.prepareMeasurement(eventJob, "Event recording", "Operator"));
    QVariantMap eventMeasurement;
    for (const auto& entry : testsupport::measurementJson(workspace))
        if (entry.toMap().value("jobId").toString() == eventJob)
            eventMeasurement = entry.toMap();
    const auto eventMeasurementId = eventMeasurement.value("id").toString();
    const auto eventPoints = eventMeasurement.value("points").toList();
    QVERIFY(!eventMeasurementId.isEmpty() && !eventPoints.isEmpty());
    const auto eventPointId = eventPoints.first().toMap().value("id").toString();
    QVERIFY(!eventPointId.isEmpty());
    int boundaryReplies = replies;
    const QJsonObject recordingArguments{{"measurementId", eventMeasurementId}, {"confirmedUnvalidated", true}};
    const QList<QJsonObject> invalidAudioOptions{
        {{"eventAudioEnabled", true}},
        {{"eventAudioEnabled", "true"}, {"eventAudioBudgetBytes", 1024 * 1024}},
        {{"eventAudioEnabled", true}, {"eventAudioBudgetBytes", "1048576"}},
        {{"eventAudioEnabled", true}, {"eventAudioBudgetBytes", 47}},
        {{"eventAudioEnabled", true}, {"eventAudioBudgetBytes", 48.5}},
        {{"eventAudioEnabled", true}, {"eventAudioBudgetBytes", 1e16}}};
    for (const auto& options : invalidAudioOptions) {
        auto arguments = recordingArguments;
        for (auto it = options.begin(); it != options.end(); ++it)
            arguments.insert(it.key(), it.value());
        send(command("prepareRecording", arguments));
        ++boundaryReplies;
        QTRY_COMPARE_WITH_TIMEOUT(replies, boundaryReplies, 10000);
        QCOMPARE(response.value("state").toString(), QString("rejected"));
        QVERIFY(response.value("error").toString().contains("event-audio"));
        QCOMPARE(testsupport::measurementJson(workspace).last().toMap().value("state").toString(),
                 QString("preparing"));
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
    const auto eventRequest = workspace.recordingRequest(eventMeasurementId);
    QVERIFY2(!eventRequest.isEmpty(), qPrintable(workspace.lastError()));
    QCOMPARE(eventRequest.value("eventAudio").toObject().value("enabled").toBool(), true);
    QCOMPARE(eventRequest.value("eventAudio").toObject().value("budgetBytes").toString(), QString("1048576"));
    QVERIFY(worker.startRecording(eventRequest));
    QTRY_COMPARE_WITH_TIMEOUT(worker.recordingFor(eventMeasurementId).state, QStringLiteral("recording"), 10000);
    QTest::qWait(300);
    QVERIFY(worker.stopRecording(eventMeasurementId));
    QTRY_COMPARE_WITH_TIMEOUT(worker.recordingFor(eventMeasurementId).state, QStringLiteral("stopped"), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(worker.recordingFor(eventMeasurementId).fresh, 10000);
    send(command("importRecordedMeasurement", {{"measurementId", eventMeasurementId}}));
    ++boundaryReplies;
    QTRY_COMPARE_WITH_TIMEOUT(replies, boundaryReplies, 10000);
    QVERIFY(importStates.contains(response.value("state").toString()));
    QTRY_COMPARE_WITH_TIMEOUT(testsupport::measurementJson(workspace).first().toMap().value("state").toString(),
                              QStringLiteral("recorded"), 10000);

    send({{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", "workspaceSnapshot"}});
    ++boundaryReplies;
    QTRY_COMPARE_WITH_TIMEOUT(replies, boundaryReplies, 10000);
    QVERIFY(response.value("recordingImports").isArray());
    QJsonObject remoteMeasurement;
    for (const auto& entry : response.value("measurements").toArray())
        if (entry.toObject().value("id") == eventMeasurementId)
            remoteMeasurement = entry.toObject();
    const auto evidence = remoteMeasurement.value("recordingEvidence").toObject();
    QVERIFY(!evidence.contains("directory"));
    const auto eventPoint = evidence.value("points").toArray().first().toObject();
    const auto clips = eventPoint.value("eventAudio").toObject().value("clips").toArray();
    QCOMPARE(clips.size(), 1);
    const auto clip = clips.first().toObject();
    const auto audioName = clip.value("audioFile").toString();
    QVERIFY(audioName.endsWith(".wav"));
    QVERIFY(!clip.contains("audioPath") && !clip.contains("metadataPath"));
    QVERIFY(!clip.contains("samples") && !clip.contains("audioBytes") && !clip.contains("data"));

    send({{"protocolVersion", remote::PROTOCOL_VERSION},
          {"message", "reportBegin"},
          {"measurementId", eventMeasurementId},
          {"recorded", true},
          {"language", "en"}});
    ++boundaryReplies;
    QTRY_COMPARE_WITH_TIMEOUT(replies, boundaryReplies, 10000);
    QCOMPARE(response.value("message").toString(), QStringLiteral("reportBegin"));
    const auto eventTransfer = response.value("transferId").toString();
    QCOMPARE(response.value("state").toString(), QStringLiteral("pending"));
    do {
        QTest::qWait(50);
        send({{"protocolVersion", remote::PROTOCOL_VERSION},
              {"message", "reportStatus"},
              {"transferId", eventTransfer}});
        ++boundaryReplies;
        QTRY_COMPARE_WITH_TIMEOUT(replies, boundaryReplies, 10000);
        QVERIFY(response.value("state").toString() != "failed");
    } while (response.value("state").toString() != "ready");
    QCOMPARE(response.value("files").toArray().size(), 3);
    for (const auto& name : {audioName, "event-audio/" + eventPointId + "/" + audioName}) {
        send({{"protocolVersion", remote::PROTOCOL_VERSION},
              {"message", "reportChunk"},
              {"transferId", eventTransfer},
              {"name", name},
              {"offset", 0}});
        ++boundaryReplies;
        QTRY_COMPARE_WITH_TIMEOUT(replies, boundaryReplies, 10000);
        QCOMPARE(response.value("message").toString(), QStringLiteral("error"));
    }
    send({{"protocolVersion", remote::PROTOCOL_VERSION}, {"message", "reportEnd"}, {"transferId", eventTransfer}});
    ++boundaryReplies;
    QTRY_COMPARE_WITH_TIMEOUT(replies, boundaryReplies, 10000);
    QCOMPARE(response.value("message").toString(), QStringLiteral("reportEnd"));
    send({{"protocolVersion", remote::PROTOCOL_VERSION},
          {"message", "reportBegin"},
          {"measurementId", eventMeasurementId},
          {"recorded", true},
          {"language", "en"},
          {"eventClips", QJsonArray{clip.value("id")}}});
    ++boundaryReplies;
    QTRY_COMPARE_WITH_TIMEOUT(replies, boundaryReplies, 10000);
    QCOMPARE(response.value("message").toString(), QStringLiteral("error"));
    send(command(
        "playEventAudio",
        {{"measurementId", eventMeasurementId}, {"measurementPointId", eventPointId}, {"clipId", clip.value("id")}}));
    ++boundaryReplies;
    QTRY_COMPARE_WITH_TIMEOUT(replies, boundaryReplies, 10000);
    QCOMPARE(response.value("state").toString(), QStringLiteral("denied"));
    QCOMPARE(failures, 0);
}

QTEST_MAIN(RemoteIdentityTest)

#include "tst_remote.moc"
