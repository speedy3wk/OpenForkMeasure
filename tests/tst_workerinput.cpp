#include <QtTest>
#include <QCoreApplication>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QProcess>
#include <QTemporaryDir>
#include <cstring>
#include <memory>

#include "audio/inputstreamregistry.h"
#include "measurement/worker/remoteinput.h"
#include "measurement/worker/workerserver.h"
#include "measurement/worker/workerclient.h"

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
    void start()
    {
        process.start(QCoreApplication::applicationFilePath(), {"--input-fixture", directory.path()});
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

} // namespace

class WorkerInputTest : public QObject
{
    Q_OBJECT
private slots:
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
        QByteArray diagnostics;
        const auto detachedSlow = [&]() {
            diagnostics += fixture.process.readAllStandardError();
            return diagnostics.contains("slow input observer");
        };
        QTRY_VERIFY_WITH_TIMEOUT(detachedSlow(), 10000);
        QVERIFY(packets > 10);
        QCOMPARE(nativeOpens, 1);
        const auto count = packets;
        QTRY_VERIFY(packets > count + 10);
        QVERIFY(healthy && healthy->active());
        healthy->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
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
                    timer->setInterval(device == "flood" ? 1 : 5);
                    QObject::connect(stream, &audio::Stream::closeMe, stream, [stream, timer]() {
                        timer->stop();
                        stream->deleteLater();
                    });
                    native->open(QIODevice::WriteOnly);
                    QObject::connect(timer, &QTimer::timeout, stream,
                        [native, stream, device, opens, frame = quint64(0)]() mutable {
                            const auto frames = device == "flood" ? 4096 : 4;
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
