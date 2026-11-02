#include <QtTest>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>
#include <QJsonDocument>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <functional>
#include <vector>

#include "measurement/storage/timeseriesarchive.h"

using namespace soundlevel;

namespace {

TimeSeriesFormat format()
{
    return {QUuid("{124c9310-8ff3-4f4a-a7db-f8bc59b6d671}"),
            QUuid("{98d44831-61ac-4495-89a5-65a9e3b57c68}"), 48000, 2.0};
}

EnergyInterval interval(quint64 firstSample = 0)
{
    EnergyInterval value;
    value.firstSample = firstSample;
    value.sampleCount = 48000;
    value.sumSquaredFullScale = 12000;
    value.peakFullScale = 0.5;
    value.utcStartMs = 1700000000000;
    value.monotonicStartNs = 1000000000;
    return value;
}

QString chunkPath(const QString &directory, quint64 index = 0)
{
    return QDir(directory).filePath(QString("%1.ofmts").arg(index, 20, 10, QLatin1Char('0')));
}

void rewrite(const QString &path, const std::function<void(QByteArray &)> &modify, bool rehash = false)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    auto bytes = file.readAll();
    file.close();
    modify(bytes);
    if (rehash) {
        bytes.chop(32);
        bytes.append(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256));
    }
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(file.write(bytes), bytes.size());
}

QByteArray legacyChunkFixture(quint16 version = 1)
{
    QByteArray bytes;
    QDataStream stream(&bytes, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_6_8);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream.setFloatingPointPrecision(QDataStream::DoublePrecision);
    stream.writeRawData("OFMSLTS", 8);
    stream << version << quint32(48000) << double(2.0);
    stream.writeRawData(format().sessionId.toRfc4122().constData(), 16);
    stream.writeRawData(format().sessionPointId.toRfc4122().constData(), 16);
    stream << quint64(0);
    stream.writeRawData(QByteArray(32, '\0').constData(), 32);
    stream << quint32(2);
    for (quint64 firstSample : {quint64(0), quint64(48000)}) {
        stream << firstSample << quint64(48000) << quint64(0) << quint64(0)
               << double(12000) << double(0.5) << qint64(1700000000000) << qint64(1000000000) << quint32(0);
        if (version >= 2)
            stream << quint32(0) << double(0) << double(0) << double(0) << double(0);
        if (version >= 3) {
            for (int curve = 0; curve < 2; ++curve)
                stream << quint32(1) << double(12000) << double(0.5) << double(0.1) << double(0.05)
                       << double(0.14) << double(0.12);
        }
        if (version >= 4)
            stream << quint32(0) << quint32(0) << double(0);
    }
    if (stream.status() != QDataStream::Ok)
        qFatal("Cannot encode fixed schema-1 fixture.");
    bytes.append(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256));
    return bytes;
}

} // namespace

class TimeSeriesArchiveTest : public QObject
{
    Q_OBJECT

private slots:
    void schemaTwoDoesNotInventWeightedEvidence()
    {
        QTemporaryDir directory;
        const auto bytes = legacyChunkFixture(2);
        QFile file(chunkPath(directory.path()));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(bytes), bytes.size());
        file.close();
        TimeSeriesArchive archive(directory.path(), format());
        QVERIFY2(archive.open(), qPrintable(archive.lastError()));
        QVERIFY(!archive.recovery().a.complete);
        QVERIFY(!archive.recovery().c.complete);
        QVERIFY(archive.levelMetrics().value("leqADb").isNull());
        QVERIFY(archive.levelMetrics().value("sampledPeakCDb").isNull());
        QVERIFY(archive.levelMetrics().value("leqZDb").isDouble());
    }

    void weightedIntervalsRoundTripAndRecover()
    {
        QTemporaryDir directory;
        QJsonObject expected;
        {
            TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            auto first = interval();
            first.a = {true, 6000, 0.4, 0.1, 0.05, 0.14, 0.12};
            first.c = {true, 10000, 0.5, 0.2, 0.1, 0.24, 0.2};
            first.c.interpolatedPeakAvailable = true;
            first.c.interpolatedPeakFullScale = 0.55;
            QVERIFY(archive.append({first}));
            auto second = first;
            second.firstSample = 48000;
            QVERIFY(archive.append({second}));
            QCOMPARE(archive.recovery().a.sumSquaredFullScale, 12000.0);
            QCOMPARE(archive.recovery().c.sumSquaredFullScale, 20000.0);
            QCOMPARE(archive.recovery().a.sampleCount, quint64(96000));
            const auto metrics = archive.levelMetrics();
            QVERIFY(metrics.value("weightedAAvailable").toBool());
            QVERIFY(metrics.value("weightedCAvailable").toBool());
            QVERIFY(std::abs(metrics.value("leqADb").toDouble() -
                             EnergyAccumulator::levelFromMeanSquare(0.125, 2)) < 1e-12);
            QVERIFY(std::abs(metrics.value("sampledPeakCDb").toDouble() -
                             EnergyAccumulator::levelFromMeanSquare(0.25, 2)) < 1e-12);
            QVERIFY(std::abs(metrics.value("lcpeakInterpolatedEstimateDb").toDouble() -
                             EnergyAccumulator::levelFromMeanSquare(0.55 * 0.55, 2)) < 1e-12);
            QCOMPARE(metrics.value("lcpeakPeakEstimateMethod").toString(), "parabolic-interpolation");
            TimeSeriesChunk read;
            QString error;
            QVERIFY(TimeSeriesArchive::readChunk(chunkPath(directory.path()), read, error));
            QCOMPARE(read.schemaVersion, quint16(5));
            QCOMPARE(read.intervals.first().a.sumSquaredFullScale, first.a.sumSquaredFullScale);
            QCOMPARE(read.intervals.first().c.fastMaximumSquaredFullScale, first.c.fastMaximumSquaredFullScale);
            QCOMPARE(read.intervals.first().c.interpolatedPeakFullScale, 0.55);
            expected = metrics;
        }
        TimeSeriesArchive reopened(directory.path(), format());
        QVERIFY(reopened.open());
        QCOMPARE(reopened.levelMetrics(), expected);
        QVERIFY(reopened.levelMetrics(true).value("leqADb").isNull());
        auto missing = interval(96000);
        QVERIFY(reopened.append({missing}));
        QVERIFY(!reopened.recovery().a.complete);
        QVERIFY(reopened.levelMetrics().value("leqADb").isNull());
    }

    void schemaFourKeepsSampledPeakWithoutInventingInterpolation()
    {
        QTemporaryDir directory;
        const auto bytes = legacyChunkFixture(4);
        QFile file(chunkPath(directory.path()));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(bytes), bytes.size());
        file.close();

        TimeSeriesArchive archive(directory.path(), format());
        QVERIFY2(archive.open(), qPrintable(archive.lastError()));
        const auto metrics = archive.levelMetrics();
        QVERIFY(metrics.value("sampledPeakCDb").isDouble());
        QVERIFY(metrics.value("lcpeakInterpolatedEstimateDb").isNull());
        QCOMPARE(metrics.value("lcpeakPeakEstimateMethod").toString(), "sampled-only");
        QVERIFY(metrics.value("lcpeakThresholdExceeded").isNull());
    }

    void malformedWeightedIntervals_data()
    {
        QTest::addColumn<QString>("scenario");
        for (auto name : {"negative", "nan", "peak", "mean", "max", "unavailable", "gap", "invalid",
                          "interpolated-below-sample", "interpolated-huge"})
            QTest::newRow(name) << QString(name);
    }

    void weightedResponseCannotResumeAfterDiscontinuity()
    {
        QTemporaryDir directory;
        const auto definition = format();
        {
            TimeSeriesArchive archive(directory.path(), definition);
            QVERIFY(archive.open());
            auto first = interval();
            first.quality |= EnergyInterval::DeviceDiscontinuity;
            QVERIFY(archive.append({first}));
            auto second = interval(48000);
            second.a = {true, 6000, 0.4, 0.1, 0.05, 0.14, 0.12};
            QVERIFY(!archive.append({second}));
            QCOMPARE(archive.recovery().nextSample, quint64(48000));
        }
        TimeSeriesArchive reopened(directory.path(), definition);
        QVERIFY(reopened.open());
        auto second = interval(48000);
        second.c = {true, 6000, 0.4, 0.1, 0.05, 0.14, 0.12};
        QVERIFY(!reopened.append({second}));
        QVERIFY(reopened.levelMetrics().value("leqCDb").isNull());
    }

    void malformedWeightedIntervals()
    {
        QFETCH(QString, scenario);
        QTemporaryDir directory;
        TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        auto value = interval();
        value.a = {true, 6000, 0.4, 0.1, 0.05, 0.14, 0.12};
        if (scenario == "negative") value.a.sumSquaredFullScale = -1;
        if (scenario == "nan") value.a.fastSquaredFullScale = std::numeric_limits<double>::quiet_NaN();
        if (scenario == "peak") value.a.peakFullScale = 1000;
        if (scenario == "mean") value.a.sumSquaredFullScale = 48000;
        if (scenario == "max") value.a.fastMaximumSquaredFullScale = 0.01;
        if (scenario == "unavailable") value.a.available = false;
        if (scenario == "gap") value.quality |= EnergyInterval::DeviceDiscontinuity;
        if (scenario == "invalid") value.invalidSampleCount = 1;
        if (scenario == "interpolated-below-sample") {
            value.a.interpolatedPeakAvailable = true;
            value.a.interpolatedPeakFullScale = 0.3;
        }
        if (scenario == "interpolated-huge") {
            value.a.interpolatedPeakAvailable = true;
            value.a.interpolatedPeakFullScale = double(std::numeric_limits<float>::max()) * 2;
        }
        QVERIFY(!archive.append({value}));
        QVERIFY(!archive.lastError().isEmpty());
        QCOMPARE(archive.recovery().nextSample, quint64(0));
    }

    void requestedFieldCheckSurvivesInterruption_data()
    {
        QTest::addColumn<bool>("finalized");
        QTest::newRow("before-source-closure") << false;
        QTest::newRow("after-source-closure") << true;
    }

    void requestedFieldCheckSurvivesInterruption()
    {
        QFETCH(bool, finalized);
        QTemporaryDir directory;
        SourceArchiveStart start{QUuid::createUuid(), {{"source", "test"}}, 2, 1,
                                 FieldCheckConfiguration{FieldCheckConfiguration::Phase::Post, 114, 1000}};
        {
            TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QCOMPARE(archive.fieldCheckState(), TimeSeriesArchive::FieldCheckState::NotRequested);
            QVERIFY(archive.recordSourceStart(start));
            QCOMPARE(archive.fieldCheckState(), TimeSeriesArchive::FieldCheckState::Pending);
            QVERIFY(archive.recordSourceStart(start));
            for (const auto *field : {"phase", "reference", "frequency", "removed"}) {
                auto changed = start;
                if (qstrcmp(field, "phase") == 0)
                    changed.fieldCheck->phase = FieldCheckConfiguration::Phase::Pre;
                if (qstrcmp(field, "reference") == 0)
                    changed.fieldCheck->referenceDb = 94;
                if (qstrcmp(field, "frequency") == 0)
                    changed.fieldCheck->nominalFrequencyHz = 250;
                if (qstrcmp(field, "removed") == 0)
                    changed.fieldCheck.reset();
                QVERIFY(!archive.recordSourceStart(changed));
            }
            QVERIFY(archive.append({interval()}));
            if (finalized) {
                SourceArchiveClosure closure;
                closure.sourceId = start.sourceId;
                closure.sourceSnapshot = start.sourceSnapshot;
                closure.channelCount = start.channelCount;
                closure.channel = start.channel;
                closure.observedFrames = 48000;
                QVERIFY(archive.finalize(closure));
            }
        }
        TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY(recovered.open());
        QVERIFY(recovered.sourceStart()->fieldCheck);
        QCOMPARE(recovered.sourceStart()->fieldCheck->phase, FieldCheckConfiguration::Phase::Post);
        QCOMPARE(recovered.sourceStart()->fieldCheck->referenceDb, 114);
        QCOMPARE(recovered.sourceStart()->fieldCheck->nominalFrequencyHz, 1000);
        QCOMPARE(recovered.fieldCheckState(), TimeSeriesArchive::FieldCheckState::Pending);
        QVERIFY(!recovered.fieldCheck());
        QCOMPARE(recovered.closure().has_value(), finalized);
        QCOMPARE(recovered.inputComplete(), finalized);
    }

    void invalidFieldCheckRequestCannotCreateStartEvidence()
    {
        QTemporaryDir directory;
        TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        SourceArchiveStart start{QUuid::createUuid(), {{"source", "test"}}, 2, 1, FieldCheckConfiguration{}};
        start.fieldCheck->nominalFrequencyHz = 24000;
        QVERIFY(!archive.recordSourceStart(start));
        QVERIFY(!archive.lastError().isEmpty());
        QVERIFY(!archive.sourceStart());
        QVERIFY(!QFile::exists(directory.filePath("source-start.ofmss")));
        QCOMPARE(archive.fieldCheckState(), TimeSeriesArchive::FieldCheckState::NotRequested);
    }

    void legacyCheckWithoutPersistedRequestRemainsReadable()
    {
        QTemporaryDir directory;
        const SourceArchiveStart start{QUuid::createUuid(), {{"source", "legacy"}}, 2, 1};
        {
            TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(archive.recordSourceStart(start));
            QCOMPARE(archive.fieldCheckState(), TimeSeriesArchive::FieldCheckState::NotRequested);
            QVERIFY(archive.append({interval()}));
            SourceArchiveClosure closure;
            closure.sourceId = start.sourceId;
            closure.sourceSnapshot = start.sourceSnapshot;
            closure.channelCount = start.channelCount;
            closure.channel = start.channel;
            closure.observedFrames = 48000;
            QVERIFY(archive.finalize(closure));
            FieldCheckAccumulator check(48000, 2.0, FieldCheckConfiguration{});
            const std::vector<float> samples(48000, 0.5f);
            check.addSamples(samples.data(), samples.size());
            QVERIFY(archive.recordFieldCheck(check.result()));
        }
        TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY(recovered.open());
        QVERIFY(!recovered.sourceStart()->fieldCheck);
        QCOMPARE(recovered.fieldCheckState(), TimeSeriesArchive::FieldCheckState::Recorded);
        QCOMPARE(recovered.fieldCheck()->energy.sampleCount, std::size_t(48000));
        QVERIFY(!recovered.fieldCheck()->stabilityAvailable);
    }

    void requestedCheckCannotBeReassignedWhenResultIsFirstRecorded()
    {
        QTemporaryDir directory;
        SourceArchiveStart start{QUuid::createUuid(), {{"source", "test"}}, 2, 1, FieldCheckConfiguration{}};
        TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        QVERIFY(archive.recordSourceStart(start));
        QVERIFY(archive.append({interval()}));
        SourceArchiveClosure closure;
        closure.sourceId = start.sourceId;
        closure.sourceSnapshot = start.sourceSnapshot;
        closure.channelCount = start.channelCount;
        closure.channel = start.channel;
        closure.observedFrames = 48000;
        QVERIFY(archive.finalize(closure));
        const std::vector<float> samples(48000, 0.5f);
        for (const auto *field : {"phase", "reference", "frequency"}) {
            auto configuration = *start.fieldCheck;
            if (qstrcmp(field, "phase") == 0)
                configuration.phase = FieldCheckConfiguration::Phase::Post;
            if (qstrcmp(field, "reference") == 0)
                configuration.referenceDb = 114;
            if (qstrcmp(field, "frequency") == 0)
                configuration.nominalFrequencyHz = 250;
            FieldCheckAccumulator check(48000, 2.0, configuration);
            check.addSamples(samples.data(), samples.size());
            QVERIFY(!archive.recordFieldCheck(check.result()));
            QVERIFY(!archive.lastError().isEmpty());
            QVERIFY(!archive.fieldCheck());
            QVERIFY(!QFile::exists(directory.filePath("field-check.ofmfc")));
            QCOMPARE(archive.fieldCheckState(), TimeSeriesArchive::FieldCheckState::Pending);
        }
        FieldCheckAccumulator check(48000, 2.0, *start.fieldCheck);
        check.addSamples(samples.data(), samples.size());
        QVERIFY(archive.recordFieldCheck(check.result()));
        QCOMPARE(archive.fieldCheckState(), TimeSeriesArchive::FieldCheckState::Recorded);
    }

    void damagedFieldCheckRequestFailsRecovery_data()
    {
        QTest::addColumn<QString>("mutation");
        for (const auto *name : {"phase", "reference", "frequency", "type", "extra", "removed", "schema"})
            QTest::newRow(name) << QString::fromLatin1(name);
    }

    void damagedFieldCheckRequestFailsRecovery()
    {
        QFETCH(QString, mutation);
        QTemporaryDir directory;
        {
            TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(archive.recordSourceStart(
                {QUuid::createUuid(), {{"source", "test"}}, 2, 1, FieldCheckConfiguration{}}));
        }
        rewrite(directory.filePath("source-start.ofmss"), [&](QByteArray &bytes) {
            auto object = QJsonDocument::fromJson(bytes.first(bytes.size() - 32)).object();
            auto check = object.value("fieldCheck").toObject();
            if (mutation == "phase") check.insert("phase", "unknown");
            if (mutation == "reference") check.insert("referenceDb", -1);
            if (mutation == "frequency") check.insert("nominalFrequencyHz", 24000);
            if (mutation == "type") check.insert("referenceDb", "94");
            if (mutation == "extra") check.insert("accepted", true);
            object.insert("fieldCheck", check);
            if (mutation == "removed") object.remove("fieldCheck");
            if (mutation == "schema") object.insert("schema", 3);
            bytes = QJsonDocument(object).toJson(QJsonDocument::Compact) + QByteArray(32, '\0');
        }, true);
        TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY(!recovered.open());
        QVERIFY(!recovered.sourceStart());
        QVERIFY(!recovered.lastError().isEmpty());
    }

    void sourceStartSurvivesUnfinishedArchiveAndCannotChange()
    {
        QTemporaryDir directory;
        const SourceArchiveStart start{QUuid::createUuid(), {{"gain", 12}}, 2, 1};
        {
            TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(archive.recordSourceStart(start));
            QVERIFY(archive.recordSourceStart(start));
            auto changed = start;
            changed.sourceSnapshot.insert("gain", 24);
            QVERIFY(!archive.recordSourceStart(changed));
            QVERIFY(archive.append({interval()}));
        }
        TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY(recovered.open());
        QVERIFY(recovered.sourceStart());
        QCOMPARE(recovered.sourceStart()->sourceId, start.sourceId);
        QCOMPARE(recovered.sourceStart()->sourceSnapshot, start.sourceSnapshot);
        QCOMPARE(recovered.sourceStart()->channelCount, start.channelCount);
        QCOMPARE(recovered.sourceStart()->channel, start.channel);
        QVERIFY(!recovered.sourceStart()->fieldCheck);
        QCOMPARE(recovered.fieldCheckState(), TimeSeriesArchive::FieldCheckState::NotRequested);
        QCOMPARE(recovered.recovery().nextSample, quint64(48000));
        QVERIFY(!recovered.closure());
        QVERIFY(!recovered.inputComplete());
    }

    void sourceStartMustPrecedeChunksAndHaveValidConfiguration()
    {
        QTemporaryDir directory;
        TimeSeriesArchive archive(directory.path(), format());
        SourceArchiveStart start{QUuid::createUuid(), {{"source", "test"}}, 2, 1};
        QVERIFY(!archive.recordSourceStart(start));
        QVERIFY(archive.open());
        auto invalid = start;
        invalid.channel = 2;
        QVERIFY(!archive.recordSourceStart(invalid));
        invalid = start;
        invalid.sourceId = QUuid();
        QVERIFY(!archive.recordSourceStart(invalid));
        invalid = start;
        invalid.sourceSnapshot = {};
        QVERIFY(!archive.recordSourceStart(invalid));
        QVERIFY(archive.append({interval()}));
        QVERIFY(!archive.recordSourceStart(start));
        QVERIFY(!archive.sourceStart());
    }

    void closureMustMatchSourceStartAndBindItsExactDigest()
    {
        QTemporaryDir directory;
        SourceArchiveStart start{QUuid::createUuid(), {{"source", "test"}}, 2, 1};
        {
            TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(archive.recordSourceStart(start));
            QVERIFY(archive.append({interval()}));
            SourceArchiveClosure closure;
            closure.sourceId = start.sourceId;
            closure.sourceSnapshot = start.sourceSnapshot;
            closure.channelCount = start.channelCount;
            closure.channel = 0;
            closure.observedFrames = 48000;
            QVERIFY(!archive.finalize(closure));
            closure.channel = start.channel;
            QVERIFY(archive.finalize(closure));
        }
        {
            TimeSeriesArchive recovered(directory.path(), format());
            QVERIFY(recovered.open());
            QVERIFY(recovered.sourceStart());
            QVERIFY(recovered.inputComplete());
        }
        // Even a rechecksummed, otherwise equivalent start has a different byte digest.
        rewrite(directory.filePath("source-start.ofmss"), [](QByteArray &bytes) {
            bytes.insert(0, ' ');
        }, true);
        TimeSeriesArchive mismatched(directory.path(), format());
        QVERIFY(!mismatched.open());
        QVERIFY(!mismatched.closure());
    }

    void damagedSourceStartFailsRecovery_data()
    {
        QTest::addColumn<QString>("mutation");
        for (const auto *name : {"checksum", "schema", "format", "source", "channel", "type",
                                 "extra", "trailing", "oversize", "deleted-start", "changed-snapshot"})
            QTest::newRow(name) << QString::fromLatin1(name);
    }

    void damagedSourceStartFailsRecovery()
    {
        QFETCH(QString, mutation);
        QTemporaryDir directory;
        {
            TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            const SourceArchiveStart start{QUuid::createUuid(), {{"source", "test"}}, 2, 1};
            QVERIFY(archive.recordSourceStart(start));
            SourceArchiveClosure closure;
            closure.sourceId = start.sourceId;
            closure.sourceSnapshot = start.sourceSnapshot;
            closure.channelCount = start.channelCount;
            closure.channel = start.channel;
            QVERIFY(archive.finalize(closure));
        }
        const auto path = directory.filePath("source-start.ofmss");
        if (mutation == "deleted-start") {
            QVERIFY(QFile::remove(path));
        } else {
            rewrite(path, [&](QByteArray &bytes) {
                if (mutation == "checksum") {
                    bytes[0] = 'x';
                    return;
                }
                if (mutation == "oversize") {
                    bytes.resize(1024 * 1024 + 1);
                    return;
                }
                if (mutation == "trailing") {
                    bytes.insert(bytes.size() - 32, 'x');
                    return;
                }
                auto object = QJsonDocument::fromJson(bytes.first(bytes.size() - 32)).object();
                if (mutation == "schema") object.insert("schema", 2);
                if (mutation == "format") object.insert("sampleRate", 44100);
                if (mutation == "source") object.insert("source", "not-a-uuid");
                if (mutation == "channel") object.insert("channel", 1.5);
                if (mutation == "type") object.insert("channels", "2");
                if (mutation == "extra") object.insert("unexpected", true);
                if (mutation == "changed-snapshot") object.insert("sourceSnapshot", QJsonObject{{"source", "changed"}});
                bytes = QJsonDocument(object).toJson(QJsonDocument::Compact) + QByteArray(32, '\0');
            }, mutation != "checksum" && mutation != "oversize");
        }
        TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY(!recovered.open());
        QVERIFY(!recovered.closure());
        QVERIFY(!recovered.lastError().isEmpty());
    }

    void sourceClosureRoundTripAndImmutability()
    {
        QTemporaryDir directory;
        SourceArchiveClosure closure;
        closure.sourceId = QUuid::createUuid();
        closure.sourceSnapshot = {{"gain", 12}, {"deviceId", "existing-input"}};
        closure.channelCount = 2;
        closure.channel = 1;
        closure.observedFrames = 48000;
        {
            TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(!archive.closure());
            QVERIFY(!archive.inputComplete());
            QVERIFY(archive.append({interval()}));
            QVERIFY(archive.finalize(closure));
            QVERIFY(archive.inputComplete());
            QVERIFY(archive.finalize(closure));
            auto changed = closure;
            changed.sourceSnapshot.insert("gain", 24);
            QVERIFY(!archive.finalize(changed));
            QVERIFY(!archive.append({interval(48000)}));
        }
        TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY(recovered.open());
        QVERIFY(recovered.closure());
        QVERIFY(recovered.inputComplete());
        QCOMPARE(recovered.closure()->sourceId, closure.sourceId);
        QCOMPARE(recovered.closure()->sourceSnapshot, closure.sourceSnapshot);
        QCOMPARE(recovered.closure()->channel, quint32(1));
        QCOMPARE(recovered.closure()->observedFrames, quint64(48000));
        QVERIFY(!recovered.append({interval(48000)}));
    }

    void closureRetainsTrailingLossAndInvalidSamples()
    {
        QTemporaryDir directory;
        {
            TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            auto value = interval();
            value.invalidSampleCount = 1;
            value.sumSquaredFullScale -= 0.25;
            QVERIFY(archive.append({value}));
            QCOMPARE(archive.recovery().invalidSamples, quint64(1));
            SourceArchiveClosure closure;
            closure.sourceId = QUuid::createUuid();
            closure.sourceSnapshot = {{"source", "test"}};
            closure.channelCount = 1;
            closure.observedFrames = 48020;
            closure.droppedFrames = 19;
            QVERIFY(!archive.finalize(closure));
            closure.droppedFrames = 20;
            closure.rejectedBlocks = 1;
            QVERIFY(archive.finalize(closure));
            QVERIFY(!archive.inputComplete());
        }
        TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY(recovered.open());
        QVERIFY(!recovered.inputComplete());
        QCOMPARE(recovered.recovery().invalidSamples, quint64(1));
        QCOMPARE(recovered.closure()->observedFrames - recovered.recovery().nextSample, quint64(20));
        QCOMPARE(recovered.closure()->droppedFrames, quint64(20));
    }

    void corruptedOrMismatchedClosureFailsRecovery_data()
    {
        QTest::addColumn<QString>("mutation");
        for (const auto *name : {"checksum", "schema", "frontier", "digest", "source", "counter",
                                 "channel", "type", "extra", "trailing", "oversize", "deleted-tail"})
            QTest::newRow(name) << QString::fromLatin1(name);
    }

    void corruptedOrMismatchedClosureFailsRecovery()
    {
        QFETCH(QString, mutation);
        QTemporaryDir directory;
        {
            TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(archive.append({interval()}));
            SourceArchiveClosure closure;
            closure.sourceId = QUuid::createUuid();
            closure.sourceSnapshot = {{"source", "test"}};
            closure.channelCount = 1;
            closure.observedFrames = 48000;
            QVERIFY(archive.finalize(closure));
        }
        const auto path = directory.filePath("source-closure.ofmsc");
        if (mutation == "deleted-tail") {
            QVERIFY(QFile::remove(chunkPath(directory.path())));
        } else {
            rewrite(path, [&](QByteArray &bytes) {
                if (mutation == "checksum") {
                    bytes[0] = 'x';
                    return;
                }
                if (mutation == "oversize") {
                    bytes.resize(1024 * 1024 + 1);
                    return;
                }
                if (mutation == "trailing") {
                    bytes.insert(bytes.size() - 32, 'x');
                    return;
                }
                auto object = QJsonDocument::fromJson(bytes.first(bytes.size() - 32)).object();
                if (mutation == "schema") object.insert("schema", 2);
                if (mutation == "frontier") object.insert("nextSample", "48001");
                if (mutation == "digest") object.insert("lastDigest", QString(64, '0'));
                if (mutation == "source") object.insert("source", "not-a-uuid");
                if (mutation == "counter") object.insert("observedFrames", "18446744073709551616");
                if (mutation == "channel") object.insert("channel", 1.5);
                if (mutation == "type") object.insert("counterOverflow", "false");
                if (mutation == "extra") object.insert("unexpected", true);
                bytes = QJsonDocument(object).toJson(QJsonDocument::Compact) + QByteArray(32, '\0');
            }, mutation != "checksum" && mutation != "oversize");
        }
        TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY(!recovered.open());
        QVERIFY(!recovered.isOpen());
        QVERIFY(!recovered.closure());
        QVERIFY(!recovered.lastError().isEmpty());
    }

    void emptyFinalizedArchiveIsNotCompleteAndCannotAttachAFreshSource()
    {
        QTemporaryDir directory;
        {
            TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            SourceArchiveClosure closure;
            closure.sourceId = QUuid::createUuid();
            closure.sourceSnapshot = {{"source", "test"}};
            closure.channelCount = 1;
            QVERIFY(archive.finalize(closure));
            QVERIFY(!archive.inputComplete());
        }
        TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY(recovered.open());
        QVERIFY(recovered.closure());
        QVERIFY(!recovered.inputComplete());
        QVERIFY(!recovered.append({interval()}));
    }

    void missingClosureNeverImpliesNormalCompletion()
    {
        QTemporaryDir directory;
        {
            TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(archive.append({interval()}));
        }
        TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY(recovered.open());
        QCOMPARE(recovered.recovery().nextSample, quint64(48000));
        QVERIFY(!recovered.closure());
        QVERIFY(!recovered.inputComplete());
    }

    void oversizedClosureCanBeCorrectedBeforeRetry()
    {
        QTemporaryDir directory;
        TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        SourceArchiveClosure closure;
        closure.sourceId = QUuid::createUuid();
        closure.sourceSnapshot = {{"source", QString(1024 * 1024, 'x')}};
        closure.channelCount = 1;
        QVERIFY(!archive.finalize(closure));
        QVERIFY(!archive.closure());
        QVERIFY(!QFileInfo::exists(directory.filePath("source-closure.ofmsc")));
        closure.sourceSnapshot = {{"source", "test"}};
        QVERIFY(archive.finalize(closure));
    }

    void linkedClosureFailsRecoveryAndBlocksAppend()
    {
#ifndef Q_OS_UNIX
        QSKIP("QFile::link creates native symbolic links only on Unix.");
#else
        QTemporaryDir directory;
        const auto closurePath = directory.filePath("source-closure.ofmsc");
        {
            TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(QFile::link(directory.filePath("missing-target"), closurePath));
            QVERIFY(!archive.append({interval()}));
        }
        TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY(!recovered.open());
        QVERIFY(!recovered.closure());
#endif
    }

    void closurePreservesFullWidthCounters_data()
    {
        QTest::addColumn<bool>("overflow");
        QTest::newRow("beyond-json-integer-precision") << false;
        QTest::newRow("saturated-counter") << true;
    }

    void closurePreservesFullWidthCounters()
    {
        QFETCH(bool, overflow);
        QTemporaryDir directory;
        SourceArchiveClosure closure;
        closure.sourceId = QUuid::createUuid();
        closure.sourceSnapshot = {{"source", "test"}};
        closure.channelCount = 1;
        closure.reason = overflow ? SourceArchiveClosure::Reason::CounterOverflow : SourceArchiveClosure::Reason::InvalidInput;
        closure.observedFrames = overflow ? 1 : (quint64(1) << 53) + 1;
        closure.droppedFrames = overflow ? std::numeric_limits<quint64>::max() : closure.observedFrames;
        closure.rejectedBlocks = std::numeric_limits<quint64>::max();
        closure.counterOverflow = overflow;
        {
            TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(archive.finalize(closure));
        }
        TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY(recovered.open());
        QVERIFY(!recovered.inputComplete());
        QCOMPARE(recovered.closure()->observedFrames, closure.observedFrames);
        QCOMPARE(recovered.closure()->droppedFrames, closure.droppedFrames);
        QCOMPARE(recovered.closure()->rejectedBlocks, closure.rejectedBlocks);
        QCOMPARE(recovered.closure()->reason, closure.reason);
        QCOMPARE(recovered.closure()->counterOverflow, overflow);
    }

    void schemaOneOriginalsRemainReadableAndUnchangedInMixedChains()
    {
        QTemporaryDir directory;
        const auto original = legacyChunkFixture();
        QCOMPARE(original.size(), qsizetype(98 + 2 * 68 + 32));
        QFile legacy(chunkPath(directory.path()));
        QVERIFY(legacy.open(QIODevice::WriteOnly));
        QCOMPARE(legacy.write(original), original.size());
        legacy.close();
        TimeSeriesChunk read;
        QString error;
        QVERIFY2(TimeSeriesArchive::readChunk(legacy.fileName(), read, error), qPrintable(error));
        QCOMPARE(read.schemaVersion, quint16(1));
        QCOMPARE(read.intervals.size(), 2);
        for (const auto &value : read.intervals) {
            QVERIFY(!value.zTimeResponseAvailable);
            QCOMPARE(value.zFastSquaredFullScale, 0.0);
            QCOMPARE(value.zSlowSquaredFullScale, 0.0);
            QCOMPARE(value.zFastMaximumSquaredFullScale, 0.0);
            QCOMPARE(value.zSlowMaximumSquaredFullScale, 0.0);
        }
        {
            TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QCOMPARE(archive.recovery().nextSample, quint64(96000));
            const auto previous = archive.recovery().lastDigest;
            QVERIFY(archive.append({interval(96000)}));
            QVERIFY(TimeSeriesArchive::readChunk(chunkPath(directory.path(), 1), read, error));
            QCOMPARE(read.schemaVersion, quint16(5));
            QCOMPARE(read.previousDigest, previous);
        }
        TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY2(recovered.open(), qPrintable(recovered.lastError()));
        QCOMPARE(recovered.recovery().chunkCount, quint64(2));
        QCOMPARE(recovered.recovery().nextSample, quint64(144000));
        QVERIFY(legacy.open(QIODevice::ReadOnly));
        QCOMPARE(legacy.readAll(), original);
    }

    void timeResponsesAndSilenceHaveAnExplicitAvailableRepresentation()
    {
        QTemporaryDir directory;
        TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        auto value = interval();
        value.zTimeResponseAvailable = true;
        value.zFastSquaredFullScale = 0.1;
        value.zSlowSquaredFullScale = 0.05;
        value.zFastMaximumSquaredFullScale = 0.2;
        value.zSlowMaximumSquaredFullScale = 0.15;
        auto silence = interval(48000);
        silence.sumSquaredFullScale = silence.peakFullScale = 0;
        silence.zTimeResponseAvailable = true;
        // A zero-initialized silent detector segment has available zero states.
        QVERIFY(archive.append({value}));
        TimeSeriesChunk read;
        QString error;
        QVERIFY(TimeSeriesArchive::readChunk(chunkPath(directory.path()), read, error));
        const auto response = read.intervals.first();
        QVERIFY(response.zTimeResponseAvailable);
        QCOMPARE(response.zFastSquaredFullScale, value.zFastSquaredFullScale);
        QCOMPARE(response.zSlowSquaredFullScale, value.zSlowSquaredFullScale);
        QCOMPARE(response.zFastMaximumSquaredFullScale, value.zFastMaximumSquaredFullScale);
        QCOMPARE(response.zSlowMaximumSquaredFullScale, value.zSlowMaximumSquaredFullScale);
        QTemporaryDir silentDirectory;
        TimeSeriesArchive silentArchive(silentDirectory.path(), format());
        QVERIFY(silentArchive.open());
        silence.firstSample = 0;
        QVERIFY(silentArchive.append({silence}));
        QVERIFY(TimeSeriesArchive::readChunk(chunkPath(silentDirectory.path()), read, error));
        QVERIFY(read.intervals.first().zTimeResponseAvailable);
        QCOMPARE(read.intervals.first().zFastSquaredFullScale, 0.0);
    }

    void invalidTimeResponsesAreRejectedBeforeWriting()
    {
        QTemporaryDir directory;
        TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        const auto response = []() {
            auto value = interval();
            value.zTimeResponseAvailable = true;
            value.zFastSquaredFullScale = value.zSlowSquaredFullScale = 0.1;
            value.zFastMaximumSquaredFullScale = value.zSlowMaximumSquaredFullScale = 0.2;
            return value;
        };
        QVector<EnergyInterval> bad;
        auto value = response(); value.zFastSquaredFullScale = -1; bad.append(value);
        value = response(); value.zSlowSquaredFullScale = std::numeric_limits<double>::quiet_NaN(); bad.append(value);
        value = response(); value.zFastMaximumSquaredFullScale = std::numeric_limits<double>::infinity(); bad.append(value);
        value = response(); value.zSlowMaximumSquaredFullScale = std::numeric_limits<double>::max(); bad.append(value);
        value = response(); value.zTimeResponseAvailable = false; bad.append(value);
        value = response(); value.invalidSampleCount = 1; bad.append(value);
        value = response(); value.quality = EnergyInterval::DeviceDiscontinuity; bad.append(value);
        value = response(); value.zFastSquaredFullScale = 0.3; bad.append(value);
        value = response(); value.zSlowSquaredFullScale = 0.3; bad.append(value);
        for (const auto &invalid : bad) {
            QVERIFY(!archive.append({invalid}));
            QCOMPARE(archive.recovery().chunkCount, quint64(0));
            QVERIFY(!archive.lastError().isEmpty());
        }
        QVERIFY(archive.append({response()}));
    }

    void aLaterIntervalCannotClaimTimeResponseRecoveryAfterAGap()
    {
        QTemporaryDir directory;
        {
            TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            auto missing = interval(48000);
            missing.quality = EnergyInterval::GapBefore;
            QVERIFY(archive.append({missing}));
            QVERIFY(archive.recovery().zTimeResponseInterrupted);
            auto resumed = interval(96000);
            resumed.zTimeResponseAvailable = true;
            QVERIFY(!archive.append({resumed}));
            QCOMPARE(archive.recovery().chunkCount, quint64(1));
        }
        TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY(recovered.open());
        QVERIFY(recovered.recovery().zTimeResponseInterrupted);
        auto resumed = interval(96000);
        resumed.zTimeResponseAvailable = true;
        QVERIFY(!recovered.append({resumed}));
    }

    void segmentMaximaCannotDecreaseAcrossChunksOrRecovery()
    {
        QTemporaryDir directory;
        {
            TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            auto value = interval();
            value.zTimeResponseAvailable = true;
            value.zFastMaximumSquaredFullScale = value.zSlowMaximumSquaredFullScale = 0.25;
            QVERIFY(archive.append({value}));
            auto decreased = value;
            decreased.firstSample = 48000;
            decreased.zSlowMaximumSquaredFullScale = 0.125;
            QVERIFY(!archive.append({decreased}));
            QCOMPARE(archive.recovery().zSlowMaximumSquaredFullScale, 0.25);
        }
        TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY(recovered.open());
        QCOMPARE(recovered.recovery().zFastMaximumSquaredFullScale, 0.25);
        auto decreased = interval(48000);
        decreased.zTimeResponseAvailable = true;
        QVERIFY(!recovered.append({decreased}));
        QCOMPARE(recovered.recovery().chunkCount, quint64(1));
    }

    void rehashedInvalidLevelFieldsStillFailDecoding_data()
    {
        QTest::addColumn<QString>("scenario");
        QTest::addColumn<int>("offset");
        const auto add = [](const char *name, int offset) {
            QTest::newRow(name) << QString::fromLatin1(name) << offset;
        };
        add("unsupported-z-flags", 166);
        add("unavailable-z-nonzero", 177);
        add("unsupported-a-flags", 202);
        add("unavailable-a-energy", 206);
        add("unsupported-c-flags", 262);
        add("unavailable-c-energy", 266);
        add("nonfinite-a-energy", 206);
        add("unavailable-a-fast", 222);
        add("unavailable-c-slow", 290);
    }

    void rehashedInvalidLevelFieldsStillFailDecoding()
    {
        QFETCH(QString, scenario);
        QFETCH(int, offset);
        QTemporaryDir directory;
        {
            TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(archive.append({interval()}));
        }
        rewrite(chunkPath(directory.path()), [=](QByteArray &bytes) {
            if (scenario.contains("unsupported"))
                bytes[offset] = 4;
            else if (scenario == "nonfinite-a-energy")
                bytes.replace(offset, sizeof(double), QByteArray(sizeof(double), char(0xff)));
            else
                bytes[offset] = 1;
        }, true);
        TimeSeriesChunk output;
        output.sequence = 321;
        QString error;
        QVERIFY(!TimeSeriesArchive::readChunk(chunkPath(directory.path()), output, error));
        QVERIFY(!error.isEmpty());
        QCOMPARE(output.sequence, quint64(321));
    }

    void roundTripUsesDocumentedBinaryShape()
    {
        QTemporaryDir directory;
        TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        QVERIFY(archive.append({interval()}));
        QCOMPARE(QFileInfo(chunkPath(directory.path())).size(), 98 + 240 + 32);
        QFile bytes(chunkPath(directory.path()));
        QVERIFY(bytes.open(QIODevice::ReadOnly));
        QCOMPARE(bytes.read(10).toHex(), QByteArray("4f464d534c5453000500"));
        TimeSeriesChunk read;
        QString error;
        QVERIFY2(TimeSeriesArchive::readChunk(chunkPath(directory.path()), read, error), qPrintable(error));
        QCOMPARE(read.schemaVersion, quint16(5));
        QCOMPARE(read.sequence, 0);
        QCOMPARE(read.previousDigest, QByteArray(32, '\0'));
        QCOMPARE(read.format.sessionId, format().sessionId);
        QCOMPARE(read.format.sessionPointId, format().sessionPointId);
        QCOMPARE(read.format.sampleRate, 48000);
        QCOMPARE(read.format.pascalsPerFullScale, 2.0);
        QCOMPARE(read.intervals.size(), 1);
        const auto value = read.intervals.first();
        QCOMPARE(value.firstSample, 0);
        QCOMPARE(value.sampleCount, 48000);
        QCOMPARE(value.invalidSampleCount, 0);
        QCOMPARE(value.clippedSampleCount, 0);
        QCOMPARE(value.sumSquaredFullScale, 12000.0);
        QCOMPARE(value.peakFullScale, 0.5);
        QCOMPARE(value.utcStartMs, interval().utcStartMs);
        QCOMPARE(value.monotonicStartNs, interval().monotonicStartNs);
        QCOMPARE(value.quality, 0);
        QVERIFY(!value.zTimeResponseAvailable);
        QCOMPARE(value.zFastSquaredFullScale, 0.0);
        QCOMPARE(value.zSlowSquaredFullScale, 0.0);
        QCOMPARE(read.digest, archive.recovery().lastDigest);
        QCOMPARE(archive.recovery().nextSample, 48000);
    }

    void shortLeqIsPersistedAndRecovered()
    {
        QTemporaryDir directory;
        const auto definition = format();
        QJsonObject expected;
        {
            TimeSeriesArchive archive(directory.path(), definition);
            QVERIFY(archive.open());
            auto value = interval();
            value.shortLeqWindowSeconds = 60;
            value.shortLeqAvailable = true;
            value.shortLeqADb = 91.25;
            QVERIFY(archive.append({value}));
            QCOMPARE(archive.levelMetrics().value("shortLeqWindowMinutes").toInt(), 1);
            QCOMPARE(archive.levelMetrics().value("shortLeqADb").toDouble(), 91.25);
            TimeSeriesChunk read;
            QString error;
            QVERIFY(TimeSeriesArchive::readChunk(chunkPath(directory.path()), read, error));
            QCOMPARE(read.intervals.first().shortLeqWindowSeconds, quint32(60));
            QVERIFY(read.intervals.first().shortLeqAvailable);
            QCOMPARE(read.intervals.first().shortLeqADb, 91.25);
            expected = archive.levelMetrics();
        }
        TimeSeriesArchive recovered(directory.path(), definition);
        QVERIFY2(recovered.open(), qPrintable(recovered.lastError()));
        QCOMPARE(recovered.levelMetrics(), expected);
    }

    void synchronizedHalfHourLeqUsesFullCoverageAndTheCapturedTimeZone()
    {
        QTemporaryDir directory;
        const auto definition = format();
        TimeSeriesArchive archive(directory.path(), definition);
        QVERIFY(archive.open());
        EnergyInterval value;
        value.sampleCount = quint64(definition.sampleRate) * 1800;
        value.sumSquaredFullScale = 0.8 * value.sampleCount;
        value.peakFullScale = 0.95;
        value.utcStartMs = QDateTime(QDate(2025, 1, 1), QTime(11, 0), QTimeZone::UTC).toMSecsSinceEpoch();
        value.a = {true, 0.8 * value.sampleCount, 0.95, 0.7, 0.7, 0.8, 0.8};
        value.c = value.a;
        QVERIFY(archive.append({value}));
        QJsonArray windows;
        QString error;
        const QTimeZone berlin(QByteArrayLiteral("Europe/Berlin"));
        QVERIFY(berlin.isValid());
        QVERIFY2(archive.halfHourLeqA(berlin, windows, error), qPrintable(error));
        QCOMPARE(windows.size(), 1);
        const auto window = windows.first().toObject();
        QVERIFY(window.value("complete").toBool());
        QVERIFY(window.value("startLocal").toString().startsWith("2025-01-01 12:00"));
        QCOMPARE(window.value("timeZone").toString(), "Europe/Berlin");
        QCOMPARE(window.value("status").toString(), "at-or-above-threshold");
        QVERIFY(window.value("leqADb").toDouble() >= 99.0);
    }

    void chainRecoversAndContinuesWithoutOverwriting()
    {
        QTemporaryDir directory;
        QByteArray firstDigest, firstBytes;
        {
            TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(archive.append({interval(), interval(48000)}));
            firstDigest = archive.recovery().lastDigest;
            QFile first(chunkPath(directory.path()));
            QVERIFY(first.open(QIODevice::ReadOnly));
            firstBytes = first.readAll();
            QVERIFY(archive.append({interval(96000)}));
            TimeSeriesChunk second;
            QString error;
            QVERIFY(TimeSeriesArchive::readChunk(chunkPath(directory.path(), 1), second, error));
            QCOMPARE(second.previousDigest, firstDigest);
        }
        TimeSeriesArchive reopened(directory.path(), format());
        QVERIFY(reopened.open());
        QCOMPARE(reopened.recovery().chunkCount, 2);
        QCOMPARE(reopened.recovery().nextSample, 144000);
        QVERIFY(reopened.append({interval(144000)}));
        QCOMPARE(reopened.recovery().chunkCount, 3);
        QFile first(chunkPath(directory.path()));
        QVERIFY(first.open(QIODevice::ReadOnly));
        QCOMPARE(first.readAll(), firstBytes);
    }

    void gapsAndUncertaintyAreExplicit()
    {
        QTemporaryDir directory;
        TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        auto value = interval(24000);
        QVERIFY(!archive.append({value}));
        value.quality = EnergyInterval::GapBefore | EnergyInterval::ClockUncertain;
        QVERIFY(archive.append({value}));
        QCOMPARE(archive.recovery().missingSamples, 24000);
        QCOMPARE(archive.recovery().uncertainIntervals, 1);
        value = interval(72000);
        value.quality = EnergyInterval::GapBefore;
        QVERIFY(!archive.append({value}));
        value.quality = EnergyInterval::DeviceDiscontinuity;
        QVERIFY(archive.append({value}));
        QCOMPARE(archive.recovery().uncertainIntervals, 2);
        QCOMPARE(archive.recovery().nextSample, 120000);
    }

    void validatesCountersEnergyAndFlagsBeforeWriting()
    {
        QTemporaryDir directory;
        TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        QVector<EnergyInterval> bad;
        auto value = interval();
        value.sampleCount = 0; bad.append(value);
        value = interval(); value.firstSample = std::numeric_limits<quint64>::max(); bad.append(value);
        value = interval(); value.invalidSampleCount = 48001; bad.append(value);
        value = interval(); value.clippedSampleCount = 48001; bad.append(value);
        value = interval(); value.sumSquaredFullScale = -1; bad.append(value);
        value = interval(); value.sumSquaredFullScale = std::numeric_limits<double>::quiet_NaN(); bad.append(value);
        value = interval(); value.peakFullScale = std::numeric_limits<double>::infinity(); bad.append(value);
        value = interval(); value.peakFullScale = 0; bad.append(value);
        value = interval(); value.peakFullScale = 2; bad.append(value);
        value = interval(); value.sumSquaredFullScale = 0.1; bad.append(value);
        value = interval(); value.invalidSampleCount = 48000; bad.append(value);
        value = interval(); value.monotonicStartNs = -1; bad.append(value);
        value = interval(); value.quality = 0x80000000; bad.append(value);
        value = interval(); value.clippedSampleCount = 1; bad.append(value);
        value = interval(); value.peakFullScale = 1e100; bad.append(value);
        for (const auto &invalid : bad) {
            QVERIFY(!archive.append({invalid}));
            QVERIFY(!archive.lastError().isEmpty());
            QCOMPARE(archive.recovery().chunkCount, 0);
        }
        QVERIFY(!archive.append({}));
        QVERIFY(!archive.append(QVector<EnergyInterval>(TimeSeriesArchive::MaximumIntervalsPerChunk + 1, interval())));
        QVERIFY(archive.append({interval()}));
        QVERIFY(!archive.append({interval()}));
        QCOMPARE(archive.recovery().chunkCount, 1);
    }

    void silenceInvalidSamplesAndClippingRemainDistinguishable()
    {
        QTemporaryDir directory;
        TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        auto silence = interval();
        silence.sumSquaredFullScale = 0;
        silence.peakFullScale = 0;
        auto invalid = silence;
        invalid.firstSample = 48000;
        invalid.invalidSampleCount = invalid.sampleCount;
        auto clipped = interval(96000);
        clipped.sumSquaredFullScale = 48000;
        clipped.peakFullScale = 1;
        clipped.clippedSampleCount = 48000;
        QVERIFY(archive.append({silence, invalid, clipped}));
        TimeSeriesChunk read;
        QString error;
        QVERIFY(TimeSeriesArchive::readChunk(chunkPath(directory.path()), read, error));
        QCOMPARE(read.intervals[0].invalidSampleCount, 0);
        QCOMPARE(read.intervals[1].invalidSampleCount, 48000);
        QCOMPARE(read.intervals[2].clippedSampleCount, 48000);
    }

    void corruptOrTruncatedChunksStopRecoveryWithoutDeletingOriginals_data()
    {
        QTest::addColumn<bool>("truncate");
        QTest::newRow("checksum") << false;
        QTest::newRow("truncation") << true;
    }

    void corruptOrTruncatedChunksStopRecoveryWithoutDeletingOriginals()
    {
        QFETCH(bool, truncate);
        QTemporaryDir directory;
        {
            TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(archive.append({interval()}));
        }
        const auto path = chunkPath(directory.path());
        rewrite(path, [&](QByteArray &bytes) {
            if (truncate)
                bytes.chop(1);
            else
                bytes[100] = static_cast<char>(bytes[100] ^ 1);
        });
        TimeSeriesChunk read;
        QString error;
        QVERIFY(!TimeSeriesArchive::readChunk(path, read, error));
        QVERIFY(!error.isEmpty());
        TimeSeriesArchive reopened(directory.path(), format());
        QVERIFY(!reopened.open());
        QVERIFY(QFileInfo::exists(path));
        QVERIFY(!reopened.append({interval(48000)}));
    }

    void unsupportedSchemaAndInvalidLengthAreRejectedAfterRehash_data()
    {
        QTest::addColumn<int>("offset");
        QTest::newRow("schema") << 8;
        QTest::newRow("record-count") << 94;
        QTest::newRow("magic") << 0;
    }

    void unsupportedSchemaAndInvalidLengthAreRejectedAfterRehash()
    {
        QFETCH(int, offset);
        QTemporaryDir directory;
        {
            TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(archive.append({interval()}));
        }
        rewrite(chunkPath(directory.path()), [&](QByteArray &bytes) { bytes[offset] = 99; }, true);
        TimeSeriesChunk read;
        QString error;
        QVERIFY(!TimeSeriesArchive::readChunk(chunkPath(directory.path()), read, error));
        QVERIFY(!error.isEmpty());
    }

    void changedConfigurationMissingChunksAndBrokenChainsAreRejected()
    {
        QTemporaryDir directory;
        {
            TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(archive.append({interval()}));
            QVERIFY(archive.append({interval(48000)}));
        }
        auto other = format();
        other.sampleRate = 44100;
        TimeSeriesArchive changed(directory.path(), other);
        QVERIFY(!changed.open());
        rewrite(chunkPath(directory.path(), 1), [](QByteArray &bytes) { bytes[62] = 1; }, true);
        TimeSeriesArchive broken(directory.path(), format());
        QVERIFY(!broken.open());
        QVERIFY(QFile::remove(chunkPath(directory.path())));
        TimeSeriesArchive missing(directory.path(), format());
        QVERIFY(!missing.open());
        QVERIFY(QFileInfo::exists(chunkPath(directory.path(), 1)));
    }

    void singleWriterAndNoOverwriteAreEnforced()
    {
        QTemporaryDir directory;
        TimeSeriesArchive first(directory.path(), format()), second(directory.path(), format());
        QVERIFY(first.open());
        QVERIFY(!second.open());
        QFile occupied(chunkPath(directory.path()));
        QVERIFY(occupied.open(QIODevice::WriteOnly));
        QCOMPARE(occupied.write("existing"), 8);
        occupied.close();
        QVERIFY(!first.append({interval()}));
        QVERIFY(occupied.open(QIODevice::ReadOnly));
        QCOMPARE(occupied.readAll(), QByteArray("existing"));
        QCOMPARE(first.recovery().chunkCount, 0);
    }

    void invalidFormatAndUnopenedWritesFail()
    {
        QTemporaryDir directory;
        TimeSeriesArchive unopened(directory.path(), format());
        QVERIFY(!unopened.append({interval()}));
        auto bad = format();
        bad.sessionId = QUuid();
        TimeSeriesArchive invalid(directory.path(), bad);
        QVERIFY(!invalid.open());
        bad = format();
        bad.pascalsPerFullScale = std::numeric_limits<double>::infinity();
        TimeSeriesArchive infinite(directory.path(), bad);
        QVERIFY(!infinite.open());
        TimeSeriesArchive empty("", format());
        QVERIFY(!empty.open());
    }

    void failedWriteDoesNotAdvanceTheCommittedFrontier()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("archive");
        const auto blockedChunk = QDir(path).filePath("00000000000000000001.ofmts");
        TimeSeriesArchive archive(path, format());
        QVERIFY(archive.open());
        QVERIFY(archive.append({interval()}));
        const auto digest = archive.recovery().lastDigest;
        QVERIFY(QDir().mkdir(blockedChunk));
        QVERIFY(!archive.append({interval(48000)}));
        QVERIFY(!archive.lastError().isEmpty());
        QCOMPARE(archive.recovery().chunkCount, 1);
        QCOMPARE(archive.recovery().nextSample, 48000);
        QCOMPARE(archive.recovery().lastDigest, digest);
        QVERIFY(QDir().rmdir(blockedChunk));
        QVERIFY(archive.append({interval(48000)}));
        QCOMPARE(archive.recovery().chunkCount, 2);
    }

    void boundedDecoderRejectsOversizedInputWithoutChangingOutput()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("oversized.ofmts");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.resize(98 + 240LL * TimeSeriesArchive::MaximumIntervalsPerChunk + 33));
        file.close();
        TimeSeriesChunk chunk;
        chunk.sequence = 123;
        QString error;
        QVERIFY(!TimeSeriesArchive::readChunk(path, chunk, error));
        QVERIFY(error.contains("size"));
        QCOMPARE(chunk.sequence, 123);
    }

    void maximumRecordCountRoundTripsAtTheExactSizeBound()
    {
        QTemporaryDir directory;
        TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        QVector<EnergyInterval> values;
        values.reserve(TimeSeriesArchive::MaximumIntervalsPerChunk);
        for (quint32 index = 0; index < TimeSeriesArchive::MaximumIntervalsPerChunk; ++index)
            values.append(interval(quint64(index) * 48000));
        QVERIFY(archive.append(values));
        const auto size = 98 + 240LL * TimeSeriesArchive::MaximumIntervalsPerChunk + 32;
        QCOMPARE(QFileInfo(chunkPath(directory.path())).size(), size);
        TimeSeriesChunk read;
        QString error;
        QVERIFY2(TimeSeriesArchive::readChunk(chunkPath(directory.path()), read, error), qPrintable(error));
        QCOMPARE(read.intervals.size(), qsizetype(TimeSeriesArchive::MaximumIntervalsPerChunk));
        QCOMPARE(read.intervals.last().firstSample, values.last().firstSample);
    }

    void legacySchemaCannotAcceptSchemaTwoTrailingFields()
    {
        QTemporaryDir directory;
        {
            TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(archive.append({interval()}));
        }
        rewrite(chunkPath(directory.path()), [](QByteArray &bytes) { bytes[8] = 1; }, true);
        TimeSeriesChunk output;
        QString error;
        QVERIFY(!TimeSeriesArchive::readChunk(chunkPath(directory.path()), output, error));
        QVERIFY(error.contains("header"));
    }

    void recoveryAfterWriterProcessExitsWithoutCleanup()
    {
        QTemporaryDir directory;
        QProcess child;
        child.start(QCoreApplication::applicationFilePath(), {"--crash-fixture", directory.path()});
        QVERIFY(child.waitForStarted());
        QVERIFY(child.waitForFinished());
        QCOMPARE(child.exitStatus(), QProcess::NormalExit);
        QCOMPARE(child.exitCode(), 0);
        QVERIFY(QFileInfo::exists(QDir(directory.path()).filePath(".writer.lock")));
        TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY2(recovered.open(), qPrintable(recovered.lastError()));
        QCOMPARE(recovered.recovery().chunkCount, 1);
        QCOMPARE(recovered.recovery().nextSample, 48000);
        QVERIFY(recovered.append({interval(48000)}));
    }

    void requestedCheckSurvivesWriterProcessExitWithoutCleanup_data()
    {
        QTest::addColumn<QString>("stage");
        QTest::newRow("start-only") << QStringLiteral("start");
        QTest::newRow("samples-committed") << QStringLiteral("samples");
        QTest::newRow("source-closed-result-missing") << QStringLiteral("closure");
    }

    void requestedCheckSurvivesWriterProcessExitWithoutCleanup()
    {
        QFETCH(QString, stage);
        QTemporaryDir directory;
        QProcess child;
        child.start(QCoreApplication::applicationFilePath(), {"--field-check-crash", directory.path(), stage});
        QVERIFY(child.waitForStarted());
        QVERIFY(child.waitForFinished());
        QCOMPARE(child.exitStatus(), QProcess::NormalExit);
        QCOMPARE(child.exitCode(), 0);
        QVERIFY(QFileInfo::exists(directory.filePath(".writer.lock")));
        TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY2(recovered.open(), qPrintable(recovered.lastError()));
        QCOMPARE(recovered.fieldCheckState(), TimeSeriesArchive::FieldCheckState::Pending);
        QVERIFY(recovered.sourceStart()->fieldCheck);
        QCOMPARE(recovered.sourceStart()->fieldCheck->phase, FieldCheckConfiguration::Phase::Post);
        QCOMPARE(recovered.sourceStart()->fieldCheck->referenceDb, 114);
        QCOMPARE(recovered.closure().has_value(), stage == "closure");
        QCOMPARE(recovered.recovery().nextSample, stage == "start" ? quint64(0) : quint64(48000));
        QVERIFY(!recovered.fieldCheck());
    }
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (app.arguments().size() == 4 && app.arguments().at(1) == "--field-check-crash") {
        const auto stage = app.arguments().at(3);
        TimeSeriesArchive archive(app.arguments().at(2), format());
        const SourceArchiveStart start{QUuid::createUuid(), {{"source", "test"}}, 2, 1,
                                       FieldCheckConfiguration{FieldCheckConfiguration::Phase::Post, 114, 1000}};
        if (!archive.open() || !archive.recordSourceStart(start))
            return 1;
        if (stage != "start" && !archive.append({interval()}))
            return 2;
        if (stage == "closure") {
            SourceArchiveClosure closure;
            closure.sourceId = start.sourceId;
            closure.sourceSnapshot = start.sourceSnapshot;
            closure.channelCount = start.channelCount;
            closure.channel = start.channel;
            closure.observedFrames = 48000;
            if (!archive.finalize(closure))
                return 3;
        }
        std::_Exit(0);
    }
    if (app.arguments().size() == 3 && app.arguments().at(1) == "--crash-fixture") {
        TimeSeriesArchive archive(app.arguments().at(2), format());
        if (!archive.open() || !archive.append({interval()}))
            return 1;
        std::_Exit(0);
    }
    TimeSeriesArchiveTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_timeseriesarchive.moc"
