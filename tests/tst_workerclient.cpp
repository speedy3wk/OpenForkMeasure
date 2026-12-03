#include <QtTest>
#include <QFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTemporaryDir>
#include <QUuid>
#include <cmath>
#include <functional>
#include <memory>

#include "worker/workerclient.h"
#include "worker/workerserver.h"


namespace
{

void respond(QLocalSocket* socket, const QJsonObject& request, const QJsonObject& result)
{
    socket->write(QJsonDocument(QJsonObject{{"protocol", worker::WorkerServer::ProtocolVersion},
                                            {"id", request.value("id")},
                                            {"result", result}})
                      .toJson(QJsonDocument::Compact) +
                  '\n');
}

void installResponder(QLocalServer& server, const std::function<void(QLocalSocket*, const QJsonObject&)>& handler)
{
    QObject::connect(&server, &QLocalServer::newConnection, &server, [&server, handler]() {
        auto* socket = server.nextPendingConnection();
        QObject::connect(socket, &QLocalSocket::readyRead, socket, [socket, handler, buffer = QByteArray()]() mutable {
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

bool installRecordingResponder(QTemporaryDir& directory, QLocalServer& server,
                               const std::function<void(QLocalSocket*, const QJsonObject&)>& handler)
{
    QFile key(worker::WorkerServer::keyPath(directory.path()));
    if (!key.open(QIODevice::WriteOnly) || key.write(QByteArray(64, 'a')) != 64)
        return false;
    key.close();
    if (!server.listen(worker::WorkerServer::endpointName(directory.path())))
        return false;
    const auto instance = QUuid::createUuid().toString();
    installResponder(server, [instance, handler](QLocalSocket* socket, const QJsonObject& request) {
        const auto method = request.value("method").toString();
        if (method == "authenticate")
            respond(socket, request, {{"authenticated", true}, {"instanceId", instance}});
        else if (method == "status")
            respond(socket, request,
                    {{"instanceId", instance},
                     {"state", "recording"},
                     {"captureAvailable", false},
                     {"activeMeasurements", 1},
                     {"activeDevices", 1}});
        else
            handler(socket, request);
    });
    return true;
}

} // namespace

class WorkerClientTest : public QObject
{
    Q_OBJECT

private slots:
    void recordingPointWirePreservesCountsAndUnavailableLevels()
    {
        const QJsonObject wire{{"id", "point"},
                               {"committedFrames", "9007199254740993"},
                               {"sampleRate", 48000},
                               {"lcpeakPeakSample", QJsonValue::Null},
                               {"leqADb", "-inf"},
                               {"leqCDb", QJsonValue::Null}};
        const auto point = workspace::RecordingPoint::fromJson(wire);
        QVERIFY(point.committedFrameCount.has_value());
        QCOMPARE(*point.committedFrameCount, quint64(9007199254740993ULL));
        QVERIFY(std::isinf(point.level("leqADb")) && point.level("leqADb") < 0);
        QVERIFY(std::isnan(point.level("leqCDb")));
        QCOMPARE(point.toJson(), wire);
    }

    void resumeReconnectsWithFreshStatus_data()
    {
        QTest::addColumn<bool>("expireBeforeSuspension");
        QTest::newRow("deadline paused") << false;
        QTest::newRow("deadline expired before suspension") << true;
    }

    void resumeReconnectsWithFreshStatus()
    {
        QFETCH(bool, expireBeforeSuspension);
        QTemporaryDir directory;
        QLocalServer server;
        QFile key(worker::WorkerServer::keyPath(directory.path()));
        QVERIFY(key.open(QIODevice::WriteOnly));
        QCOMPARE(key.write(QByteArray(64, 'a')), 64);
        key.close();
        QVERIFY(server.listen(worker::WorkerServer::endpointName(directory.path())));
        const auto instance = QUuid::createUuid().toString();
        int authentications = 0;
        int statuses = 0;
        bool answer = true;
        installResponder(server, [&](QLocalSocket* socket, const QJsonObject& request) {
            if (request.value("method") == "authenticate") {
                ++authentications;
                respond(socket, request, {{"authenticated", true}, {"instanceId", instance}});
            } else if (request.value("method") == "status" && answer) {
                ++statuses;
                respond(socket, request,
                        {{"instanceId", instance},
                         {"state", "idle"},
                         {"captureAvailable", false},
                         {"activeMeasurements", 0},
                         {"activeDevices", 0}});
                answer = statuses < 2;
            }
        });
        worker::WorkerClient client(directory.path(), "", {});
        client.connectToWorker(false);
        QTRY_COMPARE(client.connectionState(), QString("ready"));
        QTRY_COMPARE(statuses, 2);
        if (expireBeforeSuspension)
            QTRY_COMPARE_WITH_TIMEOUT(client.connectionState(), QString("error"), 8000);
        client.setApplicationSuspended(true);
        if (!expireBeforeSuspension) {
            QTest::qWait(5300);
            QCOMPARE(client.connectionState(), QString("ready"));
            QVERIFY(client.lastError().isEmpty());
        }
        answer = true;
        client.setApplicationSuspended(false);
        QTRY_COMPARE(authentications, 2);
        QTRY_COMPARE(client.connectionState(), QString("ready"));
        QVERIFY(statuses > 2);
        QVERIFY(client.lastError().isEmpty());
    }

    void guidedChecksGuardPlaybackAcrossStartAndStop()
    {
        QTemporaryDir directory;
        QLocalServer server;
        QFile key(worker::WorkerServer::keyPath(directory.path()));
        QVERIFY(key.open(QIODevice::WriteOnly));
        QCOMPARE(key.write(QByteArray(64, 'a')), 64);
        key.close();
        QVERIFY(server.listen(worker::WorkerServer::endpointName(directory.path())));
        const auto instance = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto checkId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto sourceId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        bool active = false;
        int guarded = 0;
        installResponder(server, [&](QLocalSocket* socket, const QJsonObject& request) {
            const auto method = request.value("method").toString();
            if (method == "authenticate") {
                respond(socket, request, {{"authenticated", true}, {"instanceId", instance}});
            } else if (method == "status") {
                respond(socket, request,
                        {{"instanceId", instance},
                         {"state", active ? "recording" : "idle"},
                         {"captureAvailable", false},
                         {"activeMeasurements", active ? 1 : 0},
                         {"activeDevices", active ? 1 : 0},
                         {"measurementIds", active ? QJsonArray{checkId} : QJsonArray{}},
                         {"activeSourceIds", active ? QJsonArray{sourceId} : QJsonArray{}},
                         {"activeCheckIds", active ? QJsonArray{checkId} : QJsonArray{}}});
            } else if (method == "measurement-start") {
                active = true;
                respond(socket, request,
                        {{"measurementId", checkId}, {"state", "recording"}, {"captureKind", "field-check"}});
            } else if (method == "measurement-stop") {
                active = false;
                respond(socket, request,
                        {{"measurementId", checkId}, {"state", "stopped"}, {"captureKind", "field-check"}});
            } else if (method == "measurement-status") {
                respond(socket, request,
                        {{"measurementId", checkId},
                         {"state", active ? "recording" : "stopped"},
                         {"captureKind", "field-check"}});
            }
        });
        worker::WorkerClient client(directory.path(), "", {});
        QVERIFY(client.guidedCheckMayBeActive());
        client.connectToWorker(false);
        QTRY_COMPARE(client.connectionState(), "ready");
        QVERIFY(!client.guidedCheckMayBeActive());
        client.setGuidedCheckStartGuard([&](QString&) {
            ++guarded;
            return true;
        });
        QVERIFY(client.startRecording({{"measurementId", checkId}, {"fieldCheck", QJsonObject{{"phase", "pre"}}}}));
        QCOMPARE(guarded, 1);
        QVERIFY(client.guidedCheckMayBeActive());
        QTRY_VERIFY(active);
        QTRY_VERIFY(client.statusSnapshot().activeCheckIds.contains(checkId));
        QVERIFY(client.guidedCheckMayBeActive());
        QVERIFY(client.stopRecording(checkId));
        QTRY_VERIFY(!active);
        QTRY_VERIFY(!client.guidedCheckMayBeActive());
        client.disconnectFromWorker();
        QVERIFY(client.guidedCheckMayBeActive());
    }

    void sourceActivityIsSpecificAndConservative()
    {
        QTemporaryDir directory;
        QLocalServer server;
        QFile key(worker::WorkerServer::keyPath(directory.path()));
        QVERIFY(key.open(QIODevice::WriteOnly));
        QCOMPARE(key.write(QByteArray(64, 'a')), 64);
        key.close();
        QVERIFY(server.listen(worker::WorkerServer::endpointName(directory.path())));
        const auto activeSource = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto preparingSource = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto idleSource = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto instance = QUuid::createUuid().toString();
        QLocalSocket* connection = nullptr;
        installResponder(server, [&](QLocalSocket* socket, const QJsonObject& request) {
            connection = socket;
            if (request.value("method") == "authenticate")
                respond(socket, request, {{"authenticated", true}, {"instanceId", instance}});
            else if (request.value("method") == "status")
                respond(socket, request,
                        {{"instanceId", instance},
                         {"state", "recording"},
                         {"captureAvailable", false},
                         {"activeMeasurements", 1},
                         {"activeDevices", 1},
                         {"activeSourceIds", QJsonArray{activeSource}}});
        });
        worker::WorkerClient client(directory.path(), "", {});
        QVERIFY(client.sourceMayBeRecording(idleSource));
        client.connectToWorker(false);
        QTRY_COMPARE(client.statusSnapshot().activeMeasurements, 1);
        QVERIFY(client.sourceMayBeRecording(activeSource));
        QVERIFY(!client.sourceMayBeRecording(preparingSource));
        QVERIFY(!client.sourceMayBeRecording(idleSource));
        const auto measurementId = QUuid::createUuid().toString();
        QVERIFY(client.startRecording(
            {{"measurementId", measurementId}, {"points", QJsonArray{QJsonObject{{"sourceId", preparingSource}}}}}));
        QVERIFY(client.sourceMayBeRecording(preparingSource));
        QVERIFY(!client.sourceMayBeRecording(idleSource));
        QVERIFY(connection);
        connection->abort();
        QTRY_VERIFY(client.connectionState() != "ready");
        QVERIFY(client.sourceMayBeRecording(activeSource));
        QVERIFY(client.sourceMayBeRecording(idleSource));
    }

    void observerOwnershipAndRoundRobinPollingAreIndependentOfLegacyFocus()
    {
        QTemporaryDir directory;
        QLocalServer fake;
        QHash<QString, int> polls;
        QVERIFY(installRecordingResponder(directory, fake, [&](QLocalSocket* socket, const QJsonObject& request) {
            const auto id = request.value("measurementId").toString();
            ++polls[id];
            respond(socket, request, {{"measurementId", id}, {"state", "recording"}});
        }));
        const auto first = QUuid::createUuid().toString();
        const auto second = QUuid::createUuid().toString();
        const auto legacy = QUuid::createUuid().toString();
        worker::WorkerClient client(directory.path(), "", {});
        QVERIFY(client.observeRecording(first, "overview"));
        QVERIFY(client.observeRecording(first, "detail"));
        QVERIFY(client.observeRecording(first, "detail"));
        QCOMPARE(client.recordingFor(first).observerCount, 2);
        QVERIFY(client.observeRecording(second, "overview"));
        QVERIFY(client.observeRecording(legacy, "overview"));
        client.connectToWorker(false);
        QTRY_COMPARE(client.connectionState(), "ready");
        QVERIFY(client.observeRecording(legacy, "legacy"));
        QTRY_VERIFY(polls.value(first) >= 2 && polls.value(second) >= 2 && polls.value(legacy) >= 2);
        QCOMPARE(client.recordingFor(legacy).measurementId, legacy);
        QCOMPARE(client.property("recordings").value<workspace::Recordings>().count, 3);
        QVERIFY(client.recordingFor(first).fresh);
        QVERIFY(!client.recordingFor(first).lastUpdateUtc.isEmpty());
        QVERIFY(!client.startRecording({{"measurementId", first}}));
        QVERIFY(client.lastError().contains("pending or active"));
        client.releaseRecording(first, "detail");
        QCOMPARE(client.recordingFor(first).observerCount, 1);
        const auto before = polls.value(first);
        QTRY_VERIFY(polls.value(first) > before);
        client.releaseRecording(first, "overview");
        client.releaseRecording(first, "overview");
        QVERIFY(!client.recordingFor(first).observing);
        QTest::qWait(300);
        const auto released = polls.value(first);
        const auto secondBefore = polls.value(second);
        QTRY_VERIFY(polls.value(second) > secondBefore);
        QCOMPARE(polls.value(first), released);
        client.disconnectFromWorker();
        QVERIFY(!client.recordingFor(second).fresh);
        QVERIFY(!client.recordingFor(second).lastError.isEmpty());
        QVERIFY(client.recordingMayBeActive());
    }

    void queuedCommandsAndMeasurementErrorsDoNotDisplaceOtherSnapshots()
    {
        QTemporaryDir directory;
        QLocalServer fake;
        const auto active = QUuid::createUuid().toString();
        const auto missing = QUuid::createUuid().toString();
        const auto other = QUuid::createUuid().toString();
        QJsonObject heldStart;
        QLocalSocket* peer = nullptr;
        int starts = 0;
        bool stopped = false;
        QVERIFY(installRecordingResponder(directory, fake, [&](QLocalSocket* socket, const QJsonObject& request) {
            const auto method = request.value("method").toString();
            const auto id = method == "measurement-start"
                                ? request.value("measurement").toObject().value("measurementId").toString()
                                : request.value("measurementId").toString();
            if (method == "measurement-start") {
                ++starts;
                heldStart = request;
                peer = socket;
                return;
            }
            if (id == missing) {
                socket->write(QJsonDocument(QJsonObject{{"protocol", worker::WorkerServer::ProtocolVersion},
                                                        {"id", request.value("id")},
                                                        {"error", QJsonObject{{"code", "not-found"},
                                                                              {"message", "Missing recording"}}}})
                                  .toJson(QJsonDocument::Compact) +
                              '\n');
                return;
            }
            if (method == "measurement-stop")
                stopped = true;
            respond(socket, request,
                    {{"measurementId", id}, {"state", stopped && id == active ? "stopped" : "recording"}});
        }));
        worker::WorkerClient client(directory.path(), "", {});
        QVERIFY(client.observeRecording(other, "independent"));
        client.connectToWorker(false);
        QTRY_COMPARE(client.connectionState(), "ready");
        QVERIFY(client.startRecording({{"measurementId", active}}));
        QVERIFY(!client.startRecording({{"measurementId", active}}));
        QVERIFY(client.lastError().contains("pending or active"));
        QTRY_COMPARE(starts, 1);
        QVERIFY(client.recordingMayBeActive());
        QVERIFY(client.observeRecording(missing, "missing"));
        QVERIFY(client.stopRecording(active));
        QVERIFY(client.observeRecording(other, "other-watch"));
        respond(peer, heldStart, {{"measurementId", active}, {"state", "recording"}});
        QTRY_VERIFY(stopped);
        QTRY_VERIFY(client.recordingFor(other).fresh);
        QTRY_COMPARE_WITH_TIMEOUT(client.recordingFor(missing).lastError, QString("Missing recording"), 10000);
        QVERIFY(!client.recordingFor(missing).fresh);
        QCOMPARE(client.recordingFor(active).state, "stopped");
        QCOMPARE(client.recordingFor(other).measurementId, other);
        QVERIFY(client.recordingFor(other).observing);
        QCOMPARE(client.connectionState(), "ready");
        QCOMPARE(starts, 1);
    }

    void aMeasurementReplyCannotPublishAnotherMeasurementsPayload()
    {
        QTemporaryDir directory;
        QLocalServer fake;
        const auto requested = QUuid::createUuid().toString();
        const auto wrong = QUuid::createUuid().toString();
        QVERIFY(installRecordingResponder(directory, fake, [&](QLocalSocket* socket, const QJsonObject& request) {
            respond(socket, request, {{"measurementId", wrong}, {"state", "recording"}});
        }));
        worker::WorkerClient client(directory.path(), "", {});
        client.connectToWorker(false);
        QTRY_COMPARE(client.connectionState(), "ready");
        QVERIFY(client.observeRecording(requested, "requested"));
        QTRY_COMPARE(client.connectionState(), "error");
        QVERIFY(client.lastError().contains("invalid recording state"));
        QVERIFY(!client.recordingFor(wrong).isValid());
        QVERIFY(!client.recordingFor(requested).fresh);
        QVERIFY(client.recordingMayBeActive());
    }

    void aPendingStartIsRegisteredBeforeItsFirstStatusPoll_data()
    {
        QTest::addColumn<bool>("queued");
        QTest::newRow("immediate-start") << false;
        QTest::newRow("queued-start") << true;
    }

    void aPendingStartIsRegisteredBeforeItsFirstStatusPoll()
    {
        QFETCH(bool, queued);
        QTemporaryDir directory;
        QLocalServer fake;
        const auto measurementId = QUuid::createUuid().toString();
        const auto blocking = QUuid::createUuid().toString();
        const auto unknown = QUuid::createUuid().toString();
        QJsonObject heldRequest;
        QLocalSocket* peer = nullptr;
        bool registered = false;
        QStringList measurementMethods;
        QStringList errors;
        QVERIFY(installRecordingResponder(directory, fake, [&](QLocalSocket* socket, const QJsonObject& request) {
            const auto method = request.value("method").toString();
            const auto id = method == "measurement-start"
                                ? request.value("measurement").toObject().value("measurementId").toString()
                                : request.value("measurementId").toString();
            if (id == blocking) {
                peer = socket;
                heldRequest = request;
                return;
            }
            if (id == measurementId)
                measurementMethods.append(method);
            if (method == "measurement-start")
                registered = true;
            if (id == unknown || !registered) {
                socket->write(QJsonDocument(QJsonObject{{"protocol", worker::WorkerServer::ProtocolVersion},
                                                        {"id", request.value("id")},
                                                        {"error", QJsonObject{{"code", "measurement-not-found"},
                                                                              {"message", "Unknown measurement"}}}})
                                  .toJson(QJsonDocument::Compact) +
                              '\n');
            } else
                respond(socket, request, {{"measurementId", id}, {"state", "recording"}});
        }));
        worker::WorkerClient client(directory.path(), "", {});
        connect(&client, &worker::WorkerClient::lastErrorChanged, this, [&]() {
            if (!client.lastError().isEmpty())
                errors.append(client.lastError());
        });
        client.connectToWorker(false);
        QTRY_COMPARE(client.connectionState(), "ready");
        if (queued) {
            QVERIFY(client.observeRecording(blocking, "blocking"));
            QTRY_VERIFY(!heldRequest.isEmpty());
        }
        QTest::qWait(350);
        QVERIFY(client.startRecording({{"measurementId", measurementId}}));
        if (queued)
            respond(peer, heldRequest, {{"measurementId", blocking}, {"state", "stopped"}});
        QTRY_VERIFY(measurementMethods.contains("measurement-status"));
        QCOMPARE(measurementMethods.first(), "measurement-start");
        QVERIFY(errors.isEmpty());
        QVERIFY(client.recordingFor(measurementId).fresh);
        QVERIFY(client.observeRecording(unknown, "unknown"));
        QTRY_COMPARE_WITH_TIMEOUT(client.recordingFor(unknown).lastError, QString("Unknown measurement"), 10000);
        QVERIFY(!errors.isEmpty());
    }

    void slowPollsCannotStarveQueuedCommands()
    {
        QTemporaryDir directory;
        QLocalServer fake;
        const auto watched = QUuid::createUuid().toString();
        const auto stopped = QUuid::createUuid().toString();
        int polls = 0;
        int outstanding = 0;
        int maximumOutstanding = 0;
        bool stopConfirmed = false;
        QVERIFY(installRecordingResponder(directory, fake, [&](QLocalSocket* socket, const QJsonObject& request) {
            ++outstanding;
            maximumOutstanding = qMax(maximumOutstanding, outstanding);
            if (request.value("method") == QJsonValue("measurement-status")) {
                ++polls;
                QTimer::singleShot(350, socket, [&, socket, request]() {
                    --outstanding;
                    respond(socket, request, {{"measurementId", watched}, {"state", "recording"}});
                });
            } else {
                --outstanding;
                stopConfirmed = true;
                respond(socket, request, {{"measurementId", stopped}, {"state", "stopped"}});
            }
        }));
        worker::WorkerClient client(directory.path(), "", {});
        QVERIFY(client.observeRecording(watched, "overview"));
        client.connectToWorker(false);
        QTRY_COMPARE(client.connectionState(), "ready");
        QTRY_VERIFY(polls > 0);
        QVERIFY(client.stopRecording(stopped));
        QTRY_VERIFY_WITH_TIMEOUT(stopConfirmed, 2000);
        QTRY_COMPARE(client.recordingFor(stopped).state, "stopped");
        QCOMPARE(maximumOutstanding, 1);
        QVERIFY(client.recordingFor(watched).observing);
    }

    void multiPointTimelinesCanExceedTheOutgoingRequestLimit()
    {
        QTemporaryDir directory;
        QLocalServer fake;
        const auto measurementId = QUuid::createUuid().toString();
        QJsonArray timeline;
        for (int i = 0; i < 360; ++i) {
            timeline.append(QJsonObject{{"startSeconds", i * 5},
                                        {"endSeconds", (i + 1) * 5},
                                        {"recordedSeconds", 5},
                                        {"startUtc", "2026-11-07T12:00:00.000Z"},
                                        {"leqADb", 64},
                                        {"leqCDb", 65},
                                        {"lcpeakInterpolatedEstimateDb", 75},
                                        {"inputClean", true},
                                        {"clockKnown", true}});
        }
        const QJsonObject snapshot{
            {"measurementId", measurementId},
            {"state", "recording"},
            {"points", QJsonArray{QJsonObject{{"measurementPointId", "one"}, {"timeline", timeline}},
                                  QJsonObject{{"measurementPointId", "two"}, {"timeline", timeline}}}}};
        const auto size = QJsonDocument(snapshot).toJson(QJsonDocument::Compact).size();
        QVERIFY(size > worker::WorkerServer::MaximumRequestBytes);
        QVERIFY(size < worker::WorkerServer::MaximumReplyBytes);
        QVERIFY(
            installRecordingResponder(directory, fake, [snapshot](QLocalSocket* socket, const QJsonObject& request) {
                respond(socket, request, snapshot);
            }));
        worker::WorkerClient client(directory.path(), "", {});
        QVERIFY(client.observeRecording(measurementId, "overview"));
        client.connectToWorker(false);
        QTRY_VERIFY(client.recordingFor(measurementId).fresh);
        QCOMPARE(client.connectionState(), "ready");
        const auto points = client.recordingFor(measurementId).points;
        QCOMPARE(points.size(), 2);
        QCOMPARE(points.first().timeline.size(), 360);
        QCOMPARE(points.last().timeline.last().toObject().value("lcpeakInterpolatedEstimateDb").toDouble(), 75);
    }

    void launchCapabilityMatchesQtPlatformSupport()
    {
        QTemporaryDir directory;
        worker::WorkerClient client(directory.path(), "must-not-be-launched", {});
        QCOMPARE(client.launchSupported(), bool(QT_CONFIG(process)));
        QCOMPARE(client.property("launchSupported").toBool(), client.launchSupported());
        if (!client.launchSupported()) {
            client.connectToWorker(true);
            QCOMPARE(client.connectionState(), "error");
            QVERIFY(!client.lastError().isEmpty());
            QVERIFY(client.statusSnapshot().state.isEmpty());
        }
    }

    void authenticatesAndPublishesOnlyConfirmedIdleStatus()
    {
        QTemporaryDir directory;
        worker::WorkerServer server(directory.path());
        QCOMPARE(server.start(), worker::WorkerServer::StartResult::Started);
        worker::WorkerClient client(directory.path(), "must-not-be-launched", {});
        QSignalSpy launches(&client, &worker::WorkerClient::workerLaunched);
        client.connectToWorker(false);
        QTRY_COMPARE(client.connectionState(), "ready");
        QCOMPARE(launches.count(), 0);
        QCOMPARE(client.statusSnapshot().captureAvailable, false);
        QCOMPARE(client.statusSnapshot().state, "idle");
        QCOMPARE(client.statusSnapshot().activeMeasurements, 0);
        QVERIFY(!client.lastUpdateUtc().isEmpty());
        const auto firstUpdate = client.lastUpdateUtc();
        QTRY_VERIFY(client.lastUpdateUtc() != firstUpdate);
        QVERIFY(client.lastError().isEmpty());
        QSignalSpy shutdown(&server, &worker::WorkerServer::shutdownRequested);
        QVERIFY(client.shutdownIdleWorker());
        QTRY_COMPARE(client.connectionState(), "disconnected");
        QTRY_VERIFY(!shutdown.isEmpty());
        QVERIFY(client.statusSnapshot().state.isEmpty());
        QVERIFY(client.lastUpdateUtc().isEmpty());
    }

    void applicationExitWithoutWorkerDoesNotLaunchOne()
    {
        QTemporaryDir directory;
        worker::WorkerClient client(directory.path(), "must-not-be-launched", {});
        QSignalSpy finished(&client, &worker::WorkerClient::exitPreparationFinished);
        QSignalSpy launches(&client, &worker::WorkerClient::workerLaunched);
        client.prepareForAppExit();
        QTRY_COMPARE(finished.size(), 1);
        QVERIFY(finished.first().at(0).toBool());
        QCOMPARE(launches.size(), 0);
        QCOMPARE(client.connectionState(), QString("disconnected"));
    }

    void applicationExitRefreshesRecordingStatus()
    {
        QTemporaryDir directory;
        QLocalServer server;
        QFile key(worker::WorkerServer::keyPath(directory.path()));
        QVERIFY(key.open(QIODevice::WriteOnly));
        QCOMPARE(key.write(QByteArray(64, 'a')), 64);
        key.close();
        QVERIFY(server.listen(worker::WorkerServer::endpointName(directory.path())));
        const auto instance = QUuid::createUuid().toString(QUuid::WithoutBraces);
        bool active = false;
        int shutdownRequests = 0;
        installResponder(server, [&](QLocalSocket* socket, const QJsonObject& request) {
            const auto method = request.value("method").toString();
            if (method == "authenticate")
                respond(socket, request, {{"authenticated", true}, {"instanceId", instance}});
            else if (method == "status")
                respond(socket, request,
                        {{"instanceId", instance},
                         {"state", active ? "recording" : "idle"},
                         {"captureAvailable", false},
                         {"activeMeasurements", active ? 1 : 0},
                         {"activeDevices", active ? 1 : 0}});
            else if (method == "shutdown-when-unused")
                ++shutdownRequests;
        });
        worker::WorkerClient client(directory.path(), {}, {});
        client.connectToWorker(false);
        QTRY_COMPARE(client.connectionState(), QString("ready"));
        active = true;
        QSignalSpy finished(&client, &worker::WorkerClient::exitPreparationFinished);
        client.prepareForAppExit();
        QTRY_COMPARE(finished.size(), 1);
        QVERIFY(!finished.first().at(0).toBool());
        QVERIFY(!finished.first().at(1).toString().isEmpty());
        QVERIFY(client.recordingMayBeActive());
        QCOMPARE(shutdownRequests, 0);
        QCOMPARE(client.connectionState(), QString("ready"));
    }

    void applicationExitRequiresWorkerConfirmation()
    {
        QTemporaryDir directory;
        QLocalServer server;
        QFile key(worker::WorkerServer::keyPath(directory.path()));
        QVERIFY(key.open(QIODevice::WriteOnly));
        QCOMPARE(key.write(QByteArray(64, 'a')), 64);
        key.close();
        QVERIFY(server.listen(worker::WorkerServer::endpointName(directory.path())));
        const auto instance = QUuid::createUuid().toString(QUuid::WithoutBraces);
        installResponder(server, [&](QLocalSocket* socket, const QJsonObject& request) {
            const auto method = request.value("method").toString();
            if (method == "authenticate")
                respond(socket, request, {{"authenticated", true}, {"instanceId", instance}});
            else if (method == "status")
                respond(socket, request,
                        {{"instanceId", instance},
                         {"state", "idle"},
                         {"captureAvailable", false},
                         {"activeMeasurements", 0},
                         {"activeDevices", 0}});
            else if (method == "shutdown-when-unused")
                socket->abort();
        });
        worker::WorkerClient client(directory.path(), {}, {});
        client.connectToWorker(false);
        QTRY_COMPARE(client.connectionState(), QString("ready"));
        QSignalSpy finished(&client, &worker::WorkerClient::exitPreparationFinished);
        client.prepareForAppExit();
        QTRY_COMPARE(finished.size(), 1);
        QVERIFY(!finished.first().at(0).toBool());
        QVERIFY(finished.first().at(1).toString().contains("before application exit was confirmed"));
        QCOMPARE(client.connectionState(), QString("error"));
    }

    void disconnectingTheUiDoesNotStopTheWorker()
    {
        QTemporaryDir directory;
        worker::WorkerServer server(directory.path());
        QCOMPARE(server.start(), worker::WorkerServer::StartResult::Started);
        QString instance;
        {
            worker::WorkerClient first(directory.path(), "must-not-be-launched", {});
            first.connectToWorker(false);
            QTRY_COMPARE(first.connectionState(), "ready");
            instance = first.statusSnapshot().instanceId;
        }
        worker::WorkerClient second(directory.path(), "must-not-be-launched", {});
        second.connectToWorker(false);
        QTRY_COMPARE(second.connectionState(), "ready");
        QCOMPARE(second.statusSnapshot().instanceId, instance);
        second.disconnectFromWorker();
        QVERIFY(second.statusSnapshot().state.isEmpty());
        second.connectToWorker(false);
        QTRY_COMPARE(second.connectionState(), "ready");
        QCOMPARE(second.statusSnapshot().instanceId, instance);
    }

    void reconnectsToANewOwnerWithoutDisplayingStaleStatus()
    {
        QTemporaryDir directory;
        auto server = std::make_unique<worker::WorkerServer>(directory.path());
        QCOMPARE(server->start(), worker::WorkerServer::StartResult::Started);
        worker::WorkerClient client(directory.path(), "must-not-be-launched", {});
        client.connectToWorker(false);
        QTRY_COMPARE(client.connectionState(), "ready");
        const auto firstInstance = client.statusSnapshot().instanceId;
        server.reset();
        QTRY_COMPARE(client.connectionState(), "reconnecting");
        QVERIFY(client.statusSnapshot().state.isEmpty());
        QVERIFY(client.lastUpdateUtc().isEmpty());
        server = std::make_unique<worker::WorkerServer>(directory.path());
        QCOMPARE(server->start(), worker::WorkerServer::StartResult::Started);
        QTRY_COMPARE(client.connectionState(), "ready");
        QVERIFY(client.statusSnapshot().instanceId != firstInstance);
        QVERIFY(client.lastError().isEmpty());
    }

    void malformedLocalKeysAndUnauthorizedRepliesAreExplicitErrors()
    {
        QTemporaryDir directory;
        worker::WorkerServer server(directory.path());
        QCOMPARE(server.start(), worker::WorkerServer::StartResult::Started);
        const auto path = worker::WorkerServer::keyPath(directory.path());
        QFile key(path);
        QVERIFY(key.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(key.write("invalid"), 7);
        key.close();
        worker::WorkerClient client(directory.path(), "must-not-be-launched", {});
        client.connectToWorker(false);
        QTRY_COMPARE(client.connectionState(), "error");
        QVERIFY(client.lastError().contains("malformed"));
        QVERIFY(client.statusSnapshot().state.isEmpty());
        QVERIFY(key.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(key.write(QByteArray(64, '0')), 64);
        key.close();
        client.connectToWorker(false);
        QTRY_COMPARE(client.connectionState(), "error");
        QVERIFY(client.lastError().contains("unauthorized"));
        QVERIFY(client.statusSnapshot().state.isEmpty());
    }

    void failedCompanionLaunchCannotBecomeAReadyWorker()
    {
        QTemporaryDir directory;
        worker::WorkerClient client(directory.path(), directory.filePath("missing-worker-executable"), {});
        client.connectToWorker();
        QTRY_COMPARE(client.connectionState(), "error");
        QVERIFY(!client.lastError().isEmpty());
        QVERIFY(client.statusSnapshot().state.isEmpty());
    }

    void malformedAndOversizedServerRepliesAreRejected_data()
    {
        QTest::addColumn<QByteArray>("bytes");
        QTest::newRow("invalid-json") << QByteArray("not JSON\n");
        QTest::newRow("unexpected-envelope") << QByteArray("{\"protocol\":2,\"id\":\"1\",\"result\":{}}\n");
        QTest::newRow("oversized") << QByteArray(worker::WorkerServer::MaximumReplyBytes + 1, 'x');
    }

    void malformedAndOversizedServerRepliesAreRejected()
    {
        QFETCH(QByteArray, bytes);
        QTemporaryDir directory;
        QFile key(worker::WorkerServer::keyPath(directory.path()));
        QVERIFY(key.open(QIODevice::WriteOnly));
        QCOMPARE(key.write(QByteArray(64, 'a')), 64);
        key.close();
        QLocalServer fake;
        QVERIFY(fake.listen(worker::WorkerServer::endpointName(directory.path())));
        connect(&fake, &QLocalServer::newConnection, this, [&]() {
            auto* socket = fake.nextPendingConnection();
            connect(socket, &QLocalSocket::readyRead, socket, [socket, bytes]() {
                socket->readAll();
                socket->write(bytes);
                socket->flush();
            });
        });
        worker::WorkerClient client(directory.path(), "must-not-be-launched", {});
        client.connectToWorker(false);
        QTRY_COMPARE(client.connectionState(), "error");
        QVERIFY(!client.lastError().isEmpty());
        QVERIFY(client.statusSnapshot().state.isEmpty());
    }

    void unsupportedStatusIsNeverPublished_data()
    {
        QTest::addColumn<QString>("field");
        QTest::addColumn<QJsonValue>("value");
        QTest::newRow("changed-owner") << QString("instanceId") << QJsonValue(QUuid::createUuid().toString());
        QTest::newRow("recording") << QString("state") << QJsonValue("recording");
        QTest::newRow("capture") << QString("captureAvailable") << QJsonValue(true);
        QTest::newRow("measurements") << QString("activeMeasurements") << QJsonValue(1);
        QTest::newRow("devices") << QString("activeDevices") << QJsonValue(1);
        QTest::newRow("invalid-count-type") << QString("activeDevices") << QJsonValue(false);
    }

    void unsupportedStatusIsNeverPublished()
    {
        QFETCH(QString, field);
        QFETCH(QJsonValue, value);
        QTemporaryDir directory;
        QFile key(worker::WorkerServer::keyPath(directory.path()));
        QVERIFY(key.open(QIODevice::WriteOnly));
        QCOMPARE(key.write(QByteArray(64, 'a')), 64);
        key.close();
        QLocalServer fake;
        QVERIFY(fake.listen(worker::WorkerServer::endpointName(directory.path())));
        const auto instance = QUuid::createUuid().toString();
        installResponder(fake, [=](QLocalSocket* socket, const QJsonObject& request) {
            if (request.value("method") == QJsonValue("authenticate")) {
                respond(socket, request, {{"authenticated", true}, {"instanceId", instance}});
            } else {
                QJsonObject status{{"instanceId", instance},
                                   {"state", "idle"},
                                   {"captureAvailable", false},
                                   {"activeMeasurements", 0},
                                   {"activeDevices", 0}};
                status[field] = value;
                respond(socket, request, status);
            }
        });
        worker::WorkerClient client(directory.path(), "must-not-be-launched", {});
        client.connectToWorker(false);
        QTRY_COMPARE(client.connectionState(), "error");
        QVERIFY(client.lastError().contains("unsupported or invalid"));
        QVERIFY(client.statusSnapshot().state.isEmpty());
        QVERIFY(client.lastUpdateUtc().isEmpty());
    }

    void shutdownWithoutConfirmationDoesNotStopANewOwner()
    {
        QTemporaryDir directory;
        QFile key(worker::WorkerServer::keyPath(directory.path()));
        QVERIFY(key.open(QIODevice::WriteOnly));
        QCOMPARE(key.write(QByteArray(64, 'a')), 64);
        key.close();
        QLocalServer fake;
        QVERIFY(fake.listen(worker::WorkerServer::endpointName(directory.path())));
        const auto instance = QUuid::createUuid().toString();
        int authentications = 0;
        installResponder(fake, [&](QLocalSocket* socket, const QJsonObject& request) {
            if (request.value("method") == QJsonValue("authenticate")) {
                ++authentications;
                respond(socket, request, {{"authenticated", true}, {"instanceId", instance}});
            } else if (request.value("method") == QJsonValue("status")) {
                respond(socket, request,
                        {{"instanceId", instance},
                         {"state", "idle"},
                         {"captureAvailable", false},
                         {"activeMeasurements", 0},
                         {"activeDevices", 0}});
            } else {
                socket->abort();
            }
        });
        worker::WorkerClient client(directory.path(), "must-not-be-launched", {});
        client.connectToWorker(false);
        QTRY_COMPARE(client.connectionState(), "ready");
        QVERIFY(client.shutdownIdleWorker());
        QTRY_COMPARE(client.connectionState(), "error");
        QVERIFY(client.lastError().contains("before idle shutdown was confirmed"));
        QVERIFY(client.statusSnapshot().state.isEmpty());
        QTest::qWait(300);
        QCOMPARE(authentications, 1);
    }

    void disconnectingFromReadySignalDoesNotPublishAStaleReadyState()
    {
        QTemporaryDir directory;
        worker::WorkerServer server(directory.path());
        QCOMPARE(server.start(), worker::WorkerServer::StartResult::Started);
        worker::WorkerClient client(directory.path(), "must-not-be-launched", {});
        connect(&client, &worker::WorkerClient::connectionStateChanged, this, [&]() {
            if (client.connectionState() == "ready")
                client.disconnectFromWorker();
        });
        client.connectToWorker(false);
        QTRY_COMPARE(client.connectionState(), "disconnected");
        QVERIFY(client.statusSnapshot().state.isEmpty());
        QVERIFY(client.lastUpdateUtc().isEmpty());
    }

    void repeatedAuthenticationDisconnectsStillHaveABoundedDeadline()
    {
        QTemporaryDir directory;
        QFile key(worker::WorkerServer::keyPath(directory.path()));
        QVERIFY(key.open(QIODevice::WriteOnly));
        QCOMPARE(key.write(QByteArray(64, 'a')), 64);
        key.close();
        QLocalServer fake;
        QVERIFY(fake.listen(worker::WorkerServer::endpointName(directory.path())));
        installResponder(fake, [](QLocalSocket* socket, const QJsonObject&) { socket->abort(); });
        worker::WorkerClient client(directory.path(), "must-not-be-launched", {});
        QElapsedTimer elapsed;
        elapsed.start();
        client.connectToWorker(false);
        QTRY_COMPARE_WITH_TIMEOUT(client.connectionState(), "error", 12500);
        QVERIFY(elapsed.elapsed() < 12500);
        QVERIFY(!client.lastError().isEmpty());
        QVERIFY(client.statusSnapshot().state.isEmpty());
    }

    void anUnansweredRequestHasAnExplicitDeadlineError()
    {
        QTemporaryDir directory;
        QFile key(worker::WorkerServer::keyPath(directory.path()));
        QVERIFY(key.open(QIODevice::WriteOnly));
        QCOMPARE(key.write(QByteArray(64, 'a')), 64);
        key.close();
        QLocalServer fake;
        QVERIFY(fake.listen(worker::WorkerServer::endpointName(directory.path())));
        installResponder(fake, [](QLocalSocket*, const QJsonObject&) {});
        worker::WorkerClient client(directory.path(), "must-not-be-launched", {});
        client.connectToWorker(false);
        QTRY_COMPARE_WITH_TIMEOUT(client.connectionState(), "error", 6500);
        QVERIFY(client.lastError().contains("not responding"));
        QVERIFY(client.statusSnapshot().state.isEmpty());
    }
};

QTEST_GUILESS_MAIN(WorkerClientTest)
#include "tst_workerclient.moc"
