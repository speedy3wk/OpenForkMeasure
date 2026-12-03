#include <QtTest>
#include <QCryptographicHash>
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

#include "common/timelineintervaljson.h"
#include "math/leq.h"
#include "storage/timeseriesarchive.h"


namespace
{

storage::TimeSeriesFormat format()
{
    return {QUuid("{124c9310-8ff3-4f4a-a7db-f8bc59b6d671}"), QUuid("{98d44831-61ac-4495-89a5-65a9e3b57c68}"), 48000,
            2.0};
}

math::EnergyInterval interval(quint64 firstSample = 0)
{
    math::EnergyInterval value;
    value.firstSample = firstSample;
    value.sampleCount = 48000;
    value.sumSquaredFullScale = 12000;
    value.peakFullScale = 0.5;
    value.utcStartMs = 1700000000000;
    value.monotonicStartNs = 1000000000;
    return value;
}

math::EnergyInterval profileInterval(quint32 rate, quint64 first, quint64 count, qint64 epoch, double aMean = 0.01,
                                     double cMean = 0.04)
{
    math::EnergyInterval value;
    value.firstSample = first;
    value.sampleCount = count;
    value.utcStartMs = epoch + qint64(first * 1000 / rate);
    value.monotonicStartNs = 1000000000 + qint64(first * 1000000000 / rate);
    value.sumSquaredFullScale = 0.25 * count;
    value.peakFullScale = 0.5;
    value.a = {true, aMean * count, std::sqrt(aMean), 0, 0, 0, 0};
    value.c = {true, cMean * count, std::sqrt(cMean), 0, 0, 0, 0};
    return value;
}

QString chunkPath(const QString& directory, quint64 index = 0)
{
    return QDir(directory).filePath(QString("%1.ofmts").arg(index, 20, 10, QLatin1Char('0')));
}

void rewrite(const QString& path, const std::function<void(QByteArray&)>& modify, bool rehash = false)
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

} // namespace

class TimeSeriesArchiveTest : public QObject
{
    Q_OBJECT

private slots:
    void doseSurvivesArchiveRecoveryAndRejectsInvalidEvidence()
    {
        QTemporaryDir directory;
        const auto path = directory.path();
        auto data = profileInterval(48000, 0, 48000, 1700000000000);
        data.doseAvailable = true;
        data.dosePercent = {1.0, 2.0, 3.0};
        {
            storage::TimeSeriesArchive archive(path, format());
            QVERIFY(archive.open());
            QVERIFY(archive.append({data}));
            QCOMPARE(archive.levelMetrics(false).value("noiseDosePercent").toObject().value("oshaHca").toDouble(), 3.0);
            auto invalid = data;
            invalid.firstSample = 48000;
            invalid.dosePercent[0] = -1;
            QVERIFY(!archive.append({invalid}));
        }
        storage::TimeSeriesArchive recovered(path, format());
        QVERIFY(recovered.open());
        QCOMPARE(recovered.levelMetrics(false).value("noiseDosePercent").toObject().value("niosh").toDouble(), 1.0);
    }

    void unsupportedChunkSchemaIsRejected_data()
    {
        QTest::addColumn<int>("version");
        for (const int version : {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 12})
            QTest::newRow(qPrintable(QString::number(version))) << version;
    }

    void unsupportedChunkSchemaIsRejected()
    {
        QFETCH(int, version);
        QTemporaryDir directory;
        {
            storage::TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(archive.append({interval()}));
        }
        rewrite(
            chunkPath(directory.path()),
            [version](QByteArray& bytes) {
                bytes[8] = char(version);
                bytes[9] = char(0);
            },
            true);
        QFile chunk(chunkPath(directory.path()));
        QVERIFY(chunk.open(QIODevice::ReadOnly));
        const auto original = chunk.readAll();
        chunk.close();
        storage::TimeSeriesChunk decoded;
        decoded.sequence = 321;
        QString error;
        QVERIFY(!storage::TimeSeriesArchive::readChunk(chunk.fileName(), decoded, error));
        QVERIFY(error.contains(QString("Unsupported time-series schema %1").arg(version)));
        QCOMPARE(decoded.sequence, quint64(321));
        storage::TimeSeriesFormat identity;
        const auto verified = storage::TimeSeriesArchive::readChunkIdentity(chunk.fileName(), identity, error);
        QCOMPARE(verified, version < 11);
        if (verified) {
            QCOMPARE(identity.measurementId, format().measurementId);
            QCOMPARE(identity.measurementPointId, format().measurementPointId);
        } else {
            QVERIFY(error.contains("Unsupported time-series ownership schema"));
        }
        storage::TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY(!recovered.open());
        QVERIFY(recovered.lastError().contains("Unsupported time-series schema"));
        QVERIFY(chunk.open(QIODevice::ReadOnly));
        QCOMPARE(chunk.readAll(), original);
    }

    void boundedTimelineBindsFrozenDigestAndRejectsReplacedArchive()
    {
        QTemporaryDir directory;
        const auto path = QDir(directory.path()).filePath("point");
        QByteArray frozenDigest;
        const auto writeArchive = [&](double mean) {
            storage::TimeSeriesArchive archive(path, format());
            QVERIFY(archive.open());
            QVERIFY(archive.append({profileInterval(48000, 0, 48000, 1735689600000, mean)}));
            storage::SourceArchiveClosure closure;
            closure.sourceId = QUuid::createUuid();
            closure.sourceSnapshot = {{"name", "Frozen evidence"}};
            closure.channelCount = 1;
            closure.observedFrames = 48000;
            QVERIFY(archive.finalize(closure));
            if (frozenDigest.isEmpty())
                frozenDigest = archive.recovery().lastDigest;
            else
                QVERIFY(archive.recovery().lastDigest != frozenDigest);
        };
        writeArchive(0.01);
        QCOMPARE(frozenDigest.size(), 32);
        QJsonArray rows;
        QString error;
        QVERIFY(storage::TimeSeriesArchive::timeline(path, 0, 1, 1, rows, error, frozenDigest));
        QCOMPARE(rows.size(), 1);
        auto wrongDigest = frozenDigest;
        wrongDigest[0] ^= 1;
        QVERIFY(!storage::TimeSeriesArchive::timeline(path, 0, 1, 1, rows, error, wrongDigest));
        QVERIFY(rows.isEmpty());
        QVERIFY(error.contains("frozen evidence digest"));
        QVERIFY(!storage::TimeSeriesArchive::timeline(path, 0, 1, 1, rows, error, QByteArray("bad")));
        QVERIFY(rows.isEmpty());
        QVERIFY(error.contains("32 raw"));
        QVERIFY(QDir(path).removeRecursively());
        writeArchive(0.09);
        QVERIFY(!storage::TimeSeriesArchive::timeline(path, 0, 1, 1, rows, error, frozenDigest));
        QVERIFY(rows.isEmpty());
        QVERIFY(error.contains("frozen evidence digest"));
        // The replacement is independently valid, but not the imported evidence.
        QVERIFY(storage::TimeSeriesArchive::timeline(path, 0, 1, 1, rows, error));
        QCOMPARE(rows.size(), 1);
    }

    void boundedTimelineReadsFinalizedEnergyAndEnclosingPeaks()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        auto quiet = profileInterval(48000, 0, 48000, 1735689600000, 0.01);
        auto loud = profileInterval(48000, 48000, 3 * 48000, 1735689600000, 0.09);
        quiet.c.interpolatedPeakAvailable = loud.c.interpolatedPeakAvailable = true;
        quiet.c.interpolatedPeakFullScale = 0.3;
        loud.c.interpolatedPeakFullScale = 0.8;
        loud.c.peakFullScale = 0.8;
        QVERIFY(archive.append({quiet, loud}));
        QJsonArray rows;
        QString error;
        QVERIFY(!storage::TimeSeriesArchive::timeline(directory.path(), 0, 4, 1, rows, error));
        QVERIFY(rows.isEmpty());
        QVERIFY(!error.isEmpty());
        storage::SourceArchiveClosure closure;
        closure.sourceId = QUuid::createUuid();
        closure.sourceSnapshot = {{"name", "Bounded timeline"}};
        closure.channelCount = 1;
        closure.observedFrames = 4 * 48000;
        QVERIFY(archive.finalize(closure));
        QJsonObject reportBefore, reportAfter;
        QVERIFY(archive.reportTimeline(reportBefore, error));
        // A read-only range query also works while the finalized writer owns its lock.
        QVERIFY2(storage::TimeSeriesArchive::timeline(directory.path(), 0, 4, 1, rows, error), qPrintable(error));
        QCOMPARE(rows.size(), 1);
        const auto row = rows.first().toObject();
        const auto scale = 20 * std::log10(2.0 / 20e-6);
        QVERIFY(std::abs(row.value("leqADb").toDouble() - (10 * std::log10(0.07) + scale)) < 1e-10);
        QCOMPARE(row.value("firstSample").toString(), QStringLiteral("0"));
        QCOMPARE(row.value("sampleCount").toString(), QStringLiteral("192000"));
        QVERIFY(std::abs(row.value("aEnergy").toDouble() - 0.07 * 192000 * 0.0001) < 1e-10);
        QVERIFY(std::abs(row.value("lcpeakInterpolatedEstimateDb").toDouble() - (20 * std::log10(0.8) + scale)) <
                1e-10);
        QVERIFY(!row.value("boundaryEstimated").toBool());
        QVERIFY(storage::TimeSeriesArchive::timeline(directory.path(), 0.5, 3.5, 2, rows, error));
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows.first().toObject().value("startSeconds").toDouble(), 0.5);
        QCOMPARE(rows.last().toObject().value("endSeconds").toDouble(), 3.5);
        QCOMPARE(rows.first().toObject().value("firstSample").toString(), QStringLiteral("24000"));
        QCOMPARE(rows.first().toObject().value("sampleCount").toString(), QStringLiteral("72000"));
        QVERIFY(rows.first().toObject().value("boundaryEstimated").toBool());
        QVERIFY(rows.last().toObject().value("boundaryEstimated").toBool());
        QVERIFY(storage::TimeSeriesArchive::timeline(directory.path(), 10, 20, 720, rows, error));
        QVERIFY(rows.isEmpty());
        QVERIFY(error.isEmpty());
        QVERIFY(archive.reportTimeline(reportAfter, error));
        QCOMPARE(reportAfter, reportBefore);
        for (const auto& range : {std::pair<double, double>{-1, 1},
                                  {0, -1},
                                  {1, 1},
                                  {0, std::numeric_limits<double>::infinity()},
                                  {std::numeric_limits<double>::quiet_NaN(), 1}}) {
            rows.append(QJsonObject{});
            QVERIFY(!storage::TimeSeriesArchive::timeline(directory.path(), range.first, range.second, 1, rows, error));
            QVERIFY(rows.isEmpty());
            QVERIFY(!error.isEmpty());
        }
        for (const auto limit : {0, 721})
            QVERIFY(!storage::TimeSeriesArchive::timeline(directory.path(), 0, 4, limit, rows, error));
        QVERIFY(storage::TimeSeriesArchive::timeline(directory.path(), 1e100, 1e101, 1, rows, error));
        QVERIFY(rows.isEmpty());
        rewrite(chunkPath(directory.path()), [](QByteArray& bytes) { bytes[120] ^= 1; });
        QVERIFY(!storage::TimeSeriesArchive::timeline(directory.path(), 0, 4, 2, rows, error));
        QVERIFY(rows.isEmpty());
    }

    void liveTimelineIsBoundedCommittedAndGapAware()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        QVERIFY(archive.liveTimeline().isEmpty());
        QVector<math::EnergyInterval> intervals;
        for (quint64 second = 0; second < 1810; ++second) {
            if (second == 1801)
                continue;
            auto value = profileInterval(48000, second * 48000, 48000, 1735689600000, second % 2 ? 0.09 : 0.01);
            value.c.interpolatedPeakAvailable = true;
            value.c.interpolatedPeakFullScale = 0.3;
            if (second == 1802)
                value.quality = math::EnergyInterval::GapBefore;
            if (second == 1795)
                value.quality = math::EnergyInterval::ClockUncertain;
            if (second >= 1802) {
                value.a = {};
                value.c = {};
            }
            intervals.append(value);
        }
        QVERIFY(archive.append(intervals));
        const auto rows = archive.liveTimeline();
        QCOMPARE(rows.size(), 360);
        QCOMPARE(rows.first().toObject().value("startSeconds").toDouble(), 10.0);
        QCOMPARE(rows.last().toObject().value("endSeconds").toDouble(), 1810.0);
        const auto gap = rows.at(358).toObject();
        QVERIFY(gap.value("hasGap").toBool());
        QVERIFY(!gap.value("inputClean").toBool());
        QVERIFY(gap.value("leqADb").isNull());
        QCOMPARE(gap.value("recordedSeconds").toDouble(), 4.0);
        const auto uncertain = rows.at(357).toObject();
        QVERIFY(!uncertain.value("clockKnown").toBool());
        QVERIFY(uncertain.value("leqADb").isDouble());
        QVERIFY(!archive.append({interval(0)}));
        QCOMPARE(archive.liveTimeline(), rows);
        storage::SourceArchiveClosure closure;
        closure.sourceId = QUuid::createUuid();
        closure.sourceSnapshot = {{"name", "Gap timeline"}};
        closure.channelCount = 1;
        closure.observedFrames = 1810 * 48000;
        closure.droppedFrames = 48000;
        closure.rejectedBlocks = 1;
        QVERIFY(archive.finalize(closure));
        QJsonArray range;
        QString error;
        QVERIFY2(storage::TimeSeriesArchive::timeline(directory.path(), 1800, 1810, 2, range, error),
                 qPrintable(error));
        QCOMPARE(range.size(), 2);
        QCOMPARE(range.first().toObject(), gap);
        QVERIFY(QFile::remove(chunkPath(directory.path())));
        QCOMPARE(archive.liveTimeline(), rows); // Status is independent of archive rereads.
    }

    void timelineGapPreservesInvalidSampleCount()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        auto first = profileInterval(48000, 0, 48000, 1735689600000);
        auto second = profileInterval(48000, 96000, 48000, 1735689600000);
        second.quality = math::EnergyInterval::GapBefore;
        second.a = {};
        second.c = {};
        QVERIFY(archive.append({first, second}));

        const auto rows = archive.liveTimeline();
        QCOMPARE(rows.size(), 1);
        const auto row = rows.first().toObject();
        QVERIFY(row.value("hasGap").toBool());
        QVERIFY(!row.value("valid").toBool());
        QVERIFY(!row.value("aAvailable").toBool());
        QCOMPARE(row.value("invalidSamples").toString(), QStringLiteral("0"));
        math::EnergyInterval decoded;
        QString error;
        QVERIFY2(common::timelineIntervalFromJson(row, decoded, error), qPrintable(error));
        QCOMPARE(decoded.invalidSampleCount, quint64(0));
        QVERIFY(!decoded.a.available);
        QVERIFY(!decoded.c.available);
        QVERIFY(!common::timelineIntervalToJson(decoded, 48000).value("valid").toBool());
    }

    void reportTimelineUsesEnergyAndPreservesMissingData()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        QJsonObject timeline;
        QString error;
        QVERIFY(!archive.reportTimeline(timeline, error));
        QVector<math::EnergyInterval> values;
        for (quint64 i = 0; i < 30; ++i) {
            auto value = profileInterval(48000, i * 48000, 48000, 1735689600000, i % 2 ? 0.09 : 0.01, 0.04);
            value.c.interpolatedPeakAvailable = true;
            value.c.interpolatedPeakFullScale = 0.3;
            if (i == 15) {
                value.clippedSampleCount = 1;
                value.peakFullScale = 1;
            }
            if (i == 25)
                value.quality |= math::EnergyInterval::ClockUncertain;
            values.append(value);
        }
        QVERIFY(archive.append(values));
        storage::SourceArchiveClosure closure;
        closure.sourceId = QUuid::createUuid();
        closure.sourceSnapshot = {{"name", "Report test"}};
        closure.channelCount = 1;
        closure.observedFrames = 30 * 48000;
        QVERIFY(archive.finalize(closure));
        QVERIFY(archive.reportTimeline(timeline, error));
        const auto rows = timeline.value("rows").toArray();
        QCOMPARE(rows.size(), 3);
        QCOMPARE(timeline.value("bucketSeconds").toDouble(), 10.0);
        const auto first = rows.first().toObject();
        QCOMPARE(first.value("startSeconds").toDouble(), 0.0);
        QCOMPARE(first.value("endSeconds").toDouble(), 10.0);
        const double expected = 10 * std::log10(0.05) + 20 * std::log10(2.0 / 20e-6);
        QVERIFY(std::abs(first.value("leqADb").toDouble() - expected) < 1e-10);
        QVERIFY(first.value("inputClean").toBool());
        QVERIFY(first.value("clockKnown").toBool());
        const auto clipped = rows.at(1).toObject();
        QVERIFY(!clipped.value("inputClean").toBool());
        QVERIFY(clipped.value("leqADb").isDouble());
        QVERIFY(clipped.value("lcpeakInterpolatedEstimateDb").isDouble());
        QJsonArray clipping;
        QVERIFY2(storage::TimeSeriesArchive::clippingEvents(directory.path(), clipping, error), qPrintable(error));
        QCOMPARE(clipping.size(), 1);
        QCOMPARE(clipping.first().toObject().value("startSeconds").toDouble(), 15.0);
        QCOMPARE(clipping.first().toObject().value("endSeconds").toDouble(), 16.0);
        QCOMPARE(clipping.first().toObject().value("clippedSamples").toString(), "1");
        const auto uncertain = rows.at(2).toObject();
        QVERIFY(!uncertain.value("clockKnown").toBool());
        QVERIFY(uncertain.value("startUtc").isNull());
        QVERIFY(uncertain.value("leqADb").isDouble());
        QJsonArray bounded;
        QVERIFY(storage::TimeSeriesArchive::timeline(directory.path(), 0, 30, 3, bounded, error));
        QCOMPARE(bounded.size(), rows.size());
        for (qsizetype i = 0; i < rows.size(); ++i) {
            auto row = bounded.at(i).toObject();
            QVERIFY(row.value("curves").isObject());
            row.remove("curves");
            QCOMPARE(row, rows.at(i).toObject());
        }
        // Rows that cross no clock window are the same with a time zone, plus the window level.
        QJsonObject windowed;
        QVERIFY2(archive.reportTimeline(windowed, error, 0, QTimeZone::UTC), qPrintable(error));
        QCOMPARE(windowed.value("rows").toArray().size(), rows.size());
        for (qsizetype i = 0; i < rows.size(); ++i) {
            auto row = windowed.value("rows").toArray().at(i).toObject();
            QVERIFY(row.contains("windowLeqADb"));
            row.remove("windowLeqADb");
            QCOMPARE(row, rows.at(i).toObject());
        }
    }

    // The rows of a report timeline begin at multiples of the bucket length of the wall clock, the first one shorter,
    // and carry the unweighted level of their interval.
    void reportTimelineBucketsFollowTheWallClock()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        constexpr qint64 epoch = 1735689600000 + 3000;
        QVector<math::EnergyInterval> values;
        for (quint64 i = 0; i < 25; ++i)
            values.append(profileInterval(48000, i * 48000, 48000, epoch, 0.01, 0.04));
        QVERIFY(archive.append(values));
        storage::SourceArchiveClosure closure;
        closure.sourceId = QUuid::createUuid();
        closure.sourceSnapshot = {{"name", "Report test"}};
        closure.channelCount = 1;
        closure.observedFrames = 25 * 48000;
        QVERIFY(archive.finalize(closure));
        QJsonObject timeline;
        QString error;
        QVERIFY2(archive.reportTimeline(timeline, error, 10), qPrintable(error));
        const auto rows = timeline.value("rows").toArray();
        QCOMPARE(rows.size(), 3);
        QCOMPARE(rows.at(0).toObject().value("endSeconds").toDouble(), 7.0);
        QCOMPARE(rows.at(1).toObject().value("startSeconds").toDouble(), 7.0);
        QCOMPARE(rows.at(1).toObject().value("endSeconds").toDouble(), 17.0);
        QCOMPARE(rows.at(2).toObject().value("startSeconds").toDouble(), 17.0);
        QCOMPARE(rows.at(1).toObject().value("startUtc").toString(), QStringLiteral("2025-01-01T00:00:10.000Z"));
        const double expected = 10 * std::log10(0.25) + 20 * std::log10(2.0 / 20e-6);
        QVERIFY(std::abs(rows.at(1).toObject().value("leqZDb").toDouble() - expected) < 1e-10);
    }

    // A 13 s row length does not divide the 30-minute window: the row holding 00:30:00 must still end there, and
    // every row carries the archive's running window LAeq, which at the window end is the window's own LAeq.
    void reportTimelineRowsEndAtClockWindows()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        constexpr qint64 epoch = 1735689600000 + 600000;
        constexpr qint64 boundary = 1735689600000 + 1800000;
        constexpr quint64 seconds = 1560;
        QVector<math::EnergyInterval> values;
        for (quint64 i = 0; i < seconds; ++i)
            values.append(profileInterval(48000, i * 48000, 48000, epoch,
                                          epoch + qint64(i) * 1000 < boundary ? 0.01 : 0.09, 0.04));
        QVERIFY(archive.append(values));
        storage::SourceArchiveClosure closure;
        closure.sourceId = QUuid::createUuid();
        closure.sourceSnapshot = {{"name", "Report test"}};
        closure.channelCount = 1;
        closure.observedFrames = seconds * 48000;
        QVERIFY(archive.finalize(closure));
        QJsonObject timeline;
        QString error;
        QVERIFY2(archive.reportTimeline(timeline, error, 13, QTimeZone::UTC, true), qPrintable(error));
        QCOMPARE(timeline.value("bucketSeconds").toDouble(), 13.0);
        QJsonArray windows;
        QVERIFY2(archive.halfHourLeqA(QTimeZone::UTC, windows, error), qPrintable(error));
        QCOMPARE(windows.size(), 2);
        const auto rows = timeline.value("rows").toArray();
        qsizetype lastBefore = -1;
        for (qsizetype i = 0; i < rows.size(); ++i) {
            const auto row = rows.at(i).toObject();
            const auto start =
                QDateTime::fromString(row.value("startUtc").toString(), Qt::ISODateWithMs).toMSecsSinceEpoch();
            const auto end = start + qint64(std::llround(row.value("recordedSeconds").toDouble() * 1000));
            QVERIFY2(start >= boundary || end <= boundary, qPrintable(row.value("startUtc").toString()));
            QVERIFY(row.value("windowLeqADb").isDouble());
            if (start < boundary)
                lastBefore = i;
        }
        QCOMPARE(rows.at(lastBefore).toObject().value("endSeconds").toDouble(), 1200.0);
        // QJsonValue compares the doubles exactly: the same window state gives the same bits.
        QCOMPARE(rows.at(lastBefore).toObject().value("windowLeqADb"),
                 windows.at(0).toObject().value("observedLeqADb"));
        QCOMPARE(rows.last().toObject().value("windowLeqADb"), windows.at(1).toObject().value("observedLeqADb"));
        const auto firstAfter = rows.at(lastBefore + 1).toObject();
        QCOMPARE(firstAfter.value("startUtc").toString(), QStringLiteral("2025-01-01T00:30:00.000Z"));
        QVERIFY(std::abs(firstAfter.value("windowLeqADb").toDouble() - firstAfter.value("leqADb").toDouble()) < 1e-9);
        QJsonObject untimed;
        QVERIFY2(archive.reportTimeline(untimed, error, 13), qPrintable(error));
        QVERIFY(!untimed.value("rows").toArray().first().toObject().contains("windowLeqADb"));
    }

    void clippingScanIsIncrementalAndMatchesFullScan()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        QString error;
        storage::TimeSeriesArchive::ClippingScan scan;
        const auto appendSecond = [&](quint64 second, quint32 clipped) {
            auto value = profileInterval(48000, second * 48000, 48000, 1735689600000);
            value.clippedSampleCount = clipped;
            if (clipped)
                value.peakFullScale = 1;
            QVERIFY(archive.append({value}));
        };
        const auto matchesFullScan = [&]() {
            QVERIFY2(storage::TimeSeriesArchive::scanClippingEvents(directory.path(), scan, error), qPrintable(error));
            QJsonArray full;
            QVERIFY2(storage::TimeSeriesArchive::clippingEvents(directory.path(), full, error), qPrintable(error));
            QCOMPARE(scan.occurrences(), full);
        };
        appendSecond(0, 0);
        matchesFullScan();
        QCOMPARE(scan.nextSequence, qsizetype(1));
        QCOMPARE(scan.occurrences().size(), 0);
        appendSecond(1, 3);
        matchesFullScan();
        QCOMPARE(scan.occurrences().size(), 1);
        // The occurrence left open by the previous pass merges with the
        // adjacent clipped chunk consumed by this pass.
        appendSecond(2, 2);
        matchesFullScan();
        QCOMPARE(scan.occurrences().size(), 1);
        QCOMPARE(scan.occurrences().first().toObject().value("clippedSamples").toString(), QStringLiteral("5"));
        appendSecond(3, 0);
        appendSecond(4, 0);
        appendSecond(5, 1);
        matchesFullScan();
        QCOMPARE(scan.nextSequence, qsizetype(6));
        const auto occurrences = scan.occurrences();
        QCOMPARE(occurrences.size(), 2);
        QCOMPARE(occurrences.first().toObject().value("startSeconds").toDouble(), 1.0);
        QCOMPARE(occurrences.first().toObject().value("endSeconds").toDouble(), 3.0);
        QCOMPARE(occurrences.last().toObject().value("startSeconds").toDouble(), 5.0);
        QCOMPARE(occurrences.last().toObject().value("endSeconds").toDouble(), 6.0);
    }

    void timelineCurvesEndAtRecordingValues()
    {
        QTemporaryDir directory;
        const qint64 epoch = 1735689600000;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        QVector<math::EnergyInterval> values;
        for (quint64 second = 0; second < 6; ++second) {
            auto value = profileInterval(48000, second * 48000, 48000, epoch, 0.01 * (second + 1));
            value.quality = math::EnergyInterval::UtcFromHostClock;
            // Running maxima: non-decreasing and below the interval peak.
            value.a.fastMaximumSquaredFullScale = 0.009 * (second + 1);
            value.a.slowMaximumSquaredFullScale = 0.005 * (second + 1);
            value.doseAvailable = true;
            value.dosePercent = {0.1 * (second + 1), 0.2, 0.05 * second};
            values.append(value);
        }
        QVERIFY(archive.append(values));
        storage::SourceArchiveClosure closure;
        closure.sourceId = QUuid::createUuid();
        closure.sourceSnapshot = {{"name", "Curve test"}};
        closure.channelCount = 1;
        closure.observedFrames = 6 * 48000;
        QVERIFY(archive.finalize(closure));
        QString error;
        QJsonArray rows;
        QVERIFY2(storage::TimeSeriesArchive::timeline(directory.path(), 0, 6, 3, rows, error, {}, QTimeZone::UTC, true),
                 qPrintable(error));
        QCOMPARE(rows.size(), 3);
        const auto first = rows.first().toObject().value("curves").toObject();
        const auto curves = rows.last().toObject().value("curves").toObject();
        QCOMPARE(first.value("seconds").toDouble(), 2.0);
        QCOMPARE(curves.value("seconds").toDouble(), 6.0);

        // The running values of the last bucket are the recording's own values, bit for bit.
        const auto metrics = archive.levelMetrics(false);
        QCOMPARE(curves.value("fastMaximumADb"), metrics.value("fastMaximumADb"));
        QCOMPARE(curves.value("slowMaximumADb"), metrics.value("slowMaximumADb"));
        // The time-weighted levels at the end are the recording's last ones; no rolling window is full yet.
        for (const auto* key : {"A", "C"}) {
            QCOMPARE(curves.value(QStringLiteral("fast%1Db").arg(key)),
                     metrics.value(QStringLiteral("fast%1Db").arg(key)));
            QCOMPARE(curves.value(QStringLiteral("slow%1Db").arg(key)),
                     metrics.value(QStringLiteral("slow%1Db").arg(key)));
            QVERIFY(!curves.contains(QStringLiteral("rolling1m%1Db").arg(key)));
        }
        const double seconds = metrics.value("weightedASamples").toString().toDouble() / 48000.0;
        QCOMPARE(curves.value("lex8hDb"),
                 QJsonValue(math::Leq::normalizedExposureLevel(metrics.value("leqADb").toDouble(), seconds, 28800.0)));
        QCOMPARE(curves.value("laeDb"),
                 QJsonValue(math::Leq::exposureLevel(metrics.value("leqADb").toDouble(), seconds)));
        const auto doses = metrics.value("noiseDosePercent").toObject();
        QCOMPARE(curves.value("doseNioshPercent"), doses.value("niosh"));
        QCOMPARE(curves.value("doseOshaPelPercent"), doses.value("oshaPel"));
        QCOMPARE(curves.value("doseOshaHcaPercent"), doses.value("oshaHca"));
        QVERIFY(curves.value("twaNioshDb").isDouble());
        QJsonObject profile;
        QVERIFY(archive.profileLevels(QTimeZone::UTC, profile, error, true));
        for (const auto key : {"A", "C"})
            QCOMPARE(curves.value(QStringLiteral("clock30m%1Db").arg(key)),
                     profile.value(QStringLiteral("clock30m%1").arg(key)).toObject().value("currentDb"));
        QCOMPARE(curves.value("clockStartSeconds").toDouble(), 0.0);
        QVERIFY(first.value("lex8hDb").toDouble() < curves.value("lex8hDb").toDouble());
    }

    void profileLevelsStateTheInputClockAgainstUtc()
    {
        const qint64 epoch = 1735689600000;
        for (const auto& [perSecond, seconds, expectAvailable] :
             {std::tuple<quint64, int, bool>{48002, 600, true}, std::tuple<quint64, int, bool>{48000, 600, true},
              std::tuple<quint64, int, bool>{48002, 60, false}}) {
            QTemporaryDir directory;
            storage::TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVector<math::EnergyInterval> values;
            for (int second = 0; second < seconds; ++second) {
                auto value = profileInterval(48000, quint64(second) * perSecond, perSecond, epoch);
                value.utcStartMs = epoch + qint64(second) * 1000;
                value.monotonicStartNs = 1000000000 + qint64(second) * 1000000000;
                values.append(value);
            }
            QVERIFY(archive.append(values));
            storage::SourceArchiveClosure closure;
            closure.sourceId = QUuid::createUuid();
            closure.sourceSnapshot = {{"name", "Clock test"}};
            closure.channelCount = 1;
            closure.observedFrames = quint64(seconds) * perSecond;
            QVERIFY(archive.finalize(closure));
            QJsonObject profile;
            QString error;
            QVERIFY(archive.profileLevels(QTimeZone::UTC, profile, error, true));
            const auto clock = profile.value("inputClock").toObject();
            QCOMPARE(clock.value("available").toBool(), expectAvailable);
            if (expectAvailable) {
                // The last interval starts 599 s after the first, so the span is that long.
                QVERIFY(std::abs(clock.value("driftPpm").toDouble() - (double(perSecond) / 48000.0 - 1.0) * 1e6) <
                        1e-6);
                QCOMPARE(clock.value("spanSeconds").toDouble(), 599.0);
            }
        }
    }

    void timelineCurvesCarryFullRollingWindows()
    {
        QTemporaryDir directory;
        const qint64 epoch = 1735689600000;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        QVector<math::EnergyInterval> values;
        for (quint64 second = 0; second < 130; ++second) {
            auto value = profileInterval(48000, second * 48000, 48000, epoch, 0.01 * (1 + second % 5));
            value.quality = math::EnergyInterval::UtcFromHostClock;
            values.append(value);
        }
        QVERIFY(archive.append(values));
        storage::SourceArchiveClosure closure;
        closure.sourceId = QUuid::createUuid();
        closure.sourceSnapshot = {{"name", "Rolling test"}};
        closure.channelCount = 1;
        closure.observedFrames = 130 * 48000;
        QVERIFY(archive.finalize(closure));
        QString error;
        QJsonArray rows;
        QVERIFY2(
            storage::TimeSeriesArchive::timeline(directory.path(), 0, 130, 13, rows, error, {}, QTimeZone::UTC, true),
            qPrintable(error));
        const auto first = rows.first().toObject().value("curves").toObject();
        const auto last = rows.last().toObject().value("curves").toObject();
        // A full valid minute exists after 60 seconds, not in the first bucket; longer windows are not full.
        QVERIFY(!first.contains("rolling1mADb"));
        QVERIFY(last.value("rolling1mADb").isDouble());
        QVERIFY(!last.contains("rolling5mADb"));
        QJsonObject profile;
        QVERIFY(archive.profileLevels(QTimeZone::UTC, profile, error, true));
        for (const auto* key : {"A", "C"})
            QCOMPARE(last.value(QStringLiteral("rolling1m%1Db").arg(key)),
                     profile.value(QStringLiteral("rolling1m%1").arg(key)).toObject().value("currentDb"));
    }

    void profileHostClockIsCoherentWithoutNominalSampleNanosecondEquality()
    {
        QTemporaryDir directory;
        QJsonObject expected;
        {
            storage::TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            const qint64 epoch = 1735689600000;
            QVector<math::EnergyInterval> values;
            for (quint64 packet = 0; packet < 3; ++packet) {
                auto value = profileInterval(48000, packet * 480, 480, epoch);
                value.monotonicStartNs += packet * 50000;
                value.quality = math::EnergyInterval::UtcFromHostClock;
                values.append(value);
            }
            QVERIFY(archive.append(values));
            QString error;
            QVERIFY(archive.profileLevels(QTimeZone::UTC, expected, error));
            for (const auto key : {"clock30mA", "clock30mC"}) {
                const auto clock = expected.value(key).toObject();
                QVERIFY(clock.value("valid").toBool());
                QCOMPARE(clock.value("currentObservedSeconds").toDouble(), 0.03);
            }
            QCOMPARE(expected.value("utcProvenance").toString(), "host-clock-mapped-system-utc");
        }
        storage::TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY(recovered.open());
        QJsonObject result;
        QString error;
        QVERIFY(recovered.profileLevels(QTimeZone::UTC, result, error));
        QCOMPARE(result, expected);
    }

    void profileWindowsUseEnergyAndSampleRate_data()
    {
        QTest::addColumn<quint32>("rate");
        for (quint32 rate : {2, 44100, 48000, 96000})
            QTest::newRow(qPrintable(QString::number(rate))) << rate;
    }

    void profileWindowsUseEnergyAndSampleRate()
    {
        QFETCH(quint32, rate);
        QTemporaryDir directory;
        auto definition = format();
        definition.sampleRate = rate;
        const auto epoch = QDateTime(QDate(2025, 1, 1), QTime(0, 0), QTimeZone::UTC).toMSecsSinceEpoch();
        QJsonObject expected;
        {
            storage::TimeSeriesArchive archive(directory.path(), definition);
            QVERIFY(archive.open());
            QVERIFY(archive.append({profileInterval(rate, 0, rate, epoch, 0.25)}));
            QJsonObject result;
            QString error;
            QVERIFY(archive.profileLevels(QTimeZone::UTC, result, error));
            auto window = result.value("rolling15mA").toObject();
            QVERIFY(window.value("valid").toBool());
            QVERIFY(!window.value("fullWindow").toBool());
            QCOMPARE(window.value("observedSeconds").toDouble(), 1.0);
            const auto startup = math::EnergyAccumulator::levelFromMeanSquare(0.25, 2);
            QCOMPARE(window.value("currentDb").toDouble(), startup);
            QCOMPARE(window.value("maximumDb").toDouble(), startup);
            QCOMPARE(window.value("maximumBasis").toString(), "observed-only");
            QVector<math::EnergyInterval> values;
            for (quint64 second = 1; second < 4000; ++second)
                values.append(profileInterval(rate, second * rate, rate, epoch));
            QVERIFY2(archive.append(values), qPrintable(archive.lastError()));
            QVERIFY(archive.profileLevels(QTimeZone::UTC, result, error));
            for (const auto seconds : {900, 1800, 3600}) {
                window = result.value(QString("rolling%1mA").arg(seconds / 60)).toObject();
                QVERIFY(window.value("valid").toBool());
                QVERIFY(window.value("fullWindow").toBool());
                QVERIFY(window.value("exactWindow").toBool());
                QCOMPARE(window.value("maximumBasis").toString(), "full-window");
                QCOMPARE(window.value("observedSeconds").toDouble(), double(seconds));
                QVERIFY(std::abs(window.value("currentDb").toDouble() -
                                 math::EnergyAccumulator::levelFromMeanSquare(0.01, 2)) < 1e-10);
                const auto maximum =
                    math::EnergyAccumulator::levelFromMeanSquare((0.25 + (seconds - 1) * 0.01) / seconds, 2);
                QVERIFY(std::abs(window.value("maximumDb").toDouble() - maximum) < 1e-10);
                QCOMPARE(window.value("maximumObservedDb").toDouble(), startup);
            }
            for (const auto key : {"rolling15mC", "rolling30mC"}) {
                window = result.value(key).toObject();
                QVERIFY(window.value("valid").toBool());
                QVERIFY(std::abs(window.value("currentDb").toDouble() -
                                 math::EnergyAccumulator::levelFromMeanSquare(0.04, 2)) < 1e-10);
            }
            QCOMPARE(result.value("timeResolutionSeconds").toDouble(), 1.0);
            expected = result;
            // Repeated profiles use bounded incremental state, not chunk reads.
            QVERIFY(QFile::rename(chunkPath(directory.path()), chunkPath(directory.path()) + ".held"));
            QVERIFY(archive.profileLevels(QTimeZone::UTC, result, error));
            QCOMPARE(result, expected);
            QVERIFY(QFile::rename(chunkPath(directory.path()) + ".held", chunkPath(directory.path())));
            QJsonArray clockWindows;
            QVERIFY(archive.halfHourLeqA(QTimeZone::UTC, clockWindows, error));
            QCOMPARE(clockWindows.size(), 3);
        }
        storage::TimeSeriesArchive recovered(directory.path(), definition);
        QVERIFY2(recovered.open(), qPrintable(recovered.lastError()));
        QJsonObject result;
        QString error;
        QVERIFY(recovered.profileLevels(QTimeZone::UTC, result, error));
        QCOMPARE(result, expected);
        QVERIFY(recovered.append({profileInterval(rate, 4000ULL * rate, rate, epoch)}));
        QVERIFY(recovered.profileLevels(QTimeZone::UTC, result, error));
        QCOMPARE(result.value("rolling60mA").toObject().value("observedSeconds").toDouble(), 3600.0);
    }

    void profileSilenceEmptyAndErrors()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QJsonObject result{{"stale", true}};
        QString error;
        QVERIFY(!archive.profileLevels(QTimeZone::UTC, result, error));
        QVERIFY(result.isEmpty());
        QVERIFY(!error.isEmpty());
        QVERIFY(archive.open());
        QVERIFY(archive.profileLevels(QTimeZone::UTC, result, error));
        QVERIFY(error.isEmpty());
        QVERIFY(result.value("clock30mA").toObject().value("currentDb").isNull());
        QVERIFY(!result.value("rolling15mA").toObject().value("valid").toBool());
        const qint64 epoch = 1735689600000;
        QVERIFY(archive.append({profileInterval(48000, 0, 24000, epoch, 0, 0)}));
        QVERIFY(archive.profileLevels(QTimeZone::UTC, result, error));
        for (const auto key :
             {"clock30mA", "clock30mC", "rolling15mA", "rolling15mC", "rolling30mA", "rolling30mC", "rolling60mA"}) {
            const auto window = result.value(key).toObject();
            QVERIFY(window.value("valid").toBool());
            QCOMPARE(window.value("currentDb").toString(), "-inf");
            QCOMPARE(window.value("maximumDb").toString(), "-inf");
        }
        QCOMPARE(result.value("rolling15mA").toObject().value("observedSeconds").toDouble(), 0.5);
        QCOMPARE(result.value("timeResolutionSeconds").toDouble(), 0.5);
        QVERIFY(archive.profileLevels(QTimeZone(), result, error));
        QVERIFY(!result.value("clock30mA").toObject().value("valid").toBool());
        QVERIFY(result.value("rolling15mA").toObject().value("valid").toBool());
        QVERIFY(archive.profileLevels(QTimeZone::UTC, result, error, false));
        QVERIFY(result.value("clock30mA").toObject().value("currentDb").isNull());
        QVERIFY(result.value("rolling15mA").toObject().value("valid").toBool());
    }

    void profileFractionalBoundaryEnclosesWithoutInventingEnergy()
    {
        QTemporaryDir directory;
        auto definition = format();
        definition.sampleRate = 3;
        storage::TimeSeriesArchive archive(directory.path(), definition);
        QVERIFY(archive.open());
        const qint64 epoch = 1735689600000;
        QVERIFY(archive.append({profileInterval(3, 0, 7, epoch, 0.25), profileInterval(3, 7, 2696, epoch, 0.01)}));
        QJsonObject result;
        QString error;
        QVERIFY(archive.profileLevels(QTimeZone::UTC, result, error));
        const auto window = result.value("rolling15mA").toObject();
        QVERIFY(window.value("valid").toBool());
        QVERIFY(window.value("fullWindow").toBool());
        QVERIFY(!window.value("exactWindow").toBool());
        QVERIFY(!window.value("maximumFullWindowExact").toBool());
        QCOMPARE(window.value("observedSeconds").toDouble(), 901.0);
        const auto enclosing = math::EnergyAccumulator::levelFromMeanSquare((7 * 0.25 + 2696 * 0.01) / 2703, 2);
        QVERIFY(std::abs(window.value("currentDb").toDouble() - enclosing) < 1e-12);
        QCOMPARE(window.value("maximumDb"), window.value("currentDb"));
        QCOMPARE(window.value("maximumBasis").toString(), "enclosing-full-window");
        QCOMPARE(result.value("windowMethod").toString(), "conservative-enclosing-intervals");
        QCOMPARE(result.value("maximumSampling").toString(), "committed-interval-ends");
        QVERIFY(std::abs(result.value("timeResolutionSeconds").toDouble() - 2696.0 / 3) < 1e-12);
    }

    void profileClockPartialBlocksAndFrozenZones()
    {
        QTemporaryDir directory;
        auto definition = format();
        definition.sampleRate = 2;
        storage::TimeSeriesArchive archive(directory.path(), definition);
        QVERIFY(archive.open());
        const auto epoch = QDateTime(QDate(2025, 1, 1), QTime(0, 25), QTimeZone::UTC).toMSecsSinceEpoch();
        QVERIFY(archive.append({profileInterval(2, 0, 600, epoch, 0.25), profileInterval(2, 600, 3600, epoch)}));
        QJsonObject result;
        QString error;
        const QTimeZone kathmandu(QByteArrayLiteral("Asia/Kathmandu"));
        QVERIFY(kathmandu.isValid());
        QVERIFY(archive.profileLevels(kathmandu, result, error));
        auto clock = result.value("clock30mA").toObject();
        QCOMPARE(clock.value("currentStartUtc").toString(), "2025-01-01T00:15:00.000Z");
        // Existing UTC-aligned intervals cross the new local half-hour: reject,
        // rather than redistribute their energy into the changed time zone.
        QVERIFY(!clock.value("valid").toBool());
        QVERIFY(archive.append({profileInterval(2, 4200, 600, epoch, 0.04)}));
        QVERIFY(archive.profileLevels(QTimeZone::UTC, result, error));
        clock = result.value("clock30mA").toObject();
        QVERIFY(clock.value("valid").toBool());
        QVERIFY(!clock.value("complete").toBool());
        QCOMPARE(clock.value("currentObservedSeconds").toDouble(), 300.0);
        QCOMPARE(clock.value("currentStartUtc").toString(), "2025-01-01T01:00:00.000Z");
        QCOMPARE(clock.value("currentEndUtc").toString(), "2025-01-01T01:30:00.000Z");
        QCOMPARE(clock.value("maximumDb").toDouble(), math::EnergyAccumulator::levelFromMeanSquare(0.25, 2));
        QCOMPARE(clock.value("maximumBasis").toString(), "observed-only");
    }

    void profileClockDst_data()
    {
        QTest::addColumn<QDate>("date");
        QTest::newRow("spring-forward") << QDate(2025, 3, 30);
        QTest::newRow("fall-back") << QDate(2025, 10, 26);
    }

    void profileClockDst()
    {
        QFETCH(QDate, date);
        QTemporaryDir directory;
        auto definition = format();
        definition.sampleRate = 2;
        storage::TimeSeriesArchive archive(directory.path(), definition);
        QVERIFY(archive.open());
        const auto epoch = QDateTime(date, QTime(0, 0), QTimeZone::UTC).toMSecsSinceEpoch();
        const QTimeZone berlin(QByteArrayLiteral("Europe/Berlin"));
        QJsonObject result;
        QString error;
        for (quint64 block = 0; block < 6; ++block) {
            QVERIFY(archive.append({profileInterval(2, block * 3600, 3600, epoch)}));
            QVERIFY(archive.profileLevels(berlin, result, error));
            const auto clock = result.value("clock30mA").toObject();
            QVERIFY(clock.value("valid").toBool());
            QVERIFY(clock.value("complete").toBool());
            QCOMPARE(clock.value("currentObservedSeconds").toDouble(), 1800.0);
            QCOMPARE(
                clock.value("currentStartUtc").toString(),
                QDateTime::fromMSecsSinceEpoch(epoch + block * 1800000, QTimeZone::UTC).toString(Qt::ISODateWithMs));
        }
    }

    void profileAcceptsMillisecondTruncatedHostUtc()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        const qint64 epoch = 1735689600000;
        QVector<math::EnergyInterval> values;
        for (quint64 index = 0; index < 64; ++index) {
            // Captured CoreAudio intervals: 85.333 ms each, UTC truncated more than once.
            auto value = profileInterval(48000, index * 4096, 4096, epoch);
            value.utcStartMs -= index % 3 == 1 ? 1 : 0;
            value.quality = math::EnergyInterval::UtcFromHostClock;
            values.append(value);
        }
        QVERIFY(archive.append(values));
        QJsonObject result;
        QString error;
        QVERIFY(archive.profileLevels(QTimeZone::UTC, result, error));
        for (const auto key : {"rolling15mA", "clock30mA", "clock30mC"})
            QVERIFY2(result.value(key).toObject().value("valid").toBool(), key);
    }

    void profileRejectsBadEvidence_data()
    {
        QTest::addColumn<QString>("scenario");
        for (const auto name : {"missing-a", "missing-c", "invalid", "clipped", "gap", "uncertain", "discontinuity",
                                "no-utc", "utc-jump", "utc-step", "monotonic-jump"})
            QTest::newRow(name) << QString(name);
    }

    void profileRejectsBadEvidence()
    {
        QFETCH(QString, scenario);
        QTemporaryDir directory;
        const qint64 epoch = 1735689600000;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        QVERIFY(archive.append({profileInterval(48000, 0, 48000, epoch)}));
        auto value = profileInterval(48000, 48000, 48000, epoch);
        if (scenario == "missing-a")
            value.a = {};
        if (scenario == "missing-c")
            value.c = {};
        if (scenario == "invalid") {
            value.invalidSampleCount = 1;
            value.a = {};
            value.c = {};
            value.sumSquaredFullScale = 0.25 * (value.sampleCount - 1);
        }
        if (scenario == "clipped") {
            value.clippedSampleCount = 1;
            value.peakFullScale = 1;
        }
        if (scenario == "gap") {
            value.firstSample += 48000;
            value.quality = math::EnergyInterval::GapBefore;
            value.a = {};
            value.c = {};
        }
        if (scenario == "uncertain")
            value.quality = math::EnergyInterval::ClockUncertain;
        if (scenario == "discontinuity") {
            value.quality = math::EnergyInterval::DeviceDiscontinuity;
            value.a = {};
            value.c = {};
        }
        if (scenario == "no-utc")
            value.utcStartMs = 0;
        if (scenario == "utc-jump")
            value.utcStartMs += 2000;
        if (scenario == "utc-step")
            value.utcStartMs += 6;
        if (scenario == "monotonic-jump")
            value.monotonicStartNs += 1000000000;
        QVERIFY2(archive.append({value}), qPrintable(archive.lastError()));
        QJsonObject result;
        QString error;
        QVERIFY(archive.profileLevels(QTimeZone::UTC, result, error));
        for (const auto key : {"rolling15mA", "rolling15mC", "clock30mA", "clock30mC"}) {
            const bool c = QString(key).endsWith("C");
            // Clipped levels stay valid lower bounds; the assessment discloses them.
            const bool valid =
                scenario == "clipped" || (scenario == "missing-a" && c) || (scenario == "missing-c" && !c);
            const auto window = result.value(key).toObject();
            QCOMPARE(window.value("valid").toBool(), valid);
            QCOMPARE(window.value("currentDb").isNull(), !valid);
        }
    }

    void profileWeightedAvailabilityCanRecoverAfterWindowAgesOut()
    {
        QTemporaryDir directory;
        auto definition = format();
        definition.sampleRate = 2;
        storage::TimeSeriesArchive archive(directory.path(), definition);
        QVERIFY(archive.open());
        const qint64 epoch = 1735689600000;
        auto missing = profileInterval(2, 0, 2, epoch);
        missing.a = {};
        QVERIFY(archive.append({missing}));
        QVector<math::EnergyInterval> values;
        for (quint64 second = 1; second <= 900; ++second)
            values.append(profileInterval(2, second * 2, 2, epoch));
        QVERIFY(archive.append(values));
        QJsonObject result;
        QString error;
        QVERIFY(archive.profileLevels(QTimeZone::UTC, result, error));
        const auto rolling = result.value("rolling15mA").toObject();
        QVERIFY(rolling.value("valid").toBool());
        QVERIFY(rolling.value("fullWindow").toBool());
        QVERIFY(rolling.value("maximumDb").isDouble());
        QVERIFY(!result.value("rolling30mA").toObject().value("valid").toBool());
        QVERIFY(!result.value("clock30mA").toObject().value("valid").toBool());
    }

    void profileFinalShortRecording_data()
    {
        QTest::addColumn<bool>("trailingDrop");
        QTest::newRow("complete") << false;
        QTest::newRow("trailing-drop") << true;
    }

    void profileFinalShortRecording()
    {
        QFETCH(bool, trailingDrop);
        QTemporaryDir directory;
        QJsonObject expected;
        {
            storage::TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            const qint64 epoch = 1735689600000;
            QVERIFY(archive.append(
                {profileInterval(48000, 0, 48000, epoch, 0.25), profileInterval(48000, 48000, 48000, epoch, 0.01)}));
            QJsonObject before;
            QString error;
            QVERIFY(archive.profileLevels(QTimeZone::UTC, before, error));
            storage::SourceArchiveClosure closure;
            closure.sourceId = QUuid::createUuid();
            closure.sourceSnapshot = {{"name", "Profile test"}};
            closure.channelCount = 1;
            closure.observedFrames = trailingDrop ? 144000 : 96000;
            closure.droppedFrames = trailingDrop ? 48000 : 0;
            closure.rejectedBlocks = trailingDrop ? 1 : 0;
            QVERIFY(archive.finalize(closure));
            QVERIFY(archive.profileLevels(QTimeZone::UTC, expected, error));
            if (!trailingDrop)
                QCOMPARE(expected, before);
            for (const auto key : {"clock30mA", "clock30mC", "rolling15mA", "rolling15mC", "rolling30mA", "rolling30mC",
                                   "rolling60mA"}) {
                const auto window = expected.value(key).toObject();
                QCOMPARE(window.value("valid").toBool(), !trailingDrop);
                QCOMPARE(window.value("currentDb").isNull(), trailingDrop);
                if (!trailingDrop) {
                    QVERIFY(!window.value("maximumDb").isNull());
                    QCOMPARE(window.value("maximumBasis").toString(), "observed-only");
                }
            }
        }
        storage::TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY(recovered.open());
        QJsonObject result;
        QString error;
        QVERIFY(recovered.profileLevels(QTimeZone::UTC, result, error));
        QCOMPARE(result, expected);
    }

    void profileClockCurrentPrefixesAreNotStickyMaxima()
    {
        QTemporaryDir directory;
        auto definition = format();
        definition.sampleRate = 2;
        const qint64 epoch = 1735689600000;
        const auto level = [](double energy) { return math::EnergyAccumulator::levelFromMeanSquare(energy, 2); };
        QJsonObject expected;
        for (int phase = 0; phase < 4; ++phase) {
            storage::TimeSeriesArchive archive(directory.path(), definition);
            QVERIFY2(archive.open(), qPrintable(archive.lastError()));
            QJsonObject result;
            QString error;
            if (phase) {
                QVERIFY(archive.profileLevels(QTimeZone::UTC, result, error));
                QCOMPARE(result, expected);
            }
            if (phase == 0)
                QVERIFY(archive.append({profileInterval(2, 0, 2, epoch, 0.81, 0.64)}));
            else if (phase == 1)
                QVERIFY(archive.append({profileInterval(2, 2, 3598, epoch, 0.0001, 0.0004)}));
            else if (phase == 2)
                QVERIFY(archive.append({profileInterval(2, 3600, 3600, epoch, 0.04, 0.09)}));
            else
                QVERIFY(archive.append({profileInterval(2, 7200, 2, epoch, 0.01, 0.01)}));
            QVERIFY(archive.profileLevels(QTimeZone::UTC, result, error));
            for (const auto key : {"clock30mA", "clock30mC"}) {
                const bool c = QString(key).endsWith("C");
                const auto clock = result.value(key).toObject();
                double mean = 0;
                if (phase == 0)
                    mean = c ? 0.64 : 0.81;
                else if (phase == 1)
                    mean = c ? (0.64 + 1799 * 0.0004) / 1800 : (0.81 + 1799 * 0.0001) / 1800;
                else
                    mean = c ? 0.09 : 0.04;
                QVERIFY(std::abs(clock.value("maximumDb").toDouble() - level(mean)) < 1e-10);
                QCOMPARE(clock.value("maximumObservedDb"), clock.value("maximumDb"));
                if (phase < 3)
                    QCOMPARE(clock.value("currentDb"), clock.value("maximumDb"));
                if (phase == 1) {
                    QVERIFY(clock.value("maximumDb").toDouble() <
                            expected.value(key).toObject().value("maximumDb").toDouble());
                    QCOMPARE(clock.value("maximumCompleteDb"), clock.value("currentDb"));
                }
                if (phase >= 2)
                    QVERIFY(std::abs(clock.value("maximumCompleteDb").toDouble() - level(mean)) < 1e-10);
                if (phase == 3)
                    QVERIFY(clock.value("currentDb").toDouble() < clock.value("maximumCompleteDb").toDouble());
            }
            expected = result;
        }
        storage::TimeSeriesArchive recovered(directory.path(), definition);
        QVERIFY(recovered.open());
        QJsonObject result;
        QString error;
        QVERIFY(recovered.profileLevels(QTimeZone::UTC, result, error));
        QCOMPARE(result, expected);
    }

    void profileClockIndependentCurvesAndHistoricalCompleteMaxima()
    {
        QTemporaryDir directory;
        auto definition = format();
        definition.sampleRate = 2;
        const auto epoch = QDateTime(QDate(2025, 1, 1), QTime(0, 25), QTimeZone::UTC).toMSecsSinceEpoch();
        QJsonObject expected;
        const auto level = [](double energy) { return math::EnergyAccumulator::levelFromMeanSquare(energy, 2); };
        {
            storage::TimeSeriesArchive archive(directory.path(), definition);
            QVERIFY(archive.open());
            QString error;
            QJsonObject result;
            QVERIFY(archive.profileLevels(QTimeZone::UTC, result, error));
            // Loud partial startup must not enter maximumCompleteDb.
            QVERIFY(archive.append({profileInterval(2, 0, 600, epoch, 0.81, 0.01)}));
            QVERIFY(archive.profileLevels(QTimeZone::UTC, result, error));
            for (const auto key : {"clock30mA", "clock30mC"}) {
                const auto clock = result.value(key).toObject();
                QVERIFY(clock.value("maximumCompleteDb").isNull());
                QVERIFY(clock.value("latestCompleteDb").isNull());
                QVERIFY(clock.value("latestCompleteStartUtc").isNull());
                QVERIFY(clock.value("latestCompleteEndFrame").isNull());
                QCOMPARE(clock.value("maximumBasis").toString(), "observed-only");
                // 5 observed minutes spread over the whole block bound its level from below.
                const double bound = level((key == QLatin1String("clock30mA") ? 0.81 : 0.01) * 300 / 1800);
                QVERIFY(std::abs(clock.value("currentLowerBoundDb").toDouble() - bound) < 1e-10);
                QCOMPARE(clock.value("maximumLowerBoundDb"), clock.value("currentLowerBoundDb"));
                QCOMPARE(clock.value("currentRemainingSeconds").toDouble(), 0.0);
            }
            // A/C maxima occur in different full blocks.
            QVERIFY(archive.append({profileInterval(2, 600, 3600, epoch, 0.04, 0.49)}));
            QVERIFY(archive.profileLevels(QTimeZone::UTC, result, error));
            auto a = result.value("clock30mA").toObject();
            auto c = result.value("clock30mC").toObject();
            QCOMPARE(a.value("maximumCompleteDb").toDouble(), level(0.04));
            QCOMPARE(c.value("maximumCompleteDb").toDouble(), level(0.49));
            QCOMPARE(a.value("maximumObservedDb").toDouble(), level(0.81));
            // The partial startup block keeps the highest certain bound of A.
            QVERIFY(std::abs(a.value("maximumLowerBoundDb").toDouble() - level(0.81 * 300 / 1800)) < 1e-10);
            QVERIFY(std::abs(c.value("maximumLowerBoundDb").toDouble() - level(0.49)) < 1e-10);
            QVERIFY(a.value("complete").toBool());
            QVERIFY(c.value("complete").toBool());
            QVERIFY(archive.append({profileInterval(2, 4200, 3600, epoch, 0.16, 0.09)}));
            QVERIFY(archive.profileLevels(QTimeZone::UTC, result, error));
            a = result.value("clock30mA").toObject();
            c = result.value("clock30mC").toObject();
            QCOMPARE(a.value("maximumCompleteDb").toDouble(), level(0.16));
            QCOMPARE(c.value("maximumCompleteDb").toDouble(), level(0.49));
            QCOMPARE(a.value("latestCompleteDb").toDouble(), level(0.16));
            QCOMPARE(c.value("latestCompleteDb").toDouble(), level(0.09));
            const auto latestStart =
                QDateTime::fromMSecsSinceEpoch(epoch + 2100000, QTimeZone::UTC).toString(Qt::ISODateWithMs);
            const auto latestEnd =
                QDateTime::fromMSecsSinceEpoch(epoch + 3900000, QTimeZone::UTC).toString(Qt::ISODateWithMs);
            QCOMPARE(c.value("latestCompleteStartUtc").toString(), latestStart);
            QCOMPARE(c.value("latestCompleteEndUtc").toString(), latestEnd);
            QCOMPARE(c.value("latestCompleteStartFrame").toString(), QString("4200"));
            QCOMPARE(c.value("latestCompleteEndFrame").toString(), QString("7800"));
            QVERIFY(archive.append({profileInterval(2, 7800, 60, epoch, 0.01, 0.04)}));
            QVERIFY(archive.profileLevels(QTimeZone::UTC, result, error));
            a = result.value("clock30mA").toObject();
            c = result.value("clock30mC").toObject();
            QVERIFY(!a.value("complete").toBool());
            QVERIFY(!c.value("complete").toBool());
            QCOMPARE(a.value("maximumCompleteDb").toDouble(), level(0.16));
            QCOMPARE(c.value("maximumCompleteDb").toDouble(), level(0.49));
            QCOMPARE(c.value("latestCompleteDb").toDouble(), level(0.09));
            QCOMPARE(a.value("maximumDb").toDouble(), level(0.81));
            QCOMPARE(c.value("maximumDb").toDouble(), level(0.49));
            expected = result;
        }
        storage::TimeSeriesArchive recovered(directory.path(), definition);
        QVERIFY2(recovered.open(), qPrintable(recovered.lastError()));
        QJsonObject result;
        QString error;
        QVERIFY(recovered.profileLevels(QTimeZone::UTC, result, error));
        QCOMPARE(result, expected);
        QVERIFY(recovered.append({profileInterval(2, 7860, 60, epoch, 0.01, 0.04)}));
        QVERIFY(recovered.profileLevels(QTimeZone::UTC, result, error));
        QCOMPARE(result.value("clock30mA").toObject().value("maximumCompleteDb").toDouble(), level(0.16));
        QCOMPARE(result.value("clock30mC").toObject().value("maximumCompleteDb").toDouble(), level(0.49));
    }

    void unavailableWeightingDoesNotInventEvidence()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY2(archive.open(), qPrintable(archive.lastError()));
        QVERIFY(archive.append({interval()}));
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
            storage::TimeSeriesArchive archive(directory.path(), format());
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
                             math::EnergyAccumulator::levelFromMeanSquare(0.125, 2)) < 1e-12);
            QVERIFY(std::abs(metrics.value("sampledPeakCDb").toDouble() -
                             math::EnergyAccumulator::levelFromMeanSquare(0.25, 2)) < 1e-12);
            QVERIFY(std::abs(metrics.value("lcpeakInterpolatedEstimateDb").toDouble() -
                             math::EnergyAccumulator::levelFromMeanSquare(0.55 * 0.55, 2)) < 1e-12);
            QCOMPARE(metrics.value("lcpeakPeakEstimateMethod").toString(), "parabolic-interpolation");
            storage::TimeSeriesChunk read;
            QString error;
            QVERIFY(storage::TimeSeriesArchive::readChunk(chunkPath(directory.path()), read, error));
            QCOMPARE(read.schemaVersion, quint16(11));
            QCOMPARE(read.intervals.first().a.sumSquaredFullScale, first.a.sumSquaredFullScale);
            QCOMPARE(read.intervals.first().c.fastMaximumSquaredFullScale, first.c.fastMaximumSquaredFullScale);
            QCOMPARE(read.intervals.first().c.interpolatedPeakFullScale, 0.55);
            expected = metrics;
        }
        storage::TimeSeriesArchive reopened(directory.path(), format());
        QVERIFY(reopened.open());
        QCOMPARE(reopened.levelMetrics(), expected);
        QVERIFY(reopened.levelMetrics(true).value("leqADb").isNull());
        auto missing = interval(96000);
        QVERIFY(reopened.append({missing}));
        QVERIFY(!reopened.recovery().a.complete);
        QVERIFY(reopened.levelMetrics().value("leqADb").isNull());
    }

    void sampledPeakWithoutInterpolationRemainsAvailable()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY2(archive.open(), qPrintable(archive.lastError()));
        QVERIFY(archive.append({profileInterval(48000, 0, 48000, 1735689600000)}));
        const auto metrics = archive.levelMetrics();
        QVERIFY(metrics.value("sampledPeakCDb").isDouble());
        QVERIFY(metrics.value("lcpeakInterpolatedEstimateDb").isNull());
        QCOMPARE(metrics.value("lcpeakPeakEstimateMethod").toString(), "sampled-only");
        QVERIFY(!metrics.contains("lcpeakThresholdExceeded"));
    }

    // The LCpeak time is the interval that holds the maximum, not the last interval of the recording.
    void lcpeakTimeFollowsTheIntervalOfTheMaximum()
    {
        QTemporaryDir directory;
        const auto path = directory.path();
        const qint64 epoch = 1735689600000;
        {
            storage::TimeSeriesArchive archive(path, format());
            QVERIFY2(archive.open(), qPrintable(archive.lastError()));
            auto quiet = profileInterval(48000, 0, 48000, epoch);
            quiet.c.interpolatedPeakAvailable = true;
            quiet.c.interpolatedPeakFullScale = 0.3;
            auto loud = profileInterval(48000, 48000, 48000, epoch);
            loud.c.interpolatedPeakAvailable = true;
            loud.c.interpolatedPeakFullScale = 0.8;
            auto later = profileInterval(48000, 96000, 48000, epoch);
            later.c.interpolatedPeakAvailable = true;
            later.c.interpolatedPeakFullScale = 0.5;
            QVERIFY(archive.append({quiet, loud, later}));
            const auto metrics = archive.levelMetrics();
            QCOMPARE(metrics.value("lcpeakPeakSample").toString(), QString::number(48000));
            QCOMPARE(metrics.value("lcpeakPeakUtc").toString(),
                     QDateTime::fromMSecsSinceEpoch(epoch + 1000, QTimeZone::UTC).toString(Qt::ISODateWithMs));
        }
        // The time is derived from the chunks, so it survives reopening the archive.
        storage::TimeSeriesArchive reopened(path, format());
        QVERIFY2(reopened.open(), qPrintable(reopened.lastError()));
        QCOMPARE(reopened.levelMetrics().value("lcpeakPeakSample").toString(), QString::number(48000));
    }

    // Without a captured UTC time the level stays available and the time is reported as unavailable.
    void lcpeakTimeIsUnavailableWithoutUtc()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY2(archive.open(), qPrintable(archive.lastError()));
        auto value = profileInterval(48000, 0, 48000, 0);
        value.utcStartMs = 0;
        value.c.interpolatedPeakAvailable = true;
        value.c.interpolatedPeakFullScale = 0.6;
        QVERIFY(archive.append({value}));
        const auto metrics = archive.levelMetrics();
        QVERIFY(metrics.value("lcpeakInterpolatedEstimateDb").isDouble());
        QVERIFY(metrics.value("lcpeakPeakUtc").isNull());
        QVERIFY(metrics.value("lcpeakPeakSample").isNull());
    }

    // The history leaves an uncertain clock without a time, so the peak does the same.
    void lcpeakTimeIsUnavailableWithUncertainClock()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY2(archive.open(), qPrintable(archive.lastError()));
        auto value = profileInterval(48000, 0, 48000, 1735689600000);
        value.quality |= math::EnergyInterval::ClockUncertain;
        value.c.interpolatedPeakAvailable = true;
        value.c.interpolatedPeakFullScale = 0.6;
        QVERIFY(archive.append({value}));
        const auto metrics = archive.levelMetrics();
        QVERIFY(metrics.value("lcpeakInterpolatedEstimateDb").isDouble());
        QVERIFY(metrics.value("lcpeakPeakUtc").isNull());
    }

    // The running fast and slow maxima carry the time of the interval in which they last rose.
    void fastAndSlowMaximumTimesFollowTheirRise()
    {
        QTemporaryDir directory;
        const qint64 epoch = 1735689600000;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY2(archive.open(), qPrintable(archive.lastError()));
        QVector<math::EnergyInterval> values;
        const double fast[]{0.1, 0.5, 0.5, 0.5};
        const double slow[]{0.1, 0.1, 0.3, 0.3};
        for (int second = 0; second < 4; ++second) {
            auto value = profileInterval(48000, quint64(second) * 48000, 48000, epoch);
            value.a.fastMaximumSquaredFullScale = fast[second];
            value.a.slowMaximumSquaredFullScale = slow[second];
            values.append(value);
        }
        QVERIFY2(archive.append(values), qPrintable(archive.lastError()));
        const auto metrics = archive.levelMetrics();
        const auto utc = [&](int second) {
            return QDateTime::fromMSecsSinceEpoch(epoch + second * 1000, QTimeZone::UTC).toString(Qt::ISODateWithMs);
        };
        QCOMPARE(metrics.value("fastMaximumAUtc").toString(), utc(1));
        QCOMPARE(metrics.value("slowMaximumAUtc").toString(), utc(2));
    }

    // A rolling maximum names the span of the window that holds it, from the start of its first
    // interval to the end of its last.
    void rollingMaximumCarriesItsWindowTimes()
    {
        QTemporaryDir directory;
        const qint64 epoch = 1735689600000;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY2(archive.open(), qPrintable(archive.lastError()));
        QVector<math::EnergyInterval> values;
        for (quint64 second = 0; second < 120; ++second)
            values.append(profileInterval(48000, second * 48000, 48000, epoch, second == 70 ? 0.09 : 0.01));
        QVERIFY2(archive.append(values), qPrintable(archive.lastError()));
        QJsonObject profile;
        QString error;
        QVERIFY2(archive.profileLevels(QTimeZone::UTC, profile, error, true), qPrintable(error));
        const auto window = profile.value("rolling1mA").toObject();
        const auto parse = [](const QJsonValue& value) {
            return QDateTime::fromString(value.toString(), Qt::ISODateWithMs).toMSecsSinceEpoch();
        };
        const auto start = parse(window.value("maximumStartUtc")), end = parse(window.value("maximumEndUtc"));
        QCOMPARE(end - start, qint64(60000));
        QVERIFY(start >= epoch + 11000 && start <= epoch + 70000);
        QVERIFY(end >= epoch + 71000);
    }

    // The clock windows carry the C level, the C peak with its time, and the clipped samples of each window,
    // and the profile levels name the windows that hold the maxima.
    void clockWindowsReportCPeakAndMaximumWindows()
    {
        QTemporaryDir directory;
        const qint64 epoch = 1735689600000;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY2(archive.open(), qPrintable(archive.lastError()));
        QVector<math::EnergyInterval> values;
        for (quint64 second = 0; second < 3700; ++second) {
            auto value = profileInterval(48000, second * 48000, 48000, epoch, second >= 1800 ? 0.02 : 0.01);
            value.c.interpolatedPeakAvailable = true;
            value.c.interpolatedPeakFullScale = second == 100 ? 0.8 : second == 2000 ? 0.5 : 0.3;
            values.append(value);
        }
        QVERIFY2(archive.append(values), qPrintable(archive.lastError()));
        QJsonArray windows;
        QString error;
        QVERIFY2(archive.halfHourLeqA(QTimeZone::UTC, windows, error), qPrintable(error));
        QCOMPARE(windows.size(), 3);
        const auto scale = format().pascalsPerFullScale;
        const auto first = windows.at(0).toObject(), second = windows.at(1).toObject();
        QVERIFY(first.value("complete").toBool() && first.value("completeC").toBool());
        QVERIFY(std::abs(first.value("leqCDb").toDouble() - math::EnergyAccumulator::levelFromMeanSquare(0.04, scale)) <
                1e-9);
        QVERIFY(std::abs(first.value("lcpeakDb").toDouble() -
                         math::EnergyAccumulator::levelFromMeanSquare(0.64, scale)) < 1e-9);
        QCOMPARE(first.value("lcpeakUtc").toString(),
                 QDateTime::fromMSecsSinceEpoch(epoch + 100000, QTimeZone::UTC).toString(Qt::ISODateWithMs));
        QVERIFY(std::abs(second.value("lcpeakDb").toDouble() -
                         math::EnergyAccumulator::levelFromMeanSquare(0.25, scale)) < 1e-9);
        QCOMPARE(second.value("lcpeakUtc").toString(),
                 QDateTime::fromMSecsSinceEpoch(epoch + 2000000, QTimeZone::UTC).toString(Qt::ISODateWithMs));
        QVERIFY(!windows.at(2).toObject().value("complete").toBool());

        QJsonObject profile;
        QVERIFY2(archive.profileLevels(QTimeZone::UTC, profile, error, true), qPrintable(error));
        const auto clock = profile.value("clock30mA").toObject();
        QCOMPARE(clock.value("maximumCompleteStartUtc").toString(),
                 QDateTime::fromMSecsSinceEpoch(epoch + 1800000, QTimeZone::UTC).toString(Qt::ISODateWithMs));
        QCOMPARE(clock.value("maximumCompleteEndUtc").toString(),
                 QDateTime::fromMSecsSinceEpoch(epoch + 3600000, QTimeZone::UTC).toString(Qt::ISODateWithMs));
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
            storage::TimeSeriesArchive archive(directory.path(), definition);
            QVERIFY(archive.open());
            auto first = interval();
            first.quality |= math::EnergyInterval::DeviceDiscontinuity;
            QVERIFY(archive.append({first}));
            auto second = interval(48000);
            second.a = {true, 6000, 0.4, 0.1, 0.05, 0.14, 0.12};
            QVERIFY(!archive.append({second}));
            QCOMPARE(archive.recovery().nextSample, quint64(48000));
        }
        storage::TimeSeriesArchive reopened(directory.path(), definition);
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
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        auto value = interval();
        value.a = {true, 6000, 0.4, 0.1, 0.05, 0.14, 0.12};
        if (scenario == "negative")
            value.a.sumSquaredFullScale = -1;
        if (scenario == "nan")
            value.a.fastSquaredFullScale = std::numeric_limits<double>::quiet_NaN();
        if (scenario == "peak")
            value.a.peakFullScale = 1000;
        if (scenario == "mean")
            value.a.sumSquaredFullScale = 48000;
        if (scenario == "max")
            value.a.fastMaximumSquaredFullScale = 0.01;
        if (scenario == "unavailable")
            value.a.available = false;
        if (scenario == "gap")
            value.quality |= math::EnergyInterval::DeviceDiscontinuity;
        if (scenario == "invalid")
            value.invalidSampleCount = 1;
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
        storage::SourceArchiveStart start{
            QUuid::createUuid(),
            {{"source", "test"}},
            2,
            1,
            math::FieldCheckConfiguration{math::FieldCheckConfiguration::Phase::Post, 114, 1000}};
        {
            storage::TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QCOMPARE(archive.fieldCheckState(), storage::TimeSeriesArchive::FieldCheckState::NotRequested);
            QVERIFY(archive.recordSourceStart(start));
            QCOMPARE(archive.fieldCheckState(), storage::TimeSeriesArchive::FieldCheckState::Pending);
            QVERIFY(archive.recordSourceStart(start));
            for (const auto* field : {"phase", "reference", "frequency", "removed"}) {
                auto changed = start;
                if (qstrcmp(field, "phase") == 0)
                    changed.fieldCheck->phase = math::FieldCheckConfiguration::Phase::Pre;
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
                storage::SourceArchiveClosure closure;
                closure.sourceId = start.sourceId;
                closure.sourceSnapshot = start.sourceSnapshot;
                closure.channelCount = start.channelCount;
                closure.channel = start.channel;
                closure.observedFrames = 48000;
                QVERIFY(archive.finalize(closure));
            }
        }
        storage::TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY(recovered.open());
        QVERIFY(recovered.sourceStart()->fieldCheck);
        QCOMPARE(recovered.sourceStart()->fieldCheck->phase, math::FieldCheckConfiguration::Phase::Post);
        QCOMPARE(recovered.sourceStart()->fieldCheck->referenceDb, 114);
        QCOMPARE(recovered.sourceStart()->fieldCheck->nominalFrequencyHz, 1000);
        QCOMPARE(recovered.fieldCheckState(), storage::TimeSeriesArchive::FieldCheckState::Pending);
        QVERIFY(!recovered.fieldCheck());
        QCOMPARE(recovered.closure().has_value(), finalized);
        QCOMPARE(recovered.inputComplete(), finalized);
    }

    void invalidFieldCheckRequestCannotCreateStartEvidence()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        storage::SourceArchiveStart start{
            QUuid::createUuid(), {{"source", "test"}}, 2, 1, math::FieldCheckConfiguration{}};
        start.fieldCheck->nominalFrequencyHz = 24000;
        QVERIFY(!archive.recordSourceStart(start));
        QVERIFY(!archive.lastError().isEmpty());
        QVERIFY(!archive.sourceStart());
        QVERIFY(!QFile::exists(directory.filePath("source-start.ofmss")));
        QCOMPARE(archive.fieldCheckState(), storage::TimeSeriesArchive::FieldCheckState::NotRequested);
    }

    void legacyCheckWithoutPersistedRequestRemainsReadable()
    {
        QTemporaryDir directory;
        const storage::SourceArchiveStart start{QUuid::createUuid(), {{"source", "legacy"}}, 2, 1, std::nullopt};
        {
            storage::TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(archive.recordSourceStart(start));
            QCOMPARE(archive.fieldCheckState(), storage::TimeSeriesArchive::FieldCheckState::NotRequested);
            QVERIFY(archive.append({interval()}));
            storage::SourceArchiveClosure closure;
            closure.sourceId = start.sourceId;
            closure.sourceSnapshot = start.sourceSnapshot;
            closure.channelCount = start.channelCount;
            closure.channel = start.channel;
            closure.observedFrames = 48000;
            QVERIFY(archive.finalize(closure));
            math::FieldCheckAccumulator check(48000, 2.0, math::FieldCheckConfiguration{});
            const std::vector<float> samples(48000, 0.5f);
            check.addSamples(samples.data(), samples.size());
            QVERIFY(archive.recordFieldCheck(check.result()));
        }
        storage::TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY(recovered.open());
        QVERIFY(!recovered.sourceStart()->fieldCheck);
        QCOMPARE(recovered.fieldCheckState(), storage::TimeSeriesArchive::FieldCheckState::Recorded);
        QCOMPARE(recovered.fieldCheck()->energy.sampleCount, std::size_t(48000));
        QVERIFY(!recovered.fieldCheck()->stabilityAvailable);
    }

    void requestedCheckCannotBeReassignedWhenResultIsFirstRecorded()
    {
        QTemporaryDir directory;
        storage::SourceArchiveStart start{
            QUuid::createUuid(), {{"source", "test"}}, 2, 1, math::FieldCheckConfiguration{}};
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        QVERIFY(archive.recordSourceStart(start));
        QVERIFY(archive.append({interval()}));
        storage::SourceArchiveClosure closure;
        closure.sourceId = start.sourceId;
        closure.sourceSnapshot = start.sourceSnapshot;
        closure.channelCount = start.channelCount;
        closure.channel = start.channel;
        closure.observedFrames = 48000;
        QVERIFY(archive.finalize(closure));
        const std::vector<float> samples(48000, 0.5f);
        for (const auto* field : {"phase", "reference", "frequency"}) {
            auto configuration = *start.fieldCheck;
            if (qstrcmp(field, "phase") == 0)
                configuration.phase = math::FieldCheckConfiguration::Phase::Post;
            if (qstrcmp(field, "reference") == 0)
                configuration.referenceDb = 114;
            if (qstrcmp(field, "frequency") == 0)
                configuration.nominalFrequencyHz = 250;
            math::FieldCheckAccumulator check(48000, 2.0, configuration);
            check.addSamples(samples.data(), samples.size());
            QVERIFY(!archive.recordFieldCheck(check.result()));
            QVERIFY(!archive.lastError().isEmpty());
            QVERIFY(!archive.fieldCheck());
            QVERIFY(!QFile::exists(directory.filePath("field-check.ofmfc")));
            QCOMPARE(archive.fieldCheckState(), storage::TimeSeriesArchive::FieldCheckState::Pending);
        }
        math::FieldCheckAccumulator check(48000, 2.0, *start.fieldCheck);
        check.addSamples(samples.data(), samples.size());
        QVERIFY(archive.recordFieldCheck(check.result()));
        QCOMPARE(archive.fieldCheckState(), storage::TimeSeriesArchive::FieldCheckState::Recorded);
    }

    void damagedFieldCheckRequestFailsRecovery_data()
    {
        QTest::addColumn<QString>("mutation");
        for (const auto* name : {"phase", "reference", "frequency", "type", "extra", "removed", "schema"})
            QTest::newRow(name) << QString::fromLatin1(name);
    }

    void damagedFieldCheckRequestFailsRecovery()
    {
        QFETCH(QString, mutation);
        QTemporaryDir directory;
        {
            storage::TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(archive.recordSourceStart(
                {QUuid::createUuid(), {{"source", "test"}}, 2, 1, math::FieldCheckConfiguration{}}));
        }
        rewrite(
            directory.filePath("source-start.ofmss"),
            [&](QByteArray& bytes) {
                auto object = QJsonDocument::fromJson(bytes.first(bytes.size() - 32)).object();
                auto check = object.value("fieldCheck").toObject();
                if (mutation == "phase")
                    check.insert("phase", "unknown");
                if (mutation == "reference")
                    check.insert("referenceDb", -1);
                if (mutation == "frequency")
                    check.insert("nominalFrequencyHz", 24000);
                if (mutation == "type")
                    check.insert("referenceDb", "94");
                if (mutation == "extra")
                    check.insert("accepted", true);
                object.insert("fieldCheck", check);
                if (mutation == "removed")
                    object.remove("fieldCheck");
                if (mutation == "schema")
                    object.insert("schema", 3);
                bytes = QJsonDocument(object).toJson(QJsonDocument::Compact) + QByteArray(32, '\0');
            },
            true);
        storage::TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY(!recovered.open());
        QVERIFY(!recovered.sourceStart());
        QVERIFY(!recovered.lastError().isEmpty());
    }

    void sourceStartSurvivesUnfinishedArchiveAndCannotChange()
    {
        QTemporaryDir directory;
        const storage::SourceArchiveStart start{QUuid::createUuid(), {{"gain", 12}}, 2, 1, std::nullopt};
        {
            storage::TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(archive.recordSourceStart(start));
            QVERIFY(archive.recordSourceStart(start));
            auto changed = start;
            changed.sourceSnapshot.insert("gain", 24);
            QVERIFY(!archive.recordSourceStart(changed));
            QVERIFY(archive.append({interval()}));
        }
        storage::TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY(recovered.open());
        QVERIFY(recovered.sourceStart());
        QCOMPARE(recovered.sourceStart()->sourceId, start.sourceId);
        QCOMPARE(recovered.sourceStart()->sourceSnapshot, start.sourceSnapshot);
        QCOMPARE(recovered.sourceStart()->channelCount, start.channelCount);
        QCOMPARE(recovered.sourceStart()->channel, start.channel);
        QVERIFY(!recovered.sourceStart()->fieldCheck);
        QCOMPARE(recovered.fieldCheckState(), storage::TimeSeriesArchive::FieldCheckState::NotRequested);
        QCOMPARE(recovered.recovery().nextSample, quint64(48000));
        QVERIFY(!recovered.closure());
        QVERIFY(!recovered.inputComplete());
    }

    void sourceStartMustPrecedeChunksAndHaveValidConfiguration()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        storage::SourceArchiveStart start{QUuid::createUuid(), {{"source", "test"}}, 2, 1, std::nullopt};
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
        storage::SourceArchiveStart start{QUuid::createUuid(), {{"source", "test"}}, 2, 1, std::nullopt};
        {
            storage::TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(archive.recordSourceStart(start));
            QVERIFY(archive.append({interval()}));
            storage::SourceArchiveClosure closure;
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
            storage::TimeSeriesArchive recovered(directory.path(), format());
            QVERIFY(recovered.open());
            QVERIFY(recovered.sourceStart());
            QVERIFY(recovered.inputComplete());
        }
        // Even a rechecksummed, otherwise equivalent start has a different byte digest.
        rewrite(directory.filePath("source-start.ofmss"), [](QByteArray& bytes) { bytes.insert(0, ' '); }, true);
        storage::TimeSeriesArchive mismatched(directory.path(), format());
        QVERIFY(!mismatched.open());
        QVERIFY(!mismatched.closure());
    }

    void damagedSourceStartFailsRecovery_data()
    {
        QTest::addColumn<QString>("mutation");
        for (const auto* name : {"checksum", "schema", "format", "source", "channel", "type", "extra", "trailing",
                                 "oversize", "deleted-start", "changed-snapshot"})
            QTest::newRow(name) << QString::fromLatin1(name);
    }

    void damagedSourceStartFailsRecovery()
    {
        QFETCH(QString, mutation);
        QTemporaryDir directory;
        {
            storage::TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            const storage::SourceArchiveStart start{QUuid::createUuid(), {{"source", "test"}}, 2, 1, std::nullopt};
            QVERIFY(archive.recordSourceStart(start));
            storage::SourceArchiveClosure closure;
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
            rewrite(
                path,
                [&](QByteArray& bytes) {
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
                    if (mutation == "schema")
                        object.insert("schema", 2);
                    if (mutation == "format")
                        object.insert("sampleRate", 44100);
                    if (mutation == "source")
                        object.insert("source", "not-a-uuid");
                    if (mutation == "channel")
                        object.insert("channel", 1.5);
                    if (mutation == "type")
                        object.insert("channels", "2");
                    if (mutation == "extra")
                        object.insert("unexpected", true);
                    if (mutation == "changed-snapshot")
                        object.insert("sourceSnapshot", QJsonObject{{"source", "changed"}});
                    bytes = QJsonDocument(object).toJson(QJsonDocument::Compact) + QByteArray(32, '\0');
                },
                mutation != "checksum" && mutation != "oversize");
        }
        storage::TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY(!recovered.open());
        QVERIFY(!recovered.closure());
        QVERIFY(!recovered.lastError().isEmpty());
    }

    void sourceClosureRoundTripAndImmutability()
    {
        QTemporaryDir directory;
        storage::SourceArchiveClosure closure;
        closure.sourceId = QUuid::createUuid();
        closure.sourceSnapshot = {{"gain", 12}, {"deviceId", "existing-input"}};
        closure.channelCount = 2;
        closure.channel = 1;
        closure.observedFrames = 48000;
        {
            storage::TimeSeriesArchive archive(directory.path(), format());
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
        storage::TimeSeriesArchive recovered(directory.path(), format());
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
            storage::TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            auto value = interval();
            value.invalidSampleCount = 1;
            value.sumSquaredFullScale -= 0.25;
            QVERIFY(archive.append({value}));
            QCOMPARE(archive.recovery().invalidSamples, quint64(1));
            storage::SourceArchiveClosure closure;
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
        storage::TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY(recovered.open());
        QVERIFY(!recovered.inputComplete());
        QCOMPARE(recovered.recovery().invalidSamples, quint64(1));
        QCOMPARE(recovered.closure()->observedFrames - recovered.recovery().nextSample, quint64(20));
        QCOMPARE(recovered.closure()->droppedFrames, quint64(20));
    }

    void corruptedOrMismatchedClosureFailsRecovery_data()
    {
        QTest::addColumn<QString>("mutation");
        for (const auto* name : {"checksum", "schema", "frontier", "digest", "source", "counter", "channel", "type",
                                 "extra", "trailing", "oversize", "deleted-tail"})
            QTest::newRow(name) << QString::fromLatin1(name);
    }

    void corruptedOrMismatchedClosureFailsRecovery()
    {
        QFETCH(QString, mutation);
        QTemporaryDir directory;
        {
            storage::TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(archive.append({interval()}));
            storage::SourceArchiveClosure closure;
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
            rewrite(
                path,
                [&](QByteArray& bytes) {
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
                    if (mutation == "schema")
                        object.insert("schema", 2);
                    if (mutation == "frontier")
                        object.insert("nextSample", "48001");
                    if (mutation == "digest")
                        object.insert("lastDigest", QString(64, '0'));
                    if (mutation == "source")
                        object.insert("source", "not-a-uuid");
                    if (mutation == "counter")
                        object.insert("observedFrames", "18446744073709551616");
                    if (mutation == "channel")
                        object.insert("channel", 1.5);
                    if (mutation == "type")
                        object.insert("counterOverflow", "false");
                    if (mutation == "extra")
                        object.insert("unexpected", true);
                    bytes = QJsonDocument(object).toJson(QJsonDocument::Compact) + QByteArray(32, '\0');
                },
                mutation != "checksum" && mutation != "oversize");
        }
        storage::TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY(!recovered.open());
        QVERIFY(!recovered.isOpen());
        QVERIFY(!recovered.closure());
        QVERIFY(!recovered.lastError().isEmpty());
    }

    void emptyFinalizedArchiveIsNotCompleteAndCannotAttachAFreshSource()
    {
        QTemporaryDir directory;
        {
            storage::TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            storage::SourceArchiveClosure closure;
            closure.sourceId = QUuid::createUuid();
            closure.sourceSnapshot = {{"source", "test"}};
            closure.channelCount = 1;
            QVERIFY(archive.finalize(closure));
            QVERIFY(!archive.inputComplete());
        }
        storage::TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY(recovered.open());
        QVERIFY(recovered.closure());
        QVERIFY(!recovered.inputComplete());
        QVERIFY(!recovered.append({interval()}));
    }

    void missingClosureNeverImpliesNormalCompletion()
    {
        QTemporaryDir directory;
        {
            storage::TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(archive.append({interval()}));
        }
        storage::TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY(recovered.open());
        QCOMPARE(recovered.recovery().nextSample, quint64(48000));
        QVERIFY(!recovered.closure());
        QVERIFY(!recovered.inputComplete());
    }

    void oversizedClosureCanBeCorrectedBeforeRetry()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        storage::SourceArchiveClosure closure;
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
            storage::TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(QFile::link(directory.filePath("missing-target"), closurePath));
            QVERIFY(!archive.append({interval()}));
        }
        storage::TimeSeriesArchive recovered(directory.path(), format());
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
        storage::SourceArchiveClosure closure;
        closure.sourceId = QUuid::createUuid();
        closure.sourceSnapshot = {{"source", "test"}};
        closure.channelCount = 1;
        closure.reason = overflow ? storage::SourceArchiveClosure::Reason::CounterOverflow
                                  : storage::SourceArchiveClosure::Reason::InvalidInput;
        closure.observedFrames = overflow ? 1 : (quint64(1) << 53) + 1;
        closure.droppedFrames = overflow ? std::numeric_limits<quint64>::max() : closure.observedFrames;
        closure.rejectedBlocks = std::numeric_limits<quint64>::max();
        closure.counterOverflow = overflow;
        {
            storage::TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(archive.finalize(closure));
        }
        storage::TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY(recovered.open());
        QVERIFY(!recovered.inputComplete());
        QCOMPARE(recovered.closure()->observedFrames, closure.observedFrames);
        QCOMPARE(recovered.closure()->droppedFrames, closure.droppedFrames);
        QCOMPARE(recovered.closure()->rejectedBlocks, closure.rejectedBlocks);
        QCOMPARE(recovered.closure()->reason, closure.reason);
        QCOMPARE(recovered.closure()->counterOverflow, overflow);
    }

    void timeResponsesAndSilenceHaveAnExplicitAvailableRepresentation()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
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
        storage::TimeSeriesChunk read;
        QString error;
        QVERIFY(storage::TimeSeriesArchive::readChunk(chunkPath(directory.path()), read, error));
        const auto response = read.intervals.first();
        QVERIFY(response.zTimeResponseAvailable);
        QCOMPARE(response.zFastSquaredFullScale, value.zFastSquaredFullScale);
        QCOMPARE(response.zSlowSquaredFullScale, value.zSlowSquaredFullScale);
        QCOMPARE(response.zFastMaximumSquaredFullScale, value.zFastMaximumSquaredFullScale);
        QCOMPARE(response.zSlowMaximumSquaredFullScale, value.zSlowMaximumSquaredFullScale);
        QTemporaryDir silentDirectory;
        storage::TimeSeriesArchive silentArchive(silentDirectory.path(), format());
        QVERIFY(silentArchive.open());
        silence.firstSample = 0;
        QVERIFY(silentArchive.append({silence}));
        QVERIFY(storage::TimeSeriesArchive::readChunk(chunkPath(silentDirectory.path()), read, error));
        QVERIFY(read.intervals.first().zTimeResponseAvailable);
        QCOMPARE(read.intervals.first().zFastSquaredFullScale, 0.0);
    }

    void invalidTimeResponsesAreRejectedBeforeWriting()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        const auto response = []() {
            auto value = interval();
            value.zTimeResponseAvailable = true;
            value.zFastSquaredFullScale = value.zSlowSquaredFullScale = 0.1;
            value.zFastMaximumSquaredFullScale = value.zSlowMaximumSquaredFullScale = 0.2;
            return value;
        };
        QVector<math::EnergyInterval> bad;
        auto value = response();
        value.zFastSquaredFullScale = -1;
        bad.append(value);
        value = response();
        value.zSlowSquaredFullScale = std::numeric_limits<double>::quiet_NaN();
        bad.append(value);
        value = response();
        value.zFastMaximumSquaredFullScale = std::numeric_limits<double>::infinity();
        bad.append(value);
        value = response();
        value.zSlowMaximumSquaredFullScale = std::numeric_limits<double>::max();
        bad.append(value);
        value = response();
        value.zTimeResponseAvailable = false;
        bad.append(value);
        value = response();
        value.invalidSampleCount = 1;
        bad.append(value);
        value = response();
        value.quality = math::EnergyInterval::DeviceDiscontinuity;
        bad.append(value);
        value = response();
        value.zFastSquaredFullScale = 0.3;
        bad.append(value);
        value = response();
        value.zSlowSquaredFullScale = 0.3;
        bad.append(value);
        for (const auto& invalid : bad) {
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
            storage::TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            auto missing = interval(48000);
            missing.quality = math::EnergyInterval::GapBefore;
            QVERIFY(archive.append({missing}));
            QVERIFY(archive.recovery().zTimeResponseInterrupted);
            auto resumed = interval(96000);
            resumed.zTimeResponseAvailable = true;
            QVERIFY(!archive.append({resumed}));
            QCOMPARE(archive.recovery().chunkCount, quint64(1));
        }
        storage::TimeSeriesArchive recovered(directory.path(), format());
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
            storage::TimeSeriesArchive archive(directory.path(), format());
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
        storage::TimeSeriesArchive recovered(directory.path(), format());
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
        const auto add = [](const char* name, int offset) {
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
            storage::TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(archive.append({interval()}));
        }
        rewrite(
            chunkPath(directory.path()),
            [=](QByteArray& bytes) {
                if (scenario.contains("unsupported"))
                    bytes[offset] = 4;
                else if (scenario == "nonfinite-a-energy")
                    bytes.replace(offset, sizeof(double), QByteArray(sizeof(double), char(0xff)));
                else
                    bytes[offset] = 1;
            },
            true);
        storage::TimeSeriesChunk output;
        output.sequence = 321;
        QString error;
        QVERIFY(!storage::TimeSeriesArchive::readChunk(chunkPath(directory.path()), output, error));
        QVERIFY(!error.isEmpty());
        QCOMPARE(output.sequence, quint64(321));
    }

    void roundTripUsesDocumentedBinaryShape()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        QVERIFY(archive.append({interval()}));
        QCOMPARE(QFileInfo(chunkPath(directory.path())).size(), 98 + 260 + 32);
        QFile bytes(chunkPath(directory.path()));
        QVERIFY(bytes.open(QIODevice::ReadOnly));
        QCOMPARE(bytes.read(10).toHex(), QByteArray("4f464d534c5453000b00"));
        storage::TimeSeriesChunk read;
        QString error;
        QVERIFY2(storage::TimeSeriesArchive::readChunk(chunkPath(directory.path()), read, error), qPrintable(error));
        QCOMPARE(read.schemaVersion, quint16(11));
        QCOMPARE(read.sequence, 0);
        QCOMPARE(read.previousDigest, QByteArray(32, '\0'));
        QCOMPARE(read.format.measurementId, format().measurementId);
        QCOMPARE(read.format.measurementPointId, format().measurementPointId);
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

    void everySupportedRollingWindowIsOfferedForAAndC()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        QVERIFY(archive.append({interval()}));
        QJsonObject levels;
        QString error;
        QVERIFY2(archive.profileLevels(QTimeZone::UTC, levels, error, true), qPrintable(error));
        for (const auto minutes : math::Leq::supportedWindowMinutes)
            for (const auto* weighting : {"A", "C"}) {
                const auto key = QString("rolling%1m%2").arg(minutes).arg(weighting);
                QVERIFY2(levels.value(key).isObject(), qPrintable(key));
                QVERIFY(!levels.value(key).toObject().value("fullWindow").toBool());
            }
    }

    void synchronizedHalfHourLeqUsesFullCoverageAndTheCapturedTimeZone()
    {
        QTemporaryDir directory;
        const auto definition = format();
        storage::TimeSeriesArchive archive(directory.path(), definition);
        QVERIFY(archive.open());
        math::EnergyInterval value;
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
        QVERIFY(!window.contains("status"));
        QVERIFY(!window.contains("thresholdDb"));
        QVERIFY(window.value("leqADb").toDouble() >= 99.0);
    }

    void halfHourReportRejectsTimestampOverlapDespiteFullSampleCount()
    {
        QTemporaryDir directory;
        auto definition = format();
        definition.sampleRate = 2;
        storage::TimeSeriesArchive archive(directory.path(), definition);
        QVERIFY(archive.open());
        const auto epoch = QDateTime(QDate(2025, 1, 1), QTime(0, 0), QTimeZone::UTC).toMSecsSinceEpoch();
        auto first = profileInterval(2, 0, 1800, epoch);
        auto second = profileInterval(2, 1800, 1800, epoch);
        second.utcStartMs -= 1000;
        second.monotonicStartNs -= 1000000000;
        QVERIFY(archive.append({first, second}));

        QString error;
        QJsonObject levels;
        QVERIFY(archive.profileLevels(QTimeZone::UTC, levels, error));
        QVERIFY(!levels.value("clock30mA").toObject().value("valid").toBool());
        QJsonArray windows;
        QVERIFY(archive.halfHourLeqA(QTimeZone::UTC, windows, error));
        QCOMPARE(windows.size(), 1);
        const auto window = windows.first().toObject();
        QCOMPARE(window.value("recordedSamples").toString(), "3600");
        QCOMPARE(window.value("expectedSamples").toString(), "3600");
        QVERIFY(!window.value("complete").toBool());
        QVERIFY(window.value("leqADb").isNull());
        QVERIFY(window.value("qualityFlags").toInt() & math::EnergyInterval::ClockUncertain);
    }

    void halfHourReportUsesTheSameCompleteWindowsAsLiveLevels()
    {
        QTemporaryDir directory;
        auto definition = format();
        definition.sampleRate = 2;
        storage::TimeSeriesArchive archive(directory.path(), definition);
        QVERIFY(archive.open());
        const auto epoch = QDateTime(QDate(2025, 1, 1), QTime(0, 0), QTimeZone::UTC).toMSecsSinceEpoch();
        QVERIFY(archive.append({profileInterval(2, 0, 3600, epoch, 0.04), profileInterval(2, 3600, 3600, epoch, 0.09),
                                profileInterval(2, 7200, 10, epoch, 0.16)}));

        QString error;
        QJsonObject levels;
        QVERIFY(archive.profileLevels(QTimeZone::UTC, levels, error));
        const auto clock = levels.value("clock30mA").toObject();
        QJsonArray windows;
        QVERIFY(archive.halfHourLeqA(QTimeZone::UTC, windows, error));
        QCOMPARE(windows.size(), 3);
        QVERIFY(windows.at(0).toObject().value("complete").toBool());
        QVERIFY(windows.at(1).toObject().value("complete").toBool());
        QVERIFY(!windows.at(2).toObject().value("complete").toBool());
        QCOMPARE(windows.at(1).toObject().value("leqADb"), clock.value("latestCompleteDb"));
        QCOMPARE(windows.at(1).toObject().value("leqADb"), clock.value("maximumCompleteDb"));
        QVERIFY(windows.at(2).toObject().value("leqADb").isNull());

        QVERIFY(archive.halfHourLeqA(QTimeZone::UTC, windows, error, false));
        for (const auto& window : windows) {
            QVERIFY(!window.toObject().value("complete").toBool());
            QVERIFY(window.toObject().value("leqADb").isNull());
        }
    }

    void committedClockNotificationsIncludeEveryValidWindow()
    {
        QTemporaryDir directory;
        auto definition = format();
        definition.sampleRate = 2;
        storage::TimeSeriesArchive archive(directory.path(), definition);
        QVERIFY(archive.open());
        const auto epoch = QDateTime(QDate(2025, 1, 1), QTime(0, 0), QTimeZone::UTC).toMSecsSinceEpoch();
        const auto first = profileInterval(2, 0, 3600, epoch, 0.04, 0.09);
        auto second = profileInterval(2, 3600, 3600, epoch, 0.16, 0.25);
        second.a = {};
        const auto partial = profileInterval(2, 7200, 10, epoch);
        QVector<storage::CompletedClockWindow> completed{{1, 2, 3, 4.0, 5.0}};
        QVERIFY(!archive.append({first}, &completed));
        QVERIFY(completed.isEmpty());
        QVERIFY(archive.lastError().contains("captured time zone"));
        QCOMPARE(archive.recovery().nextSample, quint64(0));
        QString error;
        QJsonObject levels;
        QVERIFY(archive.profileLevels(QTimeZone::UTC, levels, error));

        const auto blockedPath = chunkPath(directory.path());
        QVERIFY(QDir().mkdir(blockedPath));
        QVERIFY(!archive.append({first, second, partial}, &completed));
        QVERIFY(completed.isEmpty());
        QCOMPARE(archive.recovery().nextSample, quint64(0));
        QVERIFY(QDir().rmdir(blockedPath));
        QVERIFY2(archive.append({first, second, partial}, &completed), qPrintable(archive.lastError()));
        QCOMPARE(completed.size(), 2);
        QCOMPARE(completed.at(0).startUtcMs, epoch);
        QCOMPARE(completed.at(0).firstSample, quint64(0));
        QCOMPARE(completed.at(0).endSample, quint64(3600));
        QVERIFY(completed.at(0).leqADb);
        QVERIFY(completed.at(0).leqCDb);
        QCOMPARE(*completed.at(0).leqADb, math::EnergyAccumulator::levelFromMeanSquare(0.04, 2));
        QCOMPARE(completed.at(1).startUtcMs, epoch + 1800000);
        QCOMPARE(completed.at(1).firstSample, quint64(3600));
        QCOMPARE(completed.at(1).endSample, quint64(7200));
        QVERIFY(!completed.at(1).leqADb);
        QVERIFY(completed.at(1).leqCDb);
        QCOMPARE(*completed.at(1).leqCDb, math::EnergyAccumulator::levelFromMeanSquare(0.25, 2));
        QVERIFY(archive.append({profileInterval(2, 7210, 10, epoch)}, &completed));
        QVERIFY(completed.isEmpty());
    }

    void chainRecoversAndContinuesWithoutOverwriting()
    {
        QTemporaryDir directory;
        QByteArray firstDigest, firstBytes;
        {
            storage::TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(archive.append({interval(), interval(48000)}));
            firstDigest = archive.recovery().lastDigest;
            QFile first(chunkPath(directory.path()));
            QVERIFY(first.open(QIODevice::ReadOnly));
            firstBytes = first.readAll();
            QVERIFY(archive.append({interval(96000)}));
            storage::TimeSeriesChunk second;
            QString error;
            QVERIFY(storage::TimeSeriesArchive::readChunk(chunkPath(directory.path(), 1), second, error));
            QCOMPARE(second.previousDigest, firstDigest);
        }
        storage::TimeSeriesArchive reopened(directory.path(), format());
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
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        auto value = interval(24000);
        QVERIFY(!archive.append({value}));
        value.quality = math::EnergyInterval::GapBefore | math::EnergyInterval::ClockUncertain;
        QVERIFY(archive.append({value}));
        QCOMPARE(archive.recovery().missingSamples, 24000);
        QCOMPARE(archive.recovery().uncertainIntervals, 1);
        value = interval(72000);
        value.quality = math::EnergyInterval::GapBefore;
        QVERIFY(!archive.append({value}));
        value.quality = math::EnergyInterval::DeviceDiscontinuity;
        QVERIFY(archive.append({value}));
        QCOMPARE(archive.recovery().uncertainIntervals, 2);
        QCOMPARE(archive.recovery().nextSample, 120000);
    }

    void validatesCountersEnergyAndFlagsBeforeWriting()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        QVector<math::EnergyInterval> bad;
        auto value = interval();
        value.sampleCount = 0;
        bad.append(value);
        value = interval();
        value.firstSample = std::numeric_limits<quint64>::max();
        bad.append(value);
        value = interval();
        value.invalidSampleCount = 48001;
        bad.append(value);
        value = interval();
        value.clippedSampleCount = 48001;
        bad.append(value);
        value = interval();
        value.sumSquaredFullScale = -1;
        bad.append(value);
        value = interval();
        value.sumSquaredFullScale = std::numeric_limits<double>::quiet_NaN();
        bad.append(value);
        value = interval();
        value.peakFullScale = std::numeric_limits<double>::infinity();
        bad.append(value);
        value = interval();
        value.peakFullScale = 0;
        bad.append(value);
        value = interval();
        value.peakFullScale = 2;
        bad.append(value);
        value = interval();
        value.sumSquaredFullScale = 0.1;
        bad.append(value);
        value = interval();
        value.invalidSampleCount = 48000;
        bad.append(value);
        value = interval();
        value.monotonicStartNs = -1;
        bad.append(value);
        value = interval();
        value.quality = 0x80000000;
        bad.append(value);
        value = interval();
        value.clippedSampleCount = 1;
        bad.append(value);
        value = interval();
        value.peakFullScale = 1e100;
        bad.append(value);
        for (const auto& invalid : bad) {
            QVERIFY(!archive.append({invalid}));
            QVERIFY(!archive.lastError().isEmpty());
            QCOMPARE(archive.recovery().chunkCount, 0);
        }
        QVERIFY(!archive.append({}));
        QVERIFY(!archive.append(
            QVector<math::EnergyInterval>(storage::TimeSeriesArchive::MaximumIntervalsPerChunk + 1, interval())));
        QVERIFY(archive.append({interval()}));
        QVERIFY(!archive.append({interval()}));
        QCOMPARE(archive.recovery().chunkCount, 1);
    }

    void silenceInvalidSamplesAndClippingRemainDistinguishable()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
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
        storage::TimeSeriesChunk read;
        QString error;
        QVERIFY(storage::TimeSeriesArchive::readChunk(chunkPath(directory.path()), read, error));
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
            storage::TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(archive.append({interval()}));
        }
        const auto path = chunkPath(directory.path());
        rewrite(path, [&](QByteArray& bytes) {
            if (truncate)
                bytes.chop(1);
            else
                bytes[100] = static_cast<char>(bytes[100] ^ 1);
        });
        storage::TimeSeriesChunk read;
        QString error;
        QVERIFY(!storage::TimeSeriesArchive::readChunk(path, read, error));
        QVERIFY(!error.isEmpty());
        storage::TimeSeriesArchive reopened(directory.path(), format());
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
            storage::TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(archive.append({interval()}));
        }
        rewrite(chunkPath(directory.path()), [&](QByteArray& bytes) { bytes[offset] = 99; }, true);
        storage::TimeSeriesChunk read;
        QString error;
        QVERIFY(!storage::TimeSeriesArchive::readChunk(chunkPath(directory.path()), read, error));
        QVERIFY(!error.isEmpty());
    }

    void changedConfigurationMissingChunksAndBrokenChainsAreRejected()
    {
        QTemporaryDir directory;
        {
            storage::TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(archive.append({interval()}));
            QVERIFY(archive.append({interval(48000)}));
        }
        auto other = format();
        other.sampleRate = 44100;
        storage::TimeSeriesArchive changed(directory.path(), other);
        QVERIFY(!changed.open());
        rewrite(chunkPath(directory.path(), 1), [](QByteArray& bytes) { bytes[62] = 1; }, true);
        storage::TimeSeriesArchive broken(directory.path(), format());
        QVERIFY(!broken.open());
        QVERIFY(QFile::remove(chunkPath(directory.path())));
        storage::TimeSeriesArchive missing(directory.path(), format());
        QVERIFY(!missing.open());
        QVERIFY(QFileInfo::exists(chunkPath(directory.path(), 1)));
    }

    void singleWriterAndNoOverwriteAreEnforced()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive first(directory.path(), format()), second(directory.path(), format());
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
        storage::TimeSeriesArchive unopened(directory.path(), format());
        QVERIFY(!unopened.append({interval()}));
        auto bad = format();
        bad.measurementId = QUuid();
        storage::TimeSeriesArchive invalid(directory.path(), bad);
        QVERIFY(!invalid.open());
        bad = format();
        bad.pascalsPerFullScale = std::numeric_limits<double>::infinity();
        storage::TimeSeriesArchive infinite(directory.path(), bad);
        QVERIFY(!infinite.open());
        storage::TimeSeriesArchive empty("", format());
        QVERIFY(!empty.open());
    }

    void failedWriteDoesNotAdvanceTheCommittedFrontier()
    {
        QTemporaryDir directory;
        const auto path = directory.filePath("archive");
        const auto blockedChunk = QDir(path).filePath("00000000000000000001.ofmts");
        storage::TimeSeriesArchive archive(path, format());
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
        QVERIFY(file.resize(98 + 260LL * storage::TimeSeriesArchive::MaximumIntervalsPerChunk + 33));
        file.close();
        storage::TimeSeriesChunk chunk;
        chunk.sequence = 123;
        QString error;
        QVERIFY(!storage::TimeSeriesArchive::readChunk(path, chunk, error));
        QVERIFY(error.contains("size"));
        QCOMPARE(chunk.sequence, 123);
    }

    void maximumRecordCountRoundTripsAtTheExactSizeBound()
    {
        QTemporaryDir directory;
        storage::TimeSeriesArchive archive(directory.path(), format());
        QVERIFY(archive.open());
        QVector<math::EnergyInterval> values;
        values.reserve(storage::TimeSeriesArchive::MaximumIntervalsPerChunk);
        for (quint32 index = 0; index < storage::TimeSeriesArchive::MaximumIntervalsPerChunk; ++index)
            values.append(interval(quint64(index) * 48000));
        QVERIFY(archive.append(values));
        const auto size = 98 + 260LL * storage::TimeSeriesArchive::MaximumIntervalsPerChunk + 32;
        QCOMPARE(QFileInfo(chunkPath(directory.path())).size(), size);
        storage::TimeSeriesChunk read;
        QString error;
        QVERIFY2(storage::TimeSeriesArchive::readChunk(chunkPath(directory.path()), read, error), qPrintable(error));
        QCOMPARE(read.intervals.size(), qsizetype(storage::TimeSeriesArchive::MaximumIntervalsPerChunk));
        QCOMPARE(read.intervals.last().firstSample, values.last().firstSample);
    }

    void chunkCannotContainTrailingFields()
    {
        QTemporaryDir directory;
        {
            storage::TimeSeriesArchive archive(directory.path(), format());
            QVERIFY(archive.open());
            QVERIFY(archive.append({interval()}));
        }
        rewrite(
            chunkPath(directory.path()),
            [](QByteArray& bytes) { bytes.insert(bytes.size() - 32, QByteArray(8, '\0')); }, true);
        storage::TimeSeriesChunk output;
        QString error;
        QVERIFY(!storage::TimeSeriesArchive::readChunk(chunkPath(directory.path()), output, error));
        QVERIFY(error.contains("size"));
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
        storage::TimeSeriesArchive recovered(directory.path(), format());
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
        storage::TimeSeriesArchive recovered(directory.path(), format());
        QVERIFY2(recovered.open(), qPrintable(recovered.lastError()));
        QCOMPARE(recovered.fieldCheckState(), storage::TimeSeriesArchive::FieldCheckState::Pending);
        QVERIFY(recovered.sourceStart()->fieldCheck);
        QCOMPARE(recovered.sourceStart()->fieldCheck->phase, math::FieldCheckConfiguration::Phase::Post);
        QCOMPARE(recovered.sourceStart()->fieldCheck->referenceDb, 114);
        QCOMPARE(recovered.closure().has_value(), stage == "closure");
        QCOMPARE(recovered.recovery().nextSample, stage == "start" ? quint64(0) : quint64(48000));
        QVERIFY(!recovered.fieldCheck());
    }
};

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    if (app.arguments().size() == 4 && app.arguments().at(1) == "--field-check-crash") {
        const auto stage = app.arguments().at(3);
        storage::TimeSeriesArchive archive(app.arguments().at(2), format());
        const storage::SourceArchiveStart start{
            QUuid::createUuid(),
            {{"source", "test"}},
            2,
            1,
            math::FieldCheckConfiguration{math::FieldCheckConfiguration::Phase::Post, 114, 1000}};
        if (!archive.open() || !archive.recordSourceStart(start))
            return 1;
        if (stage != "start" && !archive.append({interval()}))
            return 2;
        if (stage == "closure") {
            storage::SourceArchiveClosure closure;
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
        storage::TimeSeriesArchive archive(app.arguments().at(2), format());
        if (!archive.open() || !archive.append({interval()}))
            return 1;
        std::_Exit(0);
    }
    TimeSeriesArchiveTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_timeseriesarchive.moc"
