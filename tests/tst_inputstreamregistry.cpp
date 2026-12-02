#include <QtTest>
#include <QPointer>
#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

#include "audio/inputstreamregistry.h"
#include "audio/stream.h"
#include "audio/inputdevice.h"

namespace
{

audio::Format format(unsigned int rate = 48000, unsigned int channels = 2)
{
    audio::Format value;
    value.sampleRate = rate;
    value.channelCount = channels;
    return value;
}

struct NativeInput {
    ~NativeInput() { delete stream.data(); }

    audio::InputStreamRegistry::OpenInput opener()
    {
        return [this](InputDevice* target, const audio::Format& requested) -> audio::Stream* {
            ++opens;
            if (fail)
                return nullptr;
            input = target;
            input->open(QIODevice::WriteOnly);
            stream = new audio::Stream(actualFormat.isValid() ? actualFormat : requested);
            stream->setDepth(7);
            QObject::connect(
                stream, &audio::Stream::closeMe, stream,
                [this]() {
                    ++closes;
                    input->close();
                    if (destroyOnClose)
                        delete stream.data();
                },
                Qt::DirectConnection);
            return stream;
        };
    }

    InputDevice* input = nullptr;
    QPointer<audio::Stream> stream;
    audio::Format actualFormat;
    int opens = 0;
    int closes = 0;
    bool destroyOnClose = true;
    bool fail = false;
};

} // namespace

class InputStreamRegistryTest : public QObject
{
    Q_OBJECT

private slots:
    void nativePacketsAreSplitWithoutLosingSamplesOrTiming_data()
    {
        QTest::addColumn<unsigned int>("rate");
        QTest::addColumn<int>("frames");
        QTest::newRow("coreaudio-8192") << 48000u << 8192;
        QTest::newRow("partial-tail-44100") << 44100u << 9001;
    }

    void nativePacketsAreSplitWithoutLosingSamplesOrTiming()
    {
        QFETCH(unsigned int, rate);
        QFETCH(int, frames);
        NativeInput native;
        InputDevice endpoint(nullptr);
        audio::InputStreamRegistry registry;
        QByteArray received;
        int packets = 0;
        quint64 receivedFrames = 0;
        const audio::InputTiming timing{123, 456, 789,
                                        audio::InputTiming::DevicePositionValid |
                                            audio::InputTiming::MonotonicTimeValid | audio::InputTiming::UtcTimeValid |
                                            audio::InputTiming::DeviceDiscontinuity |
                                            audio::InputTiming::InputRejectedBefore};
        endpoint.setPacketCallback([&](const char* bytes, qint64 count, const audio::InputTiming& packet) {
            QVERIFY(count > 0 && count <= qint64(audio::MaximumInputFramesPerPacket * 2 * sizeof(float)));
            QCOMPARE(count % (2 * sizeof(float)), 0);
            QCOMPARE(packet.devicePosition, timing.devicePosition + receivedFrames);
            QCOMPARE(packet.monotonicStartNs, timing.monotonicStartNs + qint64(receivedFrames * 1000000000 / rate));
            QCOMPARE(packet.utcStartMs, timing.utcStartMs + qint64(receivedFrames * 1000 / rate));
            QCOMPARE(packet.flags, packets == 0 ? timing.flags
                                                : timing.flags & ~(audio::InputTiming::DeviceDiscontinuity |
                                                                   audio::InputTiming::InputRejectedBefore));
            received.append(bytes, count);
            receivedFrames += quint64(count) / (2 * sizeof(float));
            ++packets;
        });
        auto* stream = registry.open("device", &endpoint, format(rate), native.opener());
        QVERIFY(stream);
        std::vector<float> samples(frames * 2);
        for (std::size_t i = 0; i < samples.size(); ++i)
            samples[i] = float(i);
        const QByteArray bytes(reinterpret_cast<const char*>(samples.data()), samples.size() * sizeof(float));
        QCOMPARE(native.input->writePacket(bytes.data(), bytes.size(), timing), qint64(bytes.size()));
        QCOMPARE(received, bytes);
        QCOMPARE(receivedFrames, quint64(frames));
        QCOMPARE(packets,
                 (frames + int(audio::MaximumInputFramesPerPacket) - 1) / int(audio::MaximumInputFramesPerPacket));
        stream->close();
        QTRY_COMPARE(native.closes, 1);
    }

    void oneNativeInputAndIndependentLogicalHandles()
    {
        NativeInput native;
        InputDevice first(nullptr), second(nullptr);
        audio::InputStreamRegistry registry;
        QByteArray firstBytes, secondBytes;
        audio::InputTiming firstTiming, secondTiming;
        first.setPacketCallback([&](const char* bytes, qint64 count, const audio::InputTiming& timing) {
            firstBytes.append(bytes, count);
            firstTiming = timing;
        });
        second.setPacketCallback([&](const char* bytes, qint64 count, const audio::InputTiming& timing) {
            secondBytes.append(bytes, count);
            secondTiming = timing;
        });
        auto* one = registry.open("device", &first, format(), native.opener());
        auto* two = registry.open("device", &second, format(), native.opener());
        QVERIFY(one);
        QVERIFY(two);
        QVERIFY(one != two);
        QCOMPARE(native.opens, 1);
        QCOMPARE(one->depth(), std::size_t(7));
        QCOMPARE(two->depth(), std::size_t(7));
        const float samples[] = {0.25f, -0.5f, 0.125f, -0.25f};
        const QByteArray bytes(reinterpret_cast<const char*>(samples), sizeof(samples));
        const audio::InputTiming timing{123, 456, 789,
                                        audio::InputTiming::DevicePositionValid |
                                            audio::InputTiming::MonotonicTimeValid |
                                            audio::InputTiming::InputRejectedBefore};
        QCOMPARE(native.input->writePacket(bytes.constData(), bytes.size(), timing), qint64(bytes.size()));
        QCOMPARE(firstBytes, bytes);
        QCOMPARE(secondBytes, bytes);
        QCOMPARE(firstTiming.devicePosition, timing.devicePosition);
        QCOMPARE(secondTiming.devicePosition, timing.devicePosition);
        QCOMPARE(firstTiming.monotonicStartNs, timing.monotonicStartNs);
        QCOMPARE(secondTiming.monotonicStartNs, timing.monotonicStartNs);
        QCOMPARE(firstTiming.utcStartMs, timing.utcStartMs);
        QCOMPARE(secondTiming.utcStartMs, timing.utcStartMs);
        QCOMPARE(firstTiming.flags, timing.flags);
        QCOMPARE(secondTiming.flags, timing.flags);
        one->close();
        one->close();
        QVERIFY(!first.isOpen());
        QVERIFY(two->active());
        QCOMPARE(native.closes, 0);
        QCOMPARE(native.input->write(bytes), qint64(bytes.size()));
        QCOMPARE(firstBytes, bytes);
        QCOMPARE(secondBytes, bytes + bytes);
        two->close();
        QTRY_COMPARE(native.closes, 1);
        QVERIFY(!second.isOpen());
        QVERIFY(!native.stream);
    }

    void sameTurnReattachmentAndActualFormat()
    {
        NativeInput native;
        native.actualFormat = format(96000);
        InputDevice first(nullptr), second(nullptr);
        audio::InputStreamRegistry registry;
        auto* one = registry.open("device", &first, format(), native.opener());
        QVERIFY(one);
        QCOMPARE(one->format().sampleRate, 96000u);
        one->close();
        auto* two = registry.open("device", &second, format(96000), native.opener());
        QVERIFY(two);
        QCoreApplication::processEvents();
        QCOMPARE(native.opens, 1);
        QCOMPARE(native.closes, 0);
        QVERIFY(native.stream->active());
        QSignalSpy rateChanged(two, &audio::Stream::sampleRateChanged);
        native.stream->setSampleRate(44100);
        QCOMPARE(rateChanged.count(), 1);
        QCOMPARE(two->format().sampleRate, 44100u);
        two->close();
        QTRY_COMPARE(native.closes, 1);
    }

    void incompatibleOrDuplicateSubscriptionsDoNotDisturbInput()
    {
        NativeInput native;
        InputDevice first(nullptr), second(nullptr);
        audio::InputStreamRegistry registry;
        auto* one = registry.open("device", &first, format(), native.opener());
        QVERIFY(one);
        QVERIFY(!registry.open("device", &second, format(44100), native.opener()));
        QVERIFY(registry.lastError().contains("different input format"));
        QVERIFY(!registry.open("device", &second, format(48000, 1), native.opener()));
        QVERIFY(!registry.open("device", &first, format(), native.opener()));
        QVERIFY(!registry.lastError().isEmpty());
        QCOMPARE(native.opens, 1);
        QCOMPARE(native.closes, 0);
        QVERIFY(one->active());
        one->close();
    }

    void nativeThreadRateChangeDoesNotDeliverUnderTheOldFormat()
    {
        NativeInput native;
        InputDevice endpoint(nullptr);
        audio::InputStreamRegistry registry;
        int received = 0;
        endpoint.setCallback([&](const char*, qint64) { ++received; });
        auto* handle = registry.open("device", &endpoint, format(), native.opener());
        QVERIFY(handle);
        std::thread rateChange([&]() { native.stream->setSampleRate(96000); });
        rateChange.join();
        const float samples[] = {0.25f, 0.5f};
        native.input->writePacket(reinterpret_cast<const char*>(samples), sizeof(samples), {});
        QCOMPARE(received, 0);
        QTRY_COMPARE(handle->format().sampleRate, 96000u);
        native.input->writePacket(reinterpret_cast<const char*>(samples), sizeof(samples), {});
        QCOMPARE(received, 1);
        // A queued notification after native loss must not dereference the vanished stream.
        std::thread anotherChange([&]() { native.stream->setSampleRate(44100); });
        anotherChange.join();
        delete native.stream.data();
        QCoreApplication::processEvents();
        QVERIFY(!endpoint.isOpen());
    }

    void failedOpensAndNativeShutdown()
    {
        NativeInput native;
        native.destroyOnClose = false;
        InputDevice first(nullptr), second(nullptr);
        audio::InputStreamRegistry registry;
        native.fail = true;
        QVERIFY(!registry.open("device", &first, format(), native.opener()));
        QVERIFY(!registry.lastError().isEmpty());
        native.fail = false;
        QPointer<audio::Stream> one = registry.open("device", &first, format(), native.opener());
        QVERIFY(one);
        delete native.stream.data();
        QTRY_VERIFY(!one);
        QVERIFY(!first.isOpen());
        auto* two = registry.open("device", &second, format(), native.opener());
        QVERIFY(two);
        two->close();
        QTRY_COMPARE(native.closes, 1);
        QVERIFY(!registry.open("device", &first, format(), native.opener()));
        QVERIFY(registry.lastError().contains("closing"));
        delete native.stream.data();
        auto* reopened = registry.open("device", &first, format(), native.opener());
        QVERIFY(reopened);
        QCOMPARE(native.opens, 4);
        reopened->close();
    }

    void separateDevicesAndRegistryDestruction()
    {
        NativeInput firstNative, secondNative;
        InputDevice first(nullptr), second(nullptr);
        QPointer<audio::Stream> one, two;
        {
            audio::InputStreamRegistry registry;
            one = registry.open("first", &first, format(), firstNative.opener());
            two = registry.open("second", &second, format(), secondNative.opener());
            QVERIFY(one);
            QVERIFY(two);
            QCOMPARE(firstNative.opens, 1);
            QCOMPARE(secondNative.opens, 1);
        }
        QCOMPARE(firstNative.closes, 1);
        QCOMPARE(secondNative.closes, 1);
        QVERIFY(!first.isOpen());
        QVERIFY(!second.isOpen());
        QTRY_VERIFY(!one);
        QTRY_VERIFY(!two);
    }

    void eightSubscribersDetachDuringNativePackets()
    {
        NativeInput native;
        std::vector<std::unique_ptr<InputDevice>> inputs;
        std::vector<audio::Stream*> handles;
        audio::InputStreamRegistry registry;
        std::atomic<unsigned int> delivered{0};
        std::atomic<bool> stop{false};
        for (unsigned int index = 0; index < 8; ++index) {
            inputs.push_back(std::make_unique<InputDevice>(nullptr));
            inputs.back()->setPacketCallback([&](const char*, qint64, const audio::InputTiming&) { ++delivered; });
            auto* handle = registry.open("device", inputs.back().get(), format(), native.opener());
            QVERIFY(handle);
            handles.push_back(handle);
        }
        QCOMPARE(native.opens, 1);
        std::thread producer([&]() {
            const float samples[] = {0.25f, 0.5f};
            while (!stop.load()) {
                native.input->writePacket(reinterpret_cast<const char*>(samples), sizeof(samples), {});
                std::this_thread::yield();
            }
        });
        const QDeadlineTimer deadline(1000);
        while (delivered.load() < 64 && !deadline.hasExpired())
            std::this_thread::yield();
        // Keep one live handle so the fake backend is not stopped under its producer.
        for (unsigned int index = 0; index < 7; ++index) {
            handles[index]->close();
            inputs[index].reset();
        }
        stop = true;
        producer.join();
        QVERIFY(delivered >= 64);
        QCOMPARE(native.closes, 0);
        handles.back()->close();
        QTRY_COMPARE(native.closes, 1);
    }

    void closingWaitsForTheInFlightCallback()
    {
        NativeInput native;
        auto endpoint = std::make_unique<InputDevice>(nullptr);
        audio::InputStreamRegistry registry;
        std::atomic<bool> entered{false}, release{false}, returned{false}, waited{false};
        endpoint->setPacketCallback([&](const char*, qint64, const audio::InputTiming&) {
            entered = true;
            while (!release.load())
                std::this_thread::yield();
        });
        auto* handle = registry.open("device", endpoint.get(), format(), native.opener());
        QVERIFY(handle);
        std::thread producer([&]() {
            const float samples[] = {0.25f, 0.5f};
            native.input->writePacket(reinterpret_cast<const char*>(samples), sizeof(samples), {});
        });
        const QDeadlineTimer deadline(1000);
        while (!entered.load() && !deadline.hasExpired())
            std::this_thread::yield();
        std::thread releaser([&]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            waited = !returned.load();
            release = true;
        });
        handle->close();
        returned = true;
        endpoint.reset();
        releaser.join();
        producer.join();
        QVERIFY(entered);
        QVERIFY(waited);
        QTRY_COMPARE(native.closes, 1);
    }

    void invalidRequestsNeverOpenANativeStream()
    {
        NativeInput native;
        InputDevice endpoint(nullptr);
        audio::InputStreamRegistry registry;
        QVERIFY(!registry.open("", &endpoint, format(), native.opener()));
        QVERIFY(!registry.open("device", nullptr, format(), native.opener()));
        QVERIFY(!registry.open("device", &endpoint, format(0), native.opener()));
        QVERIFY(!registry.open("device", &endpoint, format(48000, 0), native.opener()));
        QVERIFY(!registry.open("device", &endpoint, format(), {}));
        QCOMPARE(native.opens, 0);
        std::thread wrongThread([&]() { registry.open("device", &endpoint, format(), native.opener()); });
        wrongThread.join();
        QVERIFY(registry.lastError().contains("owner"));
        QCOMPARE(native.opens, 0);
    }
};

QTEST_GUILESS_MAIN(InputStreamRegistryTest)
#include "tst_inputstreamregistry.moc"
