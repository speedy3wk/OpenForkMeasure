#include <QtTest>
#include <QCoreApplication>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QLockFile>
#include <QProcess>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

#include "audio/inputstreamregistry.h"
#include "worker/remoteinput.h"
#include "worker/workerserver.h"
#include "worker/workerclient.h"
#include "worker/recording.h"
#include "storage/eventaudioarchive.h"
#include "storage/timeseriesarchive.h"
#ifdef Q_OS_MACOS
#include "audio/client.h"
#endif


namespace
{

struct Fixture {
    QTemporaryDir directory;
    QProcess process;
    ~Fixture()
    {
        if (process.state() != QProcess::NotRunning) {
            process.terminate();
            if (!process.waitForFinished(3000)) {
                process.kill();
                process.waitForFinished(3000);
            }
        }
        QLocalServer::removeServer(worker::WorkerServer::endpointName(directory.path()));
    }
    void start(bool native = false)
    {
        process.start(QCoreApplication::applicationFilePath(),
                      {native ? "--native-input-fixture" : "--input-fixture", directory.path()});
    }
    bool ready() const { return QFileInfo::exists(worker::WorkerServer::keyPath(directory.path())); }
    audio::Stream* open(InputDevice& endpoint, const QString& device = "shared")
    {
        audio::Format format;
        format.sampleRate = 44100;
        format.channelCount = 2;
        QString error;
        auto* stream = worker::RemoteInput::open(directory.path(), {}, {}, device, &endpoint, format, error);
        if (!stream)
            qWarning() << error;
        return stream;
    }
};

struct Observer {
    InputDevice endpoint{nullptr};
    QPointer<audio::Stream> stream;
    int packets = 0;
    int opens = 0;
    quint64 lastPosition = 0;
    bool timingIntact = true;
    std::vector<std::pair<quint64, unsigned int>> rates;
    Observer()
    {
        endpoint.setPacketCallback([this](const char* bytes, qint64 count, const audio::InputTiming& timing) {
            ++packets;
            float value;
            std::memcpy(&value, bytes, sizeof(value));
            opens = int(value);
            timingIntact &=
                count == 32 &&
                timing.flags == (audio::InputTiming::DevicePositionValid | audio::InputTiming::MonotonicTimeValid) &&
                timing.monotonicStartNs == qint64(timing.devicePosition * 1000) &&
                timing.devicePosition >= lastPosition;
            lastPosition = timing.devicePosition;
            if (stream)
                rates.push_back({timing.devicePosition, stream->format().sampleRate});
        });
    }
    ~Observer()
    {
        if (stream)
            stream->close();
        // The native registry retains endpoints through deferred native deletion.
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
};

QVariantMap recordingSpec(const QString& device = "shared", int count = 1)
{
    QVariantList points;
    for (int i = 0; i < count; ++i)
        points.append(QVariantMap{{"id", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                                  {"sourceId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                                  {"sourceSnapshot", QVariantMap{{"dataChanel", i % 2}}},
                                  {"device", device},
                                  {"channel", i % 2},
                                  {"channels", 2},
                                  {"sampleRate", 48000},
                                  {"pascalsPerFullScale", 2.0}});
    return {{"measurementId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
            {"operatorName", "Operator"},
            {"confirmedUnvalidated", true},
            {"points", points}};
}

QVariantMap eventRecordingSpec(int count, qint64 budget)
{
    auto request = recordingSpec("shared", count);
    auto points = request.value("points").toList();
    QVariantList preparationPoints;
    for (auto& value : points) {
        auto point = value.toMap();
        point["sampleRate"] = 8000;
        value = point;
        preparationPoints.append(QVariantMap{
            {"id", point.value("id")},
            {"snapshot", QVariantMap{{"sourceId", point.value("sourceId")},
                                     {"chain", QVariantMap{{"sourceSnapshot", point.value("sourceSnapshot")}}}}}});
    }
    request["points"] = points;
    request["measurementTimeZone"] = "UTC";
    request["eventAudio"] = QVariantMap{{"enabled", true}, {"budgetBytes", QString::number(budget)}};
    const QVariantMap profile{
        {"id", "custom"},
        {"revision", 2},
        {"source", "test threshold"},
        {"assessmentRules",
         QVariantList{QVariantMap{
             {"id", "peak"}, {"metric", "sampledPeakCDb"}, {"limitDb", -100.0}, {"comparison", "less-or-equal"}}}}};
    request["preparation"] =
        QVariantMap{{"id", request.value("measurementId")}, {"points", preparationPoints}, {"profile", profile}};
    return request;
}

} // namespace

class WorkerInputTest : public QObject
{
    Q_OBJECT
private slots:
    void measurementInputRateValidation_data()
    {
        QTest::addColumn<int>("requestedRate");
        QTest::addColumn<int>("actualRate");
        QTest::addColumn<bool>("started");
        QTest::addColumn<int>("opened");
        QTest::newRow("below-requested") << 3999 << 3999 << false << 0;
        QTest::newRow("above-requested") << 1536001 << 1536001 << false << 0;
        QTest::newRow("minimum") << 4000 << 4000 << true << 1;
        QTest::newRow("below-negotiated") << 8000 << 3999 << false << 1;
        QTest::newRow("above-negotiated") << 8000 << 1536001 << false << 1;
    }

    void measurementInputRateValidation()
    {
        QFETCH(int, requestedRate);
        QFETCH(int, actualRate);
        QFETCH(bool, started);
        QFETCH(int, opened);
        QTemporaryDir directory;
        auto request = recordingSpec();
        auto points = request.value("points").toList();
        auto point = points.first().toMap();
        point["sampleRate"] = requestedRate;
        points[0] = point;
        request["points"] = points;
        worker::Recording measurement(directory.path());
        int openings = 0;
        const bool result =
            measurement.start(QJsonObject::fromVariantMap(request),
                              [&](const QString&, InputDevice* input, const audio::Format& format) -> audio::Stream* {
                                  ++openings;
                                  if (!input->open(QIODevice::WriteOnly))
                                      return nullptr;
                                  auto actual = format;
                                  actual.sampleRate = actualRate;
                                  auto* stream = new audio::Stream(actual);
                                  connect(stream, &audio::Stream::closeMe, stream, &QObject::deleteLater);
                                  return stream;
                              });
        QCOMPARE(result, started);
        QCOMPARE(openings, opened);
        if (started) {
            QVERIFY2(measurement.stop(), qPrintable(measurement.lastError()));
        } else {
            QVERIFY(measurement.lastError().contains("sample rate"));
            QVERIFY(!measurement.active());
            if (!opened)
                QVERIFY(!QFileInfo::exists(directory.filePath(request.value("measurementId").toString())));
            else
                QCOMPARE(measurement.status().value("state").toString(), "failed");
        }
    }

    void invalidEventAudioRequestsFailBeforeOpeningInput_data()
    {
        QTest::addColumn<QString>("scenario");
        for (const auto* name :
             {"disabled-option", "budget", "missing-zone", "changed-source", "no-trigger", "field-check"})
            QTest::newRow(name) << QString::fromLatin1(name);
    }

    void invalidEventAudioRequestsFailBeforeOpeningInput()
    {
        QFETCH(QString, scenario);
        auto request = eventRecordingSpec(1, 1024 * 1024);
        if (scenario == "disabled-option")
            request["eventAudio"] = QVariantMap{{"enabled", false}, {"budgetBytes", "1048576"}};
        if (scenario == "budget")
            request["eventAudio"] = QVariantMap{{"enabled", true}, {"budgetBytes", "47"}};
        if (scenario == "missing-zone")
            request.remove("measurementTimeZone");
        if (scenario == "changed-source") {
            auto points = request.value("points").toList();
            auto point = points.first().toMap();
            point["sourceSnapshot"] = QVariantMap{{"dataChanel", 1}};
            points[0] = point;
            request["points"] = points;
        }
        if (scenario == "no-trigger") {
            auto preparation = request.value("preparation").toMap();
            auto profile = preparation.value("profile").toMap();
            profile["assessmentRules"] = QVariantList{};
            preparation["profile"] = profile;
            request["preparation"] = preparation;
        }
        if (scenario == "field-check")
            request["fieldCheck"] = QVariantMap{{"captureId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                                                {"phase", "pre"},
                                                {"referenceDb", 94.0},
                                                {"nominalFrequencyHz", 1000.0},
                                                {"durationSeconds", 3}};
        QTemporaryDir directory;
        worker::Recording measurement(directory.path());
        int opened = 0;
        QVERIFY(!measurement.start(QJsonObject::fromVariantMap(request),
                                   [&](const QString&, InputDevice*, const audio::Format&) -> audio::Stream* {
                                       ++opened;
                                       return nullptr;
                                   }));
        QCOMPARE(opened, 0);
        QVERIFY(!measurement.lastError().isEmpty());
        QVERIFY(!QFileInfo::exists(directory.filePath(request.value("measurementId").toString())));
    }

    void eventAudioUsesWorkerPointsAndSharedBudget_data()
    {
        QTest::addColumn<qint64>("budget");
        QTest::newRow("shared-capacity") << qint64(1024 * 1024);
        QTest::newRow("budget-exhausted") << qint64(44 + 100 * sizeof(float));
    }

    void eventAudioUsesWorkerPointsAndSharedBudget()
    {
        QFETCH(qint64, budget);
        QTemporaryDir directory;
        const auto request = eventRecordingSpec(2, budget);
        worker::Recording measurement(directory.path());
        QVector<InputDevice*> inputs;
        QVERIFY2(
            measurement.start(QJsonObject::fromVariantMap(request),
                              [&](const QString&, InputDevice* input, const audio::Format& format) -> audio::Stream* {
                                  if (!input->open(QIODevice::WriteOnly))
                                      return nullptr;
                                  inputs.append(input);
                                  auto* stream = new audio::Stream(format);
                                  connect(stream, &audio::Stream::closeMe, stream, &QObject::deleteLater);
                                  return stream;
                              }),
            qPrintable(measurement.lastError()));
        QCOMPARE(inputs.size(), 2);
        std::vector<float> samples(2000);
        const auto began = QDateTime::currentMSecsSinceEpoch();
        for (quint64 block = 0; block < 8; ++block) {
            for (std::size_t i = 0; i < 1000; ++i) {
                const auto wave = std::sin(2 * std::acos(-1.0) * (block * 1000 + i) / 8);
                samples[2 * i] = float(0.5 * wave);
                samples[2 * i + 1] = float(0.25 * wave);
            }
            audio::InputTiming timing;
            timing.flags = audio::InputTiming::DevicePositionValid | audio::InputTiming::MonotonicTimeValid |
                           audio::InputTiming::UtcTimeValid;
            timing.devicePosition = block * 1000;
            timing.monotonicStartNs = 1000000000 + qint64(block * 1000 * 1000000000ULL / 8000);
            timing.utcStartMs = began + qint64(block * 1000 * 1000ULL / 8000);
            for (auto* input : inputs)
                QCOMPARE(input->writePacket(reinterpret_cast<const char*>(samples.data()),
                                            qint64(samples.size() * sizeof(float)), timing),
                         qint64(samples.size() * sizeof(float)));
        }
        QVERIFY2(measurement.stop(), qPrintable(measurement.lastError()));
        QCOMPARE(measurement.status().value("state").toString(), "stopped");
        const auto statuses = measurement.status().value("points").toArray();
        QCOMPARE(statuses.size(), 2);
        const auto expectedAudioState = budget > 1024 ? "stopped" : "budget-exhausted";
        for (const auto& value : statuses) {
            const auto point = value.toObject();
            QVERIFY(point.value("inputComplete").toBool());
            QCOMPARE(point.value("committedFrames").toString(), "8000");
            QCOMPARE(point.value("eventAudio").toObject().value("state").toString(), expectedAudioState);
            QCOMPARE(point.value("eventAudio").toObject().value("usedBytes").toString(),
                     statuses.first().toObject().value("eventAudio").toObject().value("usedBytes").toString());
        }
        const auto profile = QJsonObject::fromVariantMap(request.value("preparation").toMap().value("profile").toMap());
        const auto specs = request.value("points").toList();
        QVector<storage::EventAudioEvidence> firstClips;
        QString error;
        for (int i = 0; i < specs.size(); ++i) {
            const auto point = specs.at(i).toMap();
            const storage::EventAudioIdentity identity{QUuid(request.value("measurementId").toString()),
                                                       QUuid(point.value("id").toString()),
                                                       QUuid(point.value("sourceId").toString()),
                                                       quint32(point.value("channel").toInt()),
                                                       quint32(8000),
                                                       2.0,
                                                       storage::EventAudioArchive::profileDigest(profile)};
            QVector<storage::EventAudioEvidence> clips;
            const auto pointPath =
                QDir(measurement.status().value("directory").toString()).filePath(point.value("id").toString());
            QVERIFY2(
                storage::EventAudioArchive::inspect(QFileInfo(pointPath).canonicalFilePath(), identity, clips, error),
                qPrintable(error));
            if (i == 0) {
                QCOMPARE(clips.size(), 1);
                firstClips = clips;
            } else {
                QCOMPARE(clips.size(), budget > 1024 ? 1 : 0);
            }
        }
        if (budget <= 1024)
            return;

        QFile metadata(firstClips.first().metadataPath);
        QVERIFY(metadata.open(QIODevice::ReadOnly));
        auto unfinished = QJsonDocument::fromJson(metadata.readAll()).object();
        metadata.close();
        unfinished["state"] = "writing";
        unfinished["samplesSha256"] = QJsonValue::Null;
        QVERIFY(metadata.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(metadata.write(QJsonDocument(unfinished).toJson()) > 0);
        metadata.close();
        QFile manifest(QDir(measurement.status().value("directory").toString()).filePath("measurement.json"));
        QVERIFY(manifest.open(QIODevice::ReadOnly));
        auto interrupted = QJsonDocument::fromJson(manifest.readAll()).object();
        manifest.close();
        interrupted["state"] = "recording";
        QVERIFY(manifest.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(manifest.write(QJsonDocument(interrupted).toJson()) > 0);
        manifest.close();
        QJsonArray recovered;
        QVERIFY2(worker::Recording::recover(directory.path(), recovered, error), qPrintable(error));
        QCOMPARE(recovered.size(), 1);
        QCOMPARE(recovered.first().toObject().value("state").toString(), "interrupted");
        const auto recoveredAudio =
            recovered.first().toObject().value("points").toArray().first().toObject().value("eventAudio").toObject();
        QCOMPARE(recoveredAudio.value("state").toString(), "interrupted");
        QCOMPARE(recoveredAudio.value("interruptedClips").toInt(), 1);
        QVERIFY(QFileInfo::exists(firstClips.first().audioPath));
        QVERIFY(QFileInfo::exists(firstClips.first().metadataPath));
    }

    void locationCaptureStopsBySampleDuration()
    {
        QTemporaryDir directory;
        auto spec = recordingSpec();
        auto points = spec.value("points").toList();
        auto point = points.first().toMap();
        point["sampleRate"] = 8000;
        points[0] = point;
        spec["points"] = points;
        const auto measurementId = QUuid::createUuid();
        spec["locationCheck"] =
            QVariantMap{{"captureId", measurementId.toString(QUuid::WithoutBraces)},
                        {"position", "measurement"},
                        {"durationSeconds", 15},
                        {"locationName", "FOH"},
                        {"signalSettings", QVariantMap{{"kind", "external-pink-noise"}, {"unchangedConfirmed", true}}}};
        worker::Recording measurement(directory.path());
        InputDevice* endpoint = nullptr;
        QVERIFY2(
            measurement.start(QJsonObject::fromVariantMap(spec),
                              [&](const QString&, InputDevice* input, const audio::Format& format) -> audio::Stream* {
                                  if (!input->open(QIODevice::WriteOnly))
                                      return nullptr;
                                  endpoint = input;
                                  auto* stream = new audio::Stream(format);
                                  connect(stream, &audio::Stream::closeMe, stream, &QObject::deleteLater);
                                  return stream;
                              }),
            qPrintable(measurement.lastError()));
        QVERIFY(endpoint);
        const auto began = QDateTime::currentMSecsSinceEpoch();
        quint64 position = 0;
        while (measurement.active() && position < 16 * 8000) {
            const auto count = qMin<quint64>(2048, 16 * 8000 - position);
            std::vector<float> samples(count * 2);
            for (quint64 i = 0; i < count; ++i)
                samples[i * 2] = samples[i * 2 + 1] = float(0.1 * std::sin(2 * std::acos(-1.0) * (position + i) / 8));
            audio::InputTiming timing;
            timing.flags = audio::InputTiming::DevicePositionValid | audio::InputTiming::MonotonicTimeValid |
                           audio::InputTiming::UtcTimeValid;
            timing.devicePosition = position;
            timing.monotonicStartNs = qint64(position) * 1000000000 / 8000;
            timing.utcStartMs = began + qint64(position) * 1000 / 8000;
            QCOMPARE(endpoint->writePacket(reinterpret_cast<const char*>(samples.data()),
                                           qint64(samples.size() * sizeof(float)), timing),
                     qint64(samples.size() * sizeof(float)));
            position += count;
            QTest::qWait(30);
        }
        QTRY_VERIFY(!measurement.active());
        QCOMPARE(measurement.status().value("state").toString(), "stopped");
        const auto captured = measurement.status().value("points").toArray().first().toObject();
        const auto frames = captured.value("committedFrames").toString().toULongLong();
        QVERIFY(frames >= 15 * 8000 && frames <= 16 * 8000);
        QCOMPARE(captured.value("sourceId").toString(), point.value("sourceId").toString());
        storage::TimeSeriesArchive archive(
            QDir(measurement.status().value("directory").toString()).filePath(point.value("id").toString()),
            {measurementId, QUuid(point.value("id").toString()), 8000, 2.0});
        QVERIFY2(archive.open(), qPrintable(archive.lastError()));
        QVERIFY(archive.inputComplete());
        QVERIFY(!archive.sourceStart()->fieldCheck);
        QVERIFY(archive.levelMetrics(true).value("leqADb").isDouble());
        QVERIFY(archive.levelMetrics(true).value("leqCDb").isDouble());
    }

    void inputVolumeChangesAreDocumentedWithoutStopping()
    {
        QTemporaryDir directory;
        worker::Recording measurement(directory.path());
        QJsonObject volume{{"device", 2.0}};
        QVERIFY2(measurement.start(
                     QJsonObject::fromVariantMap(recordingSpec()),
                     [&](const QString&, InputDevice* input, const audio::Format& format) -> audio::Stream* {
                         if (!input->open(QIODevice::WriteOnly))
                             return nullptr;
                         auto* stream = new audio::Stream(format);
                         connect(stream, &audio::Stream::closeMe, stream, &QObject::deleteLater);
                         return stream;
                     },
                     [&](const QString&, int) { return volume; }),
                 qPrintable(measurement.lastError()));
        volume["device"] = 6.0;
        QVERIFY(measurement.active());
        QVERIFY(measurement.stop());
        const auto gain =
            measurement.status().value("points").toArray().first().toObject().value("inputGain").toObject();
        QCOMPARE(gain.value("start").toObject(), QJsonObject({{"device", 2.0}}));
        QCOMPARE(gain.value("end").toObject(), volume);
        const auto changes = gain.value("changes").toArray();
        QCOMPARE(changes.size(), 1);
        QCOMPARE(changes.first().toObject().value("to").toObject(), volume);
    }

    void recoveringDeletedArchivesPreservesExports_data()
    {
        QTest::addColumn<bool>("damaged");
        QTest::newRow("deleted") << false;
        QTest::newRow("damaged-marker") << true;
    }

    void recoveringDeletedArchivesPreservesExports()
    {
        QFETCH(bool, damaged);
        QTemporaryDir directory;
        const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto path = directory.filePath(id);
        QVERIFY(QDir().mkpath(path));
        QFile marker(QDir(path).filePath("measurement-deleted.ofmd"));
        QVERIFY(marker.open(QIODevice::WriteOnly));
        marker.write(damaged ? QByteArray("invalid\n") : id.toUtf8() + '\n');
        marker.close();
        QFile report(QDir(path).filePath("report.pdf"));
        QVERIFY(report.open(QIODevice::WriteOnly));
        report.write("preserved export");
        report.close();
        QJsonArray recovered;
        QString error;
        QCOMPARE(worker::Recording::recover(directory.path(), recovered, error), !damaged);
        QVERIFY(recovered.isEmpty());
        QCOMPARE(error.isEmpty(), !damaged);
        QVERIFY(QFileInfo::exists(report.fileName()));
    }

    void recoveringSkipsOnlyEmptyArchiveDirectories_data()
    {
        QTest::addColumn<bool>("withData");
        QTest::newRow("empty") << false;
        QTest::newRow("data-without-manifest") << true;
    }

    void recoveringSkipsOnlyEmptyArchiveDirectories()
    {
        QFETCH(bool, withData);
        QTemporaryDir directory;
        const auto point = directory.filePath(QUuid::createUuid().toString(QUuid::WithoutBraces) + "/" +
                                              QUuid::createUuid().toString(QUuid::WithoutBraces));
        QVERIFY(QDir().mkpath(point));
        if (withData) {
            QFile chunk(QDir(point).filePath("00000000000000000000.ofmts"));
            QVERIFY(chunk.open(QIODevice::WriteOnly));
            chunk.write("data");
        }
        QJsonArray recovered;
        QString error;
        QCOMPARE(worker::Recording::recover(directory.path(), recovered, error), !withData);
        QVERIFY(recovered.isEmpty());
        QCOMPARE(error.isEmpty(), !withData);
    }

#ifdef Q_OS_MACOS
    void nativeCoreAudioInput()
    {
        const auto device = qEnvironmentVariable("OPENFORKMEASURE_TEST_AUDIO_DEVICE");
        if (device.isEmpty())
            QSKIP("Set OPENFORKMEASURE_TEST_AUDIO_DEVICE to an input device name for a real CoreAudio smoke test.");
        const auto client = audio::Client::getInstance();
        const auto devices = client->getDeviceList();
        const auto selected = std::find_if(devices.cbegin(), devices.cend(), [&](const auto& info) {
            return info.name() == device && !info.inputChannels().isEmpty();
        });
        QVERIFY2(selected != devices.cend(), qPrintable("Input device not found: " + device));
        const auto key = client->inputDeviceKey(selected->id());
        QVERIFY(!key.isEmpty());
        QVERIFY(key != selected->id());
        QCOMPARE(client->inputDeviceId(key), selected->id());
        Fixture fixture;
        fixture.start(true);
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        InputDevice endpoint(nullptr);
        quint64 frames = 0;
        endpoint.setPacketCallback([&](const char*, qint64 count, const audio::InputTiming&) {
            frames += quint64(count) / (selected->inputChannels().size() * sizeof(float));
        });
        const auto format = client->deviceInputFormat(selected->id());
        QString error;
        QPointer<audio::Stream> stream =
            worker::RemoteInput::open(fixture.directory.path(), {}, {}, key, &endpoint, format, error);
        QVERIFY2(stream, qPrintable(error + "\n" + fixture.process.readAllStandardError()));
        const auto close = qScopeGuard([&]() {
            if (stream)
                stream->close();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        });
        QTRY_VERIFY_WITH_TIMEOUT(frames >= quint64(format.sampleRate) * 2 || !stream, 10000);
        QVERIFY2(stream && stream->active(), fixture.process.readAllStandardError().constData());
        QVERIFY(frames >= quint64(format.sampleRate) * 2);

        worker::WorkerClient worker(fixture.directory.path(), {}, {});
        worker.connectToWorker(false);
        QTRY_COMPARE(worker.connectionState(), QString("ready"));
        auto spec = recordingSpec(key);
        auto point = spec.value("points").toList().first().toMap();
        point["sampleRate"] = int(format.sampleRate);
        point["channels"] = int(format.channelCount);
        spec["points"] = QVariantList{point};
        QVERIFY(worker.startRecording(spec));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("recording"));
        const auto before = frames;
        QTRY_VERIFY_WITH_TIMEOUT(frames >= before + format.sampleRate, 10000);
        QVERIFY(worker.stopRecording(spec.value("measurementId").toString()));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("stopped"));
        const auto status = worker.recording().value("points").toList().first().toMap();
        QVERIFY2(status.value("inputComplete").toBool(), qPrintable(QJsonDocument::fromVariant(status).toJson()));
        QVERIFY(status.value("committedFrames").toString().toULongLong() > 0);
        QVERIFY(stream && stream->active());
        const auto after = frames;
        QTRY_VERIFY_WITH_TIMEOUT(frames > after, 5000);
    }
#endif

    void invalidAcousticRequests_data()
    {
        QTest::addColumn<QString>("scenario");
        for (const auto* name : {"phase", "measurement-id", "duration", "fractional-duration", "reference", "frequency",
                                 "multiple-points"})
            QTest::newRow(name) << QString::fromLatin1(name);
    }

    void invalidAcousticRequests()
    {
        QFETCH(QString, scenario);
        Fixture fixture;
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        worker::WorkerClient worker(fixture.directory.path(), {}, {});
        worker.connectToWorker(false);
        QTRY_COMPARE(worker.connectionState(), QString("ready"));
        auto spec = recordingSpec("shared", scenario == "multiple-points" ? 2 : 1);
        QVariantMap check{{"captureId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                          {"phase", "pre"},
                          {"referenceDb", 94},
                          {"nominalFrequencyHz", 1000},
                          {"durationSeconds", 3}};
        if (scenario == "phase")
            check["phase"] = "adjust";
        if (scenario == "measurement-id")
            check["captureId"] = "../invalid";
        if (scenario == "duration")
            check["durationSeconds"] = 301;
        if (scenario == "fractional-duration")
            check["durationSeconds"] = 3.5;
        if (scenario == "reference")
            check["referenceDb"] = true;
        if (scenario == "frequency")
            check["nominalFrequencyHz"] = 50000;
        spec["fieldCheck"] = check;
        QVERIFY(worker.startRecording(spec));
        QTRY_VERIFY(!worker.lastError().isEmpty());
        QVERIFY(!QFileInfo::exists(fixture.directory.filePath("recordings/" + spec.value("measurementId").toString())));
        QVERIFY(worker.shutdownIdleWorker());
        QTRY_COMPARE(fixture.process.state(), QProcess::NotRunning);
    }

    void guidedChecksExcludePlaybackAcrossProcesses()
    {
        Fixture fixture;
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        worker::WorkerClient worker(fixture.directory.path(), {}, {});
        worker.connectToWorker(false);
        QTRY_COMPARE(worker.connectionState(), QString("ready"));
        QLockFile playback(worker::WorkerServer::checkPlaybackLockPath(fixture.directory.path()));
        playback.setStaleLockTime(0);
        QVERIFY(playback.tryLock(0));
        const auto makeCheck = []() {
            auto spec = recordingSpec();
            spec["fieldCheck"] = QVariantMap{{"captureId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                                             {"phase", "pre"},
                                             {"referenceDb", 94},
                                             {"nominalFrequencyHz", 1000},
                                             {"durationSeconds", 3}};
            return spec;
        };
        const auto first = makeCheck();
        const auto firstId = first.value("measurementId").toString();
        QVERIFY(worker.startRecording(first));
        QTRY_VERIFY(worker.recordingFor(firstId).value("lastError").toString().contains("playback"));
        QVERIFY(!QFileInfo::exists(fixture.directory.filePath("recordings/" + firstId)));
        playback.unlock();
        QVERIFY(worker.startRecording(first));
        QTRY_COMPARE(worker.recordingFor(firstId).value("state").toString(), QString("recording"));
        QVERIFY(!playback.tryLock(0));
        const auto second = makeCheck();
        const auto secondId = second.value("measurementId").toString();
        QVERIFY(worker.startRecording(second));
        QTRY_COMPARE(worker.recordingFor(secondId).value("state").toString(), QString("recording"));
        QVERIFY(worker.stopRecording(firstId));
        QTRY_COMPARE(worker.recordingFor(firstId).value("state").toString(), QString("stopped"));
        QVERIFY(!playback.tryLock(0));
        QVERIFY(worker.stopRecording(secondId));
        QTRY_COMPARE(worker.recordingFor(secondId).value("state").toString(), QString("stopped"));
        QTRY_VERIFY_WITH_TIMEOUT(
            !QFileInfo::exists(worker::WorkerServer::checkPlaybackLockPath(fixture.directory.path())), 3000);
        QVERIFY(playback.tryLock(0));
        playback.unlock();
    }

    void recordingInputFailureDoesNotStopAnotherMeasurement_data()
    {
        QTest::addColumn<QString>("device");
        QTest::newRow("rate-change") << QString("rate");
        QTest::newRow("native-loss") << QString("lost");
    }

    void recordingInputFailureDoesNotStopAnotherMeasurement()
    {
        QFETCH(QString, device);
        Fixture fixture;
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        worker::WorkerClient worker(fixture.directory.path(), {}, {});
        worker.connectToWorker(false);
        QTRY_COMPARE(worker.connectionState(), QString("ready"));
        const auto failing = recordingSpec(device);
        const auto healthy = recordingSpec();
        QVERIFY(worker.startRecording(failing));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("recording"));
        QVERIFY(worker.startRecording(healthy));
        QTRY_COMPARE(worker.recording().value("measurementId"), healthy.value("measurementId"));
        QTest::qWait(150);
        QVERIFY(worker.watchRecording(failing.value("measurementId").toString()));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("failed"));
        QVERIFY(!worker.recording().value("error").toString().isEmpty());
        const auto point = failing.value("points").toList().first().toMap().value("id").toString();
        storage::TimeSeriesArchive archive(
            QDir(worker.recording().value("directory").toString()).filePath(point),
            {QUuid(failing.value("measurementId").toString()), QUuid(point), 48000, 2.0});
        QVERIFY2(archive.open(), qPrintable(archive.lastError()));
        QVERIFY(archive.closure());
        QVERIFY(!archive.inputComplete());
        QVERIFY(worker.watchRecording(healthy.value("measurementId").toString()));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("recording"));
        QVERIFY(worker.stopRecording(healthy.value("measurementId").toString()));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("stopped"));
    }

    void failedStartRetainsQueryableEvidence()
    {
        Fixture fixture;
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        worker::WorkerClient worker(fixture.directory.path(), {}, {});
        worker.connectToWorker(false);
        QTRY_COMPARE(worker.connectionState(), QString("ready"));
        auto spec = recordingSpec("shared", 2);
        auto points = spec.value("points").toList();
        auto missing = points.last().toMap();
        missing["device"] = "missing";
        points.last() = missing;
        spec["points"] = points;
        QVERIFY(worker.startRecording(spec));
        QTRY_VERIFY(!worker.lastError().isEmpty());
        QVERIFY(worker.watchRecording(spec.value("measurementId").toString()));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("failed"));
        QVERIFY(QFileInfo::exists(QDir(worker.recording().value("directory").toString()).filePath("measurement.json")));
        const auto point = points.first().toMap().value("id").toString();
        storage::TimeSeriesArchive archive(QDir(worker.recording().value("directory").toString()).filePath(point),
                                           {QUuid(spec.value("measurementId").toString()), QUuid(point), 48000, 2.0});
        QVERIFY2(archive.open(), qPrintable(archive.lastError()));
        QVERIFY(archive.closure());
        QCOMPARE(worker.connectionState(), QString("ready"));
    }

    void boundedConcurrentRecording_data()
    {
        QTest::addColumn<int>("measurements");
        QTest::addColumn<int>("points");
        QTest::newRow("four-measurements-eight-points") << 4 << 2;
        QTest::newRow("eight-point-budget") << 2 << 3;
    }

    void boundedConcurrentRecording()
    {
        QFETCH(int, measurements);
        QFETCH(int, points);
        Fixture fixture;
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        worker::WorkerClient worker(fixture.directory.path(), {}, {});
        worker.connectToWorker(false);
        QTRY_COMPARE(worker.connectionState(), QString("ready"));
        QStringList ids;
        for (int i = 0; i < measurements; ++i) {
            const auto spec = recordingSpec("shared", points);
            ids.append(spec.value("measurementId").toString());
            QVERIFY(worker.startRecording(spec));
            QTRY_COMPARE(worker.recording().value("measurementId").toString(), ids.last());
            QTRY_COMPARE(worker.recording().value("state").toString(), QString("recording"));
        }
        const auto overflow = recordingSpec("shared", points);
        bool rejectedAtLimit = false;
        connect(&worker, &worker::WorkerClient::lastErrorChanged, &worker,
                [&] { rejectedAtLimit |= worker.lastError().contains("At most four measurements and eight points"); });
        QVERIFY(worker.startRecording(overflow));
        QTRY_VERIFY(rejectedAtLimit);
        QVERIFY(
            !QFileInfo::exists(fixture.directory.filePath("recordings/" + overflow.value("measurementId").toString())));
        for (const auto& id : ids) {
            QVERIFY(worker.stopRecording(id));
            QTRY_COMPARE(worker.recording().value("measurementId").toString(), id);
            QTRY_COMPARE(worker.recording().value("state").toString(), QString("stopped"));
        }
        QTRY_VERIFY(!worker.recordingMayBeActive());
    }

    void manifestCommitFailureCannotClaimSuccessfulStop()
    {
        Fixture fixture;
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        worker::WorkerClient worker(fixture.directory.path(), {}, {});
        worker.connectToWorker(false);
        QTRY_COMPARE(worker.connectionState(), QString("ready"));
        const auto spec = recordingSpec();
        const auto id = spec.value("measurementId").toString();
        QVERIFY(worker.startRecording(spec));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("recording"));
        const auto manifest = QDir(worker.recording().value("directory").toString()).filePath("measurement.json");
        QVERIFY(QFile::remove(manifest));
        QVERIFY(QDir().mkpath(manifest));
        QVERIFY(worker.stopRecording(id));
        QTRY_VERIFY(!worker.lastError().isEmpty());
        QVERIFY(worker.watchRecording(id));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("persistence-error"));
        QVERIFY(!worker.recording().value("error").toString().isEmpty());
    }

    void durableMeasurementSurvivesUiDisconnectAndSharesTheNativeOwner()
    {
        Fixture fixture;
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        const auto measurementId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto firstId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto secondId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto point = [](const QString& id, int channel) {
            return QVariantMap{
                {"id", id},
                {"sourceId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                {"sourceSnapshot", QVariantMap{{"deviceName", "Existing OFM input"}, {"dataChanel", channel}}},
                {"device", "shared"},
                {"channel", channel},
                {"channels", 2},
                {"sampleRate", 44100},
                {"pascalsPerFullScale", 2.0}};
        };
        worker::WorkerClient worker(fixture.directory.path(), {}, {});
        worker.connectToWorker(false);
        QTRY_COMPARE(worker.connectionState(), QString("ready"));
        QVERIFY(worker.startRecording({{"measurementId", measurementId},
                                       {"operatorName", "Operator"},
                                       {"confirmedUnvalidated", true},
                                       {"points", QVariantList{point(firstId, 0), point(secondId, 1)}}}));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("recording"));
        const auto recordingDirectory = worker.recording().value("directory").toString();
        worker.disconnectFromWorker();
        QVERIFY(worker.recordingMayBeActive());
        Observer observer;
        observer.stream = fixture.open(observer.endpoint);
        QVERIFY(observer.stream);
        QTRY_VERIFY(observer.packets > 140);
        QCOMPARE(observer.opens, 1);
        worker.connectToWorker(false);
        QTRY_COMPARE(worker.connectionState(), QString("ready"));
        QCOMPARE(worker.status().value("state").toString(), "recording");
        QCOMPARE(worker.status().value("activeDevices").toInt(), 1);
        QVERIFY(worker.watchRecording(measurementId));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("recording"));
        QVERIFY(worker.stopRecording(measurementId));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("stopped"));
        for (const auto& id : {firstId, secondId}) {
            storage::TimeSeriesArchive archive(QDir(recordingDirectory).filePath(id),
                                               {QUuid(measurementId), QUuid(id), 48000, 2.0});
            QVERIFY2(archive.open(), qPrintable(archive.lastError()));
            QVERIFY(archive.closure());
            QVERIFY(archive.inputComplete());
            QVERIFY(archive.recovery().nextSample > 400);
            QCOMPARE(archive.recovery().sumSquaredFullScale, double(archive.recovery().nextSample));
            QCOMPARE(archive.sourceStart()->channel, id == firstId ? 0U : 1U);
        }
        const auto packets = observer.packets;
        QTRY_VERIFY(observer.packets > packets + 2);
        QVERIFY(worker.startRecording({{"measurementId", measurementId},
                                       {"operatorName", "Operator"},
                                       {"confirmedUnvalidated", true},
                                       {"points", QVariantList{point(firstId, 0)}}}));
        QTRY_VERIFY(!worker.lastError().isEmpty());
        QCOMPARE(worker.connectionState(), QString("ready"));
        observer.stream->close();
    }

    // Field incident 2026-11-20: the GUI was force-killed during an event-audio
    // recording and the worker process died within five seconds, leaving the
    // measurement uncommitted. A client that vanishes without any protocol goodbye
    // must never take the recording worker down with it.
    void abruptClientLossDoesNotStopTheRecordingWorker()
    {
        Fixture fixture;
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        const auto request = eventRecordingSpec(1, 1024 * 1024);
        const auto measurementId = request.value("measurementId").toString();
        const auto measurementPointId = request.value("points").toList().first().toMap().value("id").toString();
        worker::WorkerClient worker(fixture.directory.path(), {}, {});
        worker.connectToWorker(false);
        QTRY_COMPARE(worker.connectionState(), QString("ready"));
        QVERIFY2(worker.startRecording(request), qPrintable(worker.lastError()));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("recording"));
        const auto directory = worker.recording().value("directory").toString();
        const auto chunkCount = [&]() {
            return QDir(QDir(directory).filePath(measurementPointId)).entryList({"*.ofmts"}, QDir::Files).size();
        };
        QTRY_VERIFY(chunkCount() > 0);
        const auto committedBeforeLoss = chunkCount();
        Observer observer;
        audio::Format matching;
        matching.sampleRate = 8000;
        matching.channelCount = 2;
        QString openError;
        observer.stream = worker::RemoteInput::open(fixture.directory.path(), {}, {}, "shared", &observer.endpoint,
                                                    matching, openError);
        QVERIFY2(observer.stream, qPrintable(openError));
        QTRY_VERIFY(observer.packets > 40);
        // Both the control connection and the streaming subscription close at
        // once, without a shutdown handshake, exactly as when the client
        // process is killed.
        observer.stream->close();
        worker.disconnectFromWorker();
        // The incident lost the worker about five seconds after the kill; wait
        // past the recording health-check interval with margin.
        QTest::qWait(7000);
        QCOMPARE(fixture.process.state(), QProcess::Running);
        worker.connectToWorker(false);
        QTRY_COMPARE(worker.connectionState(), QString("ready"));
        QCOMPARE(worker.status().value("activeMeasurements").toInt(), 1);
        QVERIFY(worker.watchRecording(measurementId));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("recording"));
        QVERIFY(chunkCount() > committedBeforeLoss);
        QVERIFY(worker.stopRecording(measurementId));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("stopped"));
    }

    void crashedMeasurementIsInterruptedNotResumed()
    {
        Fixture fixture;
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        const auto measurementId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto measurementPointId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        worker::WorkerClient worker(fixture.directory.path(), {}, {});
        worker.connectToWorker(false);
        QTRY_COMPARE(worker.connectionState(), QString("ready"));
        QVERIFY(worker.startRecording(
            {{"measurementId", measurementId},
             {"operatorName", "Operator"},
             {"confirmedUnvalidated", true},
             {"points", QVariantList{QVariantMap{{"id", measurementPointId},
                                                 {"sourceId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                                                 {"sourceSnapshot", QVariantMap{{"dataChanel", 0}}},
                                                 {"device", "shared"},
                                                 {"channel", 0},
                                                 {"channels", 2},
                                                 {"sampleRate", 48000},
                                                 {"pascalsPerFullScale", 2.0}}}}}));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("recording"));
        const auto directory = worker.recording().value("directory").toString();
        QTest::qWait(1100);
        worker.disconnectFromWorker();
        fixture.process.kill();
        QVERIFY(fixture.process.waitForFinished());
        QVERIFY(QFile::remove(worker::WorkerServer::keyPath(fixture.directory.path())));
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        worker.connectToWorker(false);
        QTRY_COMPARE(worker.connectionState(), QString("ready"));
        QCOMPARE(worker.status().value("activeMeasurements").toInt(), 0);
        QVERIFY(worker.watchRecording(measurementId));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("interrupted"));
        storage::TimeSeriesArchive archive(QDir(directory).filePath(measurementPointId),
                                           {QUuid(measurementId), QUuid(measurementPointId), 48000, 2.0});
        QVERIFY2(archive.open(), qPrintable(archive.lastError()));
        QVERIFY(archive.recovery().nextSample > 0);
        QVERIFY(!archive.closure());
        QVERIFY(!archive.inputComplete());
    }

    void packetCodecPreservesBytesAndTiming()
    {
        audio::SampleBlock block;
        block.firstFrame = 0xffffffffffff0000ULL;
        block.frameCount = 2;
        block.channelCount = 2;
        block.timing = {0xffffffffffff0001ULL, -123, 1234567890123LL, 63};
        const quint32 bits[] = {0x7fc00123, 0x80000000, 0x3f123456, 0xff800000};
        block.interleaved.resize(4);
        std::memcpy(block.interleaved.data(), bits, sizeof(bits));
        const auto packet = worker::inputprotocol::samples(block);
        QString error;
        QCOMPARE(worker::inputprotocol::messageSize(packet.first(3), error), 0);
        QCOMPARE(worker::inputprotocol::messageSize(packet, error), packet.size());
        worker::inputprotocol::Message decoded;
        QVERIFY2(worker::inputprotocol::decode(packet, decoded, error), qPrintable(error));
        QCOMPARE(decoded.block.firstFrame, block.firstFrame);
        QCOMPARE(decoded.block.timing.devicePosition, block.timing.devicePosition);
        QCOMPARE(decoded.block.timing.monotonicStartNs, block.timing.monotonicStartNs);
        QCOMPARE(decoded.block.timing.utcStartMs, block.timing.utcStartMs);
        QCOMPARE(decoded.block.timing.flags, block.timing.flags);
        QCOMPARE(std::memcmp(decoded.block.interleaved.data(), bits, sizeof(bits)), 0);
        QVERIFY(worker::inputprotocol::decode(worker::inputprotocol::rate(96000), decoded, error));
        QCOMPARE(decoded.sampleRate, 96000U);
        QVERIFY(!worker::inputprotocol::decode(packet.chopped(1), decoded, error));
        QVERIFY(!worker::inputprotocol::decode(worker::inputprotocol::rate(0), decoded, error));
        QByteArray oversized(4, char(0xff));
        QCOMPARE(worker::inputprotocol::messageSize(oversized, error), -1);
        auto wrongChannels = packet;
        wrongChannels[20] = char(65); // channels at offset 4 + 4 + 8 + 4.
        QVERIFY(!worker::inputprotocol::decode(wrongChannels, decoded, error));
    }

    void eightObserversShareOneWorkerNativeInput()
    {
        Fixture fixture;
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        std::vector<std::unique_ptr<Observer>> observers;
        for (int i = 0; i < 8; ++i) {
            auto observer = std::make_unique<Observer>();
            observer->stream = fixture.open(observer->endpoint);
            QVERIFY(observer->stream);
            QCOMPARE(observer->stream->format().sampleRate, 48000U);
            QCOMPARE(observer->stream->depth(), size_t(8));
            observers.push_back(std::move(observer));
        }
        for (const auto& observer : observers) {
            QTRY_VERIFY(observer->packets > 2);
            QCOMPARE(observer->opens, 1);
            QVERIFY(observer->timingIntact);
        }
        const auto remaining = observers.back()->packets;
        observers.erase(observers.begin());
        QTRY_VERIFY(observers.back()->packets > remaining + 2);
        QCOMPARE(observers.back()->opens, 1);
        worker::WorkerClient status(fixture.directory.path(), {}, {});
        status.connectToWorker(false);
        QTRY_COMPARE(status.connectionState(), QString("ready"));
        QCOMPARE(status.status().value("state").toString(), "observing");
        QCOMPARE(status.status().value("activeDevices").toInt(), 1);
        QVERIFY(status.shutdownIdleWorker());
        QTRY_VERIFY(!status.lastError().isEmpty());
        QCOMPARE(status.connectionState(), "ready");
        QCOMPARE(fixture.process.state(), QProcess::Running);
        observers.clear();
        QTest::qWait(100);
        QVERIFY(status.shutdownIdleWorker());
        QTRY_COMPARE(status.connectionState(), QString("disconnected"));
        QTRY_COMPARE(fixture.process.state(), QProcess::NotRunning);
        QCOMPARE(fixture.process.exitCode(), 0);
    }

    void applicationExitWaitsForOtherConnections()
    {
        Fixture fixture;
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        Observer observer;
        observer.stream = fixture.open(observer.endpoint);
        QVERIFY(observer.stream);
        QTRY_VERIFY(observer.packets > 2);

        worker::WorkerClient closing(fixture.directory.path(), {}, {});
        worker::WorkerClient other(fixture.directory.path(), {}, {});
        closing.connectToWorker(false);
        other.connectToWorker(false);
        QTRY_COMPARE(closing.connectionState(), QString("ready"));
        QTRY_COMPARE(other.connectionState(), QString("ready"));
        QSignalSpy finished(&closing, &worker::WorkerClient::exitPreparationFinished);
        closing.prepareForAppExit();
        QTRY_COMPARE(finished.size(), 1);
        QVERIFY(finished.first().at(0).toBool());

        closing.disconnectFromWorker();
        QTest::qWait(600);
        QCOMPARE(fixture.process.state(), QProcess::Running);
        other.disconnectFromWorker();
        const auto before = observer.packets;
        QTest::qWait(600);
        QCOMPARE(fixture.process.state(), QProcess::Running);
        QVERIFY(observer.stream && observer.stream->active());
        QVERIFY(observer.packets > before);
        observer.stream->close();
        QTRY_COMPARE_WITH_TIMEOUT(fixture.process.state(), QProcess::NotRunning, 5000);
        QCOMPARE(fixture.process.exitCode(), 0);
    }

    void applicationExitRejectsRecordingStartedAfterStatus()
    {
        Fixture fixture;
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        QLocalSocket closing;
        QLocalSocket other;
        closing.connectToServer(worker::WorkerServer::endpointName(fixture.directory.path()));
        other.connectToServer(worker::WorkerServer::endpointName(fixture.directory.path()));
        QVERIFY(closing.waitForConnected());
        QVERIFY(other.waitForConnected());
        const auto exchange = [](QLocalSocket& socket, const QJsonObject& request) {
            socket.write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n');
            socket.flush();
            while (!socket.canReadLine())
                if (!socket.waitForReadyRead(5000))
                    return QJsonObject{};
            return QJsonDocument::fromJson(socket.readLine()).object();
        };
        QFile key(worker::WorkerServer::keyPath(fixture.directory.path()));
        QVERIFY(key.open(QIODevice::ReadOnly));
        const auto token = QString::fromLatin1(key.readAll());
        for (auto* socket : {&closing, &other}) {
            QVERIFY(exchange(*socket, {{"protocol", 1}, {"id", "auth"}, {"method", "authenticate"}, {"token", token}})
                        .contains("result"));
        }
        const auto idle = exchange(closing, {{"protocol", 1}, {"id", "status"}, {"method", "status"}});
        QCOMPARE(idle.value("result").toObject().value("activeMeasurements").toInt(), 0);

        const auto spec = recordingSpec();
        const auto measurementId = spec.value("measurementId").toString();
        const auto started = exchange(other, {{"protocol", 1},
                                              {"id", "start"},
                                              {"method", "measurement-start"},
                                              {"measurement", QJsonObject::fromVariantMap(spec)}});
        QCOMPARE(started.value("result").toObject().value("state").toString(), QString("recording"));
        const auto rejected = exchange(closing, {{"protocol", 1}, {"id", "exit"}, {"method", "shutdown-when-unused"}});
        QCOMPARE(rejected.value("error").toObject().value("code").toString(), QString("measurement-busy"));
        const auto current = exchange(
            other,
            {{"protocol", 1}, {"id", "current"}, {"method", "measurement-status"}, {"measurementId", measurementId}});
        QCOMPARE(current.value("result").toObject().value("state").toString(), QString("recording"));
        QCOMPARE(fixture.process.state(), QProcess::Running);

        QTest::qWait(150);
        const auto stopped = exchange(
            other, {{"protocol", 1}, {"id", "stop"}, {"method", "measurement-stop"}, {"measurementId", measurementId}});
        QVERIFY(stopped.contains("result"));
        const auto armed =
            exchange(closing, {{"protocol", 1}, {"id", "exit-again"}, {"method", "shutdown-when-unused"}});
        QCOMPARE(armed.value("result").toObject().value("exitWhenUnused").toBool(), true);
        closing.abort();
        other.abort();
        QTRY_COMPARE_WITH_TIMEOUT(fixture.process.state(), QProcess::NotRunning, 5000);
    }

    void anotherClientCanRecordAfterTheClosingClientDisconnects()
    {
        Fixture fixture;
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        worker::WorkerClient closing(fixture.directory.path(), {}, {});
        worker::WorkerClient other(fixture.directory.path(), {}, {});
        closing.connectToWorker(false);
        other.connectToWorker(false);
        QTRY_COMPARE(closing.connectionState(), QString("ready"));
        QTRY_COMPARE(other.connectionState(), QString("ready"));
        QSignalSpy finished(&closing, &worker::WorkerClient::exitPreparationFinished);
        closing.prepareForAppExit();
        QTRY_COMPARE(finished.size(), 1);
        QVERIFY(finished.first().at(0).toBool());

        const auto spec = recordingSpec("flood");
        const auto measurementId = spec.value("measurementId").toString();
        QVERIFY(other.startRecording(spec));
        QTRY_VERIFY(other.lastError().contains("closing application"));
        QVERIFY(!QFileInfo::exists(fixture.directory.filePath("recordings/" + measurementId)));
        closing.disconnectFromWorker();
        QTest::qWait(300);
        QVERIFY(other.startRecording(spec));
        QTRY_COMPARE(other.recordingFor(measurementId).value("state").toString(), QString("recording"));
        const auto committedFrames = [&]() {
            const auto points = other.recordingFor(measurementId).value("points").toList();
            return points.isEmpty() ? quint64(0)
                                    : points.first().toMap().value("committedFrames").toString().toULongLong();
        };
        QTRY_VERIFY_WITH_TIMEOUT(committedFrames() >= 48000, 5000);
        const auto beforeDisconnect = committedFrames();
        other.disconnectFromWorker();
        QTest::qWait(1500);
        QCOMPARE(fixture.process.state(), QProcess::Running);
        worker::WorkerClient reconnected(fixture.directory.path(), {}, {});
        reconnected.connectToWorker(false);
        QTRY_COMPARE(reconnected.connectionState(), QString("ready"));
        QCOMPARE(reconnected.status().value("activeMeasurements").toInt(), 1);
        QVERIFY(reconnected.watchRecording(measurementId));
        QTRY_COMPARE(reconnected.recordingFor(measurementId).value("state").toString(), QString("recording"));
        const auto points = reconnected.recordingFor(measurementId).value("points").toList();
        QVERIFY(!points.isEmpty());
        const auto afterDisconnect = points.first().toMap().value("committedFrames").toString().toULongLong();
        QVERIFY(afterDisconnect > beforeDisconnect);
        QVERIFY(reconnected.stopRecording(measurementId));
        QTRY_COMPARE(reconnected.recordingFor(measurementId).value("state").toString(), QString("stopped"));
        reconnected.disconnectFromWorker();
        QTRY_COMPARE_WITH_TIMEOUT(fixture.process.state(), QProcess::NotRunning, 5000);
    }

    void uncommittedRecordingBlocksExitUntilRetry()
    {
        Fixture fixture;
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        worker::WorkerClient recording(fixture.directory.path(), {}, {});
        recording.connectToWorker(false);
        QTRY_COMPARE(recording.connectionState(), QString("ready"));
        const auto spec = recordingSpec("flood");
        const auto measurementId = spec.value("measurementId").toString();
        QVERIFY(recording.startRecording(spec));
        QTRY_COMPARE(recording.recordingFor(measurementId).value("state").toString(), QString("recording"));
        const auto committedFrames = [&]() {
            const auto points = recording.recordingFor(measurementId).value("points").toList();
            return points.isEmpty() ? quint64(0)
                                    : points.first().toMap().value("committedFrames").toString().toULongLong();
        };
        QTRY_VERIFY_WITH_TIMEOUT(committedFrames() >= 48000, 5000);
        const auto beforeError = committedFrames();

        const auto manifest = fixture.directory.filePath("recordings/" + measurementId + "/measurement.json");
        const auto backup = manifest + ".before-retry";
        QVERIFY(QFile::rename(manifest, backup));
        QVERIFY(QDir().mkdir(manifest));
        QVERIFY(recording.stopRecording(measurementId));
        QTRY_COMPARE_WITH_TIMEOUT(recording.recordingFor(measurementId).value("state").toString(),
                                  QString("persistence-error"), 5000);

        worker::WorkerClient other(fixture.directory.path(), {}, {});
        other.connectToWorker(false);
        QTRY_COMPARE(other.connectionState(), QString("ready"));
        QCOMPARE(other.status().value("activeMeasurements").toInt(), 0);
        QSignalSpy rejected(&other, &worker::WorkerClient::exitPreparationFinished);
        other.prepareForAppExit();
        QTRY_COMPARE(rejected.size(), 1);
        QVERIFY(!rejected.first().at(0).toBool());
        QVERIFY(rejected.first().at(1).toString().contains("uncommitted"));
        QCOMPARE(fixture.process.state(), QProcess::Running);

        QVERIFY(QDir().rmdir(manifest));
        QVERIFY(QFile::rename(backup, manifest));
        QVERIFY(recording.stopRecording(measurementId));
        QTRY_COMPARE_WITH_TIMEOUT(recording.recordingFor(measurementId).value("state").toString(), QString("stopped"),
                                  5000);
        QVERIFY(committedFrames() >= beforeError);
        QTRY_VERIFY(!recording.recordingMayBeActive());
        QSignalSpy finished(&recording, &worker::WorkerClient::exitPreparationFinished);
        recording.prepareForAppExit();
        QTRY_COMPARE(finished.size(), 1);
        QVERIFY(finished.first().at(0).toBool());
        other.disconnectFromWorker();
        recording.disconnectFromWorker();
        QTRY_COMPARE_WITH_TIMEOUT(fixture.process.state(), QProcess::NotRunning, 5000);
        QFile saved(manifest);
        QVERIFY(saved.open(QIODevice::ReadOnly));
        const auto persisted = QJsonDocument::fromJson(saved.readAll()).object();
        QCOMPARE(persisted.value("state").toString(), QString("stopped"));
        QCOMPARE(persisted.value("request").toObject(), QJsonObject::fromVariantMap(spec));
        const auto measurementPointId = spec.value("points").toList().first().toMap().value("id").toString();
        storage::TimeSeriesArchive archive(
            fixture.directory.filePath("recordings/" + measurementId + "/" + measurementPointId),
            {QUuid(measurementId), QUuid(measurementPointId), 48000, 2.0});
        QVERIFY2(archive.open(), qPrintable(archive.lastError()));
        QVERIFY(archive.closure());
        QVERIFY(archive.inputComplete());
        QVERIFY(archive.recovery().nextSample >= beforeError);
    }

    void existingDesktopRegistryUsesRemoteOwner()
    {
        Fixture fixture;
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        audio::InputStreamRegistry registry;
        audio::Format format;
        format.sampleRate = 44100;
        format.channelCount = 2;
        Observer first, second;
        int remoteOpens = 0;
        const auto open = [&](InputDevice* endpoint, const audio::Format& requested) {
            ++remoteOpens;
            QString error;
            return worker::RemoteInput::open(fixture.directory.path(), {}, {}, "shared", endpoint, requested, error);
        };
        first.stream = registry.open("shared", &first.endpoint, format, open);
        second.stream = registry.open("shared", &second.endpoint, format, open);
        QVERIFY(first.stream && second.stream);
        QCOMPARE(remoteOpens, 1);
        QTRY_VERIFY(first.packets > 2 && second.packets > 2);
        QCOMPARE(first.packets, second.packets);
        QVERIFY(first.timingIntact && second.timingIntact);
        auto incompatible = format;
        incompatible.channelCount = 1;
        InputDevice rejected(nullptr);
        QVERIFY(!registry.open("shared", &rejected, incompatible, open));
        QCOMPARE(remoteOpens, 1);
        first.stream->close();
        const auto count = second.packets;
        QTRY_VERIFY(second.packets > count + 2);
        QCOMPARE(second.opens, 1);
        second.stream->close();
        QTest::qWait(50);
    }

    void rateChangesAndNativeLossArePropagated()
    {
        Fixture fixture;
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        Observer observer;
        observer.stream = fixture.open(observer.endpoint, "rate");
        QVERIFY(observer.stream);
        QSignalSpy rateChanged(observer.stream, &audio::Stream::sampleRateChanged);
        QTRY_VERIFY(rateChanged.size() > 0);
        QCOMPARE(observer.stream->format().sampleRate, 96000U);
        QTRY_VERIFY(observer.packets > 22);
        for (const auto& entry : observer.rates)
            QCOMPARE(entry.second, entry.first < 80 ? 48000U : 96000U);
        observer.stream->close();
        QTest::qWait(20);
        observer.stream = fixture.open(observer.endpoint, "lost");
        QVERIFY(observer.stream);
        QTRY_VERIFY(!observer.stream);
        QVERIFY(!observer.endpoint.isOpen());
    }

    void uiStallDoesNotBlockAnotherWorkerSubscriber()
    {
        Fixture fixture;
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        Observer observer;
        observer.stream = fixture.open(observer.endpoint);
        QVERIFY(observer.stream);
        QTRY_VERIFY(observer.packets > 2);
        const auto before = observer.lastPosition;
        QTest::qSleep(400);
        QTRY_VERIFY(observer.lastPosition > before + 80);
        QCOMPARE(observer.opens, 1);
        QVERIFY(observer.timingIntact);
    }

    void slowObserverIsDetachedWithoutStoppingHealthyInput()
    {
        Fixture fixture;
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        QLocalSocket slow;
        slow.connectToServer(worker::WorkerServer::endpointName(fixture.directory.path()));
        QVERIFY(slow.waitForConnected());
        const auto exchange = [&](const QJsonObject& request) {
            slow.write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n');
            slow.flush();
            if (!slow.canReadLine() && !slow.waitForReadyRead(3000))
                return QJsonObject{};
            return QJsonDocument::fromJson(slow.readLine()).object();
        };
        QFile key(worker::WorkerServer::keyPath(fixture.directory.path()));
        QVERIFY(key.open(QIODevice::ReadOnly));
        QVERIFY(exchange({{"protocol", 1},
                          {"id", "auth"},
                          {"method", "authenticate"},
                          {"token", QString::fromLatin1(key.readAll())}})
                    .contains("result"));
        QVERIFY(exchange({{"protocol", 1},
                          {"id", "open"},
                          {"method", "input-open"},
                          {"device", "flood"},
                          {"sampleRate", 44100},
                          {"channels", 2}})
                    .contains("result"));
        slow.setReadBufferSize(1);
        InputDevice endpoint(nullptr);
        int packets = 0;
        int nativeOpens = 0;
        endpoint.setPacketCallback([&](const char* bytes, qint64 count, const audio::InputTiming&) {
            ++packets;
            float value;
            std::memcpy(&value, bytes, sizeof(value));
            nativeOpens = int(value);
            QCOMPARE(count, qint64(4096 * 2 * sizeof(float)));
        });
        QPointer<audio::Stream> healthy = fixture.open(endpoint, "flood");
        QVERIFY(healthy);
        const auto closeHealthy = qScopeGuard([&]() {
            if (healthy) {
                healthy->close();
                QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            }
        });
        QByteArray diagnostics;
        const auto detachedSlow = [&]() {
            diagnostics += fixture.process.readAllStandardError();
            return diagnostics.contains("slow input observer");
        };
        QTRY_VERIFY_WITH_TIMEOUT(detachedSlow(), 15000);
        QVERIFY(packets > 10);
        QCOMPARE(nativeOpens, 1);
        const auto count = packets;
        QTRY_VERIFY_WITH_TIMEOUT(packets > count + 10, 15000);
        diagnostics += fixture.process.readAllStandardError();
        QVERIFY2(healthy && healthy->active(),
                 qPrintable(QString("Healthy input stopped after %1 packets; worker state %2:\n%3")
                                .arg(packets)
                                .arg(int(fixture.process.state()))
                                .arg(QString::fromLocal8Bit(diagnostics))));
    }

    void overflowedObserverResubscribesWithMarkedGap()
    {
        Fixture fixture;
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        InputDevice endpoint(nullptr);
        int packets = 0;
        int gaps = 0;
        endpoint.setPacketCallback([&](const char*, qint64, const audio::InputTiming& timing) {
            ++packets;
            if (timing.flags & audio::InputTiming::InputRejectedBefore)
                ++gaps;
        });
        QPointer<audio::Stream> stream = fixture.open(endpoint, "burst");
        QVERIFY(stream);
        const auto close = qScopeGuard([&]() {
            if (stream)
                stream->close();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        });
        QTRY_VERIFY(packets > 10);
        const auto gapsBefore = gaps;
        QTest::qSleep(3000);
        QByteArray diagnostics;
        QTRY_VERIFY_WITH_TIMEOUT(
            (diagnostics += fixture.process.readAllStandardError()).contains("slow input observer"), 10000);
        const auto before = packets;
        QTRY_VERIFY_WITH_TIMEOUT(packets > before + 10, 10000);
        QVERIFY(stream && stream->active());
        QVERIFY(endpoint.isOpen());
        QVERIFY(gaps > gapsBefore);
    }

    void invalidDeviceOrFormatDoesNotOpenFallback()
    {
        Fixture fixture;
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        InputDevice endpoint(nullptr);
        QVERIFY(!fixture.open(endpoint, "missing"));
        QVERIFY(!endpoint.isOpen());
        Observer observer;
        observer.stream = fixture.open(observer.endpoint);
        QVERIFY(observer.stream);
        QTRY_VERIFY(observer.packets > 0);
        QCOMPARE(observer.opens, 1);
    }
};

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
#ifdef Q_OS_MACOS
    if (app.arguments().size() == 3 && app.arguments().at(1) == "--native-input-fixture") {
        const auto client = audio::Client::getInstance();
        worker::WorkerServer server(app.arguments().at(2));
        server.setInputOpener([&](const QString& device, InputDevice* endpoint, const audio::Format& format) {
            const auto localDevice = client->inputDeviceId(device);
            if (localDevice.isEmpty() || !client->workerInputSupported(localDevice))
                return static_cast<audio::Stream*>(nullptr);
            return client->openInput(localDevice, endpoint, format);
        });
        if (server.start() != worker::WorkerServer::StartResult::Started)
            return 3;
        QObject::connect(&server, &worker::WorkerServer::shutdownRequested, &app, &QCoreApplication::quit);
        return app.exec();
    }
#endif
    if (app.arguments().size() == 3 && app.arguments().at(1) == "--input-fixture") {
        audio::InputStreamRegistry registry;
        int opens = 0;
        worker::WorkerServer server(app.arguments().at(2));
        server.setInputOpener([&](const QString& device, InputDevice* endpoint, const audio::Format& format) {
            if (device == "missing")
                return static_cast<audio::Stream*>(nullptr);
            return registry.open(device, endpoint, format, [&](InputDevice* native, const audio::Format& requested) {
                ++opens;
                auto actual = requested;
                actual.sampleRate = 48000;
                auto* stream = new audio::Stream(actual);
                stream->setDepth(8);
                auto* timer = new QTimer(stream);
                timer->setInterval(device == "flood" ? 50 : 5);
                QObject::connect(stream, &audio::Stream::closeMe, stream, [stream, timer]() {
                    timer->stop();
                    stream->deleteLater();
                });
                native->open(QIODevice::WriteOnly);
                QObject::connect(timer, &QTimer::timeout, stream,
                                 [native, stream, device, opens, frame = quint64(0)]() mutable {
                                     const auto frames = device == "flood" || device == "burst" ? 4096 : 4;
                                     std::vector<float> samples(frames * 2, float(opens));
                                     const audio::InputTiming timing{frame, qint64(frame * 1000), 0,
                                                                     audio::InputTiming::DevicePositionValid |
                                                                         audio::InputTiming::MonotonicTimeValid};
                                     native->writePacket(reinterpret_cast<const char*>(samples.data()),
                                                         samples.size() * sizeof(float), timing);
                                     frame += frames;
                                     if (device == "rate" && frame == 80)
                                         stream->setSampleRate(96000);
                                     if (device == "lost" && frame == 80)
                                         stream->deleteLater();
                                 });
                timer->start();
                return stream;
            });
        });
        if (server.start() != worker::WorkerServer::StartResult::Started)
            return 3;
        QObject::connect(&server, &worker::WorkerServer::shutdownRequested, &app, &QCoreApplication::quit);
        return app.exec();
    }
    WorkerInputTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_workerinput.moc"
