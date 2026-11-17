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
#include <limits>
#include <memory>

#include "audio/inputstreamregistry.h"
#include "worker/remoteinput.h"
#include "worker/workerserver.h"
#include "worker/workerclient.h"
#include "worker/recordingsession.h"
#include "storage/eventaudioarchive.h"
#include "storage/timeseriesarchive.h"
#ifdef Q_OS_MACOS
#include "audio/client.h"
#endif

using namespace soundlevel;

namespace {

struct Fixture
{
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
        QLocalServer::removeServer(WorkerServer::endpointName(directory.path()));
    }
    void start(bool native = false)
    {
        process.start(QCoreApplication::applicationFilePath(),
                      {native ? "--native-input-fixture" : "--input-fixture", directory.path()});
    }
    bool ready() const { return QFileInfo::exists(WorkerServer::keyPath(directory.path())); }
    audio::Stream *open(InputDevice &endpoint, const QString &device = "shared")
    {
        audio::Format format;
        format.sampleRate = 44100;
        format.channelCount = 2;
        QString error;
        auto *stream = RemoteInput::open(directory.path(), {}, {}, device, &endpoint, format, error);
        if (!stream)
            qWarning() << error;
        return stream;
    }
};

struct Observer
{
    InputDevice endpoint{nullptr};
    QPointer<audio::Stream> stream;
    int packets = 0;
    int opens = 0;
    quint64 lastPosition = 0;
    bool timingIntact = true;
    std::vector<std::pair<quint64, unsigned int>> rates;
    Observer()
    {
        endpoint.setPacketCallback([this](const char *bytes, qint64 count, const audio::InputTiming &timing) {
            ++packets;
            float value;
            std::memcpy(&value, bytes, sizeof(value));
            opens = int(value);
            timingIntact &= count == 32 && timing.flags == (audio::InputTiming::DevicePositionValid |
                                                               audio::InputTiming::MonotonicTimeValid) &&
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

QVariantMap recordingSpec(const QString &device = "shared", int count = 1)
{
    QVariantList points;
    for (int i = 0; i < count; ++i)
        points.append(QVariantMap{
            {"id", QUuid::createUuid().toString(QUuid::WithoutBraces)},
            {"sourceId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
            {"sourceSnapshot", QVariantMap{{"dataChanel", i % 2}}},
            {"device", device}, {"channel", i % 2}, {"channels", 2},
            {"sampleRate", 48000}, {"pascalsPerFullScale", 2.0}});
    return {{"sessionId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
            {"operatorName", "Operator"}, {"confirmedUnvalidated", true}, {"points", points}};
}

audio::Stream *openSilentInput(const QString &, InputDevice *input, const audio::Format &format)
{
    if (!input->open(QIODevice::WriteOnly))
        return nullptr;
    auto *stream = new audio::Stream(format);
    QObject::connect(stream, &audio::Stream::closeMe, stream, &QObject::deleteLater);
    return stream;
}

audio::InputGainInfo testGain(const QString &controlId, int channel, double valueDb)
{
    audio::InputGainInfo info;
    info.available = true;
    info.observable = true;
    info.shared = channel < 0;
    info.channel = channel;
    info.controlType = "test-input-control";
    info.minimumDb = -10.0;
    info.maximumDb = 10.0;
    info.valueDb = valueDb;
    info.controlId = controlId;
    return info;
}

// Mirrors the source snapshot's hardwareInputGainSnapshot schema.
QVariantMap preparedGainSnapshot(const QList<audio::InputGainInfo> &controls)
{
    QVariantList entries;
    for (const auto &info : controls)
        entries.append(QVariantMap{{"controlId", info.controlId}, {"controlType", info.controlType},
            {"shared", info.shared}, {"channel", info.channel}, {"minimumDb", info.minimumDb},
            {"maximumDb", info.maximumDb}, {"valueDb", info.valueDb}});
    auto snapshot = entries.isEmpty() ? QVariantMap{{"controlId", ""}, {"channel", -1}} : entries.first().toMap();
    snapshot["available"] = !entries.isEmpty();
    snapshot["deviceKey"] = "shared";
    snapshot["controls"] = entries;
    return snapshot;
}

QVariantMap eventRecordingSpec(int count, qint64 budget)
{
    auto request = recordingSpec("shared", count);
    auto points = request.value("points").toList();
    QVariantList preparationPoints;
    for (auto &value : points) {
        auto point = value.toMap();
        point["sampleRate"] = 8000;
        value = point;
        preparationPoints.append(QVariantMap{{"id", point.value("id")},
            {"snapshot", QVariantMap{{"sourceId", point.value("sourceId")},
                {"chain", QVariantMap{{"sourceSnapshot", point.value("sourceSnapshot")}}}}}});
    }
    request["points"] = points;
    request["shortLeqWindowMinutes"] = 1;
    request["measurementTimeZone"] = "UTC";
    request["eventAudio"] = QVariantMap{{"enabled", true}, {"budgetBytes", QString::number(budget)}};
    const QVariantMap profile{{"id", "custom"}, {"revision", 2}, {"source", "test threshold"},
        {"assessmentRules", QVariantList{QVariantMap{{"id", "peak"}, {"metric", "sampledPeakCDb"},
            {"limitDb", -100.0}, {"comparison", "less-or-equal"}}}}};
    request["preparation"] = QVariantMap{{"id", request.value("sessionId")}, {"points", preparationPoints},
                                         {"profile", profile}};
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
        RecordingSession session(directory.path());
        int openings = 0;
        const bool result = session.start(QJsonObject::fromVariantMap(request),
            [&](const QString &, InputDevice *input, const audio::Format &format) -> audio::Stream * {
                ++openings;
                if (!input->open(QIODevice::WriteOnly))
                    return nullptr;
                auto actual = format;
                actual.sampleRate = actualRate;
                auto *stream = new audio::Stream(actual);
                connect(stream, &audio::Stream::closeMe, stream, &QObject::deleteLater);
                return stream;
            });
        QCOMPARE(result, started);
        QCOMPARE(openings, opened);
        if (started) {
            QVERIFY2(session.stop(), qPrintable(session.lastError()));
        } else {
            QVERIFY(session.lastError().contains("sample rate"));
            QVERIFY(!session.active());
            if (!opened)
                QVERIFY(!QFileInfo::exists(directory.filePath(request.value("sessionId").toString())));
            else
                QCOMPARE(session.status().value("state").toString(), "failed");
        }
    }

    void inputGainChangesAndObservationGapsAreFrozen()
    {
        QTemporaryDir directory;
        RecordingSession session(directory.path());
        const auto sharedGain = testGain("test-device", -1, 0.0);
        QList<audio::InputGainInfo> currentControls{testGain("test-channel-1", 0, -5.0), sharedGain};
        const auto reader = [&currentControls](const QString &, int) {
            return currentControls;
        };
        const auto request = recordingSpec();
        QVERIFY2(session.start(QJsonObject::fromVariantMap(request), openSilentInput, reader),
                 qPrintable(session.lastError()));

        currentControls[0].valueDb = 2.5;
        QTRY_COMPARE_WITH_TIMEOUT(session.status().value("points").toArray().first().toObject()
            .value("inputGainMonitoring").toObject().value("events").toArray().size(), 1, 2000);
        currentControls.removeLast();
        QTRY_COMPARE_WITH_TIMEOUT(session.status().value("points").toArray().first().toObject()
            .value("inputGainMonitoring").toObject().value("events").toArray().size(), 2, 2000);
        QCOMPARE(session.status().value("points").toArray().first().toObject()
            .value("inputGainMonitoring").toObject().value("state").toString(), "partial");
        currentControls.append(sharedGain);
        QTRY_COMPARE_WITH_TIMEOUT(session.status().value("points").toArray().first().toObject()
            .value("inputGainMonitoring").toObject().value("events").toArray().size(), 3, 2000);
        const auto manifestPath = QDir(session.status().value("directory").toString()).filePath("session.json");
        const auto readManifest = [&manifestPath]() {
            QFile file(manifestPath);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        QTRY_COMPARE_WITH_TIMEOUT(QJsonDocument::fromJson(readManifest()).object().value("points").toArray()
            .first().toObject().value("inputGainMonitoring").toObject().value("events").toArray().size(), 3, 2500);
        // Persisted gain evidence is not rewritten while nothing new was detected.
        const auto persisted = readManifest();
        QTest::qWait(1200);
        QCOMPARE(readManifest(), persisted);
        QVERIFY2(session.stop(), qPrintable(session.lastError()));

        const auto point = session.status().value("points").toArray().first().toObject();
        const auto monitoring = point.value("inputGainMonitoring").toObject();
        QCOMPARE(monitoring.value("method").toString(), "periodic-read");
        QCOMPARE(monitoring.value("state").toString(), "observed");
        const auto events = monitoring.value("events").toArray();
        QCOMPARE(monitoring.value("controls").toArray().size(), 2);
        QCOMPARE(events.at(0).toObject().value("kind").toString(), "gain-changed");
        QCOMPARE(events.at(0).toObject().value("controlId").toString(), "test-channel-1");
        QCOMPARE(events.at(0).toObject().value("timing").toString(), "detection-time");
        QCOMPARE(events.at(0).toObject().value("previous").toObject().value("value").toDouble(), -5.0);
        QCOMPARE(events.at(0).toObject().value("current").toObject().value("value").toDouble(), 2.5);
        QCOMPARE(events.at(1).toObject().value("kind").toString(), "observation-lost");
        QCOMPARE(events.at(1).toObject().value("controlId").toString(), "test-device");
        QCOMPARE(events.at(2).toObject().value("kind").toString(), "observation-restored");
        QCOMPARE(events.at(2).toObject().value("controlId").toString(), "test-device");
        for (const auto &value : events) {
            const auto time = QDateTime::fromString(value.toObject().value("detectedUtc").toString(),
                                                    Qt::ISODateWithMs);
            QVERIFY(time.isValid());
            QVERIFY(time.timeSpec() != Qt::LocalTime);
        }

        QFile manifest(QDir(session.status().value("directory").toString()).filePath("session.json"));
        QVERIFY(manifest.open(QIODevice::ReadOnly));
        const auto saved = QJsonDocument::fromJson(manifest.readAll()).object();
        const auto savedPoint = saved.value("points").toArray().first().toObject();
        QCOMPARE(savedPoint.value("inputGainMonitoring"), monitoring);
    }

    void inputGainBaselineAndFinalReadInFieldChecks_data()
    {
        QTest::addColumn<QString>("scenario");
        QTest::addColumn<QString>("kind");
        QTest::addColumn<QString>("timing");
        QTest::addColumn<QString>("state");
        QTest::addColumn<QString>("field");
        QTest::addColumn<double>("previous");
        QTest::addColumn<double>("current");
        const auto none = std::numeric_limits<double>::quiet_NaN();
        QTest::newRow("stable") << QString("stable") << QString() << QString() << QString("observed")
                                << QString() << none << none;
        QTest::newRow("change-before-stop") << QString("change-before-stop") << QString("gain-changed")
            << QString("detection-time") << QString("observed") << QString("value") << -5.0 << 2.5;
        QTest::newRow("range-before-stop") << QString("range-before-stop") << QString("control-changed")
            << QString("detection-time") << QString("observed") << QString("maximum") << 10.0 << 12.0;
        QTest::newRow("prepared-value") << QString("prepared-value") << QString("prepared-control-changed")
            << QString("before-first-observation") << QString("observed") << QString("value") << -6.0 << -5.0;
        QTest::newRow("prepared-missing") << QString("prepared-missing") << QString("prepared-control-missing")
            << QString("before-first-observation") << QString("unavailable") << QString("value") << -5.0 << none;
        QTest::newRow("unlisted-control") << QString("unlisted-control") << QString("prepared-control-changed")
            << QString("before-first-observation") << QString("observed") << QString("value") << none << -5.0;
    }

    void inputGainBaselineAndFinalReadInFieldChecks()
    {
        QFETCH(QString, scenario);
        QFETCH(QString, kind);
        QFETCH(QString, timing);
        QFETCH(QString, state);
        QFETCH(QString, field);
        QFETCH(double, previous);
        QFETCH(double, current);
        const auto channelGain = testGain("test-channel-1", 0, -5.0);
        // The other channel's element must not be attributed to this point.
        QList<audio::InputGainInfo> currentControls{channelGain, testGain("test-channel-2", 1, 3.0)};
        auto prepared = channelGain;
        if (scenario == "prepared-value")
            prepared.valueDb = -6.0;
        if (scenario == "prepared-missing")
            currentControls.removeFirst();
        auto request = recordingSpec();
        auto points = request.value("points").toList();
        auto point = points.first().toMap();
        point["sourceSnapshot"] = QVariantMap{{"dataChanel", 0}, {"hardwareInputGainSnapshot",
            preparedGainSnapshot(scenario == "unlisted-control" ? QList<audio::InputGainInfo>{} :
                                                                 QList<audio::InputGainInfo>{prepared})}};
        points[0] = point;
        request["points"] = points;
        request["fieldCheck"] = QVariantMap{
            {"measurementSessionId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
            {"phase", "pre"}, {"referenceDb", 94}, {"nominalFrequencyHz", 1000}, {"durationSeconds", 3}};
        QTemporaryDir directory;
        RecordingSession session(directory.path());
        QVERIFY2(session.start(QJsonObject::fromVariantMap(request), openSilentInput,
            [&currentControls](const QString &, int) { return currentControls; }), qPrintable(session.lastError()));
        // Without an event loop turn, only the read in stop() can observe these changes.
        if (scenario == "change-before-stop")
            currentControls[0].valueDb = 2.5;
        if (scenario == "range-before-stop")
            currentControls[0].maximumDb = 12.0;
        QVERIFY2(session.stop(), qPrintable(session.lastError()));

        const auto monitoring = session.status().value("points").toArray().first().toObject()
            .value("inputGainMonitoring").toObject();
        QCOMPARE(monitoring.value("schema").toInt(), 1);
        QCOMPARE(monitoring.value("pollIntervalMs").toInt(), 100);
        QCOMPARE(monitoring.value("eventLimit").toInt(), 256);
        QCOMPARE(monitoring.value("eventsTruncated"), QJsonValue(false));
        QCOMPARE(monitoring.value("state").toString(), state);
        const auto controls = monitoring.value("controls").toArray();
        QCOMPARE(controls.size(), 1);
        QCOMPARE(controls.first().toObject().value("controlId").toString(), "test-channel-1");
        QCOMPARE(controls.first().toObject().contains("prepared"), scenario != "unlisted-control");
        const auto events = monitoring.value("events").toArray();
        QCOMPARE(events.size(), kind.isEmpty() ? 0 : 1);
        if (!kind.isEmpty()) {
            const auto event = events.first().toObject();
            QCOMPARE(event.value("controlId").toString(), "test-channel-1");
            QCOMPARE(event.value("kind").toString(), kind);
            QCOMPARE(event.value("timing").toString(), timing);
            const auto matches = [&field](const QJsonValue &side, double expected) {
                return std::isnan(expected) ? side.isNull() : side.toObject().value(field).toDouble() == expected;
            };
            QVERIFY(matches(event.value("previous"), previous));
            QVERIFY(matches(event.value("current"), current));
        }

        QFile manifest(QDir(session.status().value("directory").toString()).filePath("session.json"));
        QVERIFY(manifest.open(QIODevice::ReadOnly));
        const auto saved = QJsonDocument::fromJson(manifest.readAll()).object();
        QVERIFY(saved.contains("fieldCheck"));
        QCOMPARE(saved.value("points").toArray().first().toObject().value("inputGainMonitoring"),
                 QJsonValue(monitoring));
    }

    void inputGainEvidenceStaysBounded_data()
    {
        QTest::addColumn<int>("pointCount");
        QTest::addColumn<int>("controlCount");
        QTest::addColumn<bool>("toggle");
        QTest::newRow("session-event-budget") << 8 << 16 << true;
        QTest::newRow("control-bound") << 1 << 17 << false;
    }

    void inputGainEvidenceStaysBounded()
    {
        QFETCH(int, pointCount);
        QFETCH(int, controlCount);
        QFETCH(bool, toggle);
        int reads = 0;
        const auto reader = [&reads, pointCount, controlCount, toggle](const QString &, int) {
            // Each poll reads every point once; alternate all values between polls.
            const bool high = toggle && (reads++ / pointCount) % 2 == 1;
            QList<audio::InputGainInfo> controls;
            for (int i = 0; i < controlCount; ++i)
                controls.append(testGain(QString("test-device-%1").arg(i, 2, 10, QChar('0')), -1,
                                         high ? 1.0 : -1.0));
            return controls;
        };
        QTemporaryDir directory;
        RecordingSession session(directory.path());
        QVERIFY2(session.start(QJsonObject::fromVariantMap(recordingSpec("shared", pointCount)), openSilentInput,
                               reader), qPrintable(session.lastError()));
        const auto allDropping = [&session]() {
            const auto points = session.status().value("points").toArray();
            return std::all_of(points.begin(), points.end(), [](const QJsonValue &point) {
                return point.toObject().value("inputGainMonitoring").toObject().value("droppedEvents").toInteger() > 0;
            });
        };
        if (toggle)
            QTRY_VERIFY_WITH_TIMEOUT(allDropping(), 3000);
        QVERIFY2(session.stop(), qPrintable(session.lastError()));

        QFile manifest(QDir(session.status().value("directory").toString()).filePath("session.json"));
        QVERIFY(manifest.open(QIODevice::ReadOnly));
        // Recovery and import read manifests up to 1 MiB.
        QVERIFY(manifest.size() < 1024 * 1024);
        const auto saved = QJsonDocument::fromJson(manifest.readAll()).object().value("points").toArray();
        const auto points = session.status().value("points").toArray();
        QCOMPARE(points.size(), pointCount);
        for (qsizetype i = 0; i < points.size(); ++i) {
            const auto monitoring = points.at(i).toObject().value("inputGainMonitoring").toObject();
            QCOMPARE(monitoring.value("eventLimit").toInt(), 256 / pointCount);
            QCOMPARE(monitoring.value("eventsTruncated"), QJsonValue(true));
            QCOMPARE(monitoring.value("events").toArray().size(), toggle ? 256 / pointCount : 0);
            QCOMPARE(monitoring.value("droppedEvents").toInteger() > 0, toggle);
            QCOMPARE(monitoring.value("controls").toArray().size(), qMin(controlCount, 16));
            QCOMPARE(saved.at(i).toObject().value("inputGainMonitoring"), QJsonValue(monitoring));
        }
    }

    void invalidEventAudioRequestsFailBeforeOpeningInput_data()
    {
        QTest::addColumn<QString>("scenario");
        for (const auto *name : {"disabled-option", "budget", "missing-zone", "changed-source",
                                 "no-trigger", "field-check"})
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
            request["fieldCheck"] = QVariantMap{
                {"measurementSessionId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                {"phase", "pre"}, {"referenceDb", 94.0}, {"nominalFrequencyHz", 1000.0},
                {"durationSeconds", 3}};
        QTemporaryDir directory;
        RecordingSession session(directory.path());
        int opened = 0;
        QVERIFY(!session.start(QJsonObject::fromVariantMap(request),
            [&](const QString &, InputDevice *, const audio::Format &) -> audio::Stream * {
                ++opened;
                return nullptr;
            }));
        QCOMPARE(opened, 0);
        QVERIFY(!session.lastError().isEmpty());
        QVERIFY(!QFileInfo::exists(directory.filePath(request.value("sessionId").toString())));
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
        RecordingSession session(directory.path());
        QVector<InputDevice *> inputs;
        QVERIFY2(session.start(QJsonObject::fromVariantMap(request),
            [&](const QString &, InputDevice *input, const audio::Format &format) -> audio::Stream * {
                if (!input->open(QIODevice::WriteOnly))
                    return nullptr;
                inputs.append(input);
                auto *stream = new audio::Stream(format);
                connect(stream, &audio::Stream::closeMe, stream, &QObject::deleteLater);
                return stream;
            }), qPrintable(session.lastError()));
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
            for (auto *input : inputs)
                QCOMPARE(input->writePacket(reinterpret_cast<const char *>(samples.data()),
                         qint64(samples.size() * sizeof(float)), timing), qint64(samples.size() * sizeof(float)));
        }
        QVERIFY2(session.stop(), qPrintable(session.lastError()));
        QCOMPARE(session.status().value("state").toString(), "stopped");
        const auto statuses = session.status().value("points").toArray();
        QCOMPARE(statuses.size(), 2);
        const auto expectedAudioState = budget > 1024 ? "stopped" : "budget-exhausted";
        for (const auto &value : statuses) {
            const auto point = value.toObject();
            QVERIFY(point.value("inputComplete").toBool());
            QCOMPARE(point.value("committedFrames").toString(), "8000");
            QCOMPARE(point.value("eventAudio").toObject().value("state").toString(), expectedAudioState);
            QCOMPARE(point.value("eventAudio").toObject().value("usedBytes").toString(),
                     statuses.first().toObject().value("eventAudio").toObject().value("usedBytes").toString());
        }
        const auto profile = QJsonObject::fromVariantMap(request.value("preparation").toMap().value("profile").toMap());
        const auto specs = request.value("points").toList();
        QVector<EventAudioEvidence> firstClips;
        QString error;
        for (int i = 0; i < specs.size(); ++i) {
            const auto point = specs.at(i).toMap();
            const EventAudioIdentity identity{QUuid(request.value("sessionId").toString()),
                QUuid(point.value("id").toString()), QUuid(point.value("sourceId").toString()),
                quint32(point.value("channel").toInt()), quint32(8000), 2.0, EventAudioArchive::profileDigest(profile)};
            QVector<EventAudioEvidence> clips;
            const auto pointPath = QDir(session.status().value("directory").toString()).filePath(point.value("id").toString());
            QVERIFY2(EventAudioArchive::inspect(QFileInfo(pointPath).canonicalFilePath(), identity, clips, error),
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
        QFile manifest(QDir(session.status().value("directory").toString()).filePath("session.json"));
        QVERIFY(manifest.open(QIODevice::ReadOnly));
        auto interrupted = QJsonDocument::fromJson(manifest.readAll()).object();
        manifest.close();
        interrupted["state"] = "recording";
        QVERIFY(manifest.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(manifest.write(QJsonDocument(interrupted).toJson()) > 0);
        manifest.close();
        QJsonArray recovered;
        QVERIFY2(RecordingSession::recover(directory.path(), recovered, error), qPrintable(error));
        QCOMPARE(recovered.size(), 1);
        QCOMPARE(recovered.first().toObject().value("state").toString(), "interrupted");
        const auto recoveredAudio = recovered.first().toObject().value("points").toArray().first().toObject()
                                        .value("eventAudio").toObject();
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
        spec["locationCheck"] = QVariantMap{{"measurementSessionId", measurementId.toString(QUuid::WithoutBraces)},
            {"position", "measurement"}, {"durationSeconds", 15}, {"locationName", "FOH"},
            {"signalSettings", QVariantMap{{"kind", "external-pink-noise"}, {"unchangedConfirmed", true}}}};
        RecordingSession session(directory.path());
        InputDevice *endpoint = nullptr;
        QVERIFY2(session.start(QJsonObject::fromVariantMap(spec),
            [&](const QString &, InputDevice *input, const audio::Format &format) -> audio::Stream * {
                if (!input->open(QIODevice::WriteOnly))
                    return nullptr;
                endpoint = input;
                auto *stream = new audio::Stream(format);
                connect(stream, &audio::Stream::closeMe, stream, &QObject::deleteLater);
                return stream;
            }), qPrintable(session.lastError()));
        QVERIFY(endpoint);
        const auto began = QDateTime::currentMSecsSinceEpoch();
        quint64 position = 0;
        while (session.active() && position < 16 * 8000) {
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
            QCOMPARE(endpoint->writePacket(reinterpret_cast<const char *>(samples.data()),
                     qint64(samples.size() * sizeof(float)), timing), qint64(samples.size() * sizeof(float)));
            position += count;
            QTest::qWait(30);
        }
        QTRY_VERIFY(!session.active());
        QCOMPARE(session.status().value("state").toString(), "stopped");
        const auto captured = session.status().value("points").toArray().first().toObject();
        const auto frames = captured.value("committedFrames").toString().toULongLong();
        QVERIFY(frames >= 15 * 8000 && frames <= 16 * 8000);
        QCOMPARE(captured.value("sourceId").toString(), point.value("sourceId").toString());
        TimeSeriesArchive archive(QDir(session.status().value("directory").toString()).filePath(point.value("id").toString()),
            {measurementId, QUuid(point.value("id").toString()), 8000, 2.0});
        QVERIFY2(archive.open(), qPrintable(archive.lastError()));
        QVERIFY(archive.inputComplete());
        QVERIFY(!archive.sourceStart()->fieldCheck);
        QVERIFY(archive.levelMetrics(true).value("leqADb").isDouble());
        QVERIFY(archive.levelMetrics(true).value("leqCDb").isDouble());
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
        QFile marker(QDir(path).filePath("session-deleted.ofmd"));
        QVERIFY(marker.open(QIODevice::WriteOnly));
        marker.write(damaged ? QByteArray("invalid\n") : id.toUtf8() + '\n');
        marker.close();
        QFile report(QDir(path).filePath("report.pdf"));
        QVERIFY(report.open(QIODevice::WriteOnly));
        report.write("preserved export");
        report.close();
        QJsonArray recovered;
        QString error;
        QCOMPARE(RecordingSession::recover(directory.path(), recovered, error), !damaged);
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
        QCOMPARE(RecordingSession::recover(directory.path(), recovered, error), !withData);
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
        const auto selected = std::find_if(devices.cbegin(), devices.cend(), [&](const auto &info) {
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
        endpoint.setPacketCallback([&](const char *, qint64 count, const audio::InputTiming &) {
            frames += quint64(count) / (selected->inputChannels().size() * sizeof(float));
        });
        const auto format = client->deviceInputFormat(selected->id());
        QString error;
        QPointer<audio::Stream> stream = RemoteInput::open(fixture.directory.path(), {}, {},
            key, &endpoint, format, error);
        QVERIFY2(stream, qPrintable(error + "\n" + fixture.process.readAllStandardError()));
        const auto close = qScopeGuard([&]() {
            if (stream)
                stream->close();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        });
        QTRY_VERIFY_WITH_TIMEOUT(frames >= quint64(format.sampleRate) * 2 || !stream, 10000);
        QVERIFY2(stream && stream->active(),
                 fixture.process.readAllStandardError().constData());
        QVERIFY(frames >= quint64(format.sampleRate) * 2);

        WorkerClient worker(fixture.directory.path(), {}, {});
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
        QVERIFY(worker.stopRecording(spec.value("sessionId").toString()));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("stopped"));
        const auto status = worker.recording().value("points").toList().first().toMap();
        QVERIFY2(status.value("inputComplete").toBool(),
                 qPrintable(QJsonDocument::fromVariant(status).toJson()));
        QVERIFY(status.value("committedFrames").toString().toULongLong() > 0);
        QVERIFY(stream && stream->active());
        const auto after = frames;
        QTRY_VERIFY_WITH_TIMEOUT(frames > after, 5000);
    }
#endif

    void invalidAcousticRequests_data()
    {
        QTest::addColumn<QString>("scenario");
        for (const auto *name : {"phase", "measurement-id", "duration", "fractional-duration",
                                 "reference", "frequency", "multiple-points"})
            QTest::newRow(name) << QString::fromLatin1(name);
    }

    void invalidAcousticRequests()
    {
        QFETCH(QString, scenario);
        Fixture fixture;
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        WorkerClient worker(fixture.directory.path(), {}, {});
        worker.connectToWorker(false);
        QTRY_COMPARE(worker.connectionState(), QString("ready"));
        auto spec = recordingSpec("shared", scenario == "multiple-points" ? 2 : 1);
        QVariantMap check{{"measurementSessionId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                          {"phase", "pre"}, {"referenceDb", 94}, {"nominalFrequencyHz", 1000},
                          {"durationSeconds", 3}};
        if (scenario == "phase") check["phase"] = "adjust";
        if (scenario == "measurement-id") check["measurementSessionId"] = "../invalid";
        if (scenario == "duration") check["durationSeconds"] = 301;
        if (scenario == "fractional-duration") check["durationSeconds"] = 3.5;
        if (scenario == "reference") check["referenceDb"] = true;
        if (scenario == "frequency") check["nominalFrequencyHz"] = 50000;
        spec["fieldCheck"] = check;
        QVERIFY(worker.startRecording(spec));
        QTRY_VERIFY(!worker.lastError().isEmpty());
        QVERIFY(!QFileInfo::exists(fixture.directory.filePath("recordings/" + spec.value("sessionId").toString())));
        QVERIFY(worker.shutdownIdleWorker());
        QTRY_COMPARE(fixture.process.state(), QProcess::NotRunning);
    }

    void guidedChecksExcludePlaybackAcrossProcesses()
    {
        Fixture fixture;
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        WorkerClient worker(fixture.directory.path(), {}, {});
        worker.connectToWorker(false);
        QTRY_COMPARE(worker.connectionState(), QString("ready"));
        QLockFile playback(WorkerServer::checkPlaybackLockPath(fixture.directory.path()));
        playback.setStaleLockTime(0);
        QVERIFY(playback.tryLock(0));
        const auto makeCheck = []() {
            auto spec = recordingSpec();
            spec["fieldCheck"] = QVariantMap{
                {"measurementSessionId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                {"phase", "pre"}, {"referenceDb", 94}, {"nominalFrequencyHz", 1000},
                {"durationSeconds", 3}};
            return spec;
        };
        const auto first = makeCheck();
        const auto firstId = first.value("sessionId").toString();
        QVERIFY(worker.startRecording(first));
        QTRY_VERIFY(worker.recordingFor(firstId).value("lastError").toString().contains("playback"));
        QVERIFY(!QFileInfo::exists(fixture.directory.filePath("recordings/" + firstId)));
        playback.unlock();
        QVERIFY(worker.startRecording(first));
        QTRY_COMPARE(worker.recordingFor(firstId).value("state").toString(), QString("recording"));
        QVERIFY(!playback.tryLock(0));
        const auto second = makeCheck();
        const auto secondId = second.value("sessionId").toString();
        QVERIFY(worker.startRecording(second));
        QTRY_COMPARE(worker.recordingFor(secondId).value("state").toString(), QString("recording"));
        QVERIFY(worker.stopRecording(firstId));
        QTRY_COMPARE(worker.recordingFor(firstId).value("state").toString(), QString("stopped"));
        QVERIFY(!playback.tryLock(0));
        QVERIFY(worker.stopRecording(secondId));
        QTRY_COMPARE(worker.recordingFor(secondId).value("state").toString(), QString("stopped"));
        QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(WorkerServer::checkPlaybackLockPath(fixture.directory.path())), 3000);
        QVERIFY(playback.tryLock(0));
        playback.unlock();
    }

    void recordingInputFailureDoesNotStopAnotherSession_data()
    {
        QTest::addColumn<QString>("device");
        QTest::newRow("rate-change") << QString("rate");
        QTest::newRow("native-loss") << QString("lost");
    }

    void recordingInputFailureDoesNotStopAnotherSession()
    {
        QFETCH(QString, device);
        Fixture fixture;
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        WorkerClient worker(fixture.directory.path(), {}, {});
        worker.connectToWorker(false);
        QTRY_COMPARE(worker.connectionState(), QString("ready"));
        const auto failing = recordingSpec(device);
        const auto healthy = recordingSpec();
        QVERIFY(worker.startRecording(failing));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("recording"));
        QVERIFY(worker.startRecording(healthy));
        QTRY_COMPARE(worker.recording().value("sessionId"), healthy.value("sessionId"));
        QTest::qWait(150);
        QVERIFY(worker.watchRecording(failing.value("sessionId").toString()));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("failed"));
        QVERIFY(!worker.recording().value("error").toString().isEmpty());
        const auto point = failing.value("points").toList().first().toMap().value("id").toString();
        TimeSeriesArchive archive(QDir(worker.recording().value("directory").toString()).filePath(point),
                                 {QUuid(failing.value("sessionId").toString()), QUuid(point), 48000, 2.0});
        QVERIFY2(archive.open(), qPrintable(archive.lastError()));
        QVERIFY(archive.closure());
        QVERIFY(!archive.inputComplete());
        QVERIFY(worker.watchRecording(healthy.value("sessionId").toString()));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("recording"));
        QVERIFY(worker.stopRecording(healthy.value("sessionId").toString()));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("stopped"));
    }

    void failedStartRetainsQueryableEvidence()
    {
        Fixture fixture;
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        WorkerClient worker(fixture.directory.path(), {}, {});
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
        QVERIFY(worker.watchRecording(spec.value("sessionId").toString()));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("failed"));
        QVERIFY(QFileInfo::exists(QDir(worker.recording().value("directory").toString()).filePath("session.json")));
        const auto point = points.first().toMap().value("id").toString();
        TimeSeriesArchive archive(QDir(worker.recording().value("directory").toString()).filePath(point),
                                 {QUuid(spec.value("sessionId").toString()), QUuid(point), 48000, 2.0});
        QVERIFY2(archive.open(), qPrintable(archive.lastError()));
        QVERIFY(archive.closure());
        QCOMPARE(worker.connectionState(), QString("ready"));
    }

    void boundedConcurrentRecording_data()
    {
        QTest::addColumn<int>("sessions");
        QTest::addColumn<int>("points");
        QTest::newRow("four-sessions-eight-points") << 4 << 2;
        QTest::newRow("eight-point-budget") << 2 << 3;
    }

    void boundedConcurrentRecording()
    {
        QFETCH(int, sessions);
        QFETCH(int, points);
        Fixture fixture;
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        WorkerClient worker(fixture.directory.path(), {}, {});
        worker.connectToWorker(false);
        QTRY_COMPARE(worker.connectionState(), QString("ready"));
        QStringList ids;
        for (int i = 0; i < sessions; ++i) {
            const auto spec = recordingSpec("shared", points);
            ids.append(spec.value("sessionId").toString());
            QVERIFY(worker.startRecording(spec));
            QTRY_COMPARE(worker.recording().value("sessionId").toString(), ids.last());
            QTRY_COMPARE(worker.recording().value("state").toString(), QString("recording"));
        }
        const auto overflow = recordingSpec("shared", points);
        bool rejectedAtLimit = false;
        connect(&worker, &WorkerClient::lastErrorChanged, &worker, [&] {
            rejectedAtLimit |= worker.lastError().contains("At most four sessions and eight points");
        });
        QVERIFY(worker.startRecording(overflow));
        QTRY_VERIFY(rejectedAtLimit);
        QVERIFY(!QFileInfo::exists(fixture.directory.filePath("recordings/" + overflow.value("sessionId").toString())));
        for (const auto &id : ids) {
            QVERIFY(worker.stopRecording(id));
            QTRY_COMPARE(worker.recording().value("sessionId").toString(), id);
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
        WorkerClient worker(fixture.directory.path(), {}, {});
        worker.connectToWorker(false);
        QTRY_COMPARE(worker.connectionState(), QString("ready"));
        const auto spec = recordingSpec();
        const auto id = spec.value("sessionId").toString();
        QVERIFY(worker.startRecording(spec));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("recording"));
        const auto manifest = QDir(worker.recording().value("directory").toString()).filePath("session.json");
        QVERIFY(QFile::remove(manifest));
        QVERIFY(QDir().mkpath(manifest));
        QVERIFY(worker.stopRecording(id));
        QTRY_VERIFY(!worker.lastError().isEmpty());
        QVERIFY(worker.watchRecording(id));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("persistence-error"));
        QVERIFY(!worker.recording().value("error").toString().isEmpty());
    }

    void durableSessionSurvivesUiDisconnectAndSharesTheNativeOwner()
    {
        Fixture fixture;
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        const auto sessionId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto firstId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto secondId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto point = [](const QString &id, int channel) {
            return QVariantMap{{"id", id}, {"sourceId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                {"sourceSnapshot", QVariantMap{{"deviceName", "Existing OSM input"}, {"dataChanel", channel}}},
                {"device", "shared"}, {"channel", channel}, {"channels", 2},
                {"sampleRate", 44100}, {"pascalsPerFullScale", 2.0}};
        };
        WorkerClient worker(fixture.directory.path(), {}, {});
        worker.connectToWorker(false);
        QTRY_COMPARE(worker.connectionState(), QString("ready"));
        QVERIFY(worker.startRecording({{"sessionId", sessionId}, {"operatorName", "Operator"},
            {"confirmedUnvalidated", true}, {"points", QVariantList{point(firstId, 0), point(secondId, 1)}}}));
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
        QVERIFY(worker.watchRecording(sessionId));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("recording"));
        QVERIFY(worker.stopRecording(sessionId));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("stopped"));
        for (const auto &id : {firstId, secondId}) {
            TimeSeriesArchive archive(QDir(recordingDirectory).filePath(id),
                                     {QUuid(sessionId), QUuid(id), 48000, 2.0});
            QVERIFY2(archive.open(), qPrintable(archive.lastError()));
            QVERIFY(archive.closure());
            QVERIFY(archive.inputComplete());
            QVERIFY(archive.recovery().nextSample > 400);
            QCOMPARE(archive.recovery().sumSquaredFullScale, double(archive.recovery().nextSample));
            QCOMPARE(archive.sourceStart()->channel, id == firstId ? 0U : 1U);
        }
        const auto packets = observer.packets;
        QTRY_VERIFY(observer.packets > packets + 2);
        QVERIFY(worker.startRecording({{"sessionId", sessionId}, {"operatorName", "Operator"},
            {"confirmedUnvalidated", true}, {"points", QVariantList{point(firstId, 0)}}}));
        QTRY_VERIFY(!worker.lastError().isEmpty());
        QCOMPARE(worker.connectionState(), QString("ready"));
        observer.stream->close();
    }

    void crashedSessionIsInterruptedNotResumed()
    {
        Fixture fixture;
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        const auto sessionId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto pointId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        WorkerClient worker(fixture.directory.path(), {}, {});
        worker.connectToWorker(false);
        QTRY_COMPARE(worker.connectionState(), QString("ready"));
        QVERIFY(worker.startRecording({{"sessionId", sessionId}, {"operatorName", "Operator"},
            {"confirmedUnvalidated", true}, {"points", QVariantList{QVariantMap{
                {"id", pointId}, {"sourceId", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                {"sourceSnapshot", QVariantMap{{"dataChanel", 0}}}, {"device", "shared"},
                {"channel", 0}, {"channels", 2}, {"sampleRate", 48000}, {"pascalsPerFullScale", 2.0}}}}}));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("recording"));
        const auto directory = worker.recording().value("directory").toString();
        QTest::qWait(1100);
        worker.disconnectFromWorker();
        fixture.process.kill();
        QVERIFY(fixture.process.waitForFinished());
        QVERIFY(QFile::remove(WorkerServer::keyPath(fixture.directory.path())));
        fixture.start();
        QVERIFY(fixture.process.waitForStarted());
        QTRY_VERIFY(fixture.ready());
        worker.connectToWorker(false);
        QTRY_COMPARE(worker.connectionState(), QString("ready"));
        QCOMPARE(worker.status().value("activeSessions").toInt(), 0);
        QVERIFY(worker.watchRecording(sessionId));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("interrupted"));
        TimeSeriesArchive archive(QDir(directory).filePath(pointId), {QUuid(sessionId), QUuid(pointId), 48000, 2.0});
        QVERIFY2(archive.open(), qPrintable(archive.lastError()));
        QVERIFY(archive.recovery().nextSample > 0);
        QVERIFY(!archive.closure());
        QVERIFY(!archive.inputComplete());
    }

    void packetCodecPreservesBytesAndTiming()
    {
        SampleBlock block;
        block.firstFrame = 0xffffffffffff0000ULL;
        block.frameCount = 2;
        block.channelCount = 2;
        block.timing = {0xffffffffffff0001ULL, -123, 1234567890123LL, 63};
        const quint32 bits[] = {0x7fc00123, 0x80000000, 0x3f123456, 0xff800000};
        block.interleaved.resize(4);
        std::memcpy(block.interleaved.data(), bits, sizeof(bits));
        const auto packet = inputprotocol::samples(block);
        QString error;
        QCOMPARE(inputprotocol::messageSize(packet.first(3), error), 0);
        QCOMPARE(inputprotocol::messageSize(packet, error), packet.size());
        inputprotocol::Message decoded;
        QVERIFY2(inputprotocol::decode(packet, decoded, error), qPrintable(error));
        QCOMPARE(decoded.block.firstFrame, block.firstFrame);
        QCOMPARE(decoded.block.timing.devicePosition, block.timing.devicePosition);
        QCOMPARE(decoded.block.timing.monotonicStartNs, block.timing.monotonicStartNs);
        QCOMPARE(decoded.block.timing.utcStartMs, block.timing.utcStartMs);
        QCOMPARE(decoded.block.timing.flags, block.timing.flags);
        QCOMPARE(std::memcmp(decoded.block.interleaved.data(), bits, sizeof(bits)), 0);
        QVERIFY(inputprotocol::decode(inputprotocol::rate(96000), decoded, error));
        QCOMPARE(decoded.sampleRate, 96000U);
        QVERIFY(!inputprotocol::decode(packet.chopped(1), decoded, error));
        QVERIFY(!inputprotocol::decode(inputprotocol::rate(0), decoded, error));
        QByteArray oversized(4, char(0xff));
        QCOMPARE(inputprotocol::messageSize(oversized, error), -1);
        auto wrongChannels = packet;
        wrongChannels[20] = char(65); // channels at offset 4 + 4 + 8 + 4.
        QVERIFY(!inputprotocol::decode(wrongChannels, decoded, error));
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
        for (const auto &observer : observers) {
            QTRY_VERIFY(observer->packets > 2);
            QCOMPARE(observer->opens, 1);
            QVERIFY(observer->timingIntact);
        }
        const auto remaining = observers.back()->packets;
        observers.erase(observers.begin());
        QTRY_VERIFY(observers.back()->packets > remaining + 2);
        QCOMPARE(observers.back()->opens, 1);
        WorkerClient status(fixture.directory.path(), {}, {});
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
        const auto open = [&](InputDevice *endpoint, const audio::Format &requested) {
            ++remoteOpens;
            QString error;
            return RemoteInput::open(fixture.directory.path(), {}, {}, "shared", endpoint, requested, error);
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
        for (const auto &entry : observer.rates)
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
        slow.connectToServer(WorkerServer::endpointName(fixture.directory.path()));
        QVERIFY(slow.waitForConnected());
        const auto exchange = [&](const QJsonObject &request) {
            slow.write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n');
            slow.flush();
            if (!slow.canReadLine() && !slow.waitForReadyRead(3000))
                return QJsonObject{};
            return QJsonDocument::fromJson(slow.readLine()).object();
        };
        QFile key(WorkerServer::keyPath(fixture.directory.path()));
        QVERIFY(key.open(QIODevice::ReadOnly));
        QVERIFY(exchange({{"protocol", 1}, {"id", "auth"}, {"method", "authenticate"},
                          {"token", QString::fromLatin1(key.readAll())}}).contains("result"));
        QVERIFY(exchange({{"protocol", 1}, {"id", "open"}, {"method", "input-open"},
                          {"device", "flood"}, {"sampleRate", 44100}, {"channels", 2}}).contains("result"));
        slow.setReadBufferSize(1);
        InputDevice endpoint(nullptr);
        int packets = 0;
        int nativeOpens = 0;
        endpoint.setPacketCallback([&](const char *bytes, qint64 count, const audio::InputTiming &) {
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
                     .arg(packets).arg(int(fixture.process.state()))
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
        endpoint.setPacketCallback([&](const char *, qint64, const audio::InputTiming &timing) {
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
        QTRY_VERIFY_WITH_TIMEOUT((diagnostics += fixture.process.readAllStandardError())
                                     .contains("slow input observer"), 10000);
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

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
#ifdef Q_OS_MACOS
    if (app.arguments().size() == 3 && app.arguments().at(1) == "--native-input-fixture") {
        const auto client = audio::Client::getInstance();
        WorkerServer server(app.arguments().at(2));
        server.setInputOpener([&](const QString &device, InputDevice *endpoint, const audio::Format &format) {
            const auto localDevice = client->inputDeviceId(device);
            if (localDevice.isEmpty() || !client->workerInputSupported(localDevice))
                return static_cast<audio::Stream *>(nullptr);
            return client->openInput(localDevice, endpoint, format);
        });
        if (server.start() != WorkerServer::StartResult::Started)
            return 3;
        QObject::connect(&server, &WorkerServer::shutdownRequested, &app, &QCoreApplication::quit);
        return app.exec();
    }
#endif
    if (app.arguments().size() == 3 && app.arguments().at(1) == "--input-fixture") {
        audio::InputStreamRegistry registry;
        int opens = 0;
        WorkerServer server(app.arguments().at(2));
        server.setInputOpener([&](const QString &device, InputDevice *endpoint, const audio::Format &format) {
            if (device == "missing")
                return static_cast<audio::Stream *>(nullptr);
            return registry.open(device, endpoint, format,
                [&](InputDevice *native, const audio::Format &requested) {
                    ++opens;
                    auto actual = requested;
                    actual.sampleRate = 48000;
                    auto *stream = new audio::Stream(actual);
                    stream->setDepth(8);
                    auto *timer = new QTimer(stream);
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
                                audio::InputTiming::DevicePositionValid | audio::InputTiming::MonotonicTimeValid};
                            native->writePacket(reinterpret_cast<const char *>(samples.data()),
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
        if (server.start() != WorkerServer::StartResult::Started)
            return 3;
        QObject::connect(&server, &WorkerServer::shutdownRequested, &app, &QCoreApplication::quit);
        return app.exec();
    }
    WorkerInputTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_workerinput.moc"
