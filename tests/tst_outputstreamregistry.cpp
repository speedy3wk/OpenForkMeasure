#include <QtTest>
#include <QBuffer>

#include "audio/outputstreamregistry.h"
#include "audio/stream.h"

class OutputStreamRegistryTest : public QObject
{
    Q_OBJECT

private slots:
    void exclusiveOwnershipSurvivesDelayedDestruction()
    {
        audio::OutputStreamRegistry registry;
        audio::Format format;
        format.sampleRate = 48000;
        format.channelCount = 2;
        QBuffer firstEndpoint, secondEndpoint, otherEndpoint;
        const auto open = [](QIODevice *, const audio::Format &requested) {
            auto *stream = new audio::Stream(requested);
            QObject::connect(stream, &audio::Stream::closeMe, stream, &QObject::deleteLater, Qt::DirectConnection);
            return stream;
        };
        auto *first = registry.open("headphones", &firstEndpoint, format, open);
        QVERIFY(first);
        QVERIFY(!registry.open("headphones", &secondEndpoint, format, open));
        auto *other = registry.open("another-output", &otherEndpoint, format, open);
        QVERIFY(other);
        first->close();
        auto *second = registry.open("headphones", &secondEndpoint, format, open);
        QVERIFY(second);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(!registry.open("headphones", &firstEndpoint, format, open));
        second->close();
        other->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        auto *again = registry.open("headphones", &firstEndpoint, format, open);
        QVERIFY(again);
        again->close();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    void failedOpenReleasesOwnership()
    {
        audio::OutputStreamRegistry registry;
        audio::Format format;
        format.sampleRate = 48000;
        format.channelCount = 2;
        QBuffer endpoint;
        QVERIFY(!registry.open("headphones", &endpoint, format,
            [](QIODevice *, const audio::Format &) -> audio::Stream * { return nullptr; }));
        auto *stream = registry.open("headphones", &endpoint, format,
            [](QIODevice *, const audio::Format &requested) {
                return new audio::Stream(requested);
            });
        QVERIFY(stream);
        stream->close();
        delete stream;
    }
};

QTEST_MAIN(OutputStreamRegistryTest)
#include "tst_outputstreamregistry.moc"
