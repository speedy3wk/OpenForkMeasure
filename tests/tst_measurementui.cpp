#include <QtTest>
#include <QAbstractListModel>
#include <QAccessible>
#include <QBuffer>
#include <QJSValue>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlError>
#include <QQuickStyle>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QCryptographicHash>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QFontMetricsF>
#include <QJsonDocument>
#include <QLocale>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QUuid>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <memory>
#include <QSet>

#include "assessment/assessment.h"
#include "audio/inputtiming.h"
#include "audio/outputstreamregistry.h"
#include "chart/meterplot.h"
#include "common/wavfile.h"
#include "audio/eventaudioplayer.h"
#include "workspace/workspace.h"
#include "source/calibrationchain.h"
#include "workspace/workspaceproxy.h"
#include "report/measurementreport.h"
#include "math/calibration.h"
#include "math/locationcorrection.h"
#include "storage/eventaudioarchive.h"
#include "storage/timeseriesarchive.h"
#include "capturedcheck.h"
#include "exportedreport.h"
#include "worker/recording.h"
#include "worker/workerclient.h"
#include "worker/workerserver.h"
#include "model/metertablemodel.h"
#include "audio/stream.h"
#include "common/appearance.h"
#include "common/notifier.h"
#include "common/qmlservices.h"
#include "common/settings.h"
#include "common/workingfolder.h"
#include "common/shortcutregistry.h"
#include "remote/items/inputitem.h"
#include "remote/remoteclient.h"
#include "source/group.h"
#include "source/inputsource.h"
#include "source/sourcelist.h"
#include "testisolation.h"
#include "testqmlservices.h"

// A measured third-octave transfer with explicit per-curve values.
static QVariantMap fixtureTransferLocation(const QString &measurement, const QString &reference,
                                           double correctionA, double correctionC, const QString &evidence)
{
    math::LocationCorrection correction;
    correction.enabled = true;
    correction.method = QStringLiteral("transfer");
    correction.measurementLocation = measurement;
    correction.referenceLocation = reference;
    correction.evidence = evidence;
    for (const auto frequency : math::LocationCorrection::BandFrequencies)
        correction.bands.append({frequency, 0.0, 0.0});
    correction.curveDb.insert(int(Weighting::A), correctionA);
    correction.curveDb.insert(int(Weighting::C), correctionC);
    return correction.toJson().toVariantMap();
}

static QVariantMap fixtureDirectLocation(const QString &location)
{
    math::LocationCorrection correction;
    correction.enabled = true;
    correction.method = QStringLiteral("direct");
    correction.measurementLocation = location;
    correction.referenceLocation = location;
    return correction.toJson().toVariantMap();
}

namespace {

void provideTestAppearance(bool darkMode)
{
    static auto *settings = new Settings("qmlTest/appearance");
    static auto *appearance = new Appearance(settings);
    appearance->setDarkMode(darkMode);
    qmlservices::provide(appearance);
}

}

namespace {

QVariantMap shortReportLayout()
{
    return {{"schema", 1}, {"name", "Short"},
            {"sections", QVariantList{QVariantMap{{"id", "metadata"}}, QVariantMap{{"id", "summary"}},
                                      QVariantMap{{"id", "integrity"}}}}};
}

QObject *findVisual(QQuickItem *item, const QString &name, bool visibleOnly = false)
{
    if (item->objectName() == name && (!visibleOnly || item->isVisible()))
        return item;
    for (auto *child : item->childItems()) {
        if (auto *found = findVisual(child, name, visibleOnly))
            return found;
    }
    return nullptr;
}

} // namespace

static QUrl inlineUrl(const QString &name)
{
    return QUrl(QStringLiteral("qrc:/tst_measurementui/") + name);
}

// Real source list with a remote Measurement item whose live snapshot the tests control.
class ObservationSources
{
public:
    ObservationSources(const QString &name = QStringLiteral("Observation fixture"))
        : list(nullptr, false), item(std::make_shared<remote::InputItem>())
    {
        item->setName(name);
        refresh();
        list.appendItem(Shared::Source(item));
    }
    void refresh()
    {
        item->setLiveObservation({{"available", true}, {"observation", true}, {"sourceName", item->name()},
            {"updatedUtc", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
            {"leqADb", 80.0}, {"fastADb", 81.0}, {"slowADb", 79.0}});
    }
    SourceList list;
    std::shared_ptr<remote::InputItem> item;
};

class NumericMeterFixture : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString title MEMBER title CONSTANT)
    Q_PROPERTY(QString value MEMBER value CONSTANT)
    Q_PROPERTY(QString sourceName MEMBER sourceName CONSTANT)
    Q_PROPERTY(QString statusText MEMBER statusText CONSTANT)
    Q_PROPERTY(QString previewText MEMBER previewText CONSTANT)
    Q_PROPERTY(QString previewVerdict MEMBER previewVerdict CONSTANT)
    Q_PROPERTY(QString budget MEMBER budget CONSTANT)
    Q_PROPERTY(QString indication MEMBER indication CONSTANT)
    Q_PROPERTY(float threshold MEMBER threshold CONSTANT)
public:
    QString title = "LAeq Raster 30 min";
    QString value;
    QString sourceName = "Input";
    QString statusText;
    QString previewText;
    QString previewVerdict;
    QString budget;
    QString indication;
    float threshold = 99;
};

class TestWorkerServer
{
private:
    QTemporaryDir directory;
    QLocalServer server;
    const QString instanceId = QUuid::createUuid().toString(QUuid::WithoutBraces);

public:
    TestWorkerServer() : client(directory.path(), {}, {})
    {
    }

    bool start()
    {
        QFile key(worker::WorkerServer::keyPath(directory.path()));
        if (!key.open(QIODevice::WriteOnly) || key.write(QByteArray(64, 'a')) != 64)
            return false;
        key.close();
        QObject::connect(&server, &QLocalServer::newConnection, &server, [this] {
            auto *socket = server.nextPendingConnection();
            QObject::connect(socket, &QLocalSocket::readyRead, socket,
                [this, socket, buffer = QByteArray()]() mutable {
                    buffer.append(socket->readAll());
                    while (buffer.contains('\n')) {
                        const auto newline = buffer.indexOf('\n');
                        const auto document = QJsonDocument::fromJson(buffer.first(newline));
                        buffer.remove(0, newline + 1);
                        if (!document.isObject())
                            continue;
                        respond(socket, document.object());
                    }
                });
        });
        if (!server.listen(worker::WorkerServer::endpointName(directory.path())))
            return false;
        client.connectToWorker(false);
        return true;
    }

    void update(const QString &id, const QVariantMap &snapshot)
    {
        auto value = snapshot;
        value.insert("measurementId", id);
        snapshots.insert(id, value);
    }

    void pauseMeasurementStatus(const QString &id, bool pause)
    {
        if (pause)
            pausedMeasurements.insert(id);
        else
            pausedMeasurements.remove(id);
    }

    int observerCount(const QString &id) const
    {
        return client.recordingFor(id).value("observerCount").toInt();
    }

    worker::WorkerClient client;
    QVariantMap snapshots;
    QSet<QString> pausedMeasurements;
    QString stoppedId;
    QVariantMap rejectedRequest;
    int startRequests = 0;
    QString startError = "Start rejected by fixture";

private:
    void respond(QLocalSocket *socket, const QJsonObject &request)
    {
        const auto method = request.value("method").toString();
        const auto id = request.value("id");
        QJsonObject result;
        if (method == "authenticate") {
            result = {{"authenticated", true}, {"instanceId", instanceId}};
        } else if (method == "status") {
            QJsonArray measurementIds;
            for (auto it = snapshots.cbegin(); it != snapshots.cend(); ++it) {
                const auto state = it.value().toMap().value("state").toString();
                if (state == "starting" || state == "recording" || state == "persistence-error")
                    measurementIds.append(it.key());
            }
            const auto count = measurementIds.size();
            result = {{"instanceId", instanceId}, {"state", count ? "recording" : "idle"},
                      {"captureAvailable", false}, {"activeMeasurements", count},
                      {"activeDevices", count ? 1 : 0}, {"measurementIds", measurementIds},
                      {"measurementRecordingAvailable", true}};
        } else if (method == "measurement-status") {
            const auto measurementId = request.value("measurementId").toString();
            if (pausedMeasurements.contains(measurementId))
                return;
            const auto snapshot = snapshots.value(
                measurementId, QVariantMap{{"measurementId", measurementId}, {"state", "stopped"}}).toMap();
            result = QJsonObject::fromVariantMap(snapshot);
        } else if (method == "measurement-start") {
            ++startRequests;
            rejectedRequest = request.value("measurement").toObject().toVariantMap();
            const auto measurementId = rejectedRequest.value("measurementId").toString();
            snapshots.insert(measurementId, QVariantMap{{"measurementId", measurementId}, {"state", "failed"},
                                                     {"error", startError}});
            socket->write(QJsonDocument(QJsonObject{
                {"protocol", worker::WorkerServer::ProtocolVersion}, {"id", id},
                {"error", QJsonObject{{"code", "fixture-rejected"}, {"message", startError}}}
            }).toJson(QJsonDocument::Compact) + '\n');
            return;
        } else if (method == "measurement-stop") {
            stoppedId = request.value("measurementId").toString();
            auto snapshot = snapshots.value(stoppedId).toMap();
            snapshot.insert("measurementId", stoppedId);
            snapshot.insert("state", "stopped");
            snapshots.insert(stoppedId, snapshot);
            result = QJsonObject::fromVariantMap(snapshot);
        } else {
            return;
        }
        socket->write(QJsonDocument(QJsonObject{
            {"protocol", worker::WorkerServer::ProtocolVersion}, {"id", id}, {"result", result}
        }).toJson(QJsonDocument::Compact) + '\n');
    }

};

class EventReviewWorkspace : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString lastError MEMBER lastError)
    Q_PROPERTY(QVariantList metricCatalog MEMBER metricCatalog CONSTANT)
    // This double stands in for a local backend, so it is never remote.
    Q_PROPERTY(bool remote MEMBER remote CONSTANT)
    Q_PROPERTY(QVariantMap recordings MEMBER recordings NOTIFY recordingsChanged)
public:
    struct Inspection {
        QString id;
        QString measurement;
        QString point;
        QString clip;
    };
    QString lastError;
    QVariantList metricCatalog;
    QVariantMap recordings;
    bool remote = false;
    QList<Inspection> inspections;
    Q_INVOKABLE QVariantMap recordingRequest(const QString &measurement) const {
        return {{"measurementId", measurement}, {"eventAudio", QVariantMap{{"enabled", true}}}};
    }
    Q_INVOKABLE QVariantMap operatorAnnotations(const QString &, int, int) const {
        return {{"annotations", QVariantList{}}, {"hasMore", false}};
    }
    Q_INVOKABLE QVariantMap clippingEvents(const QString &, const QString &) const {
        return {{"events", QVariantList{}}};
    }
    QList<QStringList> clippingRequests;
    Q_INVOKABLE QString clippingEventsAsync(const QString &measurement, const QString &point) {
        clippingRequests.append({measurement, point});
        return QString::number(clippingRequests.size());
    }
    Q_INVOKABLE QString inspectEventAudioAsync(const QString &measurement, const QString &point,
                                               const QString &clip, int, int) {
        const auto id = QString::number(inspections.size() + 1);
        inspections.append({id, measurement, point, clip});
        return id;
    }
    void finish(const QString &id, const QVariantMap &result) { emit eventAudioInspectionFinished(id, result); }
signals:
    void recordingsChanged();
    void eventAudioInspectionFinished(const QString &id, const QVariantMap &result);
    void clippingEventsFinished(const QString &id, const QVariantMap &result);
    void operatorAnnotationsChanged(const QString &measurementId);
};

namespace {

struct RecordedEventFixture
{
    QString measurementId;
    QString measurementPointId;
    QString clipId;
};

// Records a short loud tone with event audio enabled and imports it, which leaves one frozen event clip.
void recordEventFixture(workspace::Workspace &workspace, const QString &directory, RecordedEventFixture &fixture)
{
    QVERIFY(workspace.initialize());
    const QVariantList rules{QVariantMap{{"id", "peak"}, {"metric", "sampledPeakCDb"},
                                        {"comparison", "less-or-equal"}, {"limitDb", 90.0}}};
    QVERIFY(workspace.createJob("Stage", "custom", rules, "Event threshold"));
    const auto job = workspace.jobs().first().toMap().value("id").toString();
    const auto sourceId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QVERIFY(workspace.addPoint(job, "FOH", sourceId,
        {{"microphone", "Mic"}, {"interface", "Interface"}, {"calibrator", "Calibrator"},
         {"sourceSnapshot", QVariantMap{{"gain", 0}, {"dataChanel", 0}}}}));
    QVERIFY(workspace.prepareMeasurement(job, "Show", "Operator"));
    workspace.setRecordingSourceResolver([](const QString &, const QJsonObject &, QJsonObject &binding, QString &) {
        binding = {{"device", "fixture"}, {"channel", 0}, {"channels", 2}, {"sampleRate", 8000}};
        return true;
    });
    const auto preparation = workspace.measurements().first().toMap();
    fixture.measurementId = preparation.value("id").toString();
    fixture.measurementPointId = preparation.value("points").toList().first().toMap().value("id").toString();
    const auto request = workspace.prepareRecording(fixture.measurementId, true, true, 1024 * 1024);
    QVERIFY2(!request.isEmpty(), qPrintable(workspace.lastError()));
    worker::Recording recording(QDir(directory).filePath("worker/recordings"));
    InputDevice *endpoint = nullptr;
    QVERIFY2(recording.start(QJsonObject::fromVariantMap(request),
        [&](const QString &, InputDevice *input, const audio::Format &format) -> audio::Stream * {
            if (!input->open(QIODevice::WriteOnly))
                return nullptr;
            endpoint = input;
            auto *stream = new audio::Stream(format);
            QObject::connect(stream, &audio::Stream::closeMe, stream, &QObject::deleteLater);
            return stream;
        }, [](const QString &, int) { return QJsonObject{{"device", 3.0}}; }), qPrintable(recording.lastError()));
    QVERIFY(endpoint);
    const auto began = QDateTime::currentMSecsSinceEpoch();
    std::vector<float> samples(2000);
    for (quint64 block = 0; block < 8; ++block) {
        for (std::size_t i = 0; i < 1000; ++i)
            samples[2 * i] = float(0.5 * std::sin(2 * std::acos(-1.0) * (block * 1000 + i) / 8));
        audio::InputTiming timing;
        timing.flags = audio::InputTiming::DevicePositionValid | audio::InputTiming::MonotonicTimeValid |
                       audio::InputTiming::UtcTimeValid;
        timing.devicePosition = block * 1000;
        timing.monotonicStartNs = 1000000000 + qint64(block * 1000 * 1000000000ULL / 8000);
        timing.utcStartMs = began + qint64(block * 1000 * 1000ULL / 8000);
        QCOMPARE(endpoint->writePacket(reinterpret_cast<const char *>(samples.data()),
                 qint64(samples.size() * sizeof(float)), timing), qint64(samples.size() * sizeof(float)));
    }
    QTest::qWait(30);
    QVERIFY2(recording.stop(), qPrintable(recording.lastError()));
    QVERIFY2(workspace.importRecordedMeasurement(fixture.measurementId, recording.status().value("directory").toString()),
             qPrintable(workspace.lastError()));
    const auto clips = workspace.exportableEventClips(fixture.measurementId).value("clips").toList();
    QCOMPARE(clips.size(), 1);
    fixture.clipId = clips.first().toMap().value("clipId").toString();
}

// Runs `action` on a second connection to the workspace database.
void withWorkspaceDatabase(const QString &path, const std::function<void(QSqlDatabase &)> &action)
{
    const auto name = "export-fixture-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
    {
        auto connection = QSqlDatabase::addDatabase("QSQLITE", name);
        connection.setDatabaseName(path);
        QVERIFY(connection.open());
        action(connection);
        connection.close();
    }
    QSqlDatabase::removeDatabase(name);
}

QJsonObject readJsonFile(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

QStringList eventAudioFolders(const QString &parent)
{
    return QDir(parent).entryList({"*_events", "*_events-*"}, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
}

void verifyManifestFiles(const QString &folder, const QJsonArray &files)
{
    for (const auto &entry : files) {
        const auto file = entry.toObject();
        QFile content(QDir(folder).filePath(file.value("path").toString()));
        QVERIFY(content.open(QIODevice::ReadOnly));
        const auto bytes = content.readAll();
        QCOMPARE(QString::number(bytes.size()), file.value("bytes").toString());
        QCOMPARE(QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()),
                 file.value("sha256").toString());
    }
}

} // namespace

class MeasurementUiTest : public QObject
{
    Q_OBJECT

    SourceList m_noSources {nullptr, false};

private slots:
    void eventAudioSurvivesWorkerImportAndIdentityCheckedDeletion_data()
    {
        QTest::addColumn<bool>("damaged");
        QTest::addColumn<int>("requestedRate");
        QTest::addColumn<int>("sampleFrames");
        QTest::newRow("verified-lifecycle") << false << 8000 << 8000;
        QTest::newRow("negotiated-sample-rate") << false << 11025 << 8000;
        QTest::newRow("buffered-long-clip") << false << 8000 << 72000;
        QTest::newRow("damaged-event-metadata") << true << 8000 << 8000;
    }

    void eventAudioSurvivesWorkerImportAndIdentityCheckedDeletion()
    {
        
        QFETCH(bool, damaged);
        QFETCH(int, requestedRate);
        QFETCH(int, sampleFrames);
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());
        const QVariantList rules{QVariantMap{{"id", "peak"}, {"metric", "sampledPeakCDb"},
                                            {"comparison", "less-or-equal"}, {"limitDb", 90.0}}};
        QVERIFY(workspace.createJob("Stage", "custom", rules, "Event threshold"));
        const auto job = workspace.jobs().first().toMap().value("id").toString();
        const auto sourceId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const QVariantMap source{{"gain", 0}, {"dataChanel", 0}};
        QVERIFY(workspace.addPoint(job, "FOH", sourceId,
            {{"microphone", "Mic"}, {"interface", "Interface"}, {"calibrator", "Calibrator"},
             {"sourceSnapshot", source}}));
        QVERIFY(workspace.prepareMeasurement(job, "Show", "Operator"));
        workspace.setRecordingSourceResolver([requestedRate](const QString &, const QJsonObject &,
                                                             QJsonObject &binding, QString &) {
            binding = {{"device", "fixture"}, {"channel", 0}, {"channels", 2}, {"sampleRate", requestedRate}};
            return true;
        });
        const auto preparation = workspace.measurements().first().toMap();
        const auto measurementId = preparation.value("id").toString();
        const auto measurementPointId = preparation.value("points").toList().first().toMap().value("id").toString();
        const auto request = workspace.prepareRecording(measurementId, true, true, 1024 * 1024);
        QVERIFY2(!request.isEmpty(), qPrintable(workspace.lastError()));
        worker::Recording recording(directory.filePath("worker/recordings"));
        InputDevice *endpoint = nullptr;
        QVERIFY2(recording.start(QJsonObject::fromVariantMap(request),
            [&](const QString &, InputDevice *input, const audio::Format &format) -> audio::Stream * {
                if (!input->open(QIODevice::WriteOnly))
                    return nullptr;
                endpoint = input;
                auto actual = format;
                actual.sampleRate = 8000;
                auto *stream = new audio::Stream(actual);
                connect(stream, &audio::Stream::closeMe, stream, &QObject::deleteLater);
                return stream;
            }, [](const QString &, int) { return QJsonObject{{"device", 3.0}}; }), qPrintable(recording.lastError()));
        QVERIFY(endpoint);
        const auto began = QDateTime::currentMSecsSinceEpoch();
        std::vector<float> samples(2000);
        for (quint64 block = 0; block < quint64(sampleFrames / 1000); ++block) {
            for (std::size_t i = 0; i < 1000; ++i)
                samples[2 * i] = float(0.5 * std::sin(2 * std::acos(-1.0) * (block * 1000 + i) / 8));
            audio::InputTiming timing;
            timing.flags = audio::InputTiming::DevicePositionValid | audio::InputTiming::MonotonicTimeValid |
                           audio::InputTiming::UtcTimeValid;
            timing.devicePosition = block * 1000;
            timing.monotonicStartNs = 1000000000 + qint64(block * 1000 * 1000000000ULL / 8000);
            timing.utcStartMs = began + qint64(block * 1000 * 1000ULL / 8000);
            QCOMPARE(endpoint->writePacket(reinterpret_cast<const char *>(samples.data()),
                     qint64(samples.size() * sizeof(float)), timing), qint64(samples.size() * sizeof(float)));
            if (block % 16 == 15)
                QTest::qWait(20);
        }
        QTest::qWait(30);
        QSignalSpy inspections(&workspace, &workspace::Workspace::eventAudioInspectionFinished);
        QVERIFY(workspace.inspectEventAudioAsync(measurementId, measurementPointId).isEmpty());
        QVERIFY(workspace.lastError().contains("position"));
        QSignalSpy annotationChanges(&workspace, &workspace::Workspace::operatorAnnotationsChanged);
        QVERIFY(!workspace.recordOperatorAnnotation(measurementId, measurementPointId, "4000", "Operator", "Audience",
                                                     "Applause was audible."));
        QVERIFY(workspace.lastError().contains("position"));
        workspace.setRecordingPositionReader([&](const QString &measurement, const QString &point,
                                                   quint64 &lastFrame, quint32 &sampleRate, QString &) {
            if (measurement != measurementId || point != measurementPointId)
                return false;
            lastFrame = quint64(sampleFrames);
            sampleRate = 8000;
            return true;
        });
        const auto activeList = workspace.inspectEventAudioAsync(measurementId, measurementPointId);
        QVERIFY2(!activeList.isEmpty(), qPrintable(workspace.lastError()));
        QCOMPARE(inspections.size(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(inspections.size(), 1, 10000);
        auto result = inspections.takeFirst();
        QCOMPARE(result.at(0).toString(), activeList);
        const auto active = result.at(1).toMap();
        QVERIFY2(active.value("error").toString().isEmpty(), qPrintable(active.value("error").toString()));
        QCOMPARE(active.value("total").toInt(), 1);
        const auto activeClip = active.value("clips").toList().first().toMap();
        QCOMPARE(activeClip.value("state").toString(), "writing");
        QCOMPARE(activeClip.value("sampleRate").toInt(), 8000);
        const auto activeVerification = workspace.inspectEventAudioAsync(measurementId, measurementPointId,
                                                                          activeClip.value("id").toString());
        QVERIFY(!activeVerification.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(inspections.size(), 1, 10000);
        result = inspections.takeFirst();
        QCOMPARE(result.at(0).toString(), activeVerification);
        QVERIFY(!result.at(1).toMap().value("error").toString().isEmpty());
        QVERIFY(!workspace.recordOperatorAnnotation(measurementId, measurementPointId, "04000", "Operator", "", "Invalid frame"));
        QVERIFY(!workspace.recordOperatorAnnotation(measurementId, measurementPointId, "4000", "Operator", "", ""));
        QVERIFY(!workspace.recordOperatorAnnotation(measurementId, measurementPointId, "4000", "Operator", "", QString(4097, 'x')));
        QVERIFY(workspace.recordOperatorAnnotation(measurementId, measurementPointId, "4000", " Operator ", " Audience ",
                                                    " Applause was audible. "));
        QCOMPARE(annotationChanges.size(), 1);
        auto notes = workspace.operatorAnnotations(measurementId);
        QVERIFY(notes.value("error").toString().isEmpty());
        QCOMPARE(notes.value("annotations").toList().size(), 1);
        const auto firstNote = notes.value("annotations").toList().first().toMap();
        QCOMPARE(firstNote.value("kind").toString(), "operator-assessment");
        QCOMPARE(firstNote.value("frameReference").toString(), "operator-supplied-source-frame");
        QCOMPARE(firstNote.value("sampleFrame").toString(), "4000");
        QCOMPARE(firstNote.value("sampleRate").toInt(), 8000);
        QCOMPARE(firstNote.value("author").toString(), "Operator");
        QCOMPARE(firstNote.value("category").toString(), "Audience");
        QCOMPARE(firstNote.value("text").toString(), "Applause was audible.");
        QVERIFY(!firstNote.value("recordedUtc").toString().isEmpty());
        QVERIFY2(recording.stop(), qPrintable(recording.lastError()));
        const auto root = recording.status().value("directory").toString();
        const QDir pointDirectory(QDir(root).filePath(measurementPointId));
        const auto metadataNames = pointDirectory.entryList({"event-*.ofmea"}, QDir::Files);
        const auto audioNames = pointDirectory.entryList({"event-*.wav"}, QDir::Files);
        QCOMPARE(metadataNames.size(), 1);
        QCOMPARE(audioNames.size(), 1);
        QFile metadata(pointDirectory.filePath(metadataNames.first()));
        QVERIFY(metadata.open(QIODevice::ReadOnly));
        const auto original = metadata.readAll();
        metadata.close();
        if (damaged) {
            QVERIFY(metadata.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QCOMPARE(metadata.write("damaged"), qint64(7));
            metadata.close();
        }
        QVERIFY2(workspace.importRecordedMeasurement(measurementId, root), qPrintable(workspace.lastError()));
        const auto frozen = workspace.measurements().first().toMap().value("recordingEvidence").toMap()
                                .value("points").toList().first().toMap();
        QVERIFY(frozen.value("inputComplete").toBool());
        QCOMPARE(frozen.value("inputGain").toMap().value("end").toMap().value("device").toDouble(), 3.0);
        const auto eventStatus = frozen.value("eventAudio").toMap();
        workspace.setMeasurementDeletionGuard([](const QStringList &, QString &) { return true; });
        if (damaged) {
            QCOMPARE(eventStatus.value("state").toString(), "inspection-error");
            QVERIFY(!eventStatus.value("error").toString().isEmpty());
            QVERIFY(!workspace.deleteMeasurement(measurementId));
            QVERIFY(QFileInfo::exists(pointDirectory.filePath(audioNames.first())));
            QVERIFY(metadata.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QCOMPARE(metadata.write(original), qint64(original.size()));
            metadata.close();
            const auto connectionName = "annotation-fixture-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
            {
                auto connection = QSqlDatabase::addDatabase("QSQLITE", connectionName);
                connection.setDatabaseName(directory.filePath("workspace.sqlite"));
                QVERIFY(connection.open());
                QSqlQuery query(connection);
                QVERIFY(query.exec("SELECT sequence,payload FROM events WHERE kind='operator-annotation-recorded' "
                                   "ORDER BY sequence LIMIT 1"));
                QVERIFY(query.next());
                const auto sequence = query.value(0).toLongLong();
                const auto originalPayload = query.value(1).toString();
                auto payload = QJsonDocument::fromJson(originalPayload.toUtf8()).object();
                payload["author"] = "";
                query.finish();
                query.prepare("UPDATE events SET payload=? WHERE sequence=?");
                query.addBindValue(QString::fromUtf8(QJsonDocument(payload).toJson(QJsonDocument::Compact)));
                query.addBindValue(sequence);
                QVERIFY(query.exec());
                QVERIFY(workspace.operatorAnnotations(measurementId).value("error").toString().contains("damaged"));
                query.finish();
                query.prepare("UPDATE events SET payload=? WHERE sequence=?");
                query.addBindValue(originalPayload);
                query.addBindValue(sequence);
                QVERIFY(query.exec());
                query.finish();
                connection.close();
            }
            QSqlDatabase::removeDatabase(connectionName);
            QVERIFY(workspace.operatorAnnotations(measurementId).value("error").toString().isEmpty());
            QVERIFY(workspace.prepareMeasurement(job, "Another show", "Operator"));
            QString otherMeasurementId;
            for (const auto &entry : workspace.measurements()) {
                const auto candidate = entry.toMap().value("id").toString();
                if (candidate != measurementId)
                    otherMeasurementId = candidate;
            }
            QVERIFY(!otherMeasurementId.isEmpty());
            const auto otherNotes = workspace.operatorAnnotations(otherMeasurementId);
            QVERIFY(otherNotes.value("error").toString().isEmpty());
            QVERIFY(otherNotes.value("annotations").toList().isEmpty());
            QVERIFY(workspace.deleteMeasurement(otherMeasurementId));
            QVERIFY2(workspace.deleteMeasurement(measurementId), qPrintable(workspace.lastError()));
            return;
        }
        QCOMPARE(eventStatus.value("state").toString(), "stopped");
        const auto descriptions = eventStatus.value("clips").toList();
        QCOMPARE(descriptions.size(), 1);
        QCOMPARE(descriptions.first().toMap().value("integrity").toString(), "unverified");
        const auto clipId = descriptions.first().toMap().value("id").toString();
        const auto verify = workspace.inspectEventAudioAsync(measurementId, measurementPointId, clipId);
        QVERIFY2(!verify.isEmpty(), qPrintable(workspace.lastError()));
        QTRY_COMPARE_WITH_TIMEOUT(inspections.size(), 1, 10000);
        result = inspections.takeFirst();
        QCOMPARE(result.at(0).toString(), verify);
        const auto verification = result.at(1).toMap();
        QVERIFY2(verification.value("error").toString().isEmpty(), qPrintable(verification.value("error").toString()));
        QCOMPARE(verification.value("clip").toMap().value("integrity").toString(), "verified");
        audio::DeviceInfo headphones("headphones", "fixture");
        headphones.setName("Confirmed headphones");
        headphones.setOutputChannels({"Left", "Right", "Unused"});
        audio::OutputStreamRegistry outputs;
        QPointer<audio::Stream> output;
        QIODevice *endpointOutput = nullptr;
        QByteArray primed;
        int opens = 0, closes = 0;
        bool mismatch = false;
        QString deviceKey = "stable-uid";
        audio::EventAudioPlayer::OutputServices services;
        services.devices = [&]() { return audio::DeviceInfo::List{headphones}; };
        services.deviceKey = [&](const QString &id) { return id == "headphones" ? deviceKey : QString(); };
        services.format = [](const QString &) { return audio::Format{8000, 3}; };
        services.playbackGuard = [](QString &) { return true; };
        services.open = [&](const QString &id, QIODevice *endpoint, const audio::Format &format) {
            return outputs.open(id, endpoint, format, [&](QIODevice *source, const audio::Format &requested) {
                ++opens;
                primed = source->read(16 * 3 * sizeof(float));
                auto actual = requested;
                if (mismatch)
                    actual.sampleRate = 16000;
                auto *stream = new audio::Stream(actual);
                endpointOutput = source;
                output = stream;
                connect(stream, &audio::Stream::closeMe, stream, [&, source, stream]() {
                    ++closes;
                    source->close();
                    endpointOutput = nullptr;
                    stream->deleteLater();
                }, Qt::DirectConnection);
                return stream;
            });
        };
        audio::EventAudioPlayer player(&workspace, directory.filePath("worker"), services);
        QCOMPARE(player.outputDevices().size(), 1);
        workspace.setMeasurementDeletionGuard([&player](const QStringList &ids, QString &error) {
            if (player.usesMeasurement(ids)) {
                player.stop();
                if (player.busy()) {
                    error = "Wait for playback preparation to close.";
                    return false;
                }
            }
            return true;
        });
        QVERIFY(player.play(measurementId, measurementPointId, clipId, "headphones", {1}, -24.0, true));
        QVERIFY(!workspace.deleteMeasurement(measurementId));
        QVERIFY(workspace.lastError().contains("Wait"));
        QCOMPARE(player.state(), QString("stopping"));
        QTRY_COMPARE_WITH_TIMEOUT(player.state(), QString("idle"), 10000);
        QCOMPARE(opens, 0);
        QVERIFY(QFile::exists(pointDirectory.filePath(audioNames.first())));
        workspace.setMeasurementDeletionGuard([](const QStringList &, QString &) { return true; });
        QVERIFY(!player.play(measurementId, measurementPointId, clipId, "headphones", {1}, -24.0, false));
        QCOMPARE(opens, 0);
        QVERIFY(!player.play(measurementId, measurementPointId, clipId, "headphones", {1, 1}, -24.0, true));
        QCOMPARE(opens, 0);
        QVERIFY(!player.play(measurementId, measurementPointId, clipId, "headphones", {1}, 1.0, true));
        QCOMPARE(opens, 0);
        QVERIFY(player.play(measurementId, measurementPointId, clipId, "headphones", {1}, -24.0, true));
        deviceKey = "different-device";
        QTRY_COMPARE_WITH_TIMEOUT(player.state(), QString("error"), 10000);
        QVERIFY(player.lastError().contains("changed"));
        QCOMPARE(opens, 0);
        deviceKey = "stable-uid";
        QBuffer generatorOutput;
        QVERIFY(generatorOutput.open(QIODevice::ReadOnly));
        auto *generatorStream = outputs.open("headphones", &generatorOutput, {8000, 3},
            [](QIODevice *, const audio::Format &format) {
                auto *stream = new audio::Stream(format);
                QObject::connect(stream, &audio::Stream::closeMe, stream, &QObject::deleteLater);
                return stream;
            });
        QVERIFY(generatorStream);
        QVERIFY(player.play(measurementId, measurementPointId, clipId, "headphones", {1}, -24.0, true));
        QTRY_COMPARE_WITH_TIMEOUT(player.state(), QString("error"), 10000);
        QVERIFY(player.lastError().contains("open"));
        QCOMPARE(opens, 0);
        generatorStream->close();
        QLockFile check(worker::WorkerServer::checkPlaybackLockPath(directory.filePath("worker")));
        check.setStaleLockTime(0);
        QVERIFY(check.tryLock(0));
        QVERIFY(player.play(measurementId, measurementPointId, clipId, "headphones", {1}, -24.0, true));
        QTRY_COMPARE_WITH_TIMEOUT(player.state(), QString("error"), 10000);
        QVERIFY(player.lastError().contains("guided check"));
        QCOMPARE(opens, 0);
        check.unlock();
        mismatch = true;
        QVERIFY(player.play(measurementId, measurementPointId, clipId, "headphones", {1}, -24.0, true));
        QTRY_COMPARE_WITH_TIMEOUT(player.state(), QString("error"), 10000);
        QVERIFY(player.lastError().contains("sample format"));
        QCOMPARE(opens, 1);
        QCOMPARE(closes, 1);
        QCOMPARE(primed, QByteArray(primed.size(), '\0'));
        mismatch = false;
        QVERIFY(player.play(measurementId, measurementPointId, clipId, "headphones", {1}, -24.0, true));
        QVERIFY(!player.play(measurementId, measurementPointId, clipId, "headphones", {1}, -24.0, true));
        QCOMPARE(player.state(), QString("preparing"));
        QTRY_COMPARE_WITH_TIMEOUT(player.state(), QString("playing"), 10000);
        QVERIFY(endpointOutput);
        QCOMPARE(primed, QByteArray(primed.size(), '\0'));
        QFile sourceAudio(pointDirectory.filePath(audioNames.first()));
        QVERIFY(sourceAudio.open(QIODevice::ReadOnly));
        QVERIFY(sourceAudio.seek(WavFile::Float32MonoHeaderBytes));
        const auto sourceBytes = sourceAudio.read(64 * sizeof(float));
        sourceAudio.close();
        QCOMPARE(sourceBytes.size(), qsizetype(64 * sizeof(float)));
        QVERIFY(sourceAudio.open(QIODevice::ReadWrite));
        QVERIFY(sourceAudio.seek(WavFile::Float32MonoHeaderBytes));
        QCOMPARE(sourceAudio.write("xxxx", 4), qint64(4));
        sourceAudio.close();
        const auto rendered = endpointOutput->read(64 * 3 * sizeof(float));
        QCOMPARE(rendered.size(), qsizetype(64 * 3 * sizeof(float)));
        QVERIFY(sourceAudio.open(QIODevice::ReadWrite));
        QVERIFY(sourceAudio.seek(WavFile::Float32MonoHeaderBytes));
        QCOMPARE(sourceAudio.write(sourceBytes.constData(), 4), qint64(4));
        sourceAudio.close();
        const auto gain = float(std::pow(10.0, -24.0 / 20.0));
        for (int index = 0; index < 64; ++index) {
            const auto bits = qFromLittleEndian<quint32>(sourceBytes.constData() + index * sizeof(float));
            float source = 0, left = 0, right = 0, unused = 0;
            std::memcpy(&source, &bits, sizeof(source));
            std::memcpy(&left, rendered.constData() + (3 * index) * sizeof(float), sizeof(left));
            std::memcpy(&right, rendered.constData() + (3 * index + 1) * sizeof(float), sizeof(right));
            std::memcpy(&unused, rendered.constData() + (3 * index + 2) * sizeof(float), sizeof(unused));
            QCOMPARE(left, 0.0f);
            QCOMPARE(unused, 0.0f);
            QVERIFY(std::abs(right - std::clamp(source, -1.0f, 1.0f) * gain) < 1e-6f);
        }
        if (sampleFrames > 65536) {
            QVERIFY(sourceAudio.open(QIODevice::ReadOnly));
            QVERIFY(sourceAudio.seek(WavFile::Float32MonoHeaderBytes + 64 * sizeof(float)));
            int remaining = sampleFrames - 64;
            while (remaining > 0) {
                const auto frames = std::min(remaining, 256);
                const auto input = sourceAudio.read(frames * sizeof(float));
                const auto outputBytes = endpointOutput->read(frames * 3 * sizeof(float));
                QCOMPARE(input.size(), qsizetype(frames * sizeof(float)));
                QCOMPARE(outputBytes.size(), qsizetype(frames * 3 * sizeof(float)));
                for (int index = 0; index < frames; ++index) {
                    const auto bits = qFromLittleEndian<quint32>(input.constData() + index * sizeof(float));
                    float source = 0, right = 0;
                    std::memcpy(&source, &bits, sizeof(source));
                    std::memcpy(&right, outputBytes.constData() + (3 * index + 1) * sizeof(float), sizeof(right));
                    QVERIFY(std::abs(right - std::clamp(source, -1.0f, 1.0f) * gain) < 1e-6f);
                }
                remaining -= frames;
                QTest::qWait(2);
            }
            sourceAudio.close();
            for (int index = 0; index < 40 && endpointOutput; ++index) {
                const auto tail = endpointOutput->read(256 * 3 * sizeof(float));
                QCOMPARE(tail, QByteArray(tail.size(), '\0'));
                QTest::qWait(2);
            }
            QTRY_COMPARE(player.state(), QString("idle"));
        } else {
            QVERIFY(output);
            output->setSampleRate(16000);
            const auto muted = endpointOutput->read(16 * 3 * sizeof(float));
            QCOMPARE(muted, QByteArray(muted.size(), '\0'));
            QTRY_COMPARE(player.state(), QString("error"));
            QVERIFY(player.lastError().contains("sample rate changed"));
        }
        QCOMPARE(closes, 2);
        QVERIFY(player.play(measurementId, measurementPointId, clipId, "headphones", {0, 1}, -24.0, true));
        player.stop();
        QCOMPARE(player.state(), QString("stopping"));
        QTRY_COMPARE_WITH_TIMEOUT(player.state(), QString("idle"), 10000);
        QCOMPARE(opens, 2);
        QVERIFY(player.play(measurementId, measurementPointId, clipId, "headphones", {1}, -24.0, true));
        QTRY_COMPARE_WITH_TIMEOUT(player.state(), QString("playing"), 10000);
        deviceKey = "different-device";
        player.refreshOutputDevices();
        QCOMPARE(player.state(), QString("error"));
        QVERIFY(player.lastError().contains("device changed"));
        deviceKey = "stable-uid";
        if (sampleFrames > 65536) {
            QVERIFY(player.play(measurementId, measurementPointId, clipId, "headphones", {1}, -24.0, true));
            QTRY_COMPARE_WITH_TIMEOUT(player.state(), QString("playing"), 10000);
            const auto oversizedRead = endpointOutput->read(qint64(sampleFrames + 1) * 3 * sizeof(float));
            QCOMPARE(oversizedRead.size(), qsizetype(sampleFrames + 1) * 3 * qsizetype(sizeof(float)));
            QVERIFY(oversizedRead.endsWith(QByteArray(3 * sizeof(float), '\0')));
            QTRY_COMPARE_WITH_TIMEOUT(player.state(), QString("error"), 10000);
            QVERIFY(player.lastError().contains("buffered reader"));
        }
        QVERIFY(!workspace.recordOperatorAnnotation(measurementId, measurementPointId, QString::number(sampleFrames + 1),
                                                     "Operator", "", "Too late"));
        QVERIFY(workspace.lastError().contains("outside"));
        QVERIFY(!workspace.recordOperatorAnnotation(measurementId, measurementPointId, QString::number(sampleFrames),
                                                     "", "", "No author"));
        QVERIFY(workspace.recordOperatorAnnotation(measurementId, measurementPointId, QString::number(sampleFrames),
                                                    "Operator", "", "End note"));
        QCOMPARE(annotationChanges.size(), 2);
        QVERIFY(workspace.reload());
        notes = workspace.operatorAnnotations(measurementId, 0, 1);
        QCOMPARE(notes.value("annotations").toList().size(), 1);
        QVERIFY(notes.value("hasMore").toBool());
        notes = workspace.operatorAnnotations(measurementId, 1, 1);
        QCOMPARE(notes.value("annotations").toList().size(), 1);
        QCOMPARE(notes.value("annotations").toList().first().toMap().value("text").toString(), "End note");
        QVERIFY(!notes.value("hasMore").toBool());
        if (sampleFrames == 8000 && requestedRate == 8000) {
            player.stop();
            const auto priorOpens = opens;
             TestWorkerServer viewWorker;
             QVERIFY(viewWorker.start());
             QTRY_COMPARE_WITH_TIMEOUT(viewWorker.client.connectionState(), QString("ready"), 10000);
            provideTestQmlServices();
            QQmlEngine engine;
            qmlservices::provide(&workspace);
            qmlservices::provide(&viewWorker.client);
            qmlservices::provide(&player);
            provideTestAppearance(false);
            qmlservices::provide(&m_noSources);
            QList<QQmlError> warnings;
            connect(&engine, &QQmlEngine::warnings, this,
                [&](const QList<QQmlError> &errors) { warnings.append(errors); });
            QQmlComponent component(&engine, "OpenForkMeasure.Measurements", "MeasurementsWindow");
            std::unique_ptr<QObject> root(component.createWithInitialProperties({{"selectedMeasurementId", measurementId}}));
            QVERIFY2(root, qPrintable(component.errorString()));
            auto *window = qobject_cast<QQuickWindow *>(root.get());
            QVERIFY(window);
            window->resize(720, 760);
            window->show();
            auto *review = root->findChild<QObject *>("eventReview");
            auto *dashboard = root->findChild<QObject *>("measurementDashboard");
            QVERIFY(review && dashboard);
            QTRY_COMPARE_WITH_TIMEOUT(review->property("clips").toList().size(), 1, 10000);
            QTRY_COMPARE(review->property("markers").toList().size(), 3);
            QTRY_COMPARE(dashboard->property("eventMarkers").toList().size(), 3);
            QCOMPARE(opens, priorOpens);
            QVERIFY(root->setProperty("page", "summary"));
            auto *openHistory = findVisual(window->contentItem(), "measurementRecording", true);
            QVERIFY(openHistory);
            QCOMPARE(openHistory->property("text").toString(), QString("Open History"));
            QVERIFY(QMetaObject::invokeMethod(openHistory, "clicked"));
            QTRY_COMPARE(root->property("page").toString(), QString("history"));
            auto *eventsTab = qobject_cast<QQuickItem *>(findVisual(window->contentItem(), "measurementPage_events", true));
            auto *historyTab = qobject_cast<QQuickItem *>(findVisual(window->contentItem(), "measurementPage_history", true));
            QVERIFY(eventsTab && historyTab);
            eventsTab->forceActiveFocus();
            QTRY_VERIFY(eventsTab->hasActiveFocus());
            QTest::keyClick(window, Qt::Key_Space);
            QTRY_COMPARE(root->property("page").toString(), QString("events"));
            historyTab->forceActiveFocus();
            QTRY_VERIFY(historyTab->hasActiveFocus());
            QTest::keyClick(window, Qt::Key_Space);
            QTRY_COMPARE(root->property("page").toString(), QString("history"));
            QVariant unsafePosition;
            QVERIFY(QMetaObject::invokeMethod(review, "positionSeconds", Q_RETURN_ARG(QVariant, unsafePosition),
                Q_ARG(QVariant, QString("9007199254740993")), Q_ARG(QVariant, 8000)));
            QVERIFY(!unsafePosition.isValid() || unsafePosition.isNull());

            auto *timeline = qobject_cast<QQuickItem *>(findVisual(window->contentItem(), "measurementTimeline", true));
            QVERIFY(timeline);
            auto *timelineAccessible = QAccessible::queryAccessibleInterface(timeline);
            QVERIFY(timelineAccessible);
            QCOMPARE(timelineAccessible->role(), QAccessible::Graphic);
            QVERIFY(timelineAccessible->text(QAccessible::Name).contains("interval levels"));
            QQuickItem *markerItem = nullptr;
            QTRY_VERIFY((markerItem = qobject_cast<QQuickItem *>(
                findVisual(window->contentItem(), "measurementEventMarker", true))) && markerItem->isVisible());
            auto *dashboardScroll = root->findChild<QObject *>("dashboardScroll");
            QVERIFY(dashboardScroll);
            auto *dashboardContent = dashboardScroll->property("contentItem").value<QQuickItem *>();
            QVERIFY(dashboardContent);
            dashboardContent->setProperty("contentY", std::max(0.0,
                markerItem->mapToItem(dashboardContent->property("contentItem").value<QQuickItem *>(),
                                      QPointF(0, markerItem->height() / 2)).y() - 150));
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                markerItem->mapToScene(QPointF(markerItem->width() / 2, markerItem->height() / 2)).toPoint());
            QTRY_COMPARE(root->property("page").toString(), QString("events"));
            QTRY_COMPARE(review->property("selectedClipId").toString(), clipId);
            QTRY_COMPARE_WITH_TIMEOUT(review->property("verifiedClip").toMap().value("integrity").toString(),
                                      QString("verified"), 10000);
            auto *integrity = findVisual(window->contentItem(), "eventClipIntegrity_" + clipId, true);
            QVERIFY(integrity);
            QVERIFY(integrity->property("text").toString().contains("Audio verified"));
            auto *inspect = findVisual(window->contentItem(), "inspectEvent_" + clipId, true);
            QVERIFY(inspect);
            auto *inspectAccessible = QAccessible::queryAccessibleInterface(inspect);
            QVERIFY(inspectAccessible);
            QVERIFY(inspectAccessible->text(QAccessible::Name).contains("Inspect event at"));
            QCOMPARE(opens, priorOpens);
            const auto screenshots = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
            if (!screenshots.isEmpty()) {
                for (const bool dark : {false, true}) {
                    provideTestAppearance(dark);
                    QTest::qWait(200);
                    QVERIFY(window->grabWindow().save(QDir(screenshots).filePath(
                        QString("measurement-events-%1.png").arg(dark ? "dark" : "light"))));
                }
            }

            const auto find = [&](const char *name) { return findVisual(window->contentItem(), name, true); };
            auto *outputChoice = find("eventAudioOutput");
            auto *firstChannel = find("eventAudioFirstChannel");
            auto *secondChannel = find("eventAudioSecondChannel");
            auto *headphoneConfirmation = find("confirmEventHeadphones");
            auto *play = find("playEventAudio");
            QVERIFY(outputChoice && firstChannel && secondChannel && headphoneConfirmation && play);
            QVERIFY(!play->property("enabled").toBool());
            QVERIFY(outputChoice->setProperty("currentIndex", 0));
            QVERIFY(QMetaObject::invokeMethod(outputChoice, "activated", Q_ARG(int, 0)));
            QCOMPARE(firstChannel->property("count").toInt(), 3);
            QCOMPARE(secondChannel->property("count").toInt(), 4);
            QVERIFY(firstChannel->setProperty("currentIndex", 1));
            QVERIFY(QMetaObject::invokeMethod(firstChannel, "activated", Q_ARG(int, 1)));
            QVERIFY(secondChannel->setProperty("currentIndex", 2));
            QVERIFY(QMetaObject::invokeMethod(secondChannel, "activated", Q_ARG(int, 2)));
            QVERIFY(headphoneConfirmation->setProperty("checked", true));
            QVERIFY(!play->property("enabled").toBool());
            QVERIFY(secondChannel->setProperty("currentIndex", 1));
            QVERIFY(QMetaObject::invokeMethod(secondChannel, "activated", Q_ARG(int, 1)));
            QVERIFY(!headphoneConfirmation->property("checked").toBool());
            QVERIFY(!play->property("enabled").toBool());
            QVERIFY(headphoneConfirmation->setProperty("checked", true));
            QTRY_VERIFY(play->property("enabled").toBool());
            QVERIFY(QMetaObject::invokeMethod(play, "clicked"));
            QTRY_COMPARE_WITH_TIMEOUT(player.state(), QString("playing"), 10000);
            QCOMPARE(opens, priorOpens + 1);
            QVERIFY(root->setProperty("page", "overview"));
            auto *globalStop = find("stopEventAudioGlobal");
            QVERIFY(globalStop);
            QVERIFY(QMetaObject::invokeMethod(globalStop, "clicked"));
            QCOMPARE(player.state(), QString("idle"));
            QVERIFY(viewWorker.stoppedId.isEmpty());

            QVERIFY(root->setProperty("page", "events"));
            auto *frameInput = find("eventNoteFrame");
            auto *authorInput = find("eventNoteAuthor");
            auto *noteInput = find("eventNoteText");
            auto *saveNote = find("saveEventNote");
            QVERIFY(frameInput && authorInput && noteInput && saveNote);
            QVERIFY(frameInput->setProperty("text", "4000"));
            QVERIFY(!saveNote->property("enabled").toBool());
            QVERIFY(frameInput->setProperty("text", "0:01"));
            QVERIFY(authorInput->setProperty("text", "UI operator"));
            QVERIFY(noteInput->setProperty("text", "Human observation"));
            QTRY_VERIFY(saveNote->property("enabled").toBool());
            if (!screenshots.isEmpty()) {
                auto *frameItem = qobject_cast<QQuickItem *>(frameInput);
                for (auto *ancestor = frameItem->parentItem(); ancestor; ancestor = ancestor->parentItem()) {
                    if (ancestor->inherits("QQuickFlickable")) {
                        const auto y = frameItem->mapToItem(ancestor->property("contentItem").value<QQuickItem *>(),
                                                            QPointF()).y();
                        ancestor->setProperty("contentY", qMax(0.0, y - 120));
                        break;
                    }
                }
                QTest::qWait(200);
                QVERIFY(window->grabWindow().save(QDir(screenshots).filePath("measurement-event-note.png")));
            }
            QVERIFY(QMetaObject::invokeMethod(saveNote, "clicked"));
            QTRY_COMPARE(workspace.operatorAnnotations(measurementId).value("annotations").toList().size(), 3);
            QTRY_COMPARE(review->property("markers").toList().size(), 4);
            const auto savedNote = workspace.operatorAnnotations(measurementId).value("annotations").toList().last().toMap();
            QCOMPARE(savedNote.value("kind").toString(), QString("operator-assessment"));
            QCOMPARE(savedNote.value("text").toString(), QString("Human observation"));
            QCOMPARE(savedNote.value("sampleFrame").toString(),
                     QString::number(review->property("noteSampleRate").toInt()));

            auto *selection = findVisual(window->contentItem(), "exportEvent_" + clipId, true);
            QVERIFY(selection && selection->property("enabled").toBool());
            QVERIFY(selection->setProperty("checked", true));
            QVERIFY(QMetaObject::invokeMethod(selection, "clicked"));
            QCOMPARE(review->property("selectedClips").toList().size(), 1);
            auto *exportSelected = find("exportSelectedEventAudio");
            QVERIFY(exportSelected);
            QVERIFY(QMetaObject::invokeMethod(exportSelected, "clicked"));
            auto *reportDialog = root->findChild<QObject *>("eventExportSheet");
            QVERIFY(reportDialog);
            QTRY_VERIFY(reportDialog->property("visible").toBool());
            QCOMPARE(reportDialog->property("mode").toString(), QString("events"));
            QCOMPARE(reportDialog->property("title").toString(), QString("Export Event Audio"));
            QVERIFY(!reportDialog->findChild<QObject *>("measurementReportLanguage")->property("visible").toBool());
            QVERIFY(!reportDialog->findChild<QObject *>("includeAllEventAudio")->property("visible").toBool());
            // The layout choice belongs to reports: events mode never shows it, even with several layouts.
            QVERIFY(!reportDialog->findChild<QObject *>("measurementReportLayout")->property("visible").toBool());
            const auto shortLayoutId = workspace.saveReportLayout(shortReportLayout());
            QVERIFY2(!shortLayoutId.isEmpty(), qPrintable(workspace.lastError()));
            QCOMPARE(workspace.reportLayouts().size(), 2);
            QVERIFY(!reportDialog->findChild<QObject *>("measurementReportLayout")->property("visible").toBool());
            auto *exportButton = reportDialog->findChild<QObject *>("exportStart");
            QVERIFY(exportButton);
            QCOMPARE(exportButton->property("text").toString(), QString("Export Event Audio"));
            QVERIFY(!exportButton->property("enabled").toBool());
            QVERIFY(reportDialog->setProperty("destination", QUrl::fromLocalFile(directory.path())));
            QVERIFY(exportButton->property("enabled").toBool());
            QVERIFY(QMetaObject::invokeMethod(exportButton, "clicked"));
            QVERIFY(!reportDialog->property("pendingRequestId").toString().isEmpty());
            QVERIFY(reportDialog->property("exporting").toBool());
            QTRY_VERIFY_WITH_TIMEOUT(!reportDialog->property("exportResult").toMap().isEmpty(), 10000);
            QVERIFY(reportDialog->property("pendingRequestId").toString().isEmpty());
            const auto eventsResult = reportDialog->property("exportResult").toMap();
            QCOMPARE(eventsResult.value("kind").toString(), QString("event-audio"));
            QCOMPARE(eventsResult.value("clipCount").toInt(), 1);
            QVERIFY(!eventsResult.contains("pdf"));
            QCOMPARE(reportDialog->findChild<QObject *>("measurementReportResult")->property("text").toString(),
                     QString("Event audio exported"));
            QCOMPARE(reportDialog->findChild<QObject *>("measurementReportFileName")->property("text").toString(),
                     QFileInfo(eventsResult.value("directory").toUrl().toLocalFile()).fileName());
            QVERIFY(QFileInfo::exists(QDir(eventsResult.value("directory").toUrl().toLocalFile())
                                          .filePath("manifest.json")));
            QVERIFY(QMetaObject::invokeMethod(reportDialog, "close"));
            QTRY_VERIFY(!reportDialog->property("visible").toBool());

            // The Summary entry exports the report and can add every event clip of the recording.
            QVERIFY(root->setProperty("page", "summary"));
            auto *prepareReport = find("prepareReport");
            QVERIFY(prepareReport);
            QVERIFY(QMetaObject::invokeMethod(prepareReport, "clicked"));
            QObject *summaryDialog = nullptr;
            QTRY_VERIFY([&]() {
                for (auto *candidate : root->findChildren<QObject *>("exportSheet")) {
                    if (candidate->property("visible").toBool())
                        summaryDialog = candidate;
                }
                return summaryDialog != nullptr;
            }());
            QCOMPARE(summaryDialog->property("mode").toString(), QString("report"));
            QCOMPARE(summaryDialog->property("eventClipCount").toInt(), 1);
            QVERIFY(summaryDialog->property("eventClipError").toString().isEmpty());
            auto *includeAll = summaryDialog->findChild<QObject *>("includeAllEventAudio");
            auto *summaryExport = summaryDialog->findChild<QObject *>("exportStart");
            QVERIFY(includeAll && summaryExport);
            QVERIFY(includeAll->property("visible").toBool());
            QVERIFY(!includeAll->property("checked").toBool());
            QVERIFY(summaryDialog->findChild<QObject *>("measurementReportLanguage")->property("visible").toBool());
            auto *layoutChoice = summaryDialog->findChild<QObject *>("measurementReportLayout");
            QVERIFY(layoutChoice && layoutChoice->property("visible").toBool());
            QCOMPARE(layoutChoice->property("count").toInt(), 2);
            QCOMPARE(summaryDialog->property("reportLayoutId").toString(), QString("default"));
            QCOMPARE(summaryExport->property("text").toString(), QString("Export Report"));
            QVERIFY(includeAll->setProperty("checked", true));
            QVERIFY(summaryDialog->setProperty("destination", QUrl::fromLocalFile(directory.path())));
            QVERIFY(QMetaObject::invokeMethod(summaryExport, "clicked"));
            QTRY_VERIFY_WITH_TIMEOUT(!summaryDialog->property("exportResult").toMap().isEmpty(), 20000);
            const auto summaryResult = summaryDialog->property("exportResult").toMap();
            QCOMPARE(summaryResult.value("kind").toString(), QString("report"));
            QVERIFY(summaryResult.value("eventAudioIncluded").toBool());
            QCOMPARE(summaryResult.value("clipCount").toInt(), 1);
            QVERIFY(QMetaObject::invokeMethod(summaryDialog, "close"));
            QTRY_VERIFY(!summaryDialog->property("visible").toBool());
            QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
            inspections.clear();
        }
        const auto destination = QUrl::fromLocalFile(directory.path());
        const auto standardReport = workspace.exportRecordedReport(measurementId, destination, "en");
        QVERIFY2(!standardReport.isEmpty(), qPrintable(workspace.lastError()));
        QVERIFY(!standardReport.value("eventAudioIncluded").toBool());
        const auto standardDirectory = standardReport.value("directory").toUrl().toLocalFile();
        QVERIFY(!QFileInfo::exists(QDir(standardDirectory).filePath("event-audio")));
        QFile standardManifest(QDir(standardDirectory).filePath("manifest.json"));
        QVERIFY(standardManifest.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(standardManifest.readAll()).object().value("files").toArray().size(), 2);
        const QVariantList selection{QVariantMap{{"measurementPointId", measurementPointId}, {"clipId", clipId}}};
        QVERIFY(workspace.exportReportAsync(
            measurementId, destination, "en", true, {selection.first(), selection.first()}).isEmpty());
        QVERIFY(workspace.exportReportAsync(measurementId, destination, "en", false, selection).isEmpty());
        QSignalSpy exports(&workspace, &workspace::Workspace::reportExportFinished);
        const auto exportId = workspace.exportReportAsync(measurementId, destination, "en", true, selection);
        QVERIFY2(!exportId.isEmpty(), qPrintable(workspace.lastError()));
        QVERIFY(workspace.exportReportAsync(measurementId, destination, "en", true, selection).isEmpty());
        QVERIFY(workspace.lastError().contains("already running"));
        QTRY_COMPARE_WITH_TIMEOUT(exports.size(), 1, 10000);
        const auto exported = exports.takeFirst();
        QCOMPARE(exported.at(0).toString(), exportId);
        const auto audioReport = exported.at(1).toMap();
        QVERIFY2(audioReport.value("error").toString().isEmpty(), qPrintable(audioReport.value("error").toString()));
        QVERIFY(audioReport.value("eventAudioIncluded").toBool());
        const auto audioDirectory = audioReport.value("directory").toUrl().toLocalFile();
        QFile audioManifest(QDir(audioDirectory).filePath("manifest.json"));
        QVERIFY(audioManifest.open(QIODevice::ReadOnly));
        const auto exportedFiles = QJsonDocument::fromJson(audioManifest.readAll()).object().value("files").toArray();
        QCOMPARE(exportedFiles.size(), 4);
        for (const auto &entry : exportedFiles) {
            const auto file = entry.toObject();
            QFile content(QDir(audioDirectory).filePath(file.value("path").toString()));
            QVERIFY(content.open(QIODevice::ReadOnly));
            const auto bytes = content.readAll();
            QCOMPARE(QString::number(bytes.size()), file.value("bytes").toString());
            QCOMPARE(QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()),
                     file.value("sha256").toString());
        }
        QFile exportedSnapshot(exportedreport::snapshotPath(audioDirectory));
#ifndef Q_OS_WIN
        QCOMPARE(exportedreport::firstUnexpectedMode(audioDirectory), QString());
        QVERIFY(QFileInfo(audioDirectory).dir().exists());
#endif
        QVERIFY(exportedSnapshot.open(QIODevice::ReadOnly));
        const auto reportSnapshot = QJsonDocument::fromJson(exportedSnapshot.readAll()).object();
        QVERIFY(reportSnapshot.value("eventAudioIncluded").toBool());
        QCOMPARE(reportSnapshot.value("exportedEventClips").toArray().first().toObject().value("integrity").toString(),
                 "verified-copy");
        bool noteInJournal = false;
        for (const auto &entry : reportSnapshot.value("journal").toArray()) {
            const auto event = entry.toObject();
            if (event.value("kind") == "operator-annotation-recorded" &&
                event.value("payload").toObject().value("text") == "Applause was audible.")
                noteInJournal = event.value("payload").toObject().value("kind") == "operator-assessment";
        }
        QVERIFY(noteInJournal);
        QVERIFY(workspace.inspectEventAudioAsync(measurementId, measurementPointId, {}, 0, 101).isEmpty());
        QVERIFY(!workspace.lastError().isEmpty());
        const auto firstPage = workspace.inspectEventAudioAsync(measurementId, measurementPointId, {}, 0, 1);
        const auto secondPage = workspace.inspectEventAudioAsync(measurementId, measurementPointId, {}, 1, 1);
        QVERIFY(!firstPage.isEmpty());
        QVERIFY(!secondPage.isEmpty());
        QVERIFY(workspace.inspectEventAudioAsync(measurementId, measurementPointId).isEmpty());
        QVERIFY(workspace.lastError().contains("busy"));
        QTRY_COMPARE_WITH_TIMEOUT(inspections.size(), 2, 10000);
        QHash<QString, QVariantMap> pages;
        while (!inspections.isEmpty()) {
            const auto response = inspections.takeFirst();
            pages.insert(response.at(0).toString(), response.at(1).toMap());
        }
        QCOMPARE(pages.value(firstPage).value("clips").toList().size(), 1);
        QCOMPARE(pages.value(secondPage).value("clips").toList().size(), 0);
        QCOMPARE(pages.value(secondPage).value("total").toInt(), 1);
        const auto profile = QJsonObject::fromVariantMap(preparation.value("profile").toMap());
        const storage::EventAudioIdentity identity{QUuid(measurementId), QUuid(measurementPointId), QUuid(sourceId),
                                          quint32(0), quint32(8000),
                                          request.value("points").toList().first().toMap().value("pascalsPerFullScale").toDouble(),
                                          storage::EventAudioArchive::profileDigest(profile)};
        QVector<storage::EventAudioEvidence> clips;
        QString error;
        const auto pointPath = QFileInfo(QDir(root).filePath(measurementPointId)).canonicalFilePath();
        QVERIFY2(storage::EventAudioArchive::inspect(pointPath, identity, clips, error), qPrintable(error));
        QCOMPARE(clips.size(), 1);
        QCOMPARE(clips.first().integrity, "verified");
        QVector<storage::EventAudioEvidence> exportedEvents;
        QVERIFY2(storage::EventAudioArchive::inspect(QDir(audioDirectory).filePath("event-audio/" + measurementPointId),
                                            identity, exportedEvents, error), qPrintable(error));
        QCOMPARE(exportedEvents.size(), 1);
        QCOMPARE(exportedEvents.first().integrity, "verified");
        const auto completedReports = exportedreport::folders(directory.path()).size();
        const auto connectionName = "report-rollback-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
        {
            auto connection = QSqlDatabase::addDatabase("QSQLITE", connectionName);
            connection.setDatabaseName(directory.filePath("workspace.sqlite"));
            QVERIFY(connection.open());
            QSqlQuery query(connection);
            QVERIFY(query.exec("CREATE TRIGGER prevent_report_export BEFORE INSERT ON events "
                               "WHEN NEW.kind='measurement-report-exported' "
                               "BEGIN SELECT RAISE(ABORT,'test report rollback'); END"));
            const auto rollbackId = workspace.exportReportAsync(
                measurementId, destination, "en", true, selection);
            QVERIFY(!rollbackId.isEmpty());
            QTRY_COMPARE_WITH_TIMEOUT(exports.size(), 1, 10000);
            const auto rolledBack = exports.takeFirst();
            QCOMPARE(rolledBack.at(0).toString(), rollbackId);
            QVERIFY(rolledBack.at(1).toMap().value("error").toString().contains("rolled back"));
            QCOMPARE(exportedreport::folders(directory.path()).size(), completedReports);
            QTRY_VERIFY_WITH_TIMEOUT(QDir(directory.path()).entryList(
                {".ofm-report-*"}, QDir::Dirs | QDir::Hidden).isEmpty(), 10000);
            QVERIFY(query.exec("DROP TRIGGER prevent_report_export"));
            connection.close();
        }
        QSqlDatabase::removeDatabase(connectionName);
        QFile audio(clips.first().audioPath);
        QVERIFY(audio.open(QIODevice::ReadWrite));
        QVERIFY(audio.seek(44));
        const auto originalSample = audio.read(4);
        QCOMPARE(originalSample.size(), 4);
        QVERIFY(audio.seek(44));
        QCOMPARE(audio.write("xxxx", 4), qint64(4));
        audio.close();
        const auto outputOpens = opens;
        QVERIFY(player.play(measurementId, measurementPointId, clipId, "headphones", {1}, -24.0, true));
        QTRY_COMPARE_WITH_TIMEOUT(player.state(), QString("error"), 10000);
        QVERIFY(player.lastError().contains("SHA-256"));
        QCOMPARE(opens, outputOpens);
        const auto damagedAudio = workspace.inspectEventAudioAsync(measurementId, measurementPointId, clipId);
        QVERIFY(!damagedAudio.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(inspections.size(), 1, 10000);
        result = inspections.takeFirst();
        QVERIFY(result.at(1).toMap().value("error").toString().contains("SHA-256"));
        const auto failedExportId = workspace.exportReportAsync(
            measurementId, destination, "en", true, selection);
        QVERIFY(!failedExportId.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(exports.size(), 1, 10000);
        const auto failedExport = exports.takeFirst();
        QCOMPARE(failedExport.at(0).toString(), failedExportId);
        QVERIFY(failedExport.at(1).toMap().value("error").toString().contains("SHA-256"));
        QCOMPARE(exportedreport::folders(directory.path()).size(), completedReports);
        QTRY_VERIFY_WITH_TIMEOUT(QDir(directory.path()).entryList(
            {".ofm-report-*"}, QDir::Dirs | QDir::Hidden).isEmpty(), 10000);
        QVERIFY2(storage::EventAudioArchive::inspect(QDir(audioDirectory).filePath("event-audio/" + measurementPointId),
                                            identity, exportedEvents, error), qPrintable(error));
        QCOMPARE(exportedEvents.first().integrity, "verified");
        QVERIFY(audio.open(QIODevice::ReadWrite));
        QVERIFY(audio.seek(44));
        QCOMPARE(audio.write(originalSample), qint64(originalSample.size()));
        audio.close();
        QVERIFY(metadata.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(metadata.write(original + "\n"), qint64(original.size() + 1));
        metadata.close();
        const auto changedMetadata = workspace.inspectEventAudioAsync(measurementId, measurementPointId);
        QVERIFY(!changedMetadata.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(inspections.size(), 1, 10000);
        result = inspections.takeFirst();
        QVERIFY(result.at(1).toMap().value("error").toString().contains("metadata changed"));
        QVERIFY(!workspace.deleteMeasurement(measurementId));
        QVERIFY(workspace.lastError().contains("metadata changed"));
        QVERIFY(QFileInfo::exists(clips.first().audioPath));
        QVERIFY(metadata.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(metadata.write(original), qint64(original.size()));
        metadata.close();
        QVERIFY2(workspace.deleteMeasurement(measurementId), qPrintable(workspace.lastError()));
        QVERIFY(!QFileInfo::exists(clips.first().metadataPath));
        QVERIFY(!QFileInfo::exists(clips.first().audioPath));
    }

    void eventAudioExportContainsOnlyTheSelectedClips()
    {
        QTemporaryDir directory;
        const auto databasePath = directory.filePath("workspace.sqlite");
        workspace::Workspace workspace(databasePath);
        RecordedEventFixture fixture;
        recordEventFixture(workspace, directory.path(), fixture);
        if (QTest::currentTestFailed())
            return;
        const auto target = QDir(directory.path()).filePath("out");
        QVERIFY(QDir().mkpath(target));
        const auto targetUrl = QUrl::fromLocalFile(target);
        const QVariantMap clip{{"measurementPointId", fixture.measurementPointId}, {"clipId", fixture.clipId}};
        const auto otherId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        QVariantList tooMany;
        for (int index = 0; index < 4097; ++index)
            tooMany.append(clip);
        const QList<QVariantList> invalid{
            {}, {clip, clip}, {QVariantMap{{"measurementPointId", fixture.measurementPointId}, {"clipId", otherId}}},
            {QVariantMap{{"measurementPointId", otherId}, {"clipId", fixture.clipId}}},
            {QVariantMap{{"measurementPointId", fixture.measurementPointId}, {"clipId", "not-an-id"}}}, tooMany};
        for (const auto &selection : invalid) {
            QVERIFY(workspace.exportEventAudioAsync(fixture.measurementId, targetUrl, selection).isEmpty());
            QVERIFY(!workspace.lastError().isEmpty());
        }
        QVERIFY(workspace.lastError().contains("1-4096"));
        QVERIFY(workspace.exportEventAudioAsync(otherId, targetUrl, {clip}).isEmpty());
        QVERIFY(workspace.exportEventAudioAsync(fixture.measurementId, QUrl::fromLocalFile(target + "/missing"), {clip})
                    .isEmpty());
        QVERIFY(QDir(target).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty());

        QSignalSpy finished(&workspace, &workspace::Workspace::reportExportFinished);
        const auto requestId = workspace.exportEventAudioAsync(fixture.measurementId, targetUrl, {clip});
        QVERIFY2(!requestId.isEmpty(), qPrintable(workspace.lastError()));
        QVERIFY(workspace.exportEventAudioAsync(fixture.measurementId, targetUrl, {clip}).isEmpty());
        QVERIFY(workspace.lastError().contains("already running"));
        QVERIFY(workspace.exportReportAsync(fixture.measurementId, targetUrl, "en", true).isEmpty());
        QVERIFY(workspace.lastError().contains("already running"));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 20000);
        QCOMPARE(finished.first().at(0).toString(), requestId);
        const auto result = finished.takeFirst().at(1).toMap();
        QVERIFY2(result.value("error").toString().isEmpty(), qPrintable(result.value("error").toString()));
        QCOMPARE(result.value("kind").toString(), QString("event-audio"));
        QCOMPARE(result.value("clipCount").toInt(), 1);
        for (const auto *key : {"reportId", "pdf", "snapshot", "snapshotSha256", "pages"})
            QVERIFY(!result.contains(key));
        const auto folder = result.value("directory").toUrl().toLocalFile();
        QVERIFY(QFileInfo(folder).fileName().endsWith("Z_events"));
        QVERIFY(QFileInfo(folder).fileName().startsWith("Stage_Show_"));
        QCOMPARE(QDir(folder).entryList(QDir::Files | QDir::Hidden, QDir::Name), QStringList({"manifest.json"}));
        QCOMPARE(QDir(folder).entryList(QDir::Dirs | QDir::NoDotAndDotDot), QStringList({"event-audio"}));
        const auto manifest = readJsonFile(QDir(folder).filePath("manifest.json"));
        QCOMPARE(manifest.value("kind").toString(), QString("measurement-event-audio-bundle"));
        QCOMPARE(manifest.value("measurementId").toString(), fixture.measurementId);
        QVERIFY(!manifest.value("createdUtc").toString().isEmpty());
        QVERIFY(!manifest.value("signed").toBool());
        for (const auto *key : {"reportId", "snapshotSha256", "pdfPages"})
            QVERIFY(!manifest.contains(key));
        const auto prefix = "event-audio/" + fixture.measurementPointId + "/event-" + fixture.clipId;
        QStringList listed;
        for (const auto &file : manifest.value("files").toArray())
            listed.append(file.toObject().value("path").toString());
        QCOMPARE(listed, QStringList({prefix + ".ofmea", prefix + ".wav"}));
        verifyManifestFiles(folder, manifest.value("files").toArray());
        const auto exported = manifest.value("eventClips").toArray();
        QCOMPARE(exported.size(), 1);
        QCOMPARE(exported.first().toObject().value("clipId").toString(), fixture.clipId);
        QCOMPARE(exported.first().toObject().value("integrity").toString(), QString("verified-copy"));
#ifndef Q_OS_WIN
        QCOMPARE(exportedreport::firstUnexpectedMode(folder), QString());
#endif
        withWorkspaceDatabase(databasePath, [&](QSqlDatabase &database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("SELECT payload FROM events WHERE kind='measurement-event-audio-exported'"));
            QVERIFY(query.next());
            const auto payload = QJsonDocument::fromJson(query.value(0).toString().toUtf8()).object();
            QCOMPARE(payload.value("measurementId").toString(), fixture.measurementId);
            QCOMPARE(payload.value("manifest").toObject(), manifest);
            QVERIFY(!query.next());
        });
        QVERIFY(QDir(target).entryList({".ofm-report-*"}, QDir::Dirs | QDir::Hidden).isEmpty());

        // A second export takes the next free name and never overwrites the first; a report can follow.
        QVERIFY(!workspace.exportEventAudioAsync(fixture.measurementId, targetUrl, {clip}).isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 20000);
        const auto second = finished.takeFirst().at(1).toMap().value("directory").toUrl().toLocalFile();
        QVERIFY(second != folder);
        QCOMPARE(eventAudioFolders(target).size(), 2);
        QVERIFY(exportedreport::folders(target).isEmpty());
        QVERIFY(!workspace.exportReportAsync(fixture.measurementId, targetUrl, "en", true, {clip}).isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 20000);
        const auto report = finished.takeFirst().at(1).toMap();
        QVERIFY2(report.value("error").toString().isEmpty(), qPrintable(report.value("error").toString()));
        QCOMPARE(report.value("kind").toString(), QString("report"));
        QVERIFY(report.value("eventAudioIncluded").toBool());
        QCOMPARE(report.value("clipCount").toInt(), 1);
        const auto reportFolder = report.value("directory").toUrl().toLocalFile();
        const auto reportManifest = readJsonFile(QDir(reportFolder).filePath("manifest.json"));
        QCOMPARE(reportManifest.value("files").toArray().size(), 4);
        verifyManifestFiles(reportFolder, reportManifest.value("files").toArray());
        bool journaled = false;
        for (const auto &entry : readJsonFile(exportedreport::snapshotPath(reportFolder)).value("journal").toArray())
            journaled = journaled || entry.toObject().value("kind").toString() == "measurement-event-audio-exported";
        QVERIFY(journaled);
    }

    void eventAudioExportFailsWhenTheMeasurementChangesOrTheJournalFails()
    {
        QTemporaryDir directory;
        const auto databasePath = directory.filePath("workspace.sqlite");
        workspace::Workspace workspace(databasePath);
        RecordedEventFixture fixture;
        recordEventFixture(workspace, directory.path(), fixture);
        if (QTest::currentTestFailed())
            return;
        const auto target = QDir(directory.path()).filePath("out");
        QVERIFY(QDir().mkpath(target));
        const QVariantList selection{QVariantMap{{"measurementPointId", fixture.measurementPointId},
                                                 {"clipId", fixture.clipId}}};
        QSignalSpy finished(&workspace, &workspace::Workspace::reportExportFinished);
        QVERIFY(!workspace.exportEventAudioAsync(fixture.measurementId, QUrl::fromLocalFile(target), selection).isEmpty());
        QVERIFY(workspace.renameMeasurement(fixture.measurementId, "Renamed during export"));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 20000);
        QVERIFY(finished.takeFirst().at(1).toMap().value("error").toString().contains("changed during the event-audio export"));
        withWorkspaceDatabase(databasePath, [&](QSqlDatabase &database) {
            QSqlQuery query(database);
            QVERIFY(query.exec("CREATE TRIGGER prevent_event_audio_export BEFORE INSERT ON events "
                               "WHEN NEW.kind='measurement-event-audio-exported' "
                               "BEGIN SELECT RAISE(ABORT,'test event audio rollback'); END"));
            QVERIFY(!workspace.exportEventAudioAsync(fixture.measurementId, QUrl::fromLocalFile(target), selection)
                         .isEmpty());
            QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 20000);
            QVERIFY(finished.takeFirst().at(1).toMap().value("error").toString().contains("rolled back"));
            QVERIFY(query.exec("DROP TRIGGER prevent_event_audio_export"));
        });
        QVERIFY(QDir(target).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty());
    }

    void exportableEventClipsListAllClipsUpToTheLimit()
    {
        QTemporaryDir directory;
        const auto databasePath = directory.filePath("workspace.sqlite");
        workspace::Workspace workspace(databasePath);
        RecordedEventFixture fixture;
        recordEventFixture(workspace, directory.path(), fixture);
        if (QTest::currentTestFailed())
            return;
        const auto all = workspace.exportableEventClips(fixture.measurementId);
        QVERIFY(all.value("error").toString().isEmpty());
        QCOMPARE(all.value("count").toInt(), 1);
        QCOMPARE(all.value("clips").toList().first().toMap(),
                 (QVariantMap{{"measurementPointId", fixture.measurementPointId}, {"clipId", fixture.clipId}}));
        const auto unknown = workspace.exportableEventClips(QUuid::createUuid().toString(QUuid::WithoutBraces));
        QCOMPARE(unknown.value("count").toInt(), 0);
        QVERIFY(unknown.value("error").toString().isEmpty());
        // Pad the frozen inventory to the limit, then one clip beyond it.
        for (const int extra : {4095, 1}) {
            withWorkspaceDatabase(databasePath, [&](QSqlDatabase &database) {
                QSqlQuery query(database);
                QVERIFY(query.exec("SELECT sequence,payload FROM events WHERE kind='measurement-recording-imported'"));
                QVERIFY(query.next());
                const auto sequence = query.value(0).toLongLong();
                auto payload = QJsonDocument::fromJson(query.value(1).toString().toUtf8()).object();
                auto points = payload.value("points").toArray();
                auto point = points.first().toObject();
                auto eventAudio = point.value("eventAudio").toObject();
                auto clips = eventAudio.value("clips").toArray();
                const auto template_ = clips.first().toObject();
                for (int index = 0; index < extra; ++index) {
                    auto padded = template_;
                    padded["id"] = QUuid::createUuid().toString(QUuid::WithoutBraces);
                    clips.append(padded);
                }
                eventAudio["clips"] = clips;
                point["eventAudio"] = eventAudio;
                points[0] = point;
                payload["points"] = points;
                query.finish();
                query.prepare("UPDATE events SET payload=? WHERE sequence=?");
                query.addBindValue(QString::fromUtf8(QJsonDocument(payload).toJson(QJsonDocument::Compact)));
                query.addBindValue(sequence);
                QVERIFY(query.exec());
            });
            QVERIFY(workspace.reload());
            const auto padded = workspace.exportableEventClips(fixture.measurementId);
            if (extra == 4095) {
                QVERIFY2(padded.value("error").toString().isEmpty(), qPrintable(padded.value("error").toString()));
                QCOMPARE(padded.value("count").toInt(), 4096);
                QCOMPARE(padded.value("clips").toList().size(), 4096);
            } else {
                QCOMPARE(padded.value("count").toInt(), 4097);
                QVERIFY(padded.value("clips").toList().isEmpty());
                QVERIFY(padded.value("error").toString().contains("4096"));
            }
        }
    }

    void eventReviewRejectsStalePointResponses()
    {
        EventReviewWorkspace backend;
        provideTestQmlServices();
        QQmlEngine engine;
        provideTestAppearance(false);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this,
            [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        const QVariantList points{
            QVariantMap{{"id", "point-a"}, {"snapshot", QVariantMap{{"name", "A"}}}},
            QVariantMap{{"id", "point-b"}, {"snapshot", QVariantMap{{"name", "B"}}}}};
        const QVariantMap measurement{{"id", "measurement"}, {"state", "recorded"},
                                  {"operatorName", "Operator"}, {"points", points}};
        QQmlComponent component(&engine, "OpenForkMeasure.Measurements", "EventReview");
        std::unique_ptr<QObject> root(component.createWithInitialProperties(
            {{"measurement", measurement}, {"measurementPointId", "point-a"}, {"active", true},
             {"backend", QVariant::fromValue(static_cast<QObject *>(&backend))}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *item = qobject_cast<QQuickItem *>(root.get());
        QVERIFY(item);
        QQuickWindow window;
        window.resize(720, 700);
        item->setParentItem(window.contentItem());
        item->setSize(window.size());
        window.show();
        QTRY_COMPARE(backend.inspections.size(), 1);
        const auto oldList = backend.inspections.at(0);
        QCOMPARE(oldList.point, QString("point-a"));
        QVERIFY(root->setProperty("measurementPointId", "point-b"));
        QTRY_COMPARE(backend.inspections.size(), 2);
        const auto newList = backend.inspections.at(1);
        QCOMPARE(newList.point, QString("point-b"));
        const auto clip = [](const QString &id, const QString &sample) {
            return QVariantMap{{"id", id}, {"triggerSample", sample}, {"sampleRate", 8000},
                {"state", "complete"}, {"audioCreated", true}, {"integrity", "unverified"},
                {"metadataSha256", id}, {"triggerReferences", QVariantList{}},
                {"actualPreRollFrames", 0}, {"clippedSamples", 0}, {"invalidSamples", 0}};
        };
        const auto list = [](const QVariantMap &value) {
            return QVariantMap{{"clips", QVariantList{value}}, {"offset", 0}, {"total", 1}};
        };
        backend.finish(oldList.id, list(clip("old-clip", "8000")));
        QVERIFY(root->property("clips").toList().isEmpty());
        backend.finish(newList.id, list(clip("new-clip", "16000")));
        QTRY_COMPARE(root->property("clips").toList().first().toMap().value("id").toString(), QString("new-clip"));
        QVERIFY(QMetaObject::invokeMethod(root.get(), "selectClip", Q_ARG(QVariant, QVariant("new-clip"))));
        QTRY_COMPARE(backend.inspections.size(), 3);
        const auto oldVerification = backend.inspections.at(2);
        QCOMPARE(oldVerification.clip, QString("new-clip"));
        QVERIFY(root->setProperty("measurementPointId", "point-a"));
        QTRY_COMPARE(backend.inspections.size(), 4);
        auto verified = clip("new-clip", "16000");
        verified["integrity"] = "verified";
        backend.finish(oldVerification.id, {{"clip", verified}});
        QVERIFY(root->property("verifiedClip").isNull());
        backend.finish(backend.inspections.at(3).id, list(clip("current-clip", "24000")));
        QTRY_COMPARE(root->property("clips").toList().first().toMap().value("id").toString(), QString("current-clip"));
        QCOMPARE(root->property("selectedClipId").toString(), QString());
        QCOMPARE(root->property("markers").toList().first().toMap().value("id").toString(), QString("current-clip"));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void eventReviewWaitsForTheWorkersConfirmation()
    {
        EventReviewWorkspace backend;
        backend.recordings = {{"measurement", QVariantMap{{"state", "interrupted"}, {"fresh", true}}}};
        provideTestQmlServices();
        QQmlEngine engine;
        provideTestAppearance(false);
        const QVariantMap measurement{{"id", "measurement"}, {"state", "recording-requested"},
            {"operatorName", "Operator"},
            {"points", QVariantList{QVariantMap{{"id", "point"}, {"snapshot", QVariantMap{{"name", "A"}}}}}}};
        QQmlComponent component(&engine, "OpenForkMeasure.Measurements", "EventReview");
        std::unique_ptr<QObject> root(component.createWithInitialProperties(
            {{"measurement", measurement}, {"measurementPointId", "point"}, {"active", true},
             {"backend", QVariant::fromValue(static_cast<QObject *>(&backend))}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        QTRY_COMPARE(backend.clippingRequests.size(), 1);
        QVERIFY(!root->property("recordingConfirmed").toBool());
        QCOMPARE(backend.inspections.size(), 0);
        // The recording becomes confirmed: the clip list loads without waiting for the next poll.
        backend.recordings = {{"measurement", QVariantMap{{"state", "recording"}, {"fresh", true}}}};
        emit backend.recordingsChanged();
        QTRY_COMPARE(backend.inspections.size(), 1);
        QVERIFY(root->property("recordingConfirmed").toBool());
    }

    void observingAndHistoryAreDistinct_data()
    {
        QTest::addColumn<bool>("storedFirst");
        QTest::newRow("measurement-first") << false;
        QTest::newRow("stored-first") << true;
    }

    void observingAndHistoryAreDistinct()
    {
        QFETCH(bool, storedFirst);
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        worker::WorkerClient worker(directory.filePath("worker"), {}, {});
        QVERIFY(workspace.initialize());
        QVERIFY(workspace.saveProfile("Display reference", {QVariantMap{{"id", "leq"},
            {"metric", "leqADb"}, {"comparison", "less-or-equal"}, {"limitDb", 75.0}}}, "Display test"));
        const auto saved = workspace.profiles().last().toMap();
        QVERIFY(workspace.ensureDefaultJob());
        QVERIFY(workspace.updateJobProfile(workspace.jobs().first().toMap().value("id").toString(),
                                           saved.value("id").toString()));
        ObservationSources sources;
        if (storedFirst) {
            sources.list.appendItem(Shared::Source(std::make_shared<Stored>()));
            QVERIFY(sources.list.move(1, 0));
        }
        provideTestQmlServices();
        QQmlApplicationEngine engine;
        qmlservices::provide(&workspace);
        qmlservices::provide(&worker);
        provideTestAppearance(false);
        qmlservices::provide(&sources.list);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        engine.loadFromModule("OpenForkMeasure.Measurements", "MeasurementsWindow");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(1100, 760);
        window->show();
        // The sidebar reaches observation regardless of existing measurements and shows it without measurement tabs.
        auto *observationEntry = findVisual(window->contentItem(), "measurementLiveObservation", true);
        QVERIFY(observationEntry);
        QVERIFY(QMetaObject::invokeMethod(observationEntry, "clicked"));
        QCOMPARE(window->property("page").toString(), QString("live"));
        QTRY_VERIFY(observationEntry->property("selected").toBool());
        QVERIFY(!findVisual(window->contentItem(), "measurementPages", true));
        auto *dashboard = window->findChild<QObject *>("measurementDashboard");
        QVERIFY(dashboard);
        // The live view shows the selected input source without a start
        // button, so it is current as soon as the page opens.
        QVERIFY(!findVisual(window->contentItem(), "toggleLiveObservation", true));
        auto *sourceSelector = findVisual(window->contentItem(), "liveObservationSource", true);
        QVERIFY(sourceSelector);
        QTRY_COMPARE(sourceSelector->property("currentIndex").toInt(), storedFirst ? 1 : 0);
        QTRY_VERIFY(dashboard->property("observing").toBool());
        QTRY_VERIFY(dashboard->property("current").toBool());
        // Charts are rearranged by dragging their handle, inside the scrolling dashboard as in Analysis.
        auto *viewState = window->findChild<QObject *>("measurementTimeline")->findChild<QObject *>("analysisViewState");
        QVERIFY(viewState);
        QTRY_VERIFY(viewState->property("count").toInt() >= 2);
        QStringList chartIds;
        QVERIFY(QMetaObject::invokeMethod(viewState, "chartIds", Q_RETURN_ARG(QStringList, chartIds)));
        QQuickItem *dragHandle = nullptr;
        QQuickItem *dropPanel = nullptr;
        QTRY_VERIFY((dragHandle = qobject_cast<QQuickItem *>(findVisual(window->contentItem(),
                         "analysisChartDrag-" + chartIds.first(), true))) && dragHandle->isVisible());
        QTRY_VERIFY((dropPanel = qobject_cast<QQuickItem *>(findVisual(window->contentItem(),
                         "analysisChart-" + chartIds.last(), true))) && dropPanel->height() > 0);
        const auto layoutBeforeDrag = viewState->property("layout");
        const QPointF dragStart = dragHandle->mapToScene(QPointF(dragHandle->width() / 2, dragHandle->height() / 2));
        const QPointF dragEnd = dropPanel->mapToScene(QPointF(dropPanel->width() / 2, dropPanel->height() * 0.9));
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, dragStart.toPoint());
        for (int step = 1; step <= 10; ++step)
            QTest::mouseMove(window, (dragStart + (dragEnd - dragStart) * step / 10.0).toPoint(), 10);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, dragEnd.toPoint(), 10);
        QTRY_VERIFY(viewState->property("layout") != layoutBeforeDrag);
        // Without an explicit choice, observation shows the job profile as reference.
        const auto jobProfileId = workspace.jobs().first().toMap().value("profile").toMap().value("id").toString();
        QVERIFY(!jobProfileId.isEmpty());
        QCOMPARE(dashboard->property("activeProfile").toMap().value("id").toString(), jobProfileId);
        QTRY_COMPARE(dashboard->property("rules").toList().first().toMap().value("status").toString(), "over-limit");
        QVERIFY(findVisual(window->contentItem(), "profileValueStrip", true));
        QVERIFY(dashboard->setProperty("displayProfileId", saved.value("id")));
        QTRY_COMPARE(dashboard->property("rules").toList().first().toMap().value("status").toString(), "over-limit");
        QCOMPARE(dashboard->property("rules").toList().first().toMap().value("currentDb").toDouble(), 80.0);
        QCOMPARE(workspace.jobs().size(), 1);
        QCOMPARE(workspace.jobs().first().toMap().value("name").toString(), QString("General"));
        QVERIFY(workspace.jobs().first().toMap().value("points").toList().isEmpty());
        QVERIFY(workspace.measurements().isEmpty());
        // Clearing the selection stops the live view without a button.
        QVERIFY(sourceSelector->setProperty("currentIndex", -1));
        QVERIFY(QMetaObject::invokeMethod(sourceSelector, "activated", Q_ARG(int, -1)));
        QTRY_VERIFY(!dashboard->property("observing").toBool());
        sources.refresh();
        sources.list.appendItem(Shared::Source(std::make_shared<Stored>()));
        QTest::qWait(1100);
        QVERIFY(dashboard->property("observation").toMap().isEmpty());
        QVERIFY(window->setProperty("page", "history"));
        QTRY_VERIFY(!dashboard->property("observing").toBool());
        QVERIFY(!findVisual(window->contentItem(), "liveObservationSource", true));
        QVERIFY(!findVisual(window->contentItem(), "liveDisplayProfile", true));
        QVERIFY(!dashboard->property("showMeasurements").toBool());
        QVERIFY(findVisual(window->contentItem(), "measurementViewPurpose", true)->property("text")
            .toString().contains("completed measurement"));
        QVERIFY(window->setProperty("page", "live"));
        QVERIFY(!dashboard->property("observing").toBool());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void managingProfileTemplatesAndDeletingJobs_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::addColumn<int>("width");
        QTest::addColumn<int>("fontSize");
        QTest::newRow("light") << false << 1100 << 0;
        QTest::newRow("dark-narrow-large-text") << true << 620 << 22;
    }

    void managingProfileTemplatesAndDeletingJobs()
    {
        QFETCH(bool, dark);
        QFETCH(int, width);
        QFETCH(int, fontSize);
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        worker::WorkerClient worker(directory.filePath("worker"), {}, {});
        QVERIFY(workspace.initialize());
        QVERIFY(workspace.createJob("Festival / Stage A", "custom"));
        const auto jobId = workspace.jobs().first().toMap().value("id").toString();
        QVERIFY(workspace.addPoint(jobId, "FOH", QUuid::createUuid().toString(),
            {{"microphone", "Mic"}, {"interface", "Interface"}, {"calibrator", "Calibrator"},
             {"sourceSnapshot", QVariantMap{{"name", "FOH microphone"}, {"gain", 0}}}}));
        QVERIFY(workspace.prepareMeasurement(jobId, "Soundcheck", "Operator"));
        const auto first = workspace.measurements().first().toMap();
        const auto original = first.value("profile").toMap();
        QVERIFY(workspace.prepareMeasurement(jobId, "Show", "Operator"));
        provideTestQmlServices();
        QQmlApplicationEngine engine;
        qmlservices::provide(&workspace);
        qmlservices::provide(&worker);
        provideTestAppearance(dark);
        qmlservices::provide(&m_noSources);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        engine.loadFromModule("OpenForkMeasure.Measurements", "MeasurementsWindow");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->setMinimumWidth(300);
        window->resize(width, 700);
        if (fontSize) {
            auto font = window->property("font").value<QFont>();
            font.setPixelSize(fontSize);
            QVERIFY(window->setProperty("font", font));
        }
        QVERIFY(window->setProperty("page", "summary"));
        window->show();
        const auto screenshot = [&](const QString &stage) {
            const auto directory = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
            if (directory.isEmpty())
                return;
            QTest::qWait(150);
            QVERIFY(window->grabWindow().save(QDir(directory).filePath(
                QString("preparation-%1-%2.png").arg(stage, dark ? "dark-narrow" : "light"))));
        };
        const auto find = [&](const QString &name) {
            if (auto *object = window->findChild<QObject *>(name))
                return object;
            return findVisual(window->contentItem(), name);
        };
        QVERIFY(!findVisual(window->contentItem(), "preparedMeasurementProfile", true));
        const auto verifyOpaqueDialog = [&](QObject *dialog) {
            QTRY_VERIFY(dialog->property("opened").toBool());
            QTest::qWait(50);
            auto *background = qobject_cast<QQuickItem *>(qvariant_cast<QObject *>(dialog->property("background")));
            QVERIFY(background);
            const auto backgroundPixel = [&]() {
                const auto image = window->grabWindow();
                const auto position = background->mapToScene(QPointF(background->width() - 8, background->height() / 2));
                return image.pixelColor(qRound(position.x() * image.width() / window->width()),
                                        qRound(position.y() * image.height() / window->height()));
            };
            const auto expected = background->property("color").value<QColor>();
            QCOMPARE(expected.alpha(), 255);
            const auto matchesBackground = [&]() {
                const auto actual = backgroundPixel();
                // Allow two color levels for software-renderer composition rounding.
                return qAbs(actual.red() - expected.red()) <= 2 &&
                       qAbs(actual.green() - expected.green()) <= 2 &&
                       qAbs(actual.blue() - expected.blue()) <= 2;
            };
            QTRY_VERIFY2(matchesBackground(), qPrintable(dialog->objectName()));
        };
        screenshot("job");
        QVERIFY(QMetaObject::invokeMethod(find("manageMeasurementProfiles"), "triggered"));
        auto *library = find("measurementProfileLibrary");
        QVERIFY(library);
        QTRY_VERIFY(library->property("visible").toBool());
        verifyOpaqueDialog(library);
        screenshot("library");
        QVERIFY(QMetaObject::invokeMethod(find("newSavedMeasurementProfile"), "clicked"));
        auto *editor = find("savedMeasurementProfileEditor");
        QVERIFY(editor);
        QTRY_VERIFY(editor->property("visible").toBool());
        QVERIFY(find("savedMeasurementProfileName")->setProperty("text", "Festival limits"));
        QVERIFY(find("templateProfile/customLeqAThreshold")->setProperty("text", "95"));
        QVERIFY(find("templateProfile/customThresholdRationale")->setProperty("text", "Operator policy"));
        auto scrollToEnd = [&](QObject *scroll) {
            QVERIFY(scroll);
            auto *flickable = scroll->inherits("QQuickFlickable") ? scroll :
                qvariant_cast<QObject *>(scroll->property("contentItem"));
            QVERIFY(flickable);
            QVERIFY(flickable->setProperty("contentY", qMax(0.0, flickable->property("contentHeight").toDouble() -
                                                              flickable->property("height").toDouble())));
            QTest::qWait(100);
        };
        scrollToEnd(find("savedMeasurementProfileScroll"));
        auto *save = qobject_cast<QQuickItem *>(find("saveMeasurementProfileTemplate"));
        QVERIFY(save);
        verifyOpaqueDialog(editor);
        const auto savePosition = save->mapToScene(QPointF());
        QVERIFY(savePosition.y() >= 0 && savePosition.y() + save->height() <= window->height());
        QTRY_VERIFY(save->property("enabled").toBool());
        screenshot("template");
        QVERIFY(QMetaObject::invokeMethod(save, "clicked"));
        QTRY_VERIFY(!editor->property("visible").toBool());
        const auto templateId = workspace.profiles().last().toMap().value("id").toString();
        QTRY_VERIFY(find("useMeasurementProfile_" + templateId));
        QVERIFY(QMetaObject::invokeMethod(find("useMeasurementProfile_" + templateId), "clicked"));
        auto *profile = find("measurementProfileDialog");
        QTRY_VERIFY(profile->property("visible").toBool());
        QVERIFY(workspace.saveProfile("Another template", {}, {}));
        QTRY_COMPARE(find("jobProfile/measurementJobProfile")->property("currentText").toString(), QString("Festival limits"));
        QVERIFY(QMetaObject::invokeMethod(find("applyMeasurementProfile"), "clicked"));
        QTRY_VERIFY(!profile->property("visible").toBool());
        QCOMPARE(workspace.jobs().first().toMap().value("profile").toMap().value("name").toString(),
                 QString("Festival limits"));
        QCOMPARE(workspace.measurements().first().toMap().value("profile").toMap(), original);
        QVERIFY(window->setProperty("selectedMeasurementId", first.value("id")));
        QTRY_VERIFY(findVisual(window->contentItem(), "preparedMeasurementProfile", true));
        QVERIFY(findVisual(window->contentItem(), "preparedMeasurementProfile", true)->property("text").toString()
                    .contains(original.value("name").toString()));
        screenshot("measurement");
        workspace.setMeasurementDeletionGuard([](const QStringList &, QString &error) {
            error = "Capture is active";
            return false;
        });
        QVERIFY(QMetaObject::invokeMethod(find("deleteMeasurementJob"), "triggered"));
        auto *deletion = find("deleteMeasurementJobDialog");
        QTRY_VERIFY(deletion->property("visible").toBool());
        verifyOpaqueDialog(deletion);
        QCOMPARE(deletion->property("measurementCount").toInt(), 2);
        scrollToEnd(find("deleteMeasurementJobScroll"));
        auto *confirm = qobject_cast<QQuickItem *>(find("confirmDeleteMeasurementJob"));
        QVERIFY(confirm);
        const auto confirmPosition = confirm->mapToScene(QPointF());
        QVERIFY(confirmPosition.y() >= 0 && confirmPosition.y() + confirm->height() <= window->height());
        screenshot("deletion");
        QVERIFY(QMetaObject::invokeMethod(confirm, "clicked"));
        QCOMPARE(workspace.measurements().size(), 2);
        QVERIFY(deletion->property("visible").toBool());
        workspace.setMeasurementDeletionGuard({});
        QVERIFY(QMetaObject::invokeMethod(confirm, "clicked"));
        QTRY_VERIFY(!deletion->property("visible").toBool());
        QVERIFY(workspace.jobs().isEmpty());
        QVERIFY(workspace.measurements().isEmpty());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void collapsedPropertiesKeepPanelAndRestoreHeight()
    {
        QObject plot;
        plot.setObjectName("plot");
        provideTestQmlServices();
        QQmlEngine engine;
        provideTestAppearance(false);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this,
            [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        QQmlComponent panel(&engine);
        panel.setData(R"(
            import QtQuick
            Item {
                property var dataObject
                objectName: "plotProperties"
            }
        )", inlineUrl("Properties.qml"));
        QVERIFY2(panel.isReady(), qPrintable(panel.errorString()));
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import OpenForkMeasure.Elements as Elements
            ApplicationWindow {
                width: 900; height: 600
                SplitView {
                    anchors.fill: parent
                    orientation: Qt.Vertical
                    Item { SplitView.fillHeight: true }
                    Elements.PropertiesBar {
                        objectName: "propertiesBar"
                        SplitView.minimumHeight: collapsed ? collapsedHeight : 140
                        SplitView.preferredHeight: 220
                        SplitView.maximumHeight: collapsed ? collapsedHeight : 400
                    }
                }
            }
        )", inlineUrl("CollapsiblePropertiesTest.qml"));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.get());
        QVERIFY(window);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *bar = qobject_cast<QQuickItem *>(root->findChild<QObject *>("propertiesBar"));
        QVERIFY(bar);
        QTRY_COMPARE(bar->height(), 220.0);
        QVERIFY(QMetaObject::invokeMethod(bar, "open",
            Q_ARG(QVariant, QVariant::fromValue<QObject *>(&plot)),
            Q_ARG(QVariant, QVariant::fromValue<QObject *>(&panel))));
        QPointer<QQuickItem> plotPanel = qobject_cast<QQuickItem *>(
            findVisual(window->contentItem(), "plotProperties", true));
        QTRY_VERIFY(plotPanel);

        auto *toggle = qobject_cast<QQuickItem *>(findVisual(bar, "propertiesCollapseToggle", true));
        QVERIFY(toggle);
        const auto clickToggle = [&] {
            QTest::mouseClick(window, Qt::LeftButton, {},
                toggle->mapToScene(QPointF(toggle->width() / 2, toggle->height() / 2)).toPoint());
        };
        clickToggle();
        QTRY_VERIFY(bar->property("collapsed").toBool());
        QTRY_COMPARE(bar->height(), bar->property("collapsedHeight").toReal());
        QVERIFY(plotPanel);
        QVERIFY(!plotPanel->isVisible());
        QCOMPARE(bar->property("currentObject").value<QObject *>(), &plot);

        clickToggle();
        QTRY_VERIFY(!bar->property("collapsed").toBool());
        QTRY_COMPARE(bar->height(), 220.0);
        QTRY_VERIFY(plotPanel && plotPanel->isVisible());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void switchingPropertiesReplacesPlaceholder()
    {
        QObject plot;
        plot.setObjectName("plot");
        QObject measurement;
        measurement.setObjectName("measurement");
        provideTestQmlServices();
        QQmlEngine engine;
        provideTestAppearance(false);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this,
            [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        QQmlComponent panel(&engine);
        panel.setData(R"(
            import QtQuick
            Item {
                property var dataObject
                objectName: (dataObject ? dataObject.objectName : "calculator") + "Properties"
            }
        )", inlineUrl("Properties.qml"));
        QVERIFY2(panel.isReady(), qPrintable(panel.errorString()));
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import OpenForkMeasure.Elements as Elements
            ApplicationWindow {
                width: 900; height: 200
                Elements.PropertiesBar {
                    objectName: "propertiesBar"
                    anchors.fill: parent
                }
            }
        )", inlineUrl("PropertiesBarTest.qml"));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.get());
        QVERIFY(window);
        window->show();
        auto *bar = root->findChild<QObject *>("propertiesBar");
        QVERIFY(bar);
        QPointer<QQuickItem> placeholder = qobject_cast<QQuickItem *>(
            findVisual(window->contentItem(), "propertiesPlaceholder", true));
        QVERIFY(placeholder);
        QTRY_VERIFY(placeholder->isVisible());
        const auto open = [&](QObject *source) {
            return QMetaObject::invokeMethod(bar, "open",
                Q_ARG(QVariant, QVariant::fromValue(source)), Q_ARG(QVariant, QVariant::fromValue<QObject *>(&panel)));
        };
        QVERIFY(open(&plot));
        QTRY_VERIFY(findVisual(window->contentItem(), "plotProperties", true));
        QTRY_VERIFY(!placeholder->isVisible());
        QPointer<QQuickItem> plotPanel = qobject_cast<QQuickItem *>(
            findVisual(window->contentItem(), "plotProperties", true));
        QVERIFY(open(&measurement));
        QTRY_VERIFY(findVisual(window->contentItem(), "measurementProperties", true));
        QTRY_VERIFY(plotPanel.isNull());
        QVERIFY(!findVisual(window->contentItem(), "propertiesPlaceholder", true));
        QPointer<QQuickItem> measurementPanel = qobject_cast<QQuickItem *>(
            findVisual(window->contentItem(), "measurementProperties", true));
        QVERIFY(open(&plot));
        QTRY_VERIFY(findVisual(window->contentItem(), "plotProperties", true));
        QTRY_VERIFY(measurementPanel.isNull());
        for (int attempt = 0; attempt < 3; ++attempt) {
            QVERIFY(QMetaObject::invokeMethod(bar, "reset"));
            QVERIFY(open(&measurement));
            QVERIFY(open(&plot));
            QTRY_VERIFY(findVisual(window->contentItem(), "plotProperties", true));
            QTRY_VERIFY(!findVisual(window->contentItem(), "propertiesPlaceholder", true));
            QTRY_VERIFY(!findVisual(window->contentItem(), "measurementProperties", true));
        }
        QVERIFY(QMetaObject::invokeMethod(bar, "reset"));
        QTRY_VERIFY(!findVisual(window->contentItem(), "plotProperties", true));
        QTRY_VERIFY(placeholder->isVisible());
        QVERIFY(open(nullptr));
        QTRY_VERIFY(findVisual(window->contentItem(), "calculatorProperties", true));
        QVERIFY(!placeholder->isVisible());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void dropdownSelectionRemainsReadable_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::addColumn<bool>("roleModel");
        for (const bool dark : {false, true})
            for (const bool roleModel : {false, true})
                QTest::newRow(qPrintable(QString("%1-%2").arg(dark ? "dark" : "light",
                    roleModel ? "roles" : "strings"))) << dark << roleModel;
    }

    void dropdownSelectionRemainsReadable()
    {
        QFETCH(bool, dark);
        QFETCH(bool, roleModel);
        provideTestQmlServices();
        QQmlEngine engine;
        provideTestAppearance(dark);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import OpenForkMeasure.Design as Design
            ApplicationWindow {
                id: testWindow
                width: 400; height: 300
                property var options
                property string optionRole
                Design.ComboBox {
                    objectName: "dropdown"
                    anchors.centerIn: parent
                    width: 180
                    model: testWindow.options
                    textRole: testWindow.optionRole
                    currentIndex: 1
                }
            }
        )", inlineUrl("DropdownTest.qml"));
        QVariant options = QStringList{"5 min", "30 min", "Full archive"};
        if (roleModel)
            options = QVariantList{QVariantMap{{"title", "5 min"}}, QVariantMap{{"title", "30 min"}},
                                   QVariantMap{{"title", "Full archive"}}};
        std::unique_ptr<QObject> root(component.createWithInitialProperties({
            {"options", options}, {"optionRole", roleModel ? "title" : ""}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.get());
        QVERIFY(window);
        window->show();
        auto *dropdown = root->findChild<QObject *>("dropdown");
        QVERIFY(dropdown);
        auto *popup = dropdown->property("popup").value<QObject *>();
        QVERIFY(popup);
        QSignalSpy frames(window, &QQuickWindow::frameSwapped);
        QVERIFY(QMetaObject::invokeMethod(popup, "open"));
        QTRY_VERIFY(popup->property("opened").toBool());
        QTRY_VERIFY(frames.count() > 0);
        QTRY_VERIFY(findVisual(window->contentItem(), "comboBoxOption-1", true));
        auto *selected = findVisual(window->contentItem(), "comboBoxOption-1", true);
        QVERIFY(selected->property("highlighted").toBool());
        auto *text = selected->findChild<QObject *>("comboBoxOptionText");
        auto *background = selected->findChild<QObject *>("comboBoxOptionBackground");
        QVERIFY(text && background);
        QCOMPARE(text->property("text").toString(), QString("30 min"));
        const auto luminance = [](const QColor &color) {
            const auto channel = [](double value) {
                return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
            };
            return 0.2126 * channel(color.redF()) + 0.7152 * channel(color.greenF()) + 0.0722 * channel(color.blueF());
        };
        const auto foregroundLuminance = luminance(text->property("color").value<QColor>());
        const auto backgroundLuminance = luminance(background->property("color").value<QColor>());
        QVERIFY((std::max(foregroundLuminance, backgroundLuminance) + 0.05) /
                (std::min(foregroundLuminance, backgroundLuminance) + 0.05) >= 4.5);
        const auto screenshots = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
        if (!screenshots.isEmpty()) {
            QTest::qWait(150);
            QVERIFY(window->grabWindow().save(QDir(screenshots).filePath(
                QString("dropdown-%1-%2.png").arg(dark ? "dark" : "light", roleModel ? "roles" : "strings"))));
        }
        auto *third = qobject_cast<QQuickItem *>(findVisual(window->contentItem(), "comboBoxOption-2", true));
        QVERIFY(third);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
            third->mapToScene(QPointF(third->width() / 2, third->height() / 2)).toPoint());
        QTRY_COMPARE(dropdown->property("currentIndex").toInt(), 2);
        QCOMPARE(dropdown->property("currentText").toString(), QString("Full archive"));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void switchingMeasurementsKeepsTheChosenTab()
    {
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        TestWorkerServer worker;
        QVERIFY(worker.start());
        QTRY_COMPARE_WITH_TIMEOUT(worker.client.connectionState(), QString("ready"), 10000);
        QVERIFY(workspace.initialize());
        QVERIFY(workspace.createJob("Job", "custom"));
        const auto jobId = workspace.jobs().first().toMap().value("id").toString();
        QVERIFY(workspace.addPoint(jobId, "Point", QUuid::createUuid().toString(),
            {{"microphone", "Microphone"}, {"interface", "Interface"}, {"calibrator", "Calibrator"},
             {"sourceSnapshot", QVariantMap{{"gain", 0}}}}));
        QVERIFY(workspace.prepareMeasurement(jobId, "First measurement", "Operator"));
        const auto firstId = workspace.measurements().first().toMap().value("id").toString();
        QVERIFY(workspace.prepareMeasurement(jobId, "Second measurement", "Operator"));
        const auto secondId = workspace.measurements().last().toMap().value("id").toString();
        workspace.setRecordingSourceResolver([](const QString &, const QJsonObject &, QJsonObject &binding, QString &) {
            binding = {{"device", "fixture"}, {"channel", 0}, {"channels", 1}, {"sampleRate", 48000}};
            return true;
        });
        QVERIFY(!workspace.prepareRecording(firstId, true).isEmpty());
        QVERIFY(!workspace.prepareRecording(secondId, true).isEmpty());
        provideTestQmlServices();
        QQmlEngine engine;
        qmlservices::provide(&workspace);
        qmlservices::provide(&worker.client);
        provideTestAppearance(false);
        qmlservices::provide(&m_noSources);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        QQmlComponent component(&engine, "OpenForkMeasure.Measurements", "MeasurementsWindow");
        std::unique_ptr<QObject> root(component.createWithInitialProperties({{"selectedMeasurementId", firstId}}));
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.get());
        QVERIFY(window);
        window->resize(1100, 760);
        window->show();
        // A running measurement opens on Live.
        QTRY_COMPARE(root->property("page").toString(), QString("live"));
        QVERIFY(root->setProperty("page", "events"));
        QTRY_COMPARE(root->property("page").toString(), QString("events"));
        // Switching to another measurement keeps the tab the user chose.
        QVERIFY(QMetaObject::invokeMethod(root.get(), "selectMeasurement", Q_ARG(QString, secondId)));
        QTRY_COMPARE(root->property("page").toString(), QString("events"));
        QVERIFY(QMetaObject::invokeMethod(root.get(), "selectMeasurement", Q_ARG(QString, firstId)));
        QTRY_COMPARE(root->property("page").toString(), QString("events"));
        // Leaving the measurement pages returns to Summary.
        QVERIFY(root->setProperty("page", "overview"));
        QTRY_COMPARE(root->property("page").toString(), QString("overview"));
        QVERIFY(QMetaObject::invokeMethod(root.get(), "selectMeasurement", Q_ARG(QString, secondId)));
        QTRY_COMPARE(root->property("page").toString(), QString("summary"));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void resizingSidebarAndDeletingMeasurement()
    {
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        TestWorkerServer worker;
        QVERIFY(worker.start());
        QTRY_COMPARE_WITH_TIMEOUT(worker.client.connectionState(), QString("ready"), 10000);
        QVERIFY(workspace.initialize());
        QVERIFY(workspace.createJob("First job", "custom"));
        const auto jobId = workspace.jobs().first().toMap().value("id").toString();
        QVERIFY(workspace.addPoint(jobId, "Point", QUuid::createUuid().toString(),
            {{"microphone", "Microphone"}, {"interface", "Interface"}, {"calibrator", "Calibrator"},
             {"sourceSnapshot", QVariantMap{{"gain", 0}}}}));
        QVERIFY(workspace.prepareMeasurement(jobId, "First measurement", "Operator"));
        const auto firstId = workspace.measurements().first().toMap().value("id").toString();
        QVERIFY(workspace.prepareMeasurement(jobId, "Second measurement", "Operator"));
        const auto secondId = workspace.measurements().last().toMap().value("id").toString();
        QVERIFY(workspace.createJob("Second job", "custom"));
        provideTestQmlServices();
        QQmlEngine engine;
        qmlservices::provide(&workspace);
        qmlservices::provide(&worker.client);
        provideTestAppearance(false);
        qmlservices::provide(&m_noSources);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        QQmlComponent component(&engine, "OpenForkMeasure.Measurements", "MeasurementsWindow");
        std::unique_ptr<QObject> first(component.createWithInitialProperties({{"selectedMeasurementId", firstId}}));
        std::unique_ptr<QObject> second(component.createWithInitialProperties({{"selectedMeasurementId", secondId}}));
        std::unique_ptr<QObject> linked(component.createWithInitialProperties({{"selectedMeasurementId", firstId}}));
        std::unique_ptr<QObject> fresh(component.createWithInitialProperties({{"selectedJobId", jobId}}));
        QVERIFY2(first && second && linked && fresh, qPrintable(component.errorString()));
        QVERIFY(!first->findChild<QObject *>("newLocalMeasurement")->property("enabled").toBool());
        QVERIFY(fresh->findChild<QObject *>("newLocalMeasurement")->property("enabled").toBool());
        fresh.reset();
        auto *window = qobject_cast<QQuickWindow *>(first.get());
        QVERIFY(window);
        window->show();
        QTest::qWait(150);
        auto *sidebar = qobject_cast<QQuickItem *>(findVisual(window->contentItem(), "measurementSidebar", true));
        QVERIFY(sidebar);
        const auto oldWidth = sidebar->width();
        const auto divider = sidebar->mapToScene(QPointF(sidebar->width() + 3, sidebar->height() / 2)).toPoint();
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, divider);
        QTest::mouseMove(window, divider + QPoint(90, 0));
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, divider + QPoint(90, 0));
        QTRY_VERIFY(sidebar->width() > oldWidth + 50);
        const auto draggedWidth = sidebar->width();
        auto *sidebarToggle = qobject_cast<QQuickItem *>(
            findVisual(window->contentItem(), "measurementSidebarCollapseToggle", true));
        QVERIFY(sidebarToggle);
        const auto clickSidebarToggle = [&] {
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                              sidebarToggle->mapToScene(QPointF(sidebarToggle->width() / 2,
                                                                sidebarToggle->height() / 2)).toPoint());
        };
        clickSidebarToggle();
        QTRY_VERIFY(first->property("sidebarCollapsed").toBool());
        QTRY_COMPARE(sidebar->width(), 16.0);
        QCOMPARE(first->property("sidebarWidth").toReal(), std::round(draggedWidth));
        clickSidebarToggle();
        QTRY_VERIFY(!first->property("sidebarCollapsed").toBool());
        QTRY_COMPARE(sidebar->width(), std::round(draggedWidth));
        QCOMPARE(first->property("selectedMeasurementId").toString(), firstId);
        QCOMPARE(second->property("sidebarWidth").toInt(), 230);
        auto *jobSelector = findVisual(window->contentItem(), "measurementJobSelector", true);
        QVERIFY(jobSelector);
        QVERIFY(first->setProperty("selectedMeasurementId", ""));
        QVERIFY(first->setProperty("page", "summary"));
        QTRY_VERIFY(findVisual(window->contentItem(), "measurementJobSelector", true));
        jobSelector = findVisual(window->contentItem(), "measurementJobSelector", true);
        QVERIFY(jobSelector->setProperty("currentIndex", 1));
        QVERIFY(QMetaObject::invokeMethod(jobSelector, "activated", Q_ARG(int, 1)));
        QCOMPARE(first->property("selectedJobId").toString(),
                 workspace.jobs().last().toMap().value("id").toString());
        QVERIFY(first->setProperty("selectedJobId", jobId));
        QTRY_COMPARE(jobSelector->property("currentIndex").toInt(), 0);
        QVERIFY(first->setProperty("selectedMeasurementId", firstId));
        QVERIFY(first->setProperty("page", "summary"));
        QTRY_VERIFY(findVisual(window->contentItem(), "measurementActions", true));
        // Picking a measurement inside the pane must not detach it from the sidebar selection.
        auto *preparedMeasurements = first->findChild<QObject *>("measurementList");
        QVERIFY(preparedMeasurements);
        QVERIFY(QMetaObject::invokeMethod(preparedMeasurements, "measurementSelected", Q_ARG(QString, secondId)));
        QTRY_COMPARE(first->property("selectedMeasurementId").toString(), secondId);
        QVERIFY(first->setProperty("selectedMeasurementId", firstId));
        QTRY_COMPARE(preparedMeasurements->property("selectedMeasurementId").toString(), firstId);
        auto *button = first->findChild<QObject *>("deleteMeasurement");
        QVERIFY(button && button->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(button, "triggered"));
        auto *confirmation = first->findChild<QObject *>("deleteMeasurementConfirmation");
        QVERIFY(confirmation);
        auto *cancelButton = confirmation->findChild<QObject *>("cancelMeasurementDeletion");
        QVERIFY(cancelButton);
        QVERIFY(QMetaObject::invokeMethod(cancelButton, "clicked"));
        QCOMPARE(workspace.measurements().size(), 2);
        QVERIFY(QMetaObject::invokeMethod(button, "triggered"));
        const auto screenshots = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
        if (!screenshots.isEmpty()) {
            QTest::qWait(200);
            QVERIFY(window->grabWindow().save(QDir(screenshots).filePath("measurement-delete-light.png")));
        }
        auto *confirmButton = confirmation->findChild<QObject *>("confirmMeasurementDeletion");
        QVERIFY(confirmButton);
        QVERIFY(QMetaObject::invokeMethod(confirmButton, "clicked"));
        QTRY_COMPARE(workspace.measurements().size(), 1);
        QTRY_COMPARE(first->property("page").toString(), QString("overview"));
        QTRY_COMPARE(linked->property("selectedMeasurementId").toString(), QString());
        QTRY_COMPARE(linked->property("page").toString(), QString("overview"));
        QCOMPARE(second->property("selectedMeasurementId").toString(), secondId);
        QVERIFY(workspace.lastError().isEmpty());
        workspace.setRecordingSourceResolver([](const QString &, const QJsonObject &, QJsonObject &binding, QString &) {
            binding = {{"device", "fixture"}, {"channel", 0}, {"channels", 1}, {"sampleRate", 48000}};
            return true;
        });
        const auto measurementPointId = workspace.measurements().first().toMap().value("points").toList().first().toMap().value("id").toString();
        QVERIFY(!workspace.prepareRecording(secondId, true).isEmpty());
        auto *secondWindow = qobject_cast<QQuickWindow *>(second.get());
        QVERIFY(secondWindow);
        secondWindow->show();
        QTRY_VERIFY(findVisual(secondWindow->contentItem(), "measurementActions", true));
        auto *secondButton = second->findChild<QObject *>("deleteMeasurement");
        QVERIFY(secondButton);
        QTRY_VERIFY(!secondButton->property("enabled").toBool());
        worker.update(secondId, {{"state", "recording"}, {"fresh", true}});
        QTRY_VERIFY(!secondButton->property("enabled").toBool());
        worker.update(secondId, {{"state", "interrupted"}, {"fresh", true}});
        QTRY_VERIFY(secondButton->property("enabled").toBool());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void linkedViewsKeepIndependentSelection_data()
    {
        QTest::addColumn<bool>("dark");
        for (const bool dark : {false, true})
            QTest::newRow(dark ? "dark" : "light") << dark;
    }

    void linkedViewsKeepIndependentSelection()
    {
        QFETCH(bool, dark);
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());
        QVERIFY(workspace.createJob("User-defined job", "custom"));
        const auto jobId = workspace.jobs().first().toMap().value("id").toString();
        QVERIFY(workspace.addPoint(jobId, "User-defined point", QUuid::createUuid().toString(),
            {{"microphone", "Test microphone"}, {"interface", "Test interface"}, {"calibrator", "Test calibrator"},
             {"audienceLocation", fixtureTransferLocation("FOH", "Front row", 3.5, -2.0, "Fixture correction")},
             {"sourceSnapshot", QVariantMap{{"gain", 0}}}}));
        workspace.setRecordingSourceResolver([](const QString &, const QJsonObject &, QJsonObject &binding, QString &) {
            binding = {{"device", "fixture"}, {"channel", 0}, {"channels", 1}, {"sampleRate", 48000}};
            return true;
        });
        TestWorkerServer worker;
        QStringList ids;
        for (int i = 0; i < 2; ++i) {
            QVERIFY(workspace.prepareMeasurement(jobId, QString("User-defined measurement %1").arg(i), "Test operator"));
            const auto measurement = workspace.measurements().last().toMap();
            const auto id = measurement.value("id").toString();
            ids.append(id);
            const auto measurementPointId = measurement.value("points").toList().first().toMap().value("id").toString();
            QVERIFY(!workspace.prepareRecording(id, true).isEmpty());
            QVariantList timeline;
            for (int second = 0; second < 90; second += 5)
                timeline.append(QVariantMap{{"startSeconds", second}, {"endSeconds", second + 5},
                    {"firstSample", QString::number(quint64(second) * 48000)},
                    {"sampleCount", QStringLiteral("240000")},
                    {"aEnergy", 240000 * std::pow(10.0, (93.0 + i - 140.0) / 10.0)},
                    {"cEnergy", 240000 * std::pow(10.0, (97.0 + i - 140.0) / 10.0)},
                    {"aAvailable", true}, {"cAvailable", true},
                    {"leqADb", 93.0 + i}, {"leqCDb", 97.0 + i}, {"valid", true}});
            worker.update(id, {{"measurementId", id}, {"state", "recording"}, {"fresh", true},
                {"lastUpdateUtc", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                {"points", QVariantList{QVariantMap{{"id", measurementPointId}, {"sampleRate", 48000},
                    {"committedFrames", 48000 * 90}, {"leqADb", 93.0 + i},
                    {"lcpeakInterpolatedEstimateDb", 121.0 + i}, {"timeline", timeline},
                    {"droppedFrames", "0"}, {"clippedSamples", "0"}, {"invalidSamples", "0"}}}}});
        }
        QVERIFY(worker.start());
        QTRY_COMPARE_WITH_TIMEOUT(worker.client.connectionState(), QString("ready"), 10000);
        provideTestQmlServices();
        QQmlEngine engine;
        qmlservices::provide(&workspace);
        qmlservices::provide(&worker.client);
        provideTestAppearance(dark);
        qmlservices::provide(&m_noSources);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        QQmlComponent component(&engine, "OpenForkMeasure.Measurements", "MeasurementsWindow");
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> first(component.createWithInitialProperties({{"selectedMeasurementId", ids[0]}}));
        std::unique_ptr<QObject> second(component.createWithInitialProperties({{"selectedMeasurementId", ids[1]}}));
        QVERIFY2(first && second, qPrintable(component.errorString()));
        auto *firstWindow = qobject_cast<QQuickWindow *>(first.get());
        auto *secondWindow = qobject_cast<QQuickWindow *>(second.get());
        QVERIFY(firstWindow && secondWindow);
        firstWindow->resize(1100, 708);
        secondWindow->resize(1100, 708);
        firstWindow->show();
        secondWindow->show();
        QObject *firstValue = nullptr;
        QObject *secondValue = nullptr;
        QTRY_VERIFY((firstValue = findVisual(firstWindow->contentItem(), "numericMeterValue", true)) &&
                    (secondValue = findVisual(secondWindow->contentItem(), "numericMeterValue", true)));
        auto *grid = first->findChild<QObject *>("numericMeterGrid");
        auto *meterModel = grid ? qobject_cast<MeterTableModel *>(grid->property("model").value<QObject *>()) : nullptr;
        QVERIFY(meterModel);
        auto *meter = meterModel->data(meterModel->index(0, 0), MeterTableModel::MeterRole)
                          .value<Chart::MeterPlot *>();
        QVERIFY(meter);
        meter->setType(QStringLiteral("Leq"));
        meter->setCurve(QStringLiteral("A"));
        meter->setTime(math::Leq::totalTimeName());
        auto *dashboard = first->findChild<QObject *>("measurementDashboard");
        QVERIFY(dashboard);
        auto *firstBackend = dashboard->property("backend").value<workspace::WorkspaceProxy *>();
        QVERIFY(firstBackend);
        QTRY_VERIFY_WITH_TIMEOUT(dashboard->property("recording").toMap().value("fresh").toBool(), 5000);
        const auto backendId = firstBackend->timelineSourceId();
        QCOMPARE(meterModel->sourceId(), backendId);
        QCOMPARE(meter->source(), backendId);
        auto *secondGrid = second->findChild<QObject *>("numericMeterGrid");
        auto *secondModel = secondGrid
            ? qobject_cast<MeterTableModel *>(secondGrid->property("model").value<QObject *>()) : nullptr;
        QVERIFY(secondModel);
        auto *secondMeter = secondModel->data(secondModel->index(0, 0), MeterTableModel::MeterRole)
                                .value<Chart::MeterPlot *>();
        QVERIFY(secondMeter);
        secondMeter->setType(QStringLiteral("Leq"));
        secondMeter->setCurve(QStringLiteral("A"));
        secondMeter->setTime(math::Leq::totalTimeName());
        auto *secondDashboard = second->findChild<QObject *>("measurementDashboard");
        QVERIFY(secondDashboard);
        auto *secondBackend = secondDashboard->property("backend").value<workspace::WorkspaceProxy *>();
        QVERIFY(secondBackend);
        QCOMPARE(secondModel->sourceId(), secondBackend->timelineSourceId());
        QCOMPARE(secondMeter->source(), secondBackend->timelineSourceId());
        QVERIFY(firstBackend->timelineSourceId() != secondBackend->timelineSourceId());
        const auto firstTimelineSource = std::dynamic_pointer_cast<source::MeasurementTimelineSource>(
            firstBackend->timelineSourceList()->getByUUid(firstBackend->timelineSourceId()));
        const auto secondTimelineSource = std::dynamic_pointer_cast<source::MeasurementTimelineSource>(
            secondBackend->timelineSourceList()->getByUUid(secondBackend->timelineSourceId()));
        QVERIFY(firstTimelineSource);
        QVERIFY(secondTimelineSource);
        QTRY_VERIFY_WITH_TIMEOUT(!firstTimelineSource->timelineSnapshot()->intervals.empty(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!secondTimelineSource->timelineSnapshot()->intervals.empty(), 5000);
        // The measured transfer corrects every curve, so the shown Leq carries the A correction.
        QTRY_COMPARE_WITH_TIMEOUT(firstValue->property("text").toString(), "96.5", 5000);
        QTRY_COMPARE_WITH_TIMEOUT(secondValue->property("text").toString(), "97.5", 5000);
        QCOMPARE(firstTimelineSource->levelStatistic(Abstract::LevelStatistic::Leq, Weighting::A, Meter::Fast, 0).value +
                     math::Calibration::splOffsetDb, 93.0);
        QCOMPARE(secondTimelineSource->levelStatistic(Abstract::LevelStatistic::Leq, Weighting::A, Meter::Fast, 0).value +
                     math::Calibration::splOffsetDb, 94.0);
        const auto frozenMeasurements = workspace.measurements();
        QVERIFY(workspace.saveProfile("Live display", {QVariantMap{{"id", "leq"},
            {"metric", "leqADb"}, {"limitDb", 90.0}, {"comparison", "less-or-equal"}}}, "Display reference"));
        QVERIFY(dashboard->setProperty("displayProfileId", workspace.profiles().last().toMap().value("id")));
        QTRY_COMPARE(dashboard->property("rules").toList().first().toMap().value("status").toString(), "over-limit");
        auto *displayTimeline = findVisual(firstWindow->contentItem(), "measurementTimeline", true);
        QVERIFY(displayTimeline);
        // A display reference changes the compared limits, not the measured transfer.
        QCOMPARE(displayTimeline->property("locationCorrection").toMap().value("enabled").toBool(), true);
        QCOMPARE(workspace.measurements(), frozenMeasurements);
        QVERIFY(worker.stoppedId.isEmpty());
        QCOMPARE(secondValue->property("text").toString(), "97.5");
        QVERIFY(dashboard->setProperty("displayProfileId", ""));
        auto *firstTimeline = qobject_cast<QQuickItem *>(findVisual(firstWindow->contentItem(), "measurementTimeline", true));
        auto *stop = qobject_cast<QQuickItem *>(findVisual(firstWindow->contentItem(), "stopMeasurementRecording", true));
        QVERIFY(firstTimeline && stop);
        for (auto *item : {firstTimeline, stop}) {
            const auto origin = item->mapToScene(QPointF());
            QVERIFY(origin.x() >= 0 && origin.y() >= 0);
            QVERIFY2(origin.x() + item->width() <= firstWindow->width() + 1 &&
                     origin.y() + item->height() <= firstWindow->height() + 1,
                     qPrintable(QString("%1 outside default viewport: bottom %2 / %3")
                        .arg(item->objectName()).arg(origin.y() + item->height()).arg(firstWindow->height())));
        }
        QVERIFY(first->setProperty("page", "summary"));
        QCOMPARE(second->property("page").toString(), "live");
        QCOMPARE(second->property("selectedMeasurementId").toString(), ids[1]);
        QVERIFY(first->setProperty("page", "live"));
        QVERIFY(workspace.renameMeasurement(ids[0], "Renamed user measurement"));
        QTRY_VERIFY(firstWindow->title().startsWith("Renamed user measurement"));
        QVERIFY(QMetaObject::invokeMethod(stop, "clicked"));
        auto *confirmation = first->findChild<QObject *>("dashboardStopConfirmation");
        QVERIFY(confirmation);
        QVERIFY(QMetaObject::invokeMethod(confirmation, "accept"));
        QTRY_VERIFY(!confirmation->property("visible").toBool());
        QTRY_COMPARE(worker.stoppedId, ids[0]);
        QVERIFY(first->setProperty("selectedMeasurementId", ids[1]));
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            auto *value = findVisual(firstWindow->contentItem(), "numericMeterValue", true);
            return value && value->property("text").toString() == "97.5";
        }(), 5000);
        QCOMPARE(second->property("selectedMeasurementId").toString(), ids[1]);
        QTRY_COMPARE(worker.observerCount(ids[1]), 2);
        const auto screenshots = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
        if (!screenshots.isEmpty()) {
            QTest::qWait(200);
            QVERIFY(firstWindow->grabWindow().save(QDir(screenshots).filePath(QString("measurement-live-%1.png").arg(dark ? "dark" : "light"))));
        }
        first.reset();
        QTRY_COMPARE(worker.observerCount(ids[1]), 1);
        QQmlComponent factory(&engine);
        factory.setData(R"(
            import QtQuick
            import OpenForkMeasure.Measurements as Measurement
            QtObject {
                property Component view: Measurement.MeasurementsWindow {}
                function open(id) { return view.createObject(null, {selectedMeasurementId: id}); }
            }
        )", inlineUrl("ViewFactory.qml"));
        QVERIFY2(factory.isReady(), qPrintable(factory.errorString()));
        std::unique_ptr<QObject> windowFactory(factory.create());
        QVERIFY(windowFactory);
        QVariant createdWindow;
        QVERIFY(QMetaObject::invokeMethod(windowFactory.get(), "open", Q_RETURN_ARG(QVariant, createdWindow),
                                          Q_ARG(QVariant, ids[1])));
        QPointer<QQuickWindow> extra(qobject_cast<QQuickWindow *>(createdWindow.value<QObject *>()));
        QVERIFY(extra);
        extra->show();
        QTRY_COMPARE(worker.observerCount(ids[1]), 2);
        QVERIFY(extra->close());
        QTRY_VERIFY(extra.isNull());
        QTRY_COMPARE(worker.observerCount(ids[1]), 1);
        QCOMPARE(worker.stoppedId, ids[0]);
        QCOMPARE(second->property("selectedMeasurementId").toString(), ids[1]);
        QVERIFY(findVisual(secondWindow->contentItem(), "stopMeasurementRecording", true));
        auto *liveRange = findVisual(secondWindow->contentItem(), "historyTimeRange", true);
        QVERIFY(liveRange);
        QVERIFY(liveRange->setProperty("currentIndex", 1));
        auto snapshot = worker.snapshots.value(ids[1]).toMap();
        auto points = snapshot.value("points").toList();
        auto point = points.first().toMap();
        point["leqADb"] = 96.5;
        auto timeline = point.value("timeline").toList();
        for (auto &entry : timeline) {
            auto interval = entry.toMap();
            interval["leqADb"] = 96.5;
            entry = interval;
        }
        // Growing past a minute boundary must not reset the chosen time range.
        for (int second = 90; second < 150; second += 5) {
            auto interval = timeline.last().toMap();
            interval["startSeconds"] = second;
            interval["endSeconds"] = second + 5;
            interval["firstSample"] = QString::number(quint64(second) * 48000);
            timeline.append(interval);
        }
        point["committedFrames"] = 48000 * 150;
        point["timeline"] = timeline;
        points[0] = point;
        snapshot["points"] = points;
        worker.update(ids[1], snapshot);
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            auto *value = findVisual(secondWindow->contentItem(), "numericMeterValue", true);
            // The recorded 96.5 dB(A) plus the measured 3.5 dB A correction.
            return value && value->property("text").toString() == "100.0";
        }(), 5000);
        QTRY_COMPARE(findVisual(secondWindow->contentItem(), "measurementTimeline", true)->property("rangeEnd").toDouble(), 150.0);
        QCOMPARE(liveRange->property("currentIndex").toInt(), 1);
        snapshot["state"] = "failed";
        snapshot["error"] = "Recording input lost";
        snapshot["lastError"] = "";
        worker.update(ids[1], snapshot);
        auto *status = findVisual(secondWindow->contentItem(), "measurementRecordingStatus", true);
        QVERIFY(status);
        QTRY_COMPARE(status->property("text").toString(), QString("Recording failed"));
        auto *recordingError = findVisual(secondWindow->contentItem(), "recordingError", true);
        QVERIFY(recordingError);
        QCOMPARE(recordingError->property("text").toString(), QString("Recording input lost"));
        QVERIFY(!findVisual(secondWindow->contentItem(), "stopMeasurementRecording", true));
        snapshot["state"] = "recording";
        snapshot["error"] = "";
        worker.update(ids[1], snapshot);
        QTRY_COMPARE(status->property("text").toString(), QString("Recording"));
        QVERIFY(findVisual(secondWindow->contentItem(), "stopMeasurementRecording", true));
        QVERIFY(second->setProperty("minimumWidth", 300));
        secondWindow->resize(400, 540);
        auto *narrowStop = qobject_cast<QQuickItem *>(findVisual(secondWindow->contentItem(), "stopMeasurementRecording", true));
        QVERIFY(narrowStop);
        QTRY_VERIFY_WITH_TIMEOUT([&] {
            const auto narrowOrigin = narrowStop->mapToScene(QPointF());
            return narrowOrigin.x() >= 0 &&
                   narrowOrigin.x() + narrowStop->width() <= secondWindow->width() + 1;
        }(), 3000);
        snapshot["fresh"] = false;
        worker.update(ids[1], snapshot);
        worker.pauseMeasurementStatus(ids[1], true);
        QTRY_COMPARE_WITH_TIMEOUT(status->property("text").toString(), QString("Recording · values outdated"), 7000);
        QTRY_COMPARE_WITH_TIMEOUT(worker.client.connectionState(), QString("error"), 10000);
        worker.pauseMeasurementStatus(ids[1], false);
        worker.client.connectToWorker(false);
        QTRY_COMPARE_WITH_TIMEOUT(worker.client.connectionState(), QString("ready"), 10000);
        auto *pane = second->findChild<QObject *>("measurementsView");
        QVERIFY(pane);
        snapshot["state"] = "stopped";
        snapshot["directory"] = directory.filePath("missing-archive-1");
        worker.update(ids[1], snapshot);
        QTest::qWait(100);
        QVERIFY(pane->property("verificationErrors").toMap().isEmpty());
        snapshot["fresh"] = true;
        worker.update(ids[1], snapshot);
        QTRY_VERIFY(pane->property("verificationErrors").toMap().contains(ids[1]));
        const auto firstError = pane->property("verificationErrors").toMap().value(ids[1]);
        auto otherSnapshot = worker.snapshots.value(ids[0]).toMap();
        otherSnapshot["state"] = "stopped";
        otherSnapshot["directory"] = directory.filePath("missing-archive-0");
        otherSnapshot["fresh"] = true;
        worker.update(ids[0], otherSnapshot);
        QTRY_VERIFY(pane->property("verificationErrors").toMap().contains(ids[0]));
        QVERIFY(workspace.renameMeasurement(ids[0], "Another display name"));
        QVERIFY(workspace.lastError().isEmpty());
        QCOMPARE(pane->property("verificationErrors").toMap().value(ids[1]), firstError);
        QCOMPARE(pane->property("visibleError").toString(), firstError.toString());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void initTestCase()
    {
        static ShortcutRegistry shortcutRegistry(nullptr);
        ShortcutRegistry::setInstance(&shortcutRegistry);
    }

    // Settings are shared by the whole process; a chart layout saved by one
    // test must not decide the factory defaults of the next.
    void init()
    {
        QSettings settings(workingfolder::settingsFilePath(), QSettings::IniFormat);
        settings.remove("qmlTest/services/measurement");
        settings.sync();
        QCOMPARE(settings.status(), QSettings::NoError);
    }

    void numericLeqFitsTile_data()
    {
        QTest::addColumn<QString>("state");
        QTest::addColumn<bool>("dark");
        QTest::addColumn<int>("tileWidth");
        for (const auto &state : {"unknown", "green", "yellow", "red", "unavailable", "rolling"})
            for (const bool dark : {false, true})
                for (const int width : {200, 320})
                    QTest::newRow(qPrintable(QString("%1-%2-%3").arg(state).arg(dark).arg(width)))
                        << QString(state) << dark << width;
    }

    void numericLeqFitsTile()
    {
        QFETCH(QString, state);
        QFETCH(bool, dark);
        QFETCH(int, tileWidth);
        NumericMeterFixture model;
        model.value = state == "unavailable" ? "unavailable" : "98.7";
        model.indication = state == "unavailable" ? "unknown" : state;
        model.statusText = state == "unavailable" ? "Waiting for audio" : "Provisional: 42 s / 30 min";
        const auto advice = state == "red" ? "Energy budget exhausted" :
                            state == "green" ? "Below forecast limit" :
                            state == "yellow" ? "Reduce level" : "Earlier exposure unknown";
        model.previewText = state == "unavailable" ? "Half-hour forecast: waiting for audio" :
            QString("09:00-09:30 forecast: %1 dB(A) (limit 99.0 dB)")
                .arg(state == "green" || state == "unknown" ? "98.7" : "100.2");
        model.previewVerdict = state == "unavailable" ? QString() : advice;
        model.budget = state == "red" ? "exhausted" :
                       state == "green" ? "safe" :
                       state == "yellow" ? "reduce" : "unknown";
        if (state == "rolling") {
            model.title = "LAeq 30 min [rolling]";
            model.indication.clear();
            model.previewText.clear();
            model.previewVerdict.clear();
            model.budget.clear();
        } else if (state != "unavailable") {
            model.statusText = "Observed: 42 s / 30 min";
        }
        provideTestQmlServices();
        QQmlEngine engine;
        provideTestAppearance(dark);
        engine.rootContext()->setContextProperty("testDark", dark);
        engine.rootContext()->setContextProperty("testMeter", &model);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this,
                [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Window
            import QtQuick.Controls.Material
            import OpenForkMeasure.Meters as SPL
            Window {
                Material.theme: testDark ? Material.Dark : Material.Light
                SPL.MeterTile {
                    objectName: "testTile"
                    anchors.fill: parent
                    title: testMeter.title
                    value: testMeter.value
                    statusText: testMeter.statusText
                    previewText: testMeter.previewText
                    previewVerdict: testMeter.previewVerdict
                    budget: testMeter.budget
                    indication: testMeter.indication
                    sourceName: testMeter.sourceName
                    threshold: testMeter.threshold
                }
            }
        )", inlineUrl("NumericMeterTest.qml"));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        auto *tile = object->findChild<QQuickItem *>("testTile");
        QVERIFY(tile);
        auto *window = qobject_cast<QQuickWindow *>(object.get());
        QVERIFY(window);
        window->resize(tileWidth, 130);
        window->show();
        QTest::qWait(100);
        for (const auto &name : {"numericMeterValue", "numericMeterStatus", "numericMeterPreview"}) {
            auto *label = object->findChild<QQuickItem *>(name);
            QVERIFY(label);
            if (!label->isVisible())
                continue;
            QVERIFY(label->width() <= tileWidth);
            QVERIFY(label->mapToItem(tile, QPointF()).y() >= 0);
            QVERIFY(label->mapToItem(tile, QPointF(0, label->height())).y() <= tile->height() + 1);
            QVERIFY2(label->property("contentWidth").toDouble() <= label->width() + 1, name);
            QVERIFY2(label->property("contentHeight").toDouble() <= label->height() + 1, name);
        }
        const auto screenshotDirectory = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
        if (!screenshotDirectory.isEmpty())
            QVERIFY(window->grabWindow().save(QDir(screenshotDirectory).filePath(
                QString("leq-%1-%2-%3.png").arg(state, dark ? "dark" : "light").arg(tileWidth))));
        const auto textColor = object->findChild<QObject *>("numericMeterStatus")->property("color").value<QColor>();
        QCOMPARE(textColor.lightness() > 128, dark);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void creatingCustomProfileThroughWorkspace_data()
    {
        QTest::addColumn<QString>("theme");
        QTest::addColumn<int>("windowWidth");
        QTest::addColumn<int>("fontPixelSize");
        QTest::newRow("light") << QString("Light") << 760 << 0;
        QTest::newRow("dark") << QString("Dark") << 760 << 0;
        QTest::newRow("narrow") << QString("Light") << 400 << 0;
        QTest::newRow("large-font") << QString("Light") << 760 << 28;
        QTest::newRow("very-large-font") << QString("Light") << 760 << 48;
    }

    void creatingCustomProfileThroughWorkspace()
    {
        QFETCH(QString, theme);
        QFETCH(int, windowWidth);
        QFETCH(int, fontPixelSize);
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        worker::WorkerClient worker(directory.filePath("worker"), {}, {});
        QVERIFY(workspace.initialize());
        ObservationSources locationSources(QStringLiteral("Input"));
        locationSources.item->setObjectName(QStringLiteral("Input"));
        provideTestQmlServices();
        QQmlApplicationEngine engine;
        qmlservices::provide(&workspace);
        qmlservices::provide(&worker);
        provideTestAppearance(theme == "Dark");
        qmlservices::provide(&locationSources.list);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlApplicationEngine::warnings, this,
                [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        engine.loadFromModule("OpenForkMeasure.Measurements", "MeasurementsWindow");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *root = engine.rootObjects().first();
        auto *window = qobject_cast<QQuickWindow *>(root);
        QVERIFY(window);
        QVERIFY(root->setProperty("minimumWidth", 300));
        QVERIFY(root->setProperty("width", windowWidth));
        QVERIFY(root->setProperty("height", 700));
        QVERIFY(root->setProperty("page", "summary"));
        if (fontPixelSize) {
            auto font = qvariant_cast<QFont>(root->property("font"));
            font.setPixelSize(fontPixelSize);
            QVERIFY(root->setProperty("font", font));
        }
        window->show();
        QCOMPARE(workspace.jobs().first().toMap().value("name").toString(), QString("General"));
        QVERIFY(QMetaObject::invokeMethod(root->findChild<QObject *>("renameMeasurementJob"), "triggered"));
        auto *renameEditor = root->findChild<QObject *>("renameMeasurementJobEditor");
        QTRY_VERIFY(renameEditor->property("visible").toBool());
        QVERIFY(root->findChild<QObject *>("renamedMeasurementJobName")->setProperty("text", "Festival"));
        QVERIFY(QMetaObject::invokeMethod(root->findChild<QObject *>("saveMeasurementJobName"), "clicked"));
        QTRY_COMPARE(workspace.jobs().first().toMap().value("name").toString(), QString("Festival"));
        QTRY_VERIFY(!renameEditor->property("visible").toBool());
        auto *dialog = root->findChild<QObject *>("newMeasurementJobDialog");
        QVERIFY(dialog);
        QVERIFY(QMetaObject::invokeMethod(root->findChild<QObject *>("newMeasurementJob"), "clicked"));
        QTRY_VERIFY(dialog->property("visible").toBool());
        const auto find = [&](const char *name) { return root->findChild<QObject *>(name); };
        QVERIFY(find("measurementJobName")->setProperty("text", "UI custom thresholds"));
        int customIndex = -1;
        const auto profiles = workspace.profiles();
        for (int i = 0; i < profiles.size(); ++i)
            if (profiles[i].toMap().value("id").toString() == "custom")
                customIndex = i;
        QVERIFY(customIndex >= 0);
        QVERIFY(find("measurementJobProfile")->setProperty("currentIndex", customIndex));
        QVERIFY(find("customLeqAThreshold")->setProperty("text", "80"));
        QVERIFY(!find("createMeasurementJob")->property("enabled").toBool());
        QVERIFY(find("customThresholdRationale")->setProperty("text", "User threshold policy"));
        QVERIFY(find("customPeakCThreshold")->setProperty("text", "135"));
        QTRY_VERIFY(find("createMeasurementJob")->property("enabled").toBool());
        if (fontPixelSize == 48)
            QTRY_VERIFY(!find("measurementSidebar")->property("visible").toBool());
        auto *comparison = find("customLeqAComparison");
        auto *comparisonText = qobject_cast<QQuickItem *>(comparison->property("contentItem").value<QObject *>());
        QVERIFY(comparisonText);
        const QFontMetricsF comparisonFont(comparison->property("font").value<QFont>());
        QTRY_VERIFY(comparisonText->width() + 1 >=
                    comparisonFont.horizontalAdvance(comparison->property("currentText").toString()));
        QTest::qWait(350);
        auto *scroll = find("newMeasurementJobScroll");
        QVERIFY(scroll->property("contentItem").value<QObject *>()->setProperty("contentY",
            qMax(0.0, scroll->property("contentHeight").toDouble() - scroll->property("availableHeight").toDouble())));
        QTest::qWait(300);
        auto *create = qobject_cast<QQuickItem *>(find("createMeasurementJob"));
        const auto origin = create->mapToScene(QPointF());
        QVERIFY(origin.x() >= 0);
        QVERIFY(origin.y() >= 0);
        QVERIFY(origin.x() + create->width() <= window->width());
        QVERIFY2(origin.y() + create->height() <= window->height(),
            qPrintable(QString("Button bottom %1 exceeds window %2; content %3, scroll %4, height %5")
                .arg(origin.y() + create->height()).arg(window->height())
                .arg(scroll->property("contentHeight").toDouble()).arg(scroll->property("contentY").toDouble())
                .arg(scroll->property("height").toDouble())));
        const auto screenshotDirectory = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
        if (!screenshotDirectory.isEmpty())
            QVERIFY(window->grabWindow().save(QDir(screenshotDirectory).filePath(
                QString("custom-profile-%1-%2-%3.png").arg(theme).arg(windowWidth).arg(fontPixelSize))));
        QVERIFY(QMetaObject::invokeMethod(create, "clicked"));
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(workspace.jobs().size(), 2);
        const auto profile = workspace.jobs().last().toMap().value("profile").toMap();
        QCOMPARE(profile.value("source").toString(), "User threshold policy");
        QCOMPARE(profile.value("assessmentRules").toList().size(), 2);
        auto *locationEditor = find("audiencePointDialog");
        QVERIFY(locationEditor);
        QTRY_VERIFY(locationEditor->property("visible").toBool());
        QVERIFY(locationEditor->property("modal").toBool());
        QVERIFY(find("remotePointName")->setProperty("text", "FOH"));
        QVERIFY(find("remotePointMicrophone")->setProperty("text", "Test mic"));
        QVERIFY(find("remotePointInterface")->setProperty("text", "Test interface"));
        QVERIFY(find("remotePointCalibrator")->setProperty("text", "Test calibrator"));
        auto *saveLocation = qobject_cast<QQuickItem *>(find("saveAudienceLocations"));
        QVERIFY(saveLocation);
        QTRY_VERIFY(saveLocation->isEnabled());
        QTest::qWait(150);
        auto *locationScroll = find("audiencePointScroll");
        auto *locationContent = locationScroll->property("contentItem").value<QObject *>();
        QVERIFY(locationContent);
        QVERIFY(locationContent->setProperty("contentY",
            qMax(0.0, locationScroll->property("contentHeight").toDouble() -
                       locationScroll->property("availableHeight").toDouble())));
        QTest::qWait(150);
        const auto saveOrigin = saveLocation->mapToScene(QPointF());
        if (!screenshotDirectory.isEmpty())
            QVERIFY(window->grabWindow().save(QDir(screenshotDirectory).filePath(
                QString("measurement-point-%1-%2-%3.png").arg(theme).arg(windowWidth).arg(fontPixelSize))));
        QVERIFY(saveOrigin.x() >= 0);
        QVERIFY(saveOrigin.y() >= 0);
        QVERIFY(saveOrigin.x() + saveLocation->width() <= window->width());
        QVERIFY(saveOrigin.y() + saveLocation->height() <= window->height());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
            saveLocation->mapToScene(QPointF(saveLocation->width() / 2, saveLocation->height() / 2)).toPoint());
        QTRY_COMPARE(workspace.jobs().last().toMap().value("points").toList().size(), 1);
        QCOMPARE(workspace.jobs().last().toMap().value("points").toList().first().toMap().value("name").toString(),
                 QString("FOH"));
        QTRY_VERIFY(!locationEditor->property("visible").toBool());
        QCOMPARE(root->property("page").toString(), QString("setup"));
        QVERIFY(!find("prepareDialog")->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(locationEditor, "openFor", Q_ARG(bool, false)));
        QTRY_VERIFY(locationEditor->property("visible").toBool());
        QCOMPARE(find("remotePointName")->property("text").toString(), QString());
        QCOMPARE(find("remotePointMicrophone")->property("text").toString(), QString("Test mic"));
        QCOMPARE(find("remotePointInterface")->property("text").toString(), QString("Test interface"));
        QCOMPARE(find("remotePointCalibrator")->property("text").toString(), QString("Test calibrator"));
        QVERIFY(QMetaObject::invokeMethod(locationEditor, "close"));
        QTRY_VERIFY(!locationEditor->property("visible").toBool());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void editingProfilesAndAudienceLocations()
    {
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        worker::WorkerClient worker(directory.filePath("worker"), {}, {});
        QVERIFY(workspace.initialize());
        const QVariantMap extraRule{{"id", "extra-slow"}, {"metric", "slowMaximumADb"},
            {"limitDb", 1000}, {"comparison", "less-or-equal"}};
        QVERIFY(workspace.createJob("Profile editing", "custom", {extraRule}, "Operator policy"));
        const auto jobId = workspace.jobs().first().toMap().value("id").toString();
        QVERIFY(workspace.addPoint(jobId, "FOH", QUuid::createUuid().toString(),
            {{"microphone", "Test mic"}, {"interface", "Test interface"},
             {"calibrator", "Test calibrator"}, {"sourceSnapshot", QVariantMap{{"gain", 0}}},
             {"audienceLocation", fixtureDirectLocation("FOH")}}));
        provideTestQmlServices();
        QQmlApplicationEngine engine;
        qmlservices::provide(&workspace);
        qmlservices::provide(&worker);
        provideTestAppearance(false);
        qmlservices::provide(&m_noSources);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this,
            [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        engine.loadFromModule("OpenForkMeasure.Measurements", "MeasurementsWindow");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->show();
        const auto find = [&](const char *name) { return window->findChild<QObject *>(name); };
        QVERIFY(window->setProperty("page", "summary"));
        auto *edit = find("editMeasurementProfile");
        QVERIFY(edit);
        QVERIFY(QMetaObject::invokeMethod(edit, "clicked"));
        auto *profileDialog = find("measurementProfileDialog");
        QVERIFY(profileDialog);
        QTRY_VERIFY(profileDialog->property("visible").toBool());
        const auto profileControl = [&](const char *name) {
            return profileDialog->findChild<QObject *>(QString(name) == "applyMeasurementProfile" ?
                QString(name) : QString("jobProfile/") + name);
        };
        QVERIFY(profileControl("customLeqAThreshold")->setProperty("text", "400"));
        QVERIFY(QMetaObject::invokeMethod(profileControl("applyMeasurementProfile"), "clicked"));
        QTRY_VERIFY(!profileDialog->property("visible").toBool());
        auto savedProfile = workspace.jobs().first().toMap().value("profile").toMap();
        QCOMPARE(savedProfile.value("assessmentRules").toList().size(), 2);
        QCOMPARE(savedProfile.value("assessmentRules").toList().first().toMap(), extraRule);
        QCOMPARE(savedProfile.value("assessmentRules").toList().last().toMap().value("limitDb").toDouble(), 400.0);
        QVERIFY(QMetaObject::invokeMethod(edit, "clicked"));
        QVERIFY(profileControl("customLeqAComparison")->setProperty("currentIndex", 1));
        const auto extraInputName = QString("jobProfile/customExtraThreshold_extra-slow");
        auto *extraInput = findVisual(window->contentItem(), extraInputName, true);
        QVERIFY(extraInput);
        QVERIFY(extraInput->setProperty("text", "112"));
        auto *comparison = findVisual(window->contentItem(), "jobProfile/customComparison_extra-slow", true);
        QVERIFY(comparison);
        QVERIFY(QMetaObject::invokeMethod(comparison, "activated", Q_ARG(int, 1)));
        auto *metricChoice = profileControl("additionalThresholdMetric");
        QVERIFY(metricChoice);
        int shortIndex = -1;
        int availableIndex = 0;
        for (const auto &value : workspace.metricCatalog()) {
            const auto metric = value.toMap();
            if (!metric.value("customRule").toBool() || !metric.value("recordingAvailable").toBool())
                continue;
            if (metric.value("id") == "rollingLeqADb")
                shortIndex = availableIndex;
            ++availableIndex;
        }
        QVERIFY(shortIndex >= 0);
        QVERIFY(metricChoice->setProperty("currentIndex", shortIndex));
        QVERIFY(QMetaObject::invokeMethod(profileControl("addMeasurementThreshold"), "clicked"));
        QObject *shortLimit = nullptr;
        QTRY_VERIFY((shortLimit = findVisual(window->contentItem(),
            "jobProfile/customExtraThreshold_custom-rollingLeqADb", true)));
        QVERIFY(!profileControl("applyMeasurementProfile")->property("enabled").toBool());
        QVERIFY(shortLimit->setProperty("text", "92"));
        QTRY_VERIFY(profileControl("applyMeasurementProfile")->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(profileControl("applyMeasurementProfile"), "clicked"));
        QTRY_VERIFY(!profileDialog->property("visible").toBool());
        savedProfile = workspace.jobs().first().toMap().value("profile").toMap();
        const auto updatedRules = savedProfile.value("assessmentRules").toList();
        QCOMPARE(updatedRules.size(), 3);
        QCOMPARE(updatedRules.at(0).toMap().value("limitDb").toDouble(), 112.0);
        QCOMPARE(updatedRules.at(0).toMap().value("comparison").toString(), QString("less-than"));
        QCOMPARE(updatedRules.at(1).toMap().value("metric").toString(), QString("rollingLeqADb"));
        QCOMPARE(updatedRules.at(1).toMap().value("limitDb").toDouble(), 92.0);
        QCOMPARE(updatedRules.at(2).toMap().value("comparison").toString(), QString("less-than"));
        QVERIFY(QMetaObject::invokeMethod(edit, "clicked"));
        const auto profiles = workspace.profiles();
        int dinIndex = -1;
        for (int i = 0; i < profiles.size(); ++i)
            if (profiles[i].toMap().value("id").toString() == "din15905-5-2022")
                dinIndex = i;
        QVERIFY(dinIndex >= 0);
        QVERIFY(profileControl("measurementJobProfile")->setProperty("currentIndex", dinIndex));
        QVERIFY(QMetaObject::invokeMethod(profileControl("applyMeasurementProfile"), "clicked"));
        QTRY_VERIFY(!profileDialog->property("visible").toBool());
        QCOMPARE(workspace.jobs().first().toMap().value("profile").toMap().value("id").toString(),
                 "din15905-5-2022");
        QVERIFY(!findVisual(window->contentItem(), "editAudienceLocations"));
        auto *prepare = findVisual(window->contentItem(), "newLocalMeasurement", true);
        QVERIFY(prepare);
        QVERIFY(prepare->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(prepare, "clicked"));
        QTRY_VERIFY(find("prepareDialog")->property("visible").toBool());
        QVERIFY(find("prepareDialog")->property("modal").toBool());
        QVERIFY(find("operatorName")->setProperty("text", "Operator"));
        QVERIFY(QMetaObject::invokeMethod(find("confirmPreparation"), "clicked"));
        QTRY_VERIFY(!workspace.measurements().isEmpty());
        QVERIFY(!find("audienceCorrectionA"));
        QVERIFY(!find("audienceMicrophoneLocation"));
        const auto point = workspace.measurements().first().toMap().value("points").toList().first().toMap();
        auto *assistant = find("guidedLocationCorrection");
        QVERIFY(assistant);
        QVERIFY(QMetaObject::invokeMethod(assistant, "openFor", Q_ARG(QVariant, point)));
        QTRY_VERIFY(assistant->property("visible").toBool());
        QVERIFY(find("locationCorrectionSheet")->property("modal").toBool());
        QVERIFY(!find("startLocationCheck")->property("enabled").toBool());
        QVERIFY(find("locationSignalUnchanged"));
        QVERIFY(find("locationCorrectionTarget"));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void floatingPointControlsHonorLocale()
    {
        QTest::failOnWarning(QRegularExpression("should be coerced to void"));
        provideTestQmlServices();
        provideTestAppearance(false);
        QQmlEngine engine;
        QQmlComponent component(&engine, "OpenForkMeasure.Elements", "FloatSpinBox");
        std::unique_ptr<QObject> editor(component.createWithInitialProperties(
            {{"from", -90.0}, {"to", 90.0}, {"value", 6.5}, {"decimals", 1}}));
        QVERIFY2(editor, qPrintable(component.errorString()));
        QObject *spinBox = nullptr;
        for (auto *child : editor->findChildren<QObject *>()) {
            if (child->inherits("QQuickSpinBox")) {
                spinBox = child;
                break;
            }
        }
        QVERIFY(spinBox);
        for (const QLocale &locale : {QLocale("de_DE"), QLocale("en_US")}) {
            QVERIFY(spinBox->setProperty("locale", QVariant::fromValue(locale)));
            QCOMPARE(spinBox->property("displayText").toString(), locale.toString(6.5, 'f', 1));
            QJSValue parse = spinBox->property("valueFromText").value<QJSValue>();
            QVERIFY(parse.isCallable());
            const auto result = parse.call({QJSValue(locale.toString(-12.5, 'f', 1)),
                                            engine.toScriptValue(locale)});
            QVERIFY2(!result.isError(), qPrintable(result.toString()));
            QCOMPARE(result.toInt(), -125);
        }
    }

    void displayingGainDoesNotRoundAcousticAdjustment()
    {
        QTemporaryDir directory;
        provideTestQmlServices();
        QQmlApplicationEngine engine;
        provideTestAppearance(false);
        const auto qml = QString(
            "import QtQuick\nimport QtQuick.Controls\nimport OpenForkMeasure.Elements as Elements\n"
            "ApplicationWindow { id: root; visible: true; width: 400; height: 300; property real gain: 6.041199826\n"
            " Elements.FloatSpinBox { objectName: \"gain\"; from: -90; to: 90; decimals: 1;"
            " anchors.centerIn: parent; width: 160; height: 44;"
            " value: root.gain; onValueModified: function(newValue: real) { root.gain = newValue; } }\n}");
        engine.loadData(qml.toUtf8(), QUrl::fromLocalFile(directory.filePath("gain.qml")));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto *spinBox = window->findChild<QQuickItem *>("gain");
        QVERIFY(spinBox);
        QCOMPARE(window->property("gain").toDouble(), 6.041199826);
        QVERIFY(window->setProperty("gain", -33.958800174));
        QCOMPARE(window->property("gain").toDouble(), -33.958800174);
        QCOMPARE(spinBox->property("value").toDouble(), -33.958800174);

        // A user edit must not detach the field from the model it is bound to.
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
            spinBox->mapToScene(QPointF(spinBox->width() - 16, spinBox->height() / 2)).toPoint());
        QTRY_VERIFY(std::abs(window->property("gain").toDouble() + 33.9) < 1e-9);
        QVERIFY(window->setProperty("gain", 12.25));
        QCOMPARE(spinBox->property("value").toDouble(), 12.25);
    }

    void colorPickerKeepsItsModelBinding()
    {
        QTemporaryDir directory;
        provideTestQmlServices();
        provideTestAppearance(false);
        QQmlApplicationEngine engine;
        const auto qml = QString(
            "import QtQuick\nimport QtQuick.Controls\nimport OpenForkMeasure.Elements as Elements\n"
            "ApplicationWindow { id: root; visible: true; width: 400; height: 300;"
            " property color modelColor: \"#123456\";"
            " Elements.ColorPicker { objectName: \"colorPicker\"; anchors.centerIn: parent;"
            " color: root.modelColor;"
            " onColorEdited: function(selectedColor: color) { root.modelColor = selectedColor; } } }\n");
        engine.loadData(qml.toUtf8(), QUrl::fromLocalFile(directory.filePath("color-picker.qml")));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto *picker = window->findChild<QObject *>("colorPicker");
        QVERIFY(picker);

        QCOMPARE(picker->property("color").value<QColor>(), QColor("#123456"));
        QVERIFY(window->setProperty("modelColor", QColor("#345678")));
        QTRY_COMPARE(picker->property("color").value<QColor>(), QColor("#345678"));

        const QColor editedColor("#abcdef");
        QVERIFY(QMetaObject::invokeMethod(picker, "colorEdited", Qt::DirectConnection,
                                          Q_ARG(QColor, editedColor)));
        QCOMPARE(window->property("modelColor").value<QColor>(), editedColor);
        QVERIFY(window->setProperty("modelColor", QColor("#456789")));
        QTRY_COMPARE(picker->property("color").value<QColor>(), QColor("#456789"));
    }

    void inputErrorNotificationUsesBoolean()
    {
        provideTestQmlServices();
        SourceList sources(nullptr, false);
        auto source = std::make_shared<InputSource>(nullptr, false);
        qmlservices::provide(&sources);
        provideTestAppearance(false);
        QQmlEngine engine;
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine, "OpenForkMeasure.Source", "Input");
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> item(component.createWithInitialProperties({
            {"dataModel", QVariantMap{{"data", QVariant::fromValue(source.get())}}}}));
        QVERIFY2(item, qPrintable(component.errorString()));

        QSignalSpy errors(Notifier::getInstance(), &Notifier::errorReported);
        emit source->errorChanged(false);
        QCOMPARE(errors.size(), 0);
        emit source->errorChanged(true);
        QCOMPARE(errors.size(), 1);
        QVERIFY(errors.first().first().toString().contains("Device is not supported or busy"));
        QVERIFY(warnings.isEmpty());
    }

    void locationCheckUsesLiveLevelsAndAppliesCorrection()
    {
        
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());
        ObservationSources sources;
        sources.item->setLiveObservation({{"available", true}, {"slowADb", 70.0}, {"slowCDb", 72.0}});
        const auto sourceId = sources.item->uuid().toString(QUuid::WithoutBraces);
        const QVariantMap sourceSnapshot{{"gain", 0}, {"dataChanel", 1}, {"deviceName", "Fixture"}};
        QVERIFY(workspace.createJob("Location", "custom"));
        const auto jobId = workspace.jobs().first().toMap().value("id").toString();
        QVERIFY(workspace.addPoint(jobId, "FOH", sourceId,
            {{"microphone", "Mic"}, {"interface", "Input"}, {"calibrator", "Calibrator"},
             {"sourceSnapshot", sourceSnapshot}}));
        QVERIFY(workspace.prepareMeasurement(jobId, "Comparison", "Operator"));
        const auto measurementId = workspace.measurements().first().toMap().value("id").toString();
        const auto connectionName = "location-ui-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
        {
            auto connection = QSqlDatabase::addDatabase("QSQLITE", connectionName);
            connection.setDatabaseName(directory.filePath("workspace.sqlite"));
            QVERIFY(connection.open());
            QSqlQuery query(connection);
            query.prepare("UPDATE measurements SET created_utc=? WHERE id=?");
            query.addBindValue(QDateTime::currentDateTimeUtc().addSecs(-90).toString(Qt::ISODateWithMs));
            query.addBindValue(measurementId);
            QVERIFY(query.exec());
            query.finish();
            connection.close();
        }
        QSqlDatabase::removeDatabase(connectionName);
        QVERIFY(workspace.reload());
        const auto point = workspace.measurements().first().toMap().value("points").toList().first().toMap();
        const auto measurementPointId = point.value("id").toString();
        auto source = QJsonObject::fromVariantMap(sourceSnapshot);
        const auto originalSource = source;
        workspace.setRecordingSourceResolver([&](const QString &, const QJsonObject &expected,
                                                  QJsonObject &binding, QString &error) {
            if (expected != source) {
                error = "source changed";
                return false;
            }
            binding = {{"device", "fixture"}, {"channel", 1}, {"channels", 2}, {"sampleRate", 8000}};
            return true;
        });
        workspace.setLocationAdjuster([&](const QString &, const QJsonObject &expected,
                                           const QJsonObject &location, QJsonObject &updated, QString &error) {
            if (expected != source) {
                error = "source changed";
                return false;
            }
            source["locationCorrection"] = location;
            updated = source;
            return true;
        });
        const QVariantMap signal{{"kind", "external-pink-noise"}, {"unchangedConfirmed", true}};
        const auto writeCapture = [&](const QVariantMap &request, bool isTarget) {
            const auto captureId = request.value("measurementId").toString();
            const auto root = directory.filePath("worker/recordings/" + captureId);
            const auto specification = QJsonObject::fromVariantMap(request.value("points").toList().first().toMap());
            constexpr int rate = 8000;
            storage::TimeSeriesArchive archive(QDir(root).filePath(measurementPointId),
                {QUuid(measurementId), QUuid(measurementPointId), rate, specification.value("pascalsPerFullScale").toDouble()});
            QVERIFY(archive.open());
            const storage::SourceArchiveStart start{QUuid(specification.value("sourceId").toString()),
                specification.value("sourceSnapshot").toObject(), 2, 1, std::nullopt};
            QVERIFY(archive.recordSourceStart(start));
            const auto began = QDateTime::currentDateTimeUtc().addSecs(isTarget ? -30 : -60);
            QVector<math::EnergyInterval> intervals;
            for (int second = 0; second < 15; ++second) {
                math::EnergyInterval interval;
                interval.firstSample = quint64(second * rate);
                interval.sampleCount = rate;
                interval.sumSquaredFullScale = 0.001 * rate;
                interval.peakFullScale = std::sqrt(0.001);
                interval.utcStartMs = began.addSecs(second).toMSecsSinceEpoch();
                interval.monotonicStartNs = qint64(second) * 1000000000;
                const auto aMean = 0.00001 * (isTarget ? std::pow(10.0, 3.5 / 10) : 1.0);
                const auto cMean = 0.00002 * (isTarget ? std::pow(10.0, -2.0 / 10) : 1.0);
                interval.a = {true, aMean * rate, std::sqrt(aMean), 0, 0, 0, 0};
                interval.c = {true, cMean * rate, std::sqrt(cMean), 0, 0, 0, 0};
                intervals.append(interval);
            }
            QVERIFY(archive.append(intervals));
            const storage::SourceArchiveClosure closure{start.sourceId, start.sourceSnapshot, 2, 1,
                storage::SourceArchiveClosure::Reason::Stopped, quint64(15 * rate), 0, 0, false};
            QVERIFY(archive.finalize(closure));
            QVector<math::LocationBand> bands;
            for (const auto frequency : math::LocationCorrection::BandFrequencies) {
                // Twenty segments without a trend have 95 reverse arrangements on average.
                math::LocationBand band{frequency, 0.0, isTarget ? -60.0 : -63.5};
                band.independentEstimates = 40;
                band.segments = 20;
                band.reverseArrangements = 95;
                bands.append(band);
            }
            QVERIFY(archive.recordLocationSpectrum(bands));
            QFile file(QDir(root).filePath("measurement.json"));
            QVERIFY(file.open(QIODevice::WriteOnly));
            const QJsonObject manifest{{"schema", 1}, {"kind", "unvalidated-recording"},
                {"measurementId", captureId}, {"request", QJsonObject::fromVariantMap(request)},
                {"state", "stopped"}, {"startedUtc", began.toString(Qt::ISODateWithMs)},
                {"updatedUtc", began.addSecs(15).toString(Qt::ISODateWithMs)}};
            QVERIFY(file.write(QJsonDocument(manifest).toJson()) > 0);
        };
        const auto baseline = workspace.prepareLocationCheck(measurementPointId, "measurement", "FOH", 15, signal);
        QVERIFY2(!baseline.isEmpty(), qPrintable(workspace.lastError()));
        writeCapture(baseline, false);
        const auto target = workspace.prepareLocationCheck(measurementPointId, "target", "Audience", 15, signal,
                                                            baseline.value("measurementId").toString());
        QVERIFY2(!target.isEmpty(), qPrintable(workspace.lastError()));
        writeCapture(target, true);
        const auto baselineResult = workspace.inspectLocationCheck(measurementPointId, baseline.value("measurementId").toString());
        QVERIFY2(!baselineResult.isEmpty(), qPrintable(workspace.lastError()));
        const auto targetResult = workspace.inspectLocationCheck(measurementPointId, target.value("measurementId").toString());
        QVERIFY2(!targetResult.isEmpty(), qPrintable(workspace.lastError()));

        provideTestQmlServices();
        qmlservices::provide(&workspace);
        qmlservices::provide(&sources.list);
        provideTestAppearance(false);
        workspace::WorkspaceProxy proxy;
        proxy.setLocalWorkspace(&workspace);
        // The fixture transfer is a flat 3.5 dB, so every curve previews the same correction.
        const auto preview = proxy.locationTransferPreview(baselineResult, targetResult);
        QVERIFY(preview.available);
        QVERIFY(std::abs(preview.correctionA - 3.5) < 1e-9);
        QVERIFY(std::abs(preview.correctionC - 3.5) < 1e-9);
        QVERIFY(std::abs(preview.correctionZ - 3.5) < 1e-9);
        QCOMPARE(preview.bandCount, int(math::LocationCorrection::BandFrequencies.size()));
        // Two captures of 40 independent estimates: 4.343 / sqrt(40) per capture, combined in quadrature.
        QVERIFY(std::abs(preview.randomErrorDb - std::hypot(4.3429448, 4.3429448) / std::sqrt(40.0)) < 1e-6);
        QVERIFY(!proxy.locationTransferPreview({}, targetResult).available);
        QSignalSpy finished(&proxy, &workspace::WorkspaceProxy::commandFinished);
        QVERIFY(!proxy.inspectLocationCheck(measurementPointId, baseline.value("measurementId").toString()).isEmpty());
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.first().at(2).toString(), QString("completed"));
        QQmlEngine engine;
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine, "OpenForkMeasure.Measurements", "LocationCheck");
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> editor(component.createWithInitialProperties({{"backend", QVariant::fromValue(&proxy)}}));
        QVERIFY2(editor, qPrintable(component.errorString()));
        QVERIFY(QMetaObject::invokeMethod(editor.get(), "openFor", Q_ARG(QVariant, QVariant(point))));
        QVERIFY(editor->property("expanded").toBool());
        QVERIFY(QMetaObject::invokeMethod(editor.get(), "refreshLevel"));
        const auto live = editor->property("liveLevel").toMap();
        QCOMPARE(live.value("aDb").toDouble(), 70.0);
        QCOMPARE(live.value("cDb").toDouble(), 72.0);
        auto *background = editor->findChild<QObject *>("locationMeasureBackground");
        QVERIFY(background);
        QVERIFY(QMetaObject::invokeMethod(background, "clicked"));
        sources.item->setLiveObservation({{"available", true}, {"slowADb", 82.0}, {"slowCDb", 85.0}});
        QVERIFY(QMetaObject::invokeMethod(editor.get(), "refreshLevel"));
        QCOMPARE(editor->property("signalAboveBackground").toDouble(), 13.0);

        QVERIFY(editor->setProperty("measurementCapture", baselineResult));
        auto invalidTarget = targetResult;
        invalidTarget["captureId"] = QUuid::createUuid().toString(QUuid::WithoutBraces);
        QVERIFY(editor->setProperty("target", invalidTarget));
        QVERIFY(editor->findChild<QObject *>("microphoneReturnedToMonitoringLocation")->setProperty("checked", true));
        auto *apply = editor->findChild<QObject *>("applyMeasuredLocation");
        QVERIFY(apply);
        QVERIFY(QMetaObject::invokeMethod(apply, "clicked"));
        QVERIFY(editor->property("expanded").toBool());
        QVERIFY(!editor->property("error").toString().isEmpty());
        QCOMPARE(source, originalSource);
        QVERIFY(editor->setProperty("target", targetResult));
        QVERIFY(QMetaObject::invokeMethod(apply, "clicked"));
        QVERIFY(!editor->property("expanded").toBool());
        // The synthetic transfer is flat, so every curve receives the same correction.
        const auto correction = math::LocationCorrection::fromJson(
            source.value("locationCorrection").toObject());
        QVERIFY(std::abs(correction.correctionDb(Weighting::A) - 3.5) < 1e-10);
        QVERIFY(std::abs(correction.correctionDb(Weighting::C) - 3.5) < 1e-10);
        QVERIFY(std::abs(correction.correctionDb(Weighting::Z) - 3.5) < 1e-10);
        QCOMPARE(source.value("gain"), originalSource.value("gain"));
        QVERIFY(warnings.isEmpty());
    }

    void proxyObservationsAndWorkerErrors()
    {
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());
        worker::WorkerClient first(directory.filePath("first"), {}, {});
        worker::WorkerClient second(directory.filePath("second"), {}, {});
        remote::Client remote(nullptr);
        remote.setDiscoveryEnabled(false);
        workspace::WorkspaceProxy proxy;
        proxy.setLocalWorkspace(&workspace);
        proxy.setLocalWorker(&first);
        const auto localId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const auto remoteId = QUuid::createUuid().toString(QUuid::WithoutBraces);

        proxy.observeRecording(localId, "dialog");
        QCOMPARE(first.recordingFor(localId).value("observerCount").toInt(), 1);
        proxy.setRemoteHost(&remote);
        QCOMPARE(first.recordingFor(localId).value("observerCount").toInt(), 0);
        proxy.observeRecording(remoteId, "dialog");
        QVERIFY(!first.recordings().contains(remoteId));
        proxy.setRemoteHost(nullptr);
        proxy.observeRecording(localId, "dialog");
        QCOMPARE(first.recordingFor(localId).value("observerCount").toInt(), 1);
        proxy.setLocalWorker(&second);
        QCOMPARE(first.recordingFor(localId).value("observerCount").toInt(), 0);
        proxy.observeRecording(localId, "dialog");
        QCOMPARE(second.recordingFor(localId).value("observerCount").toInt(), 1);
        proxy.releaseRecording(localId, "dialog");
        QCOMPARE(second.recordingFor(localId).value("observerCount").toInt(), 0);
        {
            workspace::WorkspaceProxy window;
            window.setLocalWorker(&second);
            window.observeRecording(localId, "window");
            QCOMPARE(second.recordingFor(localId).value("observerCount").toInt(), 1);
        }
        QCOMPARE(second.recordingFor(localId).value("observerCount").toInt(), 0);

        QVERIFY(!proxy.stopRecording("invalid"));
        QVERIFY(proxy.lastError().contains("valid recording ID"));
        QVERIFY(!second.lastError().isEmpty());
        proxy.clearError();
        QVERIFY(proxy.lastError().isEmpty());
        QVERIFY(!second.lastError().isEmpty());
        QVERIFY(!proxy.renameJob("missing", "Example"));
        QVERIFY(!proxy.lastError().isEmpty());
        QVERIFY(!proxy.lastError().contains("valid recording ID"));

        proxy.setLocalWorker(nullptr);
        QCoreApplication::processEvents();
        QSignalSpy finished(&proxy, &workspace::WorkspaceProxy::commandFinished);
        const auto requestId = proxy.captureLocation("missing", "measurement", "FOH", 20, {}, {});
        QCOMPARE(finished.size(), 0);
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.first().at(0).toString(), requestId);
        QCOMPARE(finished.first().at(2).toString(), QString("failed"));
        QVERIFY(finished.first().at(3).toString().contains("worker"));

        finished.clear();
        const auto payloadId = proxy.call("inspectLocation", {{"measurementPointId", "missing"}, {"captureId", "invalid"}});
        QCOMPARE(finished.size(), 0);
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.first().at(0).toString(), payloadId);
        QCOMPARE(finished.first().at(2).toString(), QString("failed"));
        QVERIFY(!finished.first().at(3).toString().isEmpty());

        finished.clear();
        const auto clipping = proxy.clippingEvents("missing", "missing");
        QVERIFY(!clipping.value("error").toString().isEmpty());
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.first().at(2).toString(), QString("failed"));
        QCOMPARE(finished.first().at(3).toString(), clipping.value("error").toString());

        QVERIFY(proxy.clippingEventsAsync("missing", "missing").isEmpty());
        QVERIFY(!proxy.lastError().isEmpty());

        workspace::WorkspaceProxy unavailable;
        QSignalSpy unavailableFinished(&unavailable, &workspace::WorkspaceProxy::commandFinished);
        QVERIFY(unavailable.prepareRecording("missing", true).isEmpty());
        QTRY_COMPARE(unavailableFinished.size(), 1);
        QCOMPARE(unavailableFinished.first().at(2).toString(), QString("failed"));
        QVERIFY(!unavailableFinished.first().at(3).toString().isEmpty());
        unavailable.clearError();
        QSignalSpy unavailableReports(&unavailable, &workspace::WorkspaceProxy::reportExportFinished);
        QVERIFY(!unavailable.exportReport("missing", {}, "en", true).isEmpty());
        QTRY_COMPARE(unavailableReports.size(), 1);
        QVERIFY(unavailableReports.first().at(1).toMap().value("error").toString().contains("workspace"));
    }

    void recordingObservationFollowsBackend()
    {
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());
        worker::WorkerClient first(directory.filePath("first"), {}, {});
        worker::WorkerClient second(directory.filePath("second"), {}, {});
        remote::Client remote(nullptr);
        remote.setDiscoveryEnabled(false);
        workspace::WorkspaceProxy proxy;
        proxy.setLocalWorkspace(&workspace);
        proxy.setLocalWorker(&first);
        provideTestQmlServices();
        provideTestAppearance(false);
        QQmlEngine engine;
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import OpenForkMeasure
            import OpenForkMeasure.Measurements as Measurement
            ApplicationWindow {
                property WorkspaceProxy testBackend
                visible: true
                width: 800
                height: 600
                Measurement.Recording { objectName: "recording"; backend: testBackend }
            }
        )", inlineUrl("RecordingObservation.qml"));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> window(component.createWithInitialProperties(
            {{"testBackend", QVariant::fromValue(&proxy)}}));
        QVERIFY2(window, qPrintable(component.errorString()));
        auto *dialog = window->findChild<QObject *>("recording");
        QVERIFY(dialog);
        const auto measurementId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        QVERIFY(dialog->setProperty("measurement", QVariantMap{{"id", measurementId}, {"state", "recording-requested"},
            {"name", "Synthetic"}, {"profile", QVariantMap{{"name", "Custom"}, {"assessmentRules", QVariantList{}}}},
            {"points", QVariantList{}}}));
        QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
        QTRY_COMPARE(first.recordingFor(measurementId).value("observerCount").toInt(), 1);
        proxy.setRemoteHost(&remote);
        QTRY_COMPARE(first.recordingFor(measurementId).value("observerCount").toInt(), 0);
        proxy.setRemoteHost(nullptr);
        QTRY_COMPARE(first.recordingFor(measurementId).value("observerCount").toInt(), 1);
        proxy.setLocalWorker(&second);
        QTRY_COMPARE(first.recordingFor(measurementId).value("observerCount").toInt(), 0);
        QTRY_COMPARE(second.recordingFor(measurementId).value("observerCount").toInt(), 1);
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTRY_COMPARE(second.recordingFor(measurementId).value("observerCount").toInt(), 0);
        QVERIFY(warnings.isEmpty());
    }

    void guidedChecksWarnWhenHostChanges()
    {
        TestWorkerServer worker;
        QVERIFY(worker.start());
        const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        worker.update(id, {{"state", "stopped"}});
        QVERIFY(worker.client.observeRecording(id, "fixture"));
        QTRY_COMPARE(worker.client.recordingFor(id).value("state").toString(), QString("stopped"));

        remote::Client originalHost(nullptr);
        originalHost.setDiscoveryEnabled(false);
        workspace::WorkspaceProxy proxy;
        proxy.setLocalWorker(&worker.client);
        proxy.setRemoteHost(&originalHost);
        bool incomingStoppedSeen = false;
        bool incomingAppearedInactive = false;
        QObject *calibration = nullptr;
        QObject *location = nullptr;
        connect(&proxy, &workspace::WorkspaceProxy::remoteHostChanged, &proxy, [&]() {
            emit proxy.recordingsChanged();
            incomingStoppedSeen = proxy.recordings().value(id).toMap().value("state") == "stopped";
            if (incomingStoppedSeen && calibration && location)
                incomingAppearedInactive = !calibration->property("captureActive").toBool() &&
                    !location->property("activeCapture").toBool();
        });

        provideTestQmlServices();
        provideTestAppearance(false);
        QQmlEngine engine;
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import OpenForkMeasure
            import OpenForkMeasure.Measurements as Measurement
            ApplicationWindow {
                id: window
                required property WorkspaceProxy testBackend
                Measurement.CapturedCheck { objectName: "calibration"; backend: window.testBackend }
                Measurement.LocationCheck { objectName: "location"; backend: window.testBackend }
            }
        )", inlineUrl("GuidedCheckHostSwitch.qml"));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> window(component.createWithInitialProperties(
            {{"testBackend", QVariant::fromValue(&proxy)}}));
        QVERIFY2(window, qPrintable(component.errorString()));
        calibration = window->findChild<QObject *>("calibration");
        location = window->findChild<QObject *>("location");
        QVERIFY(calibration);
        QVERIFY(location);
        QSignalSpy calibrationWarnings(calibration, SIGNAL(contextWarning(QString)));
        QSignalSpy locationWarnings(location, SIGNAL(contextWarning(QString)));
        QVERIFY(calibrationWarnings.isValid());
        QVERIFY(locationWarnings.isValid());
        QVERIFY(calibration->setProperty("operationId", id));
        QVERIFY(location->setProperty("operationId", id));
        QVERIFY(calibration->property("captureActive").toBool());
        QVERIFY(location->property("activeCapture").toBool());

        proxy.setRemoteHost(nullptr);
        QVERIFY(incomingStoppedSeen);
        QVERIFY(incomingAppearedInactive);
        QCOMPARE(calibrationWarnings.size(), 1);
        QCOMPARE(locationWarnings.size(), 1);
        QVERIFY(calibrationWarnings.first().first().toString().contains("original host"));
        QVERIFY(locationWarnings.first().first().toString().contains("original host"));
        QVERIFY(calibration->property("operationId").toString().isEmpty());
        QVERIFY(location->property("operationId").toString().isEmpty());

        proxy.setRemoteHost(&originalHost);
        QVERIFY(calibration->setProperty("operationId", id));
        QVERIFY(location->setProperty("operationId", id));
        QVERIFY(calibration->setProperty("captureInspected", true));
        QVERIFY(location->setProperty("inspected", true));
        proxy.setRemoteHost(nullptr);
        QCOMPARE(calibrationWarnings.size(), 1);
        QCOMPARE(locationWarnings.size(), 1);
        QVERIFY(warnings.isEmpty());
    }

    void workspaceDisplaysContextWarnings()
    {
        provideTestQmlServices();
        provideTestAppearance(false);
        QQmlEngine engine;
        QSignalSpy warnings(&engine, &QQmlEngine::warnings);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import OpenForkMeasure.Measurements as Measurement
            ApplicationWindow {
                width: 900
                height: 700
                visible: true
                Measurement.MeasurementsView { anchors.fill: parent }
            }
        )", inlineUrl("ContextWarnings.qml"));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.get());
        QVERIFY(window);
        auto *pane = root->findChild<QObject *>("measurementsView");
        auto *calibration = root->findChild<QObject *>("capturedCheckDialog");
        auto *location = root->findChild<QObject *>("guidedLocationCorrection");
        auto *preparation = root->findChild<QObject *>("setupPane");
        QVERIFY(pane);
        QVERIFY(calibration);
        QVERIFY(location);
        QVERIFY(preparation);
        auto *proxy = qvariant_cast<workspace::WorkspaceProxy *>(preparation->property("backend"));
        QVERIFY(proxy);
        auto *label = qobject_cast<QQuickItem *>(findVisual(window->contentItem(), "measurementContextWarning"));
        auto *dismiss = findVisual(window->contentItem(), "dismissMeasurementContextWarning");
        QVERIFY(label);
        QVERIFY(dismiss);

        for (auto *editor : {calibration, location}) {
            const QString message = "Synthetic guided check warning";
            QVERIFY(QMetaObject::invokeMethod(editor, "contextWarning", Q_ARG(QString, message)));
            QCOMPARE(pane->property("contextWarning").toString(), message);
            QTRY_VERIFY(label->isVisible());
            QCOMPARE(label->property("text").toString(), message);
            QVERIFY(QMetaObject::invokeMethod(dismiss, "clicked"));
            QTRY_VERIFY(!label->isVisible());
        }

        const QString message = "Check the original host";
        emit proxy->commandFinished("request", "stopRecording", "unknown", message, {});
        QCOMPARE(pane->property("contextWarning").toString(), message);
        QTRY_VERIFY(label->isVisible());
        QVERIFY(QMetaObject::invokeMethod(dismiss, "clicked"));
        QTRY_VERIFY(!label->isVisible());
        QVERIFY(warnings.isEmpty());
    }

    void scrollingMeasurementHistory()
    {
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        worker::WorkerClient worker(directory.filePath("worker"), {}, {});
        QVERIFY(workspace.initialize());
        QVERIFY(workspace.createJob("History", "custom",
            {QVariantMap{{"id", "sampled-c"}, {"metric", "sampledPeakCDb"},
                {"limitDb", 200.0}, {"comparison", "less-or-equal"}}}, "GUI test"));
        const auto jobId = workspace.jobs().first().toMap().value("id").toString();
        QVERIFY(workspace.addPoint(jobId, "BlackHole", QUuid::createUuid().toString(),
            {{"microphone", "Loopback"}, {"interface", "BlackHole"}, {"calibrator", "Not used"},
             {"sourceSnapshot", QVariantMap{{"gain", 0}, {"dataChannel", 1}}}}));
        for (int i = 0; i < 4; ++i)
            QVERIFY(workspace.prepareMeasurement(jobId, QString("Measurement %1").arg(i), "GUI test"));
        provideTestQmlServices();
        QQmlApplicationEngine engine;
        qmlservices::provide(&workspace);
        qmlservices::provide(&worker);
        provideTestAppearance(true);
        qmlservices::provide(&m_noSources);
        engine.loadFromModule("OpenForkMeasure.Measurements", "MeasurementsWindow");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(1200, 1000);
        QVERIFY(window->setProperty("selectedMeasurementId", workspace.measurements().first().toMap().value("id")));
        QVERIFY(window->setProperty("page", "summary"));
        window->show();
        QTest::qWait(250);
        auto *scroll = window->findChild<QObject *>("measurementJobScroll");
        QVERIFY(scroll);
        auto *flickable = qvariant_cast<QObject *>(scroll->property("contentItem"));
        QVERIFY(flickable);
        auto *action = qobject_cast<QQuickItem *>(findVisual(window->contentItem(), "measurementRecording"));
        QVERIFY(action);
        const auto bottom = action->mapToItem(qobject_cast<QQuickItem *>(flickable), QPointF(0, action->height())).y();
        QVERIFY2(bottom <= flickable->property("contentHeight").toDouble(),
            qPrintable(QString("First recording action bottom %1 exceeds scrollable height %2")
                .arg(bottom).arg(flickable->property("contentHeight").toDouble())));
        QCOMPARE(worker.connectionState(), QString("disconnected"));
        QVERIFY(action->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(action, "clicked"));
        auto *setup = window->findChild<QObject *>("recordingDialog");
        QVERIFY(setup);
        QTRY_VERIFY(setup->property("visible").toBool());
    }

    void measurementPresetsFillTheirNumericGrid()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import OpenForkMeasure.Measurements as Measurement
            Measurement.MeasurementLayouts {}
        )", inlineUrl("MeasurementLayoutsTest.qml"));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> layouts(component.create());
        QVERIFY(layouts);
        // The meter table has no empty tiles; a partly filled grid used to repeat its default meter.
        for (const auto &[profile, history, rows, columns] : {
                 std::tuple{QVariantMap{{"id", "custom"}, {"kind", "custom"}}, false, 2, 3},
                 std::tuple{QVariantMap{}, false, 2, 3}}) {
            QVariantList presets;
            QVERIFY(QMetaObject::invokeMethod(layouts.get(), "presets", Q_RETURN_ARG(QVariantList, presets),
                Q_ARG(QVariant, profile), Q_ARG(bool, history),
                Q_ARG(workspace::WorkspaceProxy *, nullptr)));
            QVERIFY(!presets.isEmpty());
            for (const auto &preset : presets) {
                const auto chart = preset.toMap().value("charts").toList().first().toMap();
                const auto cells = std::count_if(chart.keyBegin(), chart.keyEnd(),
                    [](const QString &key) { return key.endsWith("/type"); });
                QCOMPARE(chart.value("rows").toInt() * chart.value("columns").toInt(), int(cells));
            }
            const auto standard = presets.first().toMap().value("charts").toList().first().toMap();
            QCOMPARE(standard.value("rows").toInt(), rows);
            QCOMPARE(standard.value("columns").toInt(), columns);
            QCOMPARE(standard.value("0/0/type").toString(), QString("RMS"));
        }
    }

    void measurementPresetsFitEveryProfile()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import OpenForkMeasure.Measurements as Measurement
            Measurement.MeasurementLayouts {}
        )", inlineUrl("MeasurementLayoutsCatalogTest.qml"));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> layouts(component.create());
        QVERIFY(layouts);
        workspace::WorkspaceProxy proxy;
        const auto leaves = [](const auto &self, const QVariantMap &node, QList<int> &charts) -> void {
            if (node.contains("chart"))
                charts.append(node.value("chart").toInt());
            else {
                self(self, node.value("first").toMap(), charts);
                self(self, node.value("second").toMap(), charts);
            }
        };
        const auto cells = [](const QVariantMap &chart) {
            return int(std::count_if(chart.keyBegin(), chart.keyEnd(),
                [](const QString &key) { return key.endsWith("/type"); }));
        };
        const auto profiles = assessment::profileCatalog();
        QVERIFY(!profiles.isEmpty());
        for (const auto &entry : profiles) {
            const auto profile = entry.toObject().toVariantMap();
            for (const bool history : {false, true}) {
                const auto name = QString("%1 %2").arg(profile.value("id").toString(), history ? "history" : "live");
                QVariantList presets;
                QVERIFY(QMetaObject::invokeMethod(layouts.get(), "presets", Q_RETURN_ARG(QVariantList, presets),
                    Q_ARG(QVariant, profile), Q_ARG(bool, history), Q_ARG(workspace::WorkspaceProxy *, &proxy)));
                // The first start offers one standard layout per profile.
                QVERIFY2(presets.size() == 1, qPrintable(name));
                const auto preset = presets.first().toMap();
                QCOMPARE(preset.value("id").toString(), QString("standard"));
                const auto charts = preset.value("charts").toList();
                QList<int> used;
                leaves(leaves, preset.value("layout").toMap(), used);
                std::sort(used.begin(), used.end());
                QCOMPARE(used.size(), int(charts.size()));
                for (int index = 0; index < charts.size(); ++index) {
                    QCOMPARE(used.at(index), index);
                    const auto chart = charts.at(index).toMap();
                    if (chart.value("type").toString() == "Numeric")
                        QVERIFY2(chart.value("rows").toInt() * chart.value("columns").toInt() == cells(chart), qPrintable(name));
                }
                const auto grid = charts.first().toMap();
                if (history) {
                    // One row of recorded values above the timeline.
                    QCOMPARE(charts.size(), 2);
                    QVERIFY2(cells(grid) >= 3, qPrintable(name));
                    if (cells(grid) <= 4)
                        QCOMPARE(grid.value("rows").toInt(), 1);
                } else if (charts.size() == 3) {
                    // The profile's values in 2x2 and its leading rule beside them.
                    QCOMPARE(grid.value("rows").toInt(), 2);
                    QCOMPARE(grid.value("columns").toInt(), 2);
                    QCOMPARE(cells(charts.at(2).toMap()), 1);
                } else {
                    QVERIFY2(charts.size() == 2, qPrintable(name));
                }
            }
        }
        // A profile with a clock window leads with that window: DIN 15905-5 in live and history.
        const auto din = std::find_if(profiles.begin(), profiles.end(),
            [](const QJsonValue &entry) { return entry.toObject().value("id").toString() == "din15905-5-2022"; });
        QVERIFY(din != profiles.end());
        QVariantList live;
        QVERIFY(QMetaObject::invokeMethod(layouts.get(), "presets", Q_RETURN_ARG(QVariantList, live),
            Q_ARG(QVariant, din->toObject().toVariantMap()), Q_ARG(bool, false), Q_ARG(workspace::WorkspaceProxy *, &proxy)));
        const auto lead = live.first().toMap().value("charts").toList().at(2).toMap();
        QCOMPARE(lead.value("0/0/type").toString(), QString("Leq Raster"));
        QCOMPARE(lead.value("0/0/maximum").toBool(), false);
        const auto grid = live.first().toMap().value("charts").toList().first().toMap();
        QCOMPARE(grid.value("0/0/type").toString(), QString("Leq Raster"));
        QCOMPARE(grid.value("0/0/maximum").toBool(), true);
        QCOMPARE(grid.value("0/1/type").toString(), QString("Peak"));
        QCOMPARE(grid.value("1/0/type").toString(), QString("Leq"));
        QCOMPARE(grid.value("1/1/type").toString(), QString("Peak"));
        QCOMPARE(grid.value("1/1/maximum").toBool(), false);
    }

    void displayingRecordedLevels()
    {
        provideTestQmlServices();
        QQmlEngine engine;
        provideTestAppearance(false);
        // Rules do not rearrange the user's tiles; a tile showing a rule's value
        // is marked and uses the rule's limit, every other tile stays free.
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import OpenForkMeasure
            import OpenForkMeasure.Meters as SPL
            SPL.Grid {
                objectName: "levels"
                width: 1000
                height: 200
                measurementsMode: true
                rules: [
                    {metric: "leqADb", label: "LAeq", limitDb: 99, profileName: "DIN"},
                    {metric: "lcpeakInterpolatedEstimateDb", label: "LCpeak", limitDb: 135}
                ]
            }
        )", inlineUrl("RecordedLevelsTest.qml"));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> panel(component.create());
        QVERIFY2(panel, qPrintable(component.errorString()));
        auto *item = qobject_cast<QQuickItem *>(panel.get());
        QVERIFY(item);
        auto *model = item->findChild<MeterTableModel *>();
        QVERIFY(model);
        QCOMPARE(model->columns(), MeterTableModel::DefaultColumns);
        QCOMPARE(model->rows(), MeterTableModel::DefaultRows);
        auto *leq = model->data(model->index(0, 0), MeterTableModel::MeterRole)
                        .value<Chart::MeterPlot *>();
        QVERIFY(leq);
        QVERIFY(leq->measurementsMode());
        QVERIFY(!leq->getAvailableTypes().toStringList().contains("Gain"));
        QVERIFY(!leq->profileMatched());
        leq->setThreshold(70.0f);
        leq->setChoiceIndex(0);
        QVERIFY(leq->profileMatched());
        QCOMPARE(leq->typeName(), QString("Leq"));
        QCOMPARE(leq->timeName(), math::Leq::totalTimeName());
        QCOMPARE(leq->threshold(), 99.0f);
        QCOMPARE(leq->profileName(), QString("DIN"));
        leq->setType(QStringLiteral("RMS"));
        QCOMPARE(leq->threshold(), 70.0f);
        auto *peak = model->data(model->index(0, 1), MeterTableModel::MeterRole)
                         .value<Chart::MeterPlot *>();
        QVERIFY(peak);
        peak->setChoiceIndex(1);
        QVERIFY(peak->maximum());
        QVERIFY(peak->interpolated());
        QCOMPARE(peak->curveName(), QString("C"));
        QCOMPARE(peak->threshold(), 135.0f);
    }

    void displayingProfileLevels_data()
    {
        QTest::addColumn<int>("width");
        QTest::addColumn<bool>("dark");
        for (int width : {300, 760})
            for (bool dark : {false, true})
                QTest::newRow(qPrintable(QString("%1-%2").arg(width).arg(dark))) << width << dark;
    }

    void displayingProfileLevels()
    {
        QFETCH(int, width);
        QFETCH(bool, dark);
        provideTestQmlServices();
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("testDark", dark);
        provideTestAppearance(dark);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this,
            [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        QQmlComponent component(&engine);
        // Tiles showing an audience profile's clock window and peak are marked.
        component.setData(R"(
            import QtQuick
            import QtQuick.Window
            import QtQuick.Controls.Material
            import OpenForkMeasure.Meters as SPL
            Window {
                Material.theme: testDark ? Material.Dark : Material.Light
                SPL.Grid {
                    objectName: "profilePanel"
                    width: parent.width
                    height: 200
                    measurementsMode: true
                    rules: [
                        {metric: "clock30mA", label: "LAeq,30min", limitDb: 99},
                        {metric: "lcpeakInterpolatedEstimateDb", label: "LCpeak", limitDb: 135}
                    ]
                }
            }
        )", inlineUrl("ProfileLevelsTest.qml"));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(object.get());
        QVERIFY(window);
        window->resize(width, 400);
        window->show();
        QTest::qWait(100);
        auto *panel = object->findChild<QQuickItem *>("profilePanel");
        QVERIFY(panel);
        auto *model = panel->findChild<MeterTableModel *>();
        QVERIFY(model);
        model->setColumns(2);
        auto *windowTile = model->data(model->index(0, 0), MeterTableModel::MeterRole)
                               .value<Chart::MeterPlot *>();
        QVERIFY(windowTile);
        windowTile->setChoiceIndex(0);
        QCOMPARE(windowTile->typeName(), QString("Leq Raster"));
        QCOMPARE(windowTile->curveName(), QString("A"));
        QCOMPARE(windowTile->threshold(), 99.0f);
        auto *peakTile = model->data(model->index(0, 1), MeterTableModel::MeterRole)
                             .value<Chart::MeterPlot *>();
        QVERIFY(peakTile);
        peakTile->setChoiceIndex(1);
        QCOMPARE(peakTile->curveName(), QString("C"));
        QCOMPARE(peakTile->threshold(), 135.0f);
        const std::function<int(QQuickItem *)> markedTitles = [&](QQuickItem *item) {
            int count = item->objectName() == QLatin1String("numericMeterTitle") && item->isVisible() &&
                item->property("text").toString().startsWith(QStringLiteral("● "));
            for (auto *child : item->childItems())
                count += markedTitles(child);
            return count;
        };
        QTRY_COMPARE(markedTitles(panel), 2);
        const auto screenshotDirectory = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
        if (!screenshotDirectory.isEmpty())
            QVERIFY(window->grabWindow().save(QDir(screenshotDirectory).filePath(
                QString("profile-levels-%1-%2.png").arg(width).arg(dark))));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void rejectedStartRetainsRecordingRecovery_data()
    {
        QTest::addColumn<bool>("eventAudio");
        QTest::newRow("no-threshold") << false;
        QTest::newRow("event-audio-opt-in") << true;
    }

    void rejectedStartRetainsRecordingRecovery()
    {
        QFETCH(bool, eventAudio);
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        workspace.setRecordingSourceResolver([](const QString &, const QJsonObject &, QJsonObject &binding, QString &) {
            binding = {{"device", "fixture"}, {"channel", 0}, {"channels", 1}, {"sampleRate", 48000}};
            return true;
        });
        QVERIFY(workspace.initialize());
        const QVariantList rules = eventAudio ? QVariantList{QVariantMap{
            {"id", "peak"}, {"metric", "sampledPeakCDb"},
            {"limitDb", 140.0}, {"comparison", "less-or-equal"}}} : QVariantList{};
        QVERIFY(workspace.createJob("Recovery", "custom", rules, eventAudio ? "Test policy" : ""));
        const auto jobId = workspace.jobs().first().toMap().value("id").toString();
        QVERIFY(workspace.addPoint(jobId, "FOH", QUuid::createUuid().toString(),
            {{"microphone", "Test mic"}, {"interface", "Test interface"},
             {"calibrator", "Test calibrator"}, {"sourceSnapshot", QVariantMap{{"gain", 0}}}}));
        QVERIFY(workspace.prepareMeasurement(jobId, "Rejected start", "Operator"));
        const auto measurement = workspace.measurements().first().toMap();
        const auto id = measurement.value("id").toString();
        const auto measurementPointId = measurement.value("points").toList().first().toMap().value("id").toString();
        TestWorkerServer worker;
        QVERIFY(worker.start());
        QTRY_COMPARE_WITH_TIMEOUT(worker.client.connectionState(), QString("ready"), 10000);
        provideTestQmlServices();
        QQmlApplicationEngine engine;
        qmlservices::provide(&workspace);
        qmlservices::provide(&worker.client);
        provideTestAppearance(false);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this,
            [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        engine.loadData(QString(
            "import QtQuick\nimport QtQuick.Controls\nimport OpenForkMeasure\nimport OpenForkMeasure.Measurements as Measurement\n"
            "ApplicationWindow { id: harness; width: 900; height: 700; visible: true;"
            " property var backend: MeasurementWorkspace\n"
            " Measurement.Recording { objectName: \"recordingSetup\";"
            " backend: WorkspaceProxy { localWorkspace: MeasurementWorkspace; localWorker: MeasurementWorker } }\n}\n").toUtf8(),
            QUrl::fromLocalFile(directory.filePath("recording-recovery.qml")));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *dialog = engine.rootObjects().first()->findChild<QObject *>("recordingSetup");
        QVERIFY(dialog);
        QSignalSpy started(dialog, SIGNAL(recordingStarted(QString)));
        QVERIFY(QMetaObject::invokeMethod(dialog, "openFor", Q_ARG(QVariant, measurement)));
        QTRY_VERIFY(dialog->property("visible").toBool());
        QVERIFY(dialog->setProperty("scales", QVariantMap{{measurementPointId, 2.0}}));
        auto *confirmation = dialog->findChild<QObject *>("confirmRecording");
        QVERIFY(confirmation);
        QVERIFY(confirmation->setProperty("checked", true));
        auto *audio = dialog->findChild<QObject *>("enableEventAudio");
        auto *budget = dialog->findChild<QObject *>("eventAudioBudgetMiB");
        QVERIFY(audio && budget);
        QVERIFY(!audio->property("checked").toBool());
        QCOMPARE(audio->property("enabled").toBool(), eventAudio);
        if (eventAudio) {
            QVERIFY(audio->setProperty("checked", true));
            QVERIFY(budget->setProperty("currentIndex", -1));
            QVERIFY(!dialog->findChild<QObject *>("startMeasurementRecording")->property("enabled").toBool());
            QVERIFY(budget->setProperty("currentIndex", 0));
        }
        auto *start = dialog->findChild<QObject *>("startMeasurementRecording");
        QVERIFY(start);
        QTRY_VERIFY(start->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(start, "clicked"));
        QCOMPARE(started.count(), 0);
        QTRY_COMPARE(worker.rejectedRequest.value("measurementId").toString(), id);
        QCOMPARE(workspace.recordingRequest(id), worker.rejectedRequest);
        const auto audioRequest = worker.rejectedRequest.value("eventAudio").toMap();
        QCOMPARE(audioRequest.value("enabled").toBool(), eventAudio);
        if (eventAudio)
            QCOMPARE(audioRequest.value("budgetBytes").toString(), QString("268435456"));
        QVERIFY(dialog->property("visible").toBool());
        QVERIFY(dialog->property("monitoring").toBool());
        QTRY_VERIFY(worker.observerCount(id) > 0);
        const auto errorVisible = [&] {
            for (const auto *child : dialog->findChildren<QObject *>())
                if (child->property("visible").toBool() &&
                    child->property("text").toString().contains(worker.startError))
                    return true;
            return false;
        };
        QTRY_VERIFY(errorVisible());
        auto *diagnostics = dialog->findChild<QObject *>("recordingDiagnostics");
        QVERIFY(diagnostics);
        QVERIFY(diagnostics->setProperty("checked", true));
        auto *retry = dialog->findChild<QObject *>("retryMeasurementRecording");
        QVERIFY(retry);
        QTRY_VERIFY(retry->property("visible").toBool());
        QVERIFY(retry->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(retry, "clicked"));
        QCOMPARE(started.count(), 0);
        QTRY_COMPARE(worker.startRequests, 2);
        QCOMPARE(worker.rejectedRequest, workspace.recordingRequest(id));
        QVariant summary;
        const QVariantMap rawLevels{{"halfHourLeqA", QVariantList{QVariantMap{
            {"startLocal", "10:00"}, {"endLocal", "10:30"}, {"leqADb", 100},
            {"complete", true}, {"status", "at-or-above-threshold"}}}}};
        QVERIFY(QMetaObject::invokeMethod(dialog, "halfHourSummary", Q_RETURN_ARG(QVariant, summary),
            Q_ARG(QVariant, rawLevels)));
        QVERIFY(summary.toString().contains("complete interval"));
        QVERIFY(!summary.toString().contains("99 dB"));
        QVERIFY(!summary.toString().contains("threshold"));
        auto rawPoint = rawLevels;
        rawPoint["id"] = measurementPointId;
        rawPoint["lcpeakInterpolatedEstimateDb"] = 140.0;
        rawPoint["lcpeakThresholdExceeded"] = true;
        worker.update(id, {{"state", "failed"}, {"points", QVariantList{rawPoint}}});
        worker.client.watchRecording(id);
        QTRY_COMPARE_WITH_TIMEOUT(worker.client.recordingFor(id).value("points").toList().size(), 1, 5000);
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QTRY_VERIFY(findVisual(window->contentItem(), "recordingPointLevels", true));
        const auto technicalText = findVisual(window->contentItem(), "recordingPointLevels", true)
            ->property("text").toString();
        QVERIFY(technicalText.contains("140.00 dB(C)"));
        QVERIFY(!technicalText.contains("135 dB"));
        QVERIFY(!technicalText.contains("99 dB"));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void guidedCalibrationAndVerification_data()
    {
        QTest::addColumn<bool>("prepared");
        QTest::newRow("analysis-source") << false;
        QTest::newRow("prepared-measurement") << true;
    }

    void guidedCalibrationAndVerification()
    {
        QFETCH(bool, prepared);
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        QVERIFY(workspace.initialize());
        const auto sourceId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        QJsonObject source{{"gain", 0}, {"offset", -3}, {"levelResponse", 0}};
        int adjustments = 0;
        QJsonObject calibration;
        workspace.setSourceSnapshotReader([&](const QString &, QJsonObject &snapshot, QString &) {
            snapshot = source;
            return true;
        });
        workspace.setCalibrationStateReader([&](const QString &) {
            return QJsonObject{{"chain", calibrationchain::of(source, 8000, {})}, {"lastCalibration", calibration}};
        });
        workspace.setCalibrationRecorder([&](const QString &, const QString &captureId, QString &) {
            calibration = {{"chain", calibrationchain::of(source, 8000, {})}, {"captureId", captureId}};
            return true;
        });
        const workspace::Workspace::RecordingSourceResolver resolve =
            [&](const QString &, const QJsonObject &expected, QJsonObject &binding, QString &error) {
            if (source != expected) {
                error = "Source changed";
                return false;
            }
            binding = {{"device", "existing"}, {"channel", 0}, {"channels", 1}, {"sampleRate", 8000}};
            return true;
        };
        workspace.setCalibrationSourceResolver(resolve);
        workspace.setRecordingSourceResolver(resolve);
        workspace.setAcousticGainAdjuster([&](const QString &, const QJsonObject &expected, double gain,
                                              const std::optional<QJsonObject> &restore, QJsonObject &updated,
                                              QString &) {
            if (source != expected)
                return false;
            source["gain"] = gain;
            if (restore && restore->isEmpty())
                source.remove("lastCalibration");
            else
                source["lastCalibration"] = restore ? *restore : QJsonObject{{"aligned", gain}};
            updated = source;
            ++adjustments;
            return true;
        });
        QVariantMap preparedPoint;
        if (prepared) {
            QVERIFY(workspace.createJob("Calibration", "custom", {QVariantMap{
                {"id", "sampled-c"}, {"metric", "sampledPeakCDb"},
                {"limitDb", 200.0}, {"comparison", "less-or-equal"}}}, "Calibration workflow test"));
            const auto jobId = workspace.jobs().first().toMap().value("id").toString();
            QVERIFY(workspace.addPoint(jobId, "Microphone", sourceId, {
                {"microphone", "Test microphone"}, {"interface", "Test interface"},
                {"calibrator", "Test calibrator"}, {"sourceSnapshot", source.toVariantMap()}}));
            QVERIFY(workspace.prepareMeasurement(jobId, "Prepared measurement", "Operator"));
            preparedPoint = workspace.measurements().first().toMap().value("points").toList().first().toMap();
        }
        worker::WorkerServer server(directory.filePath("worker"));
        server.setInputOpener([](const QString &, InputDevice *endpoint, const audio::Format &format) {
            auto *stream = new audio::Stream(format);
            auto *timer = new QTimer(stream);
            timer->setInterval(5);
            endpoint->open(QIODevice::WriteOnly);
            auto frame = std::make_shared<quint64>(0);
            QElapsedTimer clock;
            clock.start();
            const auto monotonicStart = clock.nsecsElapsed();
            const auto utcStart = QDateTime::currentMSecsSinceEpoch();
            QObject::connect(timer, &QTimer::timeout, stream, [endpoint, frame, monotonicStart, utcStart] {
                float samples[40];
                for (int i = 0; i < 40; ++i)
                    samples[i] = float(0.0025 * std::sqrt(2.0) *
                        std::sin(2 * std::acos(-1.0) * 1000 * (*frame + i) / 8000));
                const audio::InputTiming timing{*frame,
                    monotonicStart + qint64(*frame * 1000000000 / 8000),
                    utcStart + qint64(*frame * 1000 / 8000),
                    audio::InputTiming::DevicePositionValid | audio::InputTiming::MonotonicTimeValid |
                        audio::InputTiming::UtcTimeValid};
                endpoint->writePacket(reinterpret_cast<const char *>(samples), sizeof(samples), timing);
                *frame += 40;
            });
            QObject::connect(stream, &audio::Stream::closeMe, stream, [stream, timer, endpoint] {
                timer->stop();
                endpoint->close();
                stream->deleteLater();
            });
            timer->start();
            return stream;
        });
        QCOMPARE(server.start(), worker::WorkerServer::StartResult::Started);
        worker::WorkerClient worker(directory.filePath("worker"), {}, {});
        worker.connectToWorker(false);
        QTRY_COMPARE(worker.connectionState(), QString("ready"));
        workspace.setSourceActivityGuard([&](const QString &id, QString &error) {
            error = "Input in use";
            return !worker.sourceMayBeRecording(id);
        });
        provideTestQmlServices();
        QQmlEngine engine;
        qmlservices::provide(&workspace);
        qmlservices::provide(&worker);
        provideTestAppearance(false);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this,
            [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import OpenForkMeasure
            import OpenForkMeasure.Measurements as MeasureUI
            ApplicationWindow {
                id: testWindow
                property var backend: MeasurementWorkspace
                width: 600; height: 600; visible: true
                MeasureUI.CapturedCheck {
                    anchors.fill: parent
                    backend: WorkspaceProxy { localWorkspace: MeasurementWorkspace; localWorker: MeasurementWorker }
                }
            }
        )", inlineUrl("SourceCalibrationTest.qml"));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *assistant = root->findChild<QObject *>("capturedCheckDialog");
        QVERIFY(assistant);
        if (prepared) {
            QVERIFY(QMetaObject::invokeMethod(assistant, "openFor",
                Q_ARG(QVariant, preparedPoint), Q_ARG(QString, QString("pre"))));
        } else {
            QVERIFY(QMetaObject::invokeMethod(assistant, "openForSource",
                Q_ARG(QString, sourceId), Q_ARG(QString, QString("Analysis microphone"))));
        }
        auto *start = root->findChild<QObject *>("startAcousticCheck");
        QVERIFY(start);
        QVERIFY(start->property("enabled").toBool());
        QVERIFY(root->findChild<QObject *>("acousticDuration")->setProperty("value", 3));
        QVERIFY(QMetaObject::invokeMethod(start, "clicked"));
        QTRY_VERIFY(!assistant->property("operationId").toString().isEmpty());
        const auto firstCapture = assistant->property("operationId").toString();
        QTRY_VERIFY_WITH_TIMEOUT(assistant->property("preview").toMap().contains("digest"), 30000);
        QCOMPARE(assistant->property("sourceOnly").toBool(), !prepared);
        QVERIFY(assistant->property("offersCorrection").toBool());
        auto *apply = root->findChild<QObject *>("applyGuidedCalibration");
        QVERIFY(apply);
        QTRY_VERIFY2(apply->property("enabled").toBool(),
            qPrintable(QString("blocked=%1 busy=%2 preview=%3").arg(assistant->property("sourceBlocked").toBool())
                .arg(assistant->property("busy").toBool())
                .arg(QString::fromUtf8(QJsonDocument::fromVariant(assistant->property("preview")).toJson()))));
        QVERIFY(QMetaObject::invokeMethod(apply, "clicked"));
        QTRY_COMPARE(adjustments, 1);
        QTRY_VERIFY(assistant->property("operationId").toString() != firstCapture);
        QTRY_VERIFY_WITH_TIMEOUT(assistant->property("preview").toMap().contains("digest"), 30000);
        QVERIFY2(assistant->property("deviationNegligible").toBool(), qPrintable(workspace.lastError()));
        QVERIFY(!assistant->property("offersCorrection").toBool());
        QCOMPARE(source.value("offset"), QJsonValue(-3));
        QCOMPARE(source.value("levelResponse"), QJsonValue(0));
        QVERIFY(std::abs(source.value("gain").toDouble() - 6.0412) < 0.001);
        const auto finalCapture = assistant->property("operationId").toString();
        QVERIFY(QMetaObject::invokeMethod(root->findChild<QObject *>("saveCapturedCheck"), "clicked"));
        QTRY_VERIFY2(!assistant->property("visible").toBool(), qPrintable(assistant->property("inspectionError").toString()));
        // In Analysis the matching capture becomes the source calibration.
        QCOMPARE(calibration.value("captureId").toString(), prepared ? QString() : finalCapture);
        QCOMPARE(workspace.measurements().size(), prepared ? 1 : 0);
        QCOMPARE(workspace.jobs().size(), prepared ? 1 : 0);
        if (prepared) {
            const auto point = workspace.measurements().first().toMap().value("points").toList().first().toMap();
            QCOMPARE(point.value("id"), preparedPoint.value("id"));
            const auto checks = point.value("checks").toList();
            QCOMPARE(checks.size(), 2);
            QVERIFY(checks.first().toMap().value("outdated").toBool());
            QVERIFY(!checks.last().toMap().value("outdated").toBool());
            const auto snapshot = point.value("snapshot").toMap().value("chain").toMap().value("sourceSnapshot").toMap();
            QVERIFY(std::abs(snapshot.value("gain").toDouble() - source.value("gain").toDouble()) < 0.001);
        }
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }

    void preparingAndDocumentingAPreCheck_data()
    {
        QTest::addColumn<QString>("theme");
        QTest::addColumn<int>("windowWidth");
        QTest::addColumn<int>("fontPixelSize");
        QTest::addColumn<bool>("audience");
        QTest::newRow("light") << QString("Light") << 760 << 0 << false;
        QTest::newRow("dark") << QString("Dark") << 760 << 0 << false;
        QTest::newRow("narrow") << QString("Light") << 400 << 0 << false;
        QTest::newRow("large-font") << QString("Light") << 760 << 28 << false;
        QTest::newRow("din-audience") << QString("Light") << 1100 << 0 << true;
    }

    void preparingAndDocumentingAPreCheck()
    {
        QFETCH(QString, theme);
        QFETCH(int, windowWidth);
        QFETCH(int, fontPixelSize);
        QFETCH(bool, audience);
        QTemporaryDir directory;
        workspace::Workspace workspace(directory.filePath("workspace.sqlite"));
        worker::WorkerServer server(directory.filePath("worker"));
        server.setInputOpener([](const QString &, InputDevice *endpoint, const audio::Format &format) {
            auto *stream = new audio::Stream(format);
            auto *timer = new QTimer(stream);
            timer->setInterval(5);
            endpoint->open(QIODevice::WriteOnly);
            auto nextFrame = std::make_shared<quint64>(0);
            QElapsedTimer clock;
            clock.start();
            const auto monotonicStartNs = clock.nsecsElapsed();
            const auto utcStartMs = QDateTime::currentDateTimeUtc().toMSecsSinceEpoch();
            QObject::connect(timer, &QTimer::timeout, stream, [endpoint, nextFrame, monotonicStartNs, utcStartMs]() {
                float samples[480];
                for (int i = 0; i < 480; i += 2) {
                    samples[i] = 0.25f;
                    samples[i + 1] = 0.5f;
                }
                const audio::InputTiming timing{
                    *nextFrame,
                    monotonicStartNs + qint64(*nextFrame * 1000000000 / 48000),
                    utcStartMs + qint64(*nextFrame * 1000 / 48000),
                    audio::InputTiming::DevicePositionValid | audio::InputTiming::MonotonicTimeValid |
                        audio::InputTiming::UtcTimeValid};
                endpoint->writePacket(reinterpret_cast<const char *>(samples), sizeof(samples), timing);
                *nextFrame += 240;
            });
            QObject::connect(stream, &audio::Stream::closeMe, stream, [stream, timer, endpoint]() {
                timer->stop();
                endpoint->close();
                stream->deleteLater();
            });
            timer->start();
            return stream;
        });
        QCOMPARE(server.start(), worker::WorkerServer::StartResult::Started);
        worker::WorkerClient worker(directory.filePath("worker"), {}, {});
        worker.connectToWorker(false);
        QTRY_COMPARE(worker.connectionState(), QString("ready"));
        workspace.setRecordingSourceResolver([](const QString &, const QJsonObject &,
                                                 QJsonObject &binding, QString &) {
            binding = {{"device", "existing"}, {"channel", 1}, {"channels", 2}, {"sampleRate", 48000}};
            return true;
        });
        workspace.setInputChannelNamer([](const QString &, int channel) {
            return QString("Measurement Mic %1").arg(channel + 1);
        });
        QVERIFY(workspace.initialize());
        QVERIFY(workspace.createJob("Test job", "custom",
            {QVariantMap{{"id", "sampled-c"}, {"metric", "sampledPeakCDb"},
                {"limitDb", 200.0}, {"comparison", "less-or-equal"}}}, "Synthetic capture test policy"));
        const auto job = workspace.jobs().first().toMap();
        const auto jobId = job.value("id").toString();
        QVERIFY(workspace.addPoint(jobId, "FOH", QUuid::createUuid().toString(),
                                   {{"microphone", "Mic / 123"}, {"interface", "Interface / 456"},
                                    {"calibrator", "Calibrator / 789"},
                                    {"sourceSnapshot", QVariantMap{{"gain", 0}, {"dataChanel", 1},
                                                                   {"deviceName", "USB Audio"}}}}));
        if (audience) {
            QVERIFY(workspace.updateJobProfile(jobId, "din15905-5-2022"));
            const auto jobPointId = workspace.jobs().first().toMap().value("points").toList().first().toMap()
                .value("id").toString();
            QVERIFY(workspace.updateAudienceLocation(jobId, jobPointId,
                fixtureTransferLocation("FOH", "Front row", 3.5, -2.0, "Comparison measurement")));
        }

        provideTestQmlServices();
        QQmlApplicationEngine engine;
        qmlservices::provide(&workspace);
        qmlservices::provide(&worker);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlApplicationEngine::warnings, this,
                [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        provideTestAppearance(theme == "Dark");
        qmlservices::provide(&m_noSources);
        engine.loadFromModule("OpenForkMeasure.Measurements", "MeasurementsWindow");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *root = engine.rootObjects().first();
        auto *window = qobject_cast<QQuickWindow *>(root);
        QVERIFY(window);
        QVERIFY(root->setProperty("minimumWidth", 300));
        QVERIFY(root->setProperty("page", "summary"));
        window->setWidth(windowWidth);
        window->setHeight(540);
        window->show();
        if (fontPixelSize > 0) {
            auto font = root->property("font").value<QFont>();
            font.setPixelSize(fontPixelSize);
            QVERIFY(root->setProperty("font", font));
        }
        const auto find = [&](const char *name) {
            const auto objectName = QString::fromLatin1(name);
            if (auto *object = findVisual(window->contentItem(), objectName, true))
                return object;
            if (auto *object = root->findChild<QObject *>(objectName))
                return object;
            return findVisual(window->contentItem(), objectName);
        };
        auto *prepare = find("newLocalMeasurement");
        QVERIFY(prepare);
        QVERIFY(prepare->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(prepare, "clicked"));
        QTRY_VERIFY(find("prepareDialog")->property("visible").toBool());
        QVERIFY(find("measurementName")->setProperty("text", "Individual measurement"));
        QVERIFY(find("operatorName")->setProperty("text", "Operator"));
        QVERIFY(QMetaObject::invokeMethod(find("confirmPreparation"), "clicked"));
        QTRY_COMPARE(workspace.measurements().size(), 1);
        QTRY_VERIFY(!find("prepareDialog")->property("visible").toBool());
        QTRY_VERIFY(find("capturedPreCheck"));
        if (fontPixelSize == 0) {
            auto *jobScroll = find("measurementJobScroll");
            QVERIFY(jobScroll);
            auto *jobFlickable = qvariant_cast<QObject *>(jobScroll->property("contentItem"));
            QVERIFY(jobFlickable);
            QVERIFY(jobFlickable->setProperty("contentY", 0));
            QTest::qWait(100);
            auto *recordingAction = qobject_cast<QQuickItem *>(find("measurementRecording"));
            QVERIFY(recordingAction);
            const auto recordingActionOrigin = recordingAction->mapToScene(QPointF());
            QVERIFY2(recordingActionOrigin.y() >= 0 && recordingActionOrigin.y() + recordingAction->height() <= window->height(),
                qPrintable(QString("Recording action bottom %1, window %2, content %3, scroll %4")
                    .arg(recordingActionOrigin.y() + recordingAction->height()).arg(window->height())
                    .arg(jobFlickable->property("contentHeight").toDouble())
                    .arg(jobFlickable->property("contentY").toDouble())));
        }
        const auto measurementPointId = workspace.measurements().first().toMap().value("points").toList()
                                        .first().toMap().value("id").toString();
        QVERIFY2(testsupport::recordCapturedPreCheck(workspace, measurementPointId, directory.path(),
                     {{"operatorName", "Operator"}, {"calibrator", "Calibrator / 789"},
                      {"evidenceReference", "Protocol 123"}}),
                 qPrintable(workspace.lastError()));
        const auto point = workspace.measurements().first().toMap().value("points").toList().first().toMap();
        QCOMPARE(point.value("checks").toList().size(), 1);
        QCOMPARE(point.value("preCheckStatus").toString(), "unassessed");
        QCOMPARE(workspace.measurements().first().toMap().value("recording").toBool(), false);
        // Locally the calibration belongs to the source; remote controllers use the point check below.
        QVERIFY(QMetaObject::invokeMethod(find("capturedPreCheck"), "clicked"));
        QTRY_VERIFY(find("capturedCheckDialog")->property("visible").toBool());
        QVERIFY(find("capturedCheckDialog")->property("sourceOnly").toBool());
        QCOMPARE(find("capturedCheckDialog")->property("inputSourceId").toString(),
                 point.value("snapshot").toMap().value("sourceId").toString());
        QVERIFY(QMetaObject::invokeMethod(find("capturedCheckDialog"), "close"));
        QTRY_VERIFY(!find("capturedCheckDialog")->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(find("capturedCheckDialog"), "openFor",
                                          Q_ARG(QVariant, QVariant(point)), Q_ARG(QString, QString("pre"))));
        QTRY_VERIFY(find("capturedCheckDialog")->property("visible").toBool());
        QVERIFY(find("calibrationSheet")->property("modal").toBool());
        QVERIFY(!find("saveCapturedCheck")->property("visible").toBool());
        if (theme == "Light" && windowWidth == 760 && fontPixelSize == 0 && !audience) {
            QVERIFY(find("acousticDuration")->setProperty("value", 30));
            QVERIFY(QMetaObject::invokeMethod(find("startAcousticCheck"), "clicked"));
            QTRY_COMPARE(worker.recording().value("state").toString(), QString("recording"));
            QTRY_VERIFY(find("stopAcousticCheck")->property("enabled").toBool());
            QTest::qWait(100);
            QVERIFY(QMetaObject::invokeMethod(find("stopAcousticCheck"), "clicked"));
            QTRY_COMPARE_WITH_TIMEOUT(worker.recording().value("state").toString(), QString("stopped"), 10000);
            QTRY_VERIFY_WITH_TIMEOUT(find("capturedCheckDialog")->property("inspectionError").toString()
                                         .contains("selected duration"), 10000);
            QVERIFY(!find("capturedCheckDialog")->property("preview").toMap().contains("digest"));
            QCOMPARE(workspace.measurements().first().toMap().value("points").toList().first().toMap()
                         .value("checks").toList().size(), 1);
            QTRY_VERIFY_WITH_TIMEOUT(find("startAcousticCheck")->property("enabled").toBool(), 10000);
        }
        QVERIFY(find("acousticDuration")->setProperty("value", 3));
        QVERIFY(find("startAcousticCheck")->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(find("startAcousticCheck"), "clicked"));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("recording"));
        QVERIFY(!find("startAcousticCheck")->property("enabled").toBool());
        QTRY_COMPARE_WITH_TIMEOUT(worker.recording().value("state").toString(), QString("stopped"), 30000);
        QTRY_VERIFY2(find("capturedCheckDialog")->property("preview").toMap().contains("digest"),
                     qPrintable(workspace.lastError() + "\n" + find("capturedPreview")->property("text").toString()));
        const auto nativePreview = find("capturedCheckDialog")->property("preview").toMap();
        QVERIFY(find("saveCapturedCheck")->property("visible").toBool());
        QVERIFY(nativePreview.value("stabilityAvailable").toBool());
        QVERIFY(nativePreview.value("inputComplete").toBool());
        if (theme == "Light" && windowWidth == 760 && fontPixelSize == 0 && !audience) {
            auto *checkDialog = find("capturedCheckDialog");
            QTRY_VERIFY(findVisual(window->contentItem(), "applyGuidedCalibration", true));
            auto tiny = nativePreview;
            auto evidence = tiny.value("evidence").toMap();
            evidence["deviationDb"] = 0.05;
            tiny["evidence"] = evidence;
            QVERIFY(checkDialog->setProperty("preview", tiny));
            QTRY_VERIFY(!findVisual(window->contentItem(), "applyGuidedCalibration", true));
            QVERIFY(checkDialog->property("deviationNegligible").toBool());
            QVERIFY(checkDialog->setProperty("preview", nativePreview));
            QTRY_VERIFY(findVisual(window->contentItem(), "applyGuidedCalibration", true));
            const auto gainCheckFor = [&](double deviation, bool outdated) {
                const QVariantMap check{{"id", "check"}, {"outdated", outdated}, {"observation", QVariantMap{
                    {"kind", "captured-observation"}, {"phase", "pre"}, {"inputComplete", true},
                    {"levelsAvailable", true}, {"stabilityAvailable", true}, {"suggestedGainDb", deviation},
                    {"evidence", QVariantMap{{"deviationDb", deviation}}}}}};
                QVariant result;
                const QVariant point = QVariantMap{{"checks", QVariantList{check}}};
                if (!QMetaObject::invokeMethod(find("measurementList"), "gainCorrectionCheck",
                        Q_RETURN_ARG(QVariant, result), Q_ARG(QVariant, point)))
                    return QString("invoke failed");
                if (result.metaType() == QMetaType::fromType<QJSValue>())
                    result = result.value<QJSValue>().toVariant();
                return result.toMap().value("id").toString();
            };
            QCOMPARE(gainCheckFor(0.09, false), QString());
            QCOMPARE(gainCheckFor(-0.09, false), QString());
            QCOMPARE(gainCheckFor(0.1, false), QString("check"));
            QCOMPARE(gainCheckFor(0.5, true), QString());
        }
        QVERIFY(std::abs(nativePreview.value("evidence").toMap().value("leqDb").toDouble() -
                         (20 * std::log10(0.5) + 140)) < 1e-10);
        QCOMPARE(workspace.measurements().first().toMap().value("state").toString(), "preparing");
        QVERIFY(find("saveCapturedCheck")->property("enabled").toBool());
        QTRY_COMPARE(find("capturedCheckDialog")->property("opacity").toDouble(), 1.0);
        QTest::qWait(150);
        auto *flickable = qvariant_cast<QObject *>(find("capturedCheckScroll")->property("contentItem"));
        QVERIFY(flickable);
        QVERIFY(flickable->setProperty("contentY", flickable->property("contentHeight").toDouble() -
                                                  flickable->property("height").toDouble()));
        QTest::qWait(100);
        auto *saveButton = qobject_cast<QQuickItem *>(find("saveCapturedCheck"));
        QVERIFY(saveButton);
        const auto topLeft = saveButton->mapToScene(QPointF(0, 0));
        QVERIFY(topLeft.x() >= 0);
        QVERIFY(topLeft.y() >= 0);
        QVERIFY2(topLeft.x() + saveButton->width() <= window->width(),
                 qPrintable(QString("x=%1 width=%2 window=%3 grid=%4 column=%5 scroll=%6")
                     .arg(topLeft.x()).arg(saveButton->width()).arg(window->width())
                     .arg(saveButton->parentItem()->width())
                     .arg(saveButton->parentItem()->parentItem()->width())
                     .arg(find("capturedCheckScroll")->property("availableWidth").toDouble())));
        QVERIFY2(topLeft.y() + saveButton->height() <= window->height(),
            qPrintable(QString("Button bottom %1; window %2; editor %3; editor top %4; inner %5; position %6")
                .arg(topLeft.y() + saveButton->height()).arg(window->height())
                .arg(find("capturedCheckDialog")->property("height").toDouble())
                .arg(qobject_cast<QQuickItem *>(find("capturedCheckDialog"))->mapToScene(QPointF()).y())
                .arg(flickable->property("height").toDouble()).arg(flickable->property("contentY").toDouble())));
        const auto screenshotDirectory = qEnvironmentVariable("OPENFORKMEASURE_TEST_SCREENSHOTS");
        if (!screenshotDirectory.isEmpty()) {
            QVERIFY(window->grabWindow().save(QDir(screenshotDirectory).filePath(
                QString("guided-check-%1-%2-%3.png").arg(theme).arg(windowWidth).arg(fontPixelSize))));
        }
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          saveButton->mapToScene(QPointF(saveButton->width() / 2, saveButton->height() / 2)).toPoint());
        QTRY_VERIFY(!find("capturedCheckDialog")->property("visible").toBool());
        QCOMPARE(workspace.measurements().first().toMap().value("points").toList().first().toMap().value("checks").toList().size(), 2);
        auto *gainAction = findVisual(window->contentItem(), "applyAcousticGain", true);
        QVERIFY(gainAction);
        QVERIFY(QMetaObject::invokeMethod(gainAction, "clicked"));
        QTRY_VERIFY(find("acousticGainConfirmation")->property("visible").toBool());
        QCOMPARE(find("acousticGainConfirmation")->property("point").toMap().value("id").toString(), measurementPointId);
        QVERIFY(std::abs(find("acousticGainConfirmation")->property("proposedGainDb").toDouble() -
                         (94 - (20 * std::log10(0.5) + 140))) < 1e-10);
        if (!screenshotDirectory.isEmpty()) {
            QTest::qWait(250);
            QVERIFY(window->grabWindow().save(QDir(screenshotDirectory).filePath(
                QString("guided-gain-%1-%2-%3.png").arg(theme).arg(windowWidth).arg(fontPixelSize))));
        }
        QVERIFY(find("acousticGainConfirmation")->property("modal").toBool());
        QVERIFY(QMetaObject::invokeMethod(find("acousticGainConfirmation"), "close"));
        QTRY_VERIFY(!find("acousticGainConfirmation")->property("visible").toBool());
        QCOMPARE(workspace.measurements().size(), 1);
        QVERIFY(QMetaObject::invokeMethod(find("prepareReport"), "clicked"));
        QTRY_VERIFY(find("exportSheet")->property("visible").toBool());
        QVERIFY(!find("exportStart")->property("enabled").toBool());
        QVERIFY(find("exportSheet")->setProperty("destination", QUrl::fromLocalFile(directory.path())));
        QVERIFY(find("measurementReportLanguage")->setProperty("currentIndex", 1));
        QVERIFY(!find("includeAllEventAudio")->property("visible").toBool());
        // A single (built-in) layout offers no choice; a second one shows the selector.
        QVERIFY(!find("measurementReportLayout")->property("visible").toBool());
        QVERIFY(!find("exportSheet")->property("layoutChoiceAvailable").toBool());
        const auto shortLayoutId = workspace.saveReportLayout(shortReportLayout());
        QVERIFY2(!shortLayoutId.isEmpty(), qPrintable(workspace.lastError()));
        QTRY_VERIFY(find("measurementReportLayout")->property("visible").toBool());
        QVERIFY(find("measurementReportLayout")->setProperty("currentIndex", 1));
        QCOMPARE(find("exportSheet")->property("reportLayoutId").toString(), shortLayoutId);
        QVERIFY(!find("confirmExport"));
        QTRY_VERIFY(find("exportStart")->property("enabled").toBool());
        QTRY_COMPARE(find("exportSheet")->property("opacity").toDouble(), 1.0);
        auto *reportFlickable = qvariant_cast<QObject *>(find("measurementReportScroll")->property("contentItem"));
        QVERIFY(reportFlickable);
        QVERIFY(reportFlickable->setProperty("contentY", reportFlickable->property("contentHeight").toDouble() -
                                                       reportFlickable->property("height").toDouble()));
        QTest::qWait(100);
        auto *exportButton = qobject_cast<QQuickItem *>(find("exportStart"));
        QVERIFY(exportButton);
        const auto reportButtonOrigin = exportButton->mapToScene(QPointF(0, 0));
        QVERIFY(reportButtonOrigin.x() >= 0);
        QVERIFY(reportButtonOrigin.y() >= 0);
        QVERIFY(reportButtonOrigin.x() + exportButton->width() <= window->width());
        QVERIFY(reportButtonOrigin.y() + exportButton->height() <= window->height());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          exportButton->mapToScene(QPointF(exportButton->width() / 2, exportButton->height() / 2)).toPoint());
        QTRY_VERIFY(find("measurementReportResult")->property("visible").toBool());
        const auto exportResult = find("exportSheet")->property("exportResult").toMap();
        QVERIFY(!exportResult.value("reportId").toString().isEmpty());
        QVERIFY(QFileInfo::exists(exportResult.value("pdf").toUrl().toLocalFile()));
        QFile layoutManifest(QDir(exportResult.value("directory").toUrl().toLocalFile()).filePath("manifest.json"));
        QVERIFY(layoutManifest.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(layoutManifest.readAll()).object().value("rendering").toObject()
                     .value("layoutId").toString(), shortLayoutId);
        QVERIFY(!find("exportStart")->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(find("exportSheet"), "close"));
        QTRY_VERIFY(!find("exportSheet")->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(find("measurementRecording"), "clicked"));
        QTRY_VERIFY(find("recordingDialog")->property("visible").toBool());
        QCOMPARE(find("recordingCalibrationStatus")->property("text").toString(), QString("Documented"));
        QVERIFY(!find("recordingCalibrate")->property("visible").toBool());
        auto *inputDescription = find("recordingInputDescription");
        QVERIFY(inputDescription);
        QVERIFY(inputDescription->property("text").toString().contains("Measurement Mic 2"));
        QVERIFY(inputDescription->property("text").toString().contains("USB Audio"));
        QVERIFY(!find("startMeasurementRecording")->property("enabled").toBool());
        QVERIFY(find("confirmRecording")->setProperty("checked", true));
        QTRY_VERIFY(find("startMeasurementRecording")->property("enabled").toBool());
        QTRY_COMPARE(find("recordingDialog")->property("opacity").toDouble(), 1.0);
        QVERIFY(!find("recordingWarning"));
        if (!screenshotDirectory.isEmpty())
            QVERIFY(window->grabWindow().save(QDir(screenshotDirectory).filePath(
                QString("recording-start-%1-%2-%3.png").arg(theme).arg(windowWidth).arg(fontPixelSize))));
        auto *recordingFlickable = qvariant_cast<QObject *>(find("recordingScroll")->property("contentItem"));
        QVERIFY(recordingFlickable);
        auto *startRecording = qobject_cast<QQuickItem *>(find("startMeasurementRecording"));
        QVERIFY(startRecording);
        QVERIFY(recordingFlickable->setProperty("contentY", 100));
        QTest::qWait(100);
        const auto startOrigin = startRecording->mapToScene(QPointF());
        QVERIFY(startOrigin.x() >= 0);
        QVERIFY(startOrigin.y() >= 0);
        QVERIFY(startOrigin.x() + startRecording->width() <= window->width());
        QVERIFY(startOrigin.y() + startRecording->height() <= window->height());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          startRecording->mapToScene(QPointF(startRecording->width()/2, startRecording->height()/2)).toPoint());
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("recording"));
        QTRY_VERIFY(!find("recordingDialog")->property("visible").toBool());
        QTRY_COMPARE(root->property("page").toString(), QString("live"));
        QTRY_COMPARE(find("measurementRecordingStatus")->property("text").toString(), QString("Recording"));
        QTRY_VERIFY(find("numericMeterGrid"));
        auto *stopRecording = qobject_cast<QQuickItem *>(find("stopMeasurementRecording"));
        QVERIFY(stopRecording);
        if (!screenshotDirectory.isEmpty())
            QVERIFY(window->grabWindow().save(QDir(screenshotDirectory).filePath(
                QString("live-recording-%1-%2-%3.png").arg(theme).arg(windowWidth).arg(fontPixelSize))));
        const auto stopOrigin = stopRecording->mapToScene(QPointF());
        QVERIFY(stopOrigin.x() >= 0);
        QVERIFY(stopOrigin.y() >= 0);
        QVERIFY(stopOrigin.x() + stopRecording->width() <= window->width());
        QVERIFY(stopOrigin.y() + stopRecording->height() <= window->height());
        QVERIFY(root->setProperty("page", "overview"));
        QVERIFY(worker.recordingMayBeActive());
        QVERIFY(QMetaObject::invokeMethod(find("measurementRecording"), "clicked"));
        QTRY_COMPARE(root->property("page").toString(), QString("live"));
        QTRY_COMPARE(find("measurementRecordingStatus")->property("text").toString(), QString("Recording"));
        QVERIFY(!workspace.recordingRequest(workspace.measurements().first().toMap().value("id").toString())
                     .contains("shortLeqWindowMinutes"));
        QVERIFY(!workspace.importRecordedMeasurement(
            workspace.measurements().first().toMap().value("id").toString(), worker.recording().value("directory").toString()));
        QVERIFY(worker.recordingMayBeActive());
        QCOMPARE(workspace.measurements().first().toMap().value("state").toString(), "recording-requested");
        QVERIFY(!find("capturedPreCheck")->property("visible").toBool());
        QTest::qWait(50);
        QVERIFY(QMetaObject::invokeMethod(find("stopMeasurementRecording"), "clicked"));
        QVERIFY(QMetaObject::invokeMethod(find("dashboardStopConfirmation"), "accept"));
        remote::Client selectedHost(nullptr);
        selectedHost.setDiscoveryEnabled(false);
        auto *measurementsView = find("measurementsView");
        QVERIFY(measurementsView);
        const bool verifyWhileRemote = theme == "Light" && windowWidth == 760 && fontPixelSize == 0 && !audience;
        if (verifyWhileRemote) {
            QVERIFY(measurementsView->setProperty("selectedRemoteHost",
                QVariant::fromValue(static_cast<QObject *>(&selectedHost))));
            QVERIFY(measurementsView->setProperty("remotePreparationContext", true));
            QTRY_VERIFY(measurementsView->property("remoteContext").toBool());
        }
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("stopped"));
        QTRY_VERIFY(!find("dashboardStopConfirmation")->property("visible").toBool());
        QTRY_COMPARE(workspace.measurements().first().toMap().value("state").toString(), QString("recorded"));
        if (verifyWhileRemote) {
            QVERIFY(measurementsView->setProperty("remotePreparationContext", false));
            QVERIFY(measurementsView->setProperty("selectedRemoteHost", QVariant::fromValue(static_cast<QObject *>(nullptr))));
        }
        QTRY_VERIFY(!worker.recordingMayBeActive());
        const auto levels = worker.recording().value("points").toList().first().toMap();
        QVERIFY(levels.value("levelsValid").toBool());
        // The recording freezes the prepared chain's factor; the synthetic input has an RMS of 0.5 FS.
        const auto frozen = workspace.recordingRequest(workspace.measurements().first().toMap().value("id").toString());
        const auto frozenPoint = frozen.value("points").toList().first().toMap();
        const auto preparedChain = QJsonObject::fromVariantMap(frozen.value("preparation").toMap().value("points")
            .toList().first().toMap().value("snapshot").toMap().value("chain").toMap());
        QCOMPARE(frozenPoint.value("pascalsPerFullScale").toDouble(), workspace::Workspace::preparedPressureScale(preparedChain));
        QVERIFY(std::abs(levels.value("leqZDb").toDouble() -
                         20 * std::log10(0.5 * frozenPoint.value("pascalsPerFullScale").toDouble() / 20e-6)) < 1e-10);
        QCOMPARE(levels.value("invalidSamples").toString(), "0");
        QVariantMap finalProfileAssessment;
        if (audience) {
            QTRY_VERIFY(find("numericMeterGrid"));
            finalProfileAssessment = workspace.assessRecording(
                workspace.measurements().first().toMap().value("id").toString(),
                worker.recording().value("points").toList(), false);
            const auto rules = finalProfileAssessment.value("points").toList().first().toMap().value("rules").toList();
            QCOMPARE(rules.size(), 2);
            QCOMPARE(rules.first().toMap().value("correctionDb").toDouble(), 3.5);
            QCOMPARE(rules.last().toMap().value("correctionDb").toDouble(), -2.0);
            QVERIFY(rules.first().toMap().value("observedDb").isValid());
        }
        if (!screenshotDirectory.isEmpty()) {
            auto *dashboardFlickable = qvariant_cast<QObject *>(find("dashboardScroll")->property("contentItem"));
            QVERIFY(dashboardFlickable);
            QVERIFY(dashboardFlickable->setProperty("contentY", 0));
            QTest::qWait(250);
            QVERIFY(window->grabWindow().save(QDir(screenshotDirectory).filePath(
                QString("recording-status-%1-%2-%3.png").arg(theme).arg(windowWidth).arg(fontPixelSize))));
        }
        const auto recordingDirectory = worker.recording().value("directory").toString();
        const auto measurementId = workspace.measurements().first().toMap().value("id").toString();
        {
            storage::TimeSeriesArchive recorded(QDir(recordingDirectory).filePath(point.value("id").toString()),
                {QUuid(measurementId), QUuid(point.value("id").toString()), 48000,
                 frozenPoint.value("pascalsPerFullScale").toDouble()});
            QVERIFY2(recorded.open(), qPrintable(recorded.lastError()));
            QVERIFY(recorded.inputComplete());
            QVERIFY(recorded.recovery().nextSample > 0);
            QCOMPARE(recorded.recovery().sumSquaredFullScale, double(recorded.recovery().nextSample) * 0.25);
            QVERIFY(!workspace.importRecordedMeasurement(measurementId, recordingDirectory));
        }
        QFile manifestFile(QDir(recordingDirectory).filePath("measurement.json"));
        QVERIFY(manifestFile.open(QIODevice::ReadOnly));
        const auto originalManifest = manifestFile.readAll();
        manifestFile.close();
        auto wrongManifest = QJsonDocument::fromJson(originalManifest).object();
        auto wrongRequest = wrongManifest.value("request").toObject();
        wrongRequest["operatorName"] = "Different operator";
        wrongManifest["request"] = wrongRequest;
        const auto changedManifest = QJsonDocument(wrongManifest).toJson();
        QVERIFY(manifestFile.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(manifestFile.write(changedManifest), changedManifest.size());
        manifestFile.close();
        QVERIFY(!workspace.importRecordedMeasurement(measurementId, recordingDirectory));
        // A manifest that does not match is refused before any archive is read.
        QVERIFY(!workspace.importRecordedMeasurementAsync(measurementId, recordingDirectory));
        QVERIFY(workspace.recordingImports().isEmpty());
        QCOMPARE(workspace.measurements().first().toMap().value("state").toString(), "recorded");
        QVERIFY(manifestFile.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(manifestFile.write(originalManifest), originalManifest.size());
        manifestFile.close();
        QVERIFY(workspace.importRecordedMeasurement(measurementId, recordingDirectory));
        {
            // The archive is read on a pool thread; a second request joins the running one.
            QSignalSpy imported(&workspace, &workspace::Workspace::recordingImportFinished);
            QVERIFY(workspace.importRecordedMeasurementAsync(measurementId, recordingDirectory));
            QCOMPARE(workspace.recordingImports(), QStringList{measurementId});
            QVERIFY(workspace.importRecordedMeasurementAsync(measurementId, recordingDirectory));
            QTRY_COMPARE(imported.size(), 1);
            QCOMPARE(imported.first().at(0).toString(), measurementId);
            QVERIFY2(imported.first().at(1).toBool(), qPrintable(imported.first().at(2).toString()));
            QVERIFY(workspace.recordingImports().isEmpty());
        }
        QCOMPARE(workspace.measurements().first().toMap().value("state").toString(), "recorded");
        const auto sealed = workspace.measurements().first().toMap().value("recordingEvidence").toMap();
        const auto sealedPoint = sealed.value("points").toList().first().toMap();
        QVERIFY(sealedPoint.value("inputComplete").toBool());
        QVERIFY(!sealedPoint.contains("shortLeqWindowMinutes"));
        QVERIFY(sealedPoint.value("halfHourLeqA").toList().size() > 0);
        QCOMPARE(sealedPoint.value("lcpeakSampledEstimateDb").typeId(), QMetaType::Double);
        QCOMPARE(sealedPoint.value("lcpeakInterpolatedEstimateDb").typeId(), QMetaType::Double);
        QVERIFY(std::abs(sealedPoint.value("leqZDb").toDouble() - levels.value("leqZDb").toDouble()) < 1e-10);
        for (const auto *key : {"leqADb", "leqCDb", "sampledPeakADb", "sampledPeakCDb",
                               "fastMaximumADb", "slowMaximumCDb"}) {
            QVERIFY(sealedPoint.contains(key));
            QVERIFY(!sealedPoint.value(key).isNull());
            QCOMPARE(sealedPoint.value(key), levels.value(key));
        }
        const auto comparison = sealed.value("profileAssessment").toMap();
        // The gain correction was cancelled, so the recording keeps the prepared 0 dB gain (about 134 dB here);
        // a short DIN recording at that level projects its 30-minute window above the limit.
        QVERIFY2(comparison.value("status").toString() == (audience ? "warning" : "under-limit"),
                 qPrintable(QString::fromUtf8(QJsonDocument(QJsonObject::fromVariantMap(comparison)).toJson())));
        QVERIFY(root->setProperty("page", "history"));
        QTRY_VERIFY(find("historyNavigator") && find("historyNavigator")->property("visible").toBool());
        QVERIFY(!find("historyTimeRange")->property("visible").toBool());
        if (audience) {
            auto *dashboard = find("measurementDashboard");
            QVERIFY(dashboard);
            auto *backend = dashboard->property("backend").value<workspace::WorkspaceProxy *>();
            QVERIFY(backend);
            auto source = std::dynamic_pointer_cast<source::MeasurementTimelineSource>(
                backend->timelineSourceList()->getByUUid(backend->timelineSourceId()));
            QVERIFY(source);
            const auto clock = sealedPoint.value("profileLevels").toMap().value("clock30mA").toMap();
            const auto observed = clock.value("maximumObservedDb");
            QVERIFY(observed.metaType() == QMetaType::fromType<double>());
            const auto raster = [&]() {
                return source->levelStatistic(Abstract::LevelStatistic::RasterMaximum, Weighting::A, Meter::Fast, 30);
            };
            QTRY_COMPARE(raster().value + math::Calibration::splOffsetDb, observed.toDouble());
            QVERIFY(raster().historical);
            QVERIFY(!raster().complete);
        }
        if (verifyWhileRemote) {
            auto *dashboard = find("measurementDashboard");
            QVERIFY(dashboard);
            auto *backend = qvariant_cast<workspace::WorkspaceProxy *>(dashboard->property("backend"));
            QVERIFY(backend);
            const auto priorTimeline = dashboard->property("archiveTimeline").toList();
            QVERIFY(dashboard->setProperty("timelineRequestId", "new-request"));
            emit backend->recordingTimelineFinished("old-request", measurementId, measurementPointId,
                {{"intervals", QVariantList{QVariantMap{{"startSeconds", 0}, {"endSeconds", 1}, {"leqADb", 11.0}}}}});
            QCOMPARE(dashboard->property("archiveTimeline").toList(), priorTimeline);
            const QVariantList currentTimeline{QVariantMap{{"startSeconds", 0}, {"endSeconds", 1},
                {"firstSample", "0"}, {"sampleCount", "48000"}, {"aAvailable", true}, {"cAvailable", false},
                {"aEnergy", 48000 * std::pow(10.0, -5.3)}, {"leqADb", 87.0}}};
            emit backend->recordingTimelineFinished("new-request", measurementId, measurementPointId,
                {{"intervals", currentTimeline}});
            QCOMPARE(dashboard->property("archiveTimeline").toList(), currentTimeline);
        }
        auto *navigator = find("historyNavigator");
        QVERIFY(navigator);
        const auto recordingSeconds = navigator->property("duration").toDouble();
        QVERIFY(recordingSeconds > 0);
        // The navigator starts on the whole recording and moves the dashboard's shown range.
        QCOMPARE(navigator->property("shownFrom").toDouble(), 0.0);
        QCOMPARE(navigator->property("shownTo").toDouble(), recordingSeconds);
        const double half = recordingSeconds / 2;
        // Test recordings can be shorter than the navigator's minimum span, which clamps requests.
        const double span = std::min(recordingSeconds, std::max(navigator->property("minimumSpan").toDouble(), half));
        const double start = std::min(half / 2, recordingSeconds - span);
        QVERIFY(QMetaObject::invokeMethod(navigator, "request", Q_ARG(double, half / 2), Q_ARG(double, half * 1.5)));
        auto *shownDashboard = find("measurementDashboard");
        QTRY_COMPARE(shownDashboard->property("shownFrom").toDouble(), start);
        QCOMPARE(shownDashboard->property("shownTo").toDouble(), start + span);
        QTRY_COMPARE(navigator->property("shownFrom").toDouble(), start);
        // A request beyond the recording keeps the span and stays inside it.
        QVERIFY(QMetaObject::invokeMethod(navigator, "request", Q_ARG(double, recordingSeconds),
                                          Q_ARG(double, recordingSeconds + half)));
        QTRY_COMPARE(shownDashboard->property("shownTo").toDouble(), recordingSeconds);
        QVERIFY(shownDashboard->property("shownFrom").toDouble() >= 0);
        // The resize grip drafts a height while dragged and saves it with the layout when released.
        const auto heightBefore = navigator->property("height").toDouble();
        QVERIFY(QMetaObject::invokeMethod(navigator, "trackHeightRequested", Q_ARG(double, 90.0)));
        QTRY_VERIFY(navigator->property("height").toDouble() > heightBefore + 40);
        QVERIFY(QMetaObject::invokeMethod(navigator, "trackHeightEdited", Q_ARG(double, 90.0)));
        QTRY_COMPARE(shownDashboard->property("navigatorTrackHeight").toDouble(), 90.0);
        auto *historyLayout = find("measurementTimeline");
        QVERIFY(historyLayout);
        QCOMPARE(historyLayout->property("layoutOptions").toMap().value("historyNavigatorHeight").toDouble(), 90.0);
        // The navigator's cursor is linked to the dashboard and its timelines; leaving clears it.
        QVERIFY(std::isnan(shownDashboard->property("cursorSeconds").toDouble()));
        QVERIFY(QMetaObject::invokeMethod(navigator, "cursorMoved", Q_ARG(double, half)));
        QTRY_COMPARE(shownDashboard->property("cursorSeconds").toDouble(), half);
        QTRY_COMPARE(historyLayout->property("cursorSeconds").toDouble(), half);
        QTRY_COMPARE(navigator->property("cursorSeconds").toDouble(), half);
        // The cursor reaches the History numerics: the timeline source reads the archive at that time.
        auto *cursorBackend = qvariant_cast<workspace::WorkspaceProxy *>(shownDashboard->property("backend"));
        QVERIFY(cursorBackend);
        const auto cursorSource = std::dynamic_pointer_cast<source::MeasurementTimelineSource>(
            cursorBackend->timelineSourceList()->getByUUid(cursorBackend->timelineSourceId()));
        QVERIFY(cursorSource);
        QTRY_VERIFY(std::isfinite(cursorSource->levelStatistic(Abstract::LevelStatistic::Leq, Weighting::A,
                                                               Meter::Fast, 0).atSeconds));
        QVERIFY(QMetaObject::invokeMethod(navigator, "cursorMoved", Q_ARG(double, std::numeric_limits<double>::quiet_NaN())));
        QTRY_VERIFY(std::isnan(shownDashboard->property("cursorSeconds").toDouble()));
        QTRY_VERIFY(std::isnan(cursorSource->levelStatistic(Abstract::LevelStatistic::Leq, Weighting::A,
                                                            Meter::Fast, 0).atSeconds));
        if (!screenshotDirectory.isEmpty()) {
            QVERIFY(window->grabWindow().save(QDir(screenshotDirectory).filePath(
                QString("history-range-%1-%2-%3.png").arg(theme).arg(windowWidth).arg(fontPixelSize))));
        }
        QVERIFY(root->setProperty("page", "summary"));
        if (verifyWhileRemote) {
            worker.disconnectFromWorker();
            QCOMPARE(worker.connectionState(), QString("disconnected"));
            auto *historyAction = find("measurementRecording");
            QVERIFY(historyAction);
            QVERIFY(historyAction->property("text").toString().contains("History"));
            QVERIFY(historyAction->property("enabled").toBool());
            QVERIFY(QMetaObject::invokeMethod(historyAction, "clicked"));
            QTRY_COMPARE(root->property("page").toString(), QString("history"));
            QVERIFY(root->setProperty("page", "summary"));
            worker.connectToWorker(false);
            QTRY_COMPARE_WITH_TIMEOUT(worker.connectionState(), QString("ready"), 10000);
        }
        if (audience) {
            QCOMPARE(comparison.value("status"), finalProfileAssessment.value("status"));
            QCOMPARE(comparison.value("points").toList().first().toMap().value("rules"),
                     finalProfileAssessment.value("points").toList().first().toMap().value("rules"));
            const auto summary = find("measurementAssessment")->property("text").toString();
            QVERIFY(summary.contains("Warning level reached"));
            QVERIFY(!summary.contains("clock30mA"));
            QVERIFY(!summary.contains(measurementPointId));

            const QVariantMap windowRule{{"metric", "clock30mA"}, {"status", "not-assessable"},
                {"reason", "Waiting for valid measured levels."},
                {"window", QVariantMap{{"complete", false}}}};
            const QVariantMap recordedAssessment{{"status", "not-assessable"},
                {"points", QVariantList{QVariantMap{
                    {"reason", "Nonzero, invalid or unknown clippedSamples; evidence is not assessable."},
                    {"rules", QVariantList{windowRule}}}}}};
            auto recordedPoint = QVariantMap{{"inputComplete", true}, {"clippedSamples", "2350"},
                {"invalidSamples", "0"}, {"missingSamples", "0"}};
            const auto detailFor = [&](const QVariantMap &assessment, const QVariantMap &evidence) {
                QVariant detail;
                if (!QMetaObject::invokeMethod(find("measurementList"), "assessmentDetail",
                        Q_RETURN_ARG(QVariant, detail), Q_ARG(QVariant, QVariant(assessment)),
                        Q_ARG(QVariant, QVariant(evidence))))
                    return QString();
                return detail.toString();
            };
            const auto detail = detailFor(recordedAssessment, {{"points", QVariantList{recordedPoint}}});
            QVERIFY(detail.contains("clipped", Qt::CaseInsensitive));
            QVERIFY(detail.contains("30-minute"));
            QVERIFY(detail.contains("calibrat", Qt::CaseInsensitive));
            QVERIFY(!detail.contains("clippedSamples"));
            recordedPoint["invalidSamples"] = "2";
            const auto incompleteDetail = detailFor(recordedAssessment, {{"points", QVariantList{recordedPoint}}});
            QVERIFY(incompleteDetail.contains("invalid", Qt::CaseInsensitive));
            recordedPoint["clippedSamples"] = "0";
            recordedPoint["invalidSamples"] = "0";
            const QVariantMap shortAssessment{{"status", "not-assessable"},
                {"points", QVariantList{QVariantMap{{"rules", QVariantList{windowRule}}}}}};
            const auto shortDetail = detailFor(shortAssessment, {{"points", QVariantList{recordedPoint}}});
            QVERIFY(shortDetail.contains("30-minute window"));
            QVERIFY(shortDetail.contains("Next: record"));
            QVERIFY(!shortDetail.contains("gain", Qt::CaseInsensitive));
        }
        QCOMPARE(workspace.measurements().first().toMap().value("profileAssessment").toMap(), comparison);
        QVERIFY(!sealed.value("manifestSha256").toString().isEmpty());
        QVERIFY(workspace.importRecordedMeasurement(measurementId, recordingDirectory));
        const auto missingPostReport = workspace.exportRecordedReport(
            measurementId, QUrl::fromLocalFile(directory.path()), "de");
        QVERIFY(!missingPostReport.isEmpty());
        QFile missingPostSnapshot(exportedreport::snapshotPath(missingPostReport.value("directory").toUrl().toLocalFile()));
        QVERIFY(missingPostSnapshot.open(QIODevice::ReadOnly));
        QString germanHtml, germanError;
        QVERIFY(report::measurementReportHtml(
            QJsonDocument::fromJson(missingPostSnapshot.readAll()).object(), {},
            exportedreport::defaultLayout(), germanHtml, germanError));
        QVERIFY(germanHtml.contains("Messbericht"));
        QVERIFY(germanHtml.contains("Nachprüfung: fehlt"));
        QVERIFY(germanHtml.contains("Halb-Stunden-Raster LAeq(A)"));
        QVERIFY(germanHtml.contains("Parabelinterpolation"));
        auto priorPost = QDateTime::fromString(sealed.value("startedUtc").toString(), Qt::ISODateWithMs);
        QVERIFY(workspace.exportMeasurementReport(measurementId, QUrl::fromLocalFile(directory.path()), "en").isEmpty());
        QVERIFY(QMetaObject::invokeMethod(find("recordingDialog"), "close"));
        QTRY_VERIFY(!find("recordingDialog")->property("visible").toBool());
        QVERIFY(!find("capturedPreCheck")->property("visible").toBool());
        QVERIFY(find("capturedPostCheck")->property("enabled").toBool());
        workspace.clearError();
        QVERIFY(flickable->setProperty("contentY", 60));
        QCOMPARE(flickable->property("contentY").toDouble(), 60.0);
        QVERIFY(QMetaObject::invokeMethod(find("capturedPostCheck"), "clicked"));
        QCOMPARE(find("capturedCheckDialog")->property("phase").toString(), "post");
        QTRY_COMPARE(flickable->property("contentY").toDouble(), 0.0);
        if (!screenshotDirectory.isEmpty()) {
            QTest::qWait(150);
            QVERIFY(window->grabWindow().save(QDir(screenshotDirectory).filePath(
                QString("post-check-%1-%2-%3.png").arg(theme).arg(windowWidth).arg(fontPixelSize))));
        }
        QVERIFY(QMetaObject::invokeMethod(find("startAcousticCheck"), "clicked"));
        QTRY_COMPARE(worker.recording().value("state").toString(), QString("recording"));
        QTRY_COMPARE_WITH_TIMEOUT(worker.recording().value("state").toString(), QString("stopped"), 12000);
        QTRY_VERIFY(find("capturedCheckDialog")->property("preview").toMap().contains("digest"));
        const auto postPreview = find("capturedCheckDialog")->property("preview").toMap();
        const auto postArchivePath = find("capturedCheckDialog")->property("captureDirectory").toString();
        QVERIFY(workspace.inspectCapturedPreCheck(measurementPointId, postArchivePath).isEmpty());
        auto earlyCaptured = QVariantMap{
            {"operatorName", "Early"}, {"calibrator", "Calibrator / 789"}, {"evidenceReference", "Invalid timing"},
            {"observedUtc", priorPost.addMSecs(-1).toString(Qt::ISODateWithMs)}, {"confirmedForThisMeasurement", true}};
        QVERIFY(!workspace.recordCapturedPostCheck(measurementPointId, postArchivePath,
            postPreview.value("digest").toString(), earlyCaptured));
        QVERIFY(QMetaObject::invokeMethod(find("saveCapturedCheck"), "clicked"));
        QTRY_VERIFY(!find("capturedCheckDialog")->property("visible").toBool());
        const auto capturedPost = workspace.measurements().first().toMap().value("points").toList().first().toMap()
                                      .value("checks").toList().last().toMap();
        QCOMPARE(capturedPost.value("observation").toMap().value("phase").toString(), "post");
        QVERIFY(workspace.applyCapturedGain(measurementPointId, capturedPost.value("id").toString(), true).isEmpty());
        const auto finalPoint = workspace.measurements().first().toMap().value("points").toList().first().toMap();
        QCOMPARE(finalPoint.value("postCheckStatus").toString(), "unassessed");
        QCOMPARE(finalPoint.value("checks").toList().last().toMap().value("observation").toMap().value("phase").toString(), "post");
        QVERIFY(QMetaObject::invokeMethod(find("prepareReport"), "clicked"));
        QTRY_VERIFY(find("exportSheet")->property("visible").toBool());
        QVERIFY(find("exportSheet")->property("recorded").toBool());
        QVERIFY(find("exportSheet")->setProperty("destination", QUrl::fromLocalFile(directory.path())));
        QVERIFY(!find("confirmExport"));
        QVERIFY(QMetaObject::invokeMethod(find("exportStart"), "clicked"));
        QTRY_VERIFY(find("measurementReportResult")->property("visible").toBool());
        const auto finalReport = find("exportSheet")->property("exportResult").toMap();
        QVERIFY(QFileInfo::exists(finalReport.value("pdf").toUrl().toLocalFile()));
        QFile snapshot(exportedreport::snapshotPath(finalReport.value("directory").toUrl().toLocalFile()));
        QVERIFY(snapshot.open(QIODevice::ReadOnly));
        const auto recordedSnapshot = QJsonDocument::fromJson(snapshot.readAll()).object();
        QCOMPARE(recordedSnapshot.value("kind").toString(), "unvalidated-measurement-report");
        QVERIFY(recordedSnapshot.value("measurementDataAvailable").toBool());
        QCOMPARE(recordedSnapshot.value("measurement").toObject().value("recordingEvidence").toObject(),
                 QJsonObject::fromVariantMap(sealed));
        const auto reportTimelines = recordedSnapshot.value("reportTimelines").toArray();
        QCOMPARE(reportTimelines.size(), 1);
        const auto reportTimeline = reportTimelines.first().toObject();
        QVERIFY(reportTimeline.value("available").toBool());
        QVERIFY(!reportTimeline.value("rows").toArray().isEmpty());
        QString html, renderError;
        QVERIFY(report::measurementReportHtml(recordedSnapshot, {}, exportedreport::defaultLayout(), html, renderError));
        QVERIFY(html.contains("Measurement report"));
        QVERIFY(html.contains("Post-check"));
        QVERIFY(html.contains("Leq dB(Z)"));
        QVERIFY(html.contains("Leq dB(A)"));
        QVERIFY(html.contains("Leq dB(C)"));
        QVERIFY(html.contains("LCpeak dB(C)"));
        QVERIFY(!html.contains("135 dB(C) interpolated-peak threshold"));
        QVERIFY(html.contains(audience ? "Warning level reached" : "Below limits in recorded data"));
        if (audience) {
            QVERIFY(html.contains("Applied location correction"));
            QVERIFY(html.contains("3.5 dB(A)"));
            QVERIFY(html.contains("-2.0 dB(C)"));
            QVERIFY(html.contains("Measurement profile"));
            QVERIFY(!html.contains("Rule profile / unvalidated"));
            QVERIFY(!html.contains("informational 99 dB threshold"));
        } else {
            QVERIFY(html.contains("Synthetic capture test policy"));
        }
        QCOMPARE(recordedSnapshot.value("measurement").toObject().value("profileAssessment").toObject(),
                 QJsonObject::fromVariantMap(comparison));
        if (audience) {
            const auto offlinePath = recordingDirectory + "-offline";
            QVERIFY(QDir().rename(recordingDirectory, offlinePath));
            const auto offlineReport = workspace.exportRecordedReport(measurementId, QUrl::fromLocalFile(directory.path()), "en");
            QVERIFY2(!offlineReport.isEmpty(), qPrintable(workspace.lastError()));
            QFile offlineSnapshot(exportedreport::snapshotPath(offlineReport.value("directory").toUrl().toLocalFile()));
            QVERIFY(offlineSnapshot.open(QIODevice::ReadOnly));
            const auto offline = QJsonDocument::fromJson(offlineSnapshot.readAll()).object();
            QVERIFY(!offline.value("reportTimelines").toArray().first().toObject().value("available").toBool());
            QString offlineHtml, offlineError;
            QVERIFY(report::measurementReportHtml(offline, {}, exportedreport::defaultLayout(), offlineHtml, offlineError));
            QVERIFY(offlineHtml.contains("Detailed time history unavailable"));
            QCOMPARE(offline.value("measurement").toObject().value("profileAssessment"),
                     recordedSnapshot.value("measurement").toObject().value("profileAssessment"));
            QVERIFY(QDir().rename(offlinePath, recordingDirectory));
            const auto chunkPath = QDir(recordingDirectory).filePath(
                measurementPointId + "/00000000000000000000.ofmts");
            QFile chunk(chunkPath);
            QVERIFY(chunk.open(QIODevice::ReadOnly));
            const auto original = chunk.readAll();
            chunk.close();
            auto damaged = original;
            QVERIFY(damaged.size() > 100);
            damaged[100] = char(damaged[100] ^ 1);
            QVERIFY(chunk.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QCOMPARE(chunk.write(damaged), damaged.size());
            chunk.close();
            QVERIFY(workspace.exportRecordedReport(measurementId, QUrl::fromLocalFile(directory.path()), "en").isEmpty());
            QVERIFY(!workspace.lastError().isEmpty());
            QVERIFY(chunk.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QCOMPARE(chunk.write(original), original.size());
            chunk.close();
        }
        if (!screenshotDirectory.isEmpty()) {
            QTest::qWait(250);
            QVERIFY(window->grabWindow().save(QDir(screenshotDirectory).filePath(
                QString("recorded-report-%1-%2-%3.png").arg(theme).arg(windowWidth).arg(fontPixelSize))));
        }
        workspace::Workspace reopenedWorkspace(directory.filePath("workspace.sqlite"));
        QVERIFY(reopenedWorkspace.initialize());
        QCOMPARE(reopenedWorkspace.measurements().first().toMap().value("state").toString(), "recorded");
        QCOMPARE(reopenedWorkspace.measurements().first().toMap().value("recordingEvidence").toMap(), sealed);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }
    void groupColorIndicatorsFollowChildOrder()
    {
        SourceList list(nullptr, false);
        const auto groupSource = list.addGroup();
        auto *group = qobject_cast<Source::Group *>(groupSource.get());
        QVERIFY(group);
        auto *children = group->sourceList();
        const QList<QColor> colors{QColor("#ff0000"), QColor("#00ff00"), QColor("#0000ff")};
        for (const auto &color : colors)
            children->addStandardLine()->setColor(color);
        provideTestQmlServices();
        QQmlEngine engine;
        provideTestAppearance(false);
        QList<QQmlError> warnings;
        connect(&engine, &QQmlEngine::warnings, this,
            [&](const QList<QQmlError> &errors) { warnings.append(errors); });
        QQmlComponent component(&engine, "OpenForkMeasure.Source", "Group");
        QTRY_VERIFY_WITH_TIMEOUT(!component.isLoading(), 5000);
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> object(component.createWithInitialProperties({
            {"dataModel", QVariant::fromValue(groupSource)}, {"width", 300}}));
        QVERIFY2(object, qPrintable(component.errorString()));
        QQuickWindow window;
        auto *item = qobject_cast<QQuickItem *>(object.get());
        QVERIFY(item);
        item->setParentItem(window.contentItem());
        const std::function<QQuickItem *(QQuickItem *)> findRepeater = [&](QQuickItem *parent) -> QQuickItem * {
            if (parent->inherits("QQuickRepeater"))
                return parent;
            for (auto *child : parent->childItems()) {
                if (auto *found = findRepeater(child))
                    return found;
            }
            return nullptr;
        };
        auto *repeater = findRepeater(item);
        QVERIFY(repeater);
        const auto indicatorColors = [&] {
            QList<QColor> result;
            const int count = repeater->property("count").toInt();
            for (int i = 0; i < count; ++i) {
                QQuickItem *indicator = nullptr;
                if (!QMetaObject::invokeMethod(repeater, "itemAt", Q_RETURN_ARG(QQuickItem *, indicator), Q_ARG(int, i))
                    || !indicator)
                    return QList<QColor>{};
                result.append(indicator->property("color").value<QColor>());
            }
            return result;
        };
        const auto childColors = [&] {
            QList<QColor> result;
            for (const auto &child : children->items())
                result.append(child->color());
            return result;
        };
        QCOMPARE(indicatorColors(), colors);

        QVERIFY(children->move(0, 2));
        QCOMPARE(childColors(), (QList<QColor>{colors[1], colors[2], colors[0]}));
        QTRY_COMPARE(indicatorColors(), childColors());

        children->get(1)->setColor(QColor("#ffff00"));
        QTRY_COMPARE(indicatorColors(), childColors());

        group->remove(children->get(0).uuid());
        QCOMPARE(children->count(), 2);
        QTRY_COMPARE(indicatorColors(), childColors());

        children->addStandardLine()->setColor(QColor("#00ffff"));
        QVERIFY(children->move(2, 0));
        QTRY_COMPARE(indicatorColors(), childColors());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.isEmpty() ? QString() : warnings.first().toString()));
    }
};

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    // Each run starts with fresh, isolated settings instead of reusing earlier layouts.
    testisolation::isolateAppData(testisolation::uniqueName("MeasurementUiTests"));
    QQuickStyle::setStyle("Material");
    MeasurementUiTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_measurementui.moc"
