#include "timeseriesarchive.h"
#include "common/timelineintervaljson.h"
#include "math/calibration.h"
#include "math/leq.h"
#include "math/dose.h"
#include "math/rollingleq.h"
#include "math/energyaccumulator.h"
#include "math/timelinebuckets.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QSaveFile>
#include <QJsonDocument>
#include <QJsonParseError>
#include <algorithm>
#include <cmath>
#include <array>
#include <deque>
#include <functional>
#include <limits>
#include <utility>

namespace storage
{
namespace
{

constexpr quint16 SchemaVersion = 11;
constexpr qsizetype HeaderSize = 98;
constexpr qsizetype IntervalSize = 260;
constexpr qsizetype DigestSize = 32;
constexpr char Magic[] = "OFMSLTS";
constexpr qsizetype MaximumClosureBytes = 1024 * 1024;
const QString ClosureName = QStringLiteral("source-closure.ofmsc");
const QString StartName = QStringLiteral("source-start.ofmss");
const QString FieldCheckName = QStringLiteral("field-check.ofmfc");
const QString LocationSpectrumName = QStringLiteral("location-spectrum.ofmls");

//! A captured band is finite and its trend statistic is a possible reverse-arrangement count.
bool validLocationBand(const math::LocationBand& band)
{
    if (!(band.frequencyHz > 0) || !std::isfinite(band.frequencyHz) || !std::isfinite(band.monitorDb) ||
        !std::isfinite(band.independentEstimates) || band.independentEstimates < 0 || band.segments < 0)
        return false;
    if (band.segments == 0)
        return band.reverseArrangements == 0;
    return band.segments >= math::LocationBand::MinimumSegments && band.reverseArrangements >= 0 &&
           qint64(band.reverseArrangements) <= qint64(band.segments) * (band.segments - 1) / 2;
}
constexpr quint32 KnownQuality = math::EnergyInterval::GapBefore | math::EnergyInterval::ClockUncertain |
                                 math::EnergyInterval::DeviceDiscontinuity | math::EnergyInterval::UtcFromHostClock;

void configure(QDataStream& stream)
{
    stream.setVersion(QDataStream::Qt_6_8);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream.setFloatingPointPrecision(QDataStream::DoublePrecision);
}

bool validFormat(const TimeSeriesFormat& format)
{
    return !format.measurementId.isNull() && !format.measurementPointId.isNull() && format.sampleRate > 0 &&
           std::isfinite(format.pascalsPerFullScale) && format.pascalsPerFullScale > 0;
}

bool readChunkPayload(const QString& path, QByteArray& payload, QByteArray& digest, QString& error)
{
    error.clear();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        error = QStringLiteral("Cannot read time-series chunk: %1").arg(file.errorString());
        return false;
    }
    if (file.size() < HeaderSize + DigestSize ||
        file.size() > HeaderSize + IntervalSize * TimeSeriesArchive::MaximumIntervalsPerChunk + DigestSize) {
        error = QStringLiteral("Time-series chunk has an invalid or unsupported size.");
        return false;
    }
    const auto bytes =
        file.read(HeaderSize + IntervalSize * TimeSeriesArchive::MaximumIntervalsPerChunk + DigestSize + 1);
    if (file.error() != QFileDevice::NoError || bytes.size() != file.size()) {
        error = QStringLiteral("Cannot finish reading time-series chunk: %1").arg(file.errorString());
        return false;
    }
    payload = bytes.first(bytes.size() - DigestSize);
    digest = bytes.last(DigestSize);
    if (QCryptographicHash::hash(payload, QCryptographicHash::Sha256) != digest) {
        error = QStringLiteral("Time-series chunk checksum does not match.");
        return false;
    }
    return true;
}

bool readIdentityHeader(QDataStream& in, quint16& version, TimeSeriesFormat& format, QString& error)
{
    char magic[8], measurement[16], point[16];
    in.readRawData(magic, 8);
    in >> version >> format.sampleRate >> format.pascalsPerFullScale;
    in.readRawData(measurement, 16);
    in.readRawData(point, 16);
    format.measurementId = QUuid::fromRfc4122(QByteArray(measurement, 16));
    format.measurementPointId = QUuid::fromRfc4122(QByteArray(point, 16));
    if (in.status() != QDataStream::Ok || QByteArray(magic, 8) != QByteArray(Magic, 8) || version == 0) {
        error = QStringLiteral("Time-series chunk header is invalid.");
        return false;
    }
    if (!validFormat(format)) {
        error = QStringLiteral("Time-series chunk format, interval count or size is invalid.");
        return false;
    }
    return true;
}

bool sameFormat(const TimeSeriesFormat& a, const TimeSeriesFormat& b)
{
    return a.measurementId == b.measurementId && a.measurementPointId == b.measurementPointId &&
           a.sampleRate == b.sampleRate && a.pascalsPerFullScale == b.pascalsPerFullScale;
}

QString chunkName(quint64 sequence)
{
    return QString("%1.ofmts").arg(sequence, 20, 10, QLatin1Char('0'));
}

bool validTimeResponse(const math::EnergyInterval& interval)
{
    const double maximum = static_cast<double>(std::numeric_limits<float>::max()) * std::numeric_limits<float>::max();
    for (const auto value : {interval.zFastSquaredFullScale, interval.zSlowSquaredFullScale,
                             interval.zFastMaximumSquaredFullScale, interval.zSlowMaximumSquaredFullScale}) {
        if (!std::isfinite(value) || value < 0 || value > maximum || (!interval.zTimeResponseAvailable && value != 0))
            return false;
    }
    return !interval.zTimeResponseAvailable ||
           (interval.invalidSampleCount == 0 &&
            !(interval.quality & (math::EnergyInterval::GapBefore | math::EnergyInterval::DeviceDiscontinuity)) &&
            interval.zFastSquaredFullScale <= interval.zFastMaximumSquaredFullScale &&
            interval.zSlowSquaredFullScale <= interval.zSlowMaximumSquaredFullScale);
}

bool advanceWeighted(const math::WeightedInterval& interval, const math::EnergyInterval& raw, WeightedRecovery& state,
                     QString& error)
{
    state.interrupted |= raw.invalidSampleCount ||
                         (raw.quality & (math::EnergyInterval::GapBefore | math::EnergyInterval::DeviceDiscontinuity));
    const double maximum = double(std::numeric_limits<float>::max()) * std::numeric_limits<float>::max();
    for (double value :
         {interval.sumSquaredFullScale, interval.peakFullScale, interval.fastSquaredFullScale,
          interval.slowSquaredFullScale, interval.fastMaximumSquaredFullScale, interval.slowMaximumSquaredFullScale}) {
        if (!std::isfinite(value) || value < 0 || (!interval.available && value != 0)) {
            error = QStringLiteral("Invalid or unavailable A/C energy or time-response values.");
            return false;
        }
    }
    if (!std::isfinite(interval.interpolatedPeakFullScale) || interval.interpolatedPeakFullScale < 0 ||
        (!interval.interpolatedPeakAvailable && interval.interpolatedPeakFullScale != 0) ||
        (interval.interpolatedPeakAvailable && !interval.available)) {
        error = QStringLiteral("Invalid or unavailable interpolated peak estimate.");
        return false;
    }
    if (!interval.available) {
        state.complete = false;
        state.interpolatedPeakAvailable = false;
        return true;
    }
    const auto peakSquared = interval.peakFullScale * interval.peakFullScale;
    if (state.interrupted || interval.peakFullScale > std::numeric_limits<float>::max() ||
        ((interval.sumSquaredFullScale == 0) != (interval.peakFullScale == 0)) ||
        peakSquared > interval.sumSquaredFullScale * (1.0 + 1e-12) ||
        interval.sumSquaredFullScale / double(raw.sampleCount) > peakSquared * (1.0 + 1e-12) ||
        interval.fastSquaredFullScale > interval.fastMaximumSquaredFullScale ||
        interval.slowSquaredFullScale > interval.slowMaximumSquaredFullScale ||
        interval.fastMaximumSquaredFullScale > maximum || interval.slowMaximumSquaredFullScale > maximum ||
        interval.fastMaximumSquaredFullScale < state.fastMaximumSquaredFullScale ||
        interval.slowMaximumSquaredFullScale < state.slowMaximumSquaredFullScale ||
        raw.sampleCount > std::numeric_limits<quint64>::max() - state.sampleCount) {
        error = QStringLiteral("Inconsistent A/C energy, peak, coverage or response maxima.");
        return false;
    }
    if (interval.interpolatedPeakAvailable &&
        (interval.interpolatedPeakFullScale < interval.peakFullScale ||
         interval.interpolatedPeakFullScale > double(std::numeric_limits<float>::max()) * 1.125)) {
        error = QStringLiteral("Interpolated peak estimate is inconsistent with sampled peak bounds.");
        return false;
    }
    const auto corrected = interval.sumSquaredFullScale - state.energyCompensation;
    const auto sum = state.sumSquaredFullScale + corrected;
    if (!std::isfinite(sum)) {
        error = QStringLiteral("A/C aggregate energy overflow.");
        return false;
    }
    state.energyCompensation = (sum - state.sumSquaredFullScale) - corrected;
    state.sumSquaredFullScale = sum;
    state.peakFullScale = std::max(state.peakFullScale, interval.peakFullScale);
    state.interpolatedPeakAvailable &= interval.interpolatedPeakAvailable;
    if (interval.interpolatedPeakAvailable && interval.interpolatedPeakFullScale > state.interpolatedPeakFullScale) {
        state.interpolatedPeakFullScale = interval.interpolatedPeakFullScale;
        // The estimate belongs to the interval's decision sample; its true maximum can lie up to
        // 1.5 samples before it, which is below the interval's one-second resolution.
        state.interpolatedPeakSample = raw.firstSample;
        // An uncertain clock gives no time, as in the level history.
        state.interpolatedPeakUtcMs = (raw.quality & math::EnergyInterval::ClockUncertain) ? 0 : raw.utcStartMs;
    }
    // The running maximum rose in this interval; an uncertain clock gives no time.
    const qint64 intervalUtcMs = (raw.quality & math::EnergyInterval::ClockUncertain) ? 0 : raw.utcStartMs;
    if (interval.fastMaximumSquaredFullScale > state.fastMaximumSquaredFullScale)
        state.fastMaximumUtcMs = intervalUtcMs;
    if (interval.slowMaximumSquaredFullScale > state.slowMaximumSquaredFullScale)
        state.slowMaximumUtcMs = intervalUtcMs;
    state.fastSquaredFullScale = interval.fastSquaredFullScale;
    state.slowSquaredFullScale = interval.slowSquaredFullScale;
    state.fastMaximumSquaredFullScale = interval.fastMaximumSquaredFullScale;
    state.slowMaximumSquaredFullScale = interval.slowMaximumSquaredFullScale;
    state.sampleCount += raw.sampleCount;
    return true;
}

void accumulateDose(const QVector<math::EnergyInterval>& intervals, TimeSeriesRecovery& state)
{
    for (const auto& interval : intervals) {
        if (!interval.doseAvailable) {
            state.doseComplete = false;
            continue;
        }
        for (std::size_t i = 0; i < state.dosePercent.size(); ++i) {
            const double corrected = interval.dosePercent[i] - state.doseCompensation[i];
            const double sum = state.dosePercent[i] + corrected;
            state.doseCompensation[i] = (sum - state.dosePercent[i]) - corrected;
            state.dosePercent[i] = sum;
        }
    }
}

bool advance(const QVector<math::EnergyInterval>& intervals, TimeSeriesRecovery& state, QString& error,
             bool isolatedChunk = false)
{
    bool first = true;
    for (const auto& interval : intervals) {
        const auto maximum = std::numeric_limits<quint64>::max();
        if (interval.sampleCount == 0 || interval.sampleCount > maximum - interval.firstSample ||
            interval.firstSample < state.nextSample || interval.invalidSampleCount > interval.sampleCount ||
            interval.clippedSampleCount > interval.sampleCount - interval.invalidSampleCount ||
            !std::isfinite(interval.sumSquaredFullScale) || interval.sumSquaredFullScale < 0 ||
            !std::isfinite(interval.peakFullScale) || interval.peakFullScale < 0 ||
            interval.peakFullScale > std::numeric_limits<float>::max() ||
            ((interval.peakFullScale >= 1) != (interval.clippedSampleCount != 0)) || interval.monotonicStartNs < 0 ||
            (interval.quality & ~KnownQuality) != 0) {
            error = QStringLiteral("Invalid time-series interval, sample range, counters, energy or quality flags.");
            return false;
        }
        if (!validTimeResponse(interval)) {
            error = QStringLiteral("Invalid, unavailable or discontinuous Z time-response values.");
            return false;
        }
        for (const auto dose : interval.dosePercent) {
            if (!std::isfinite(dose) || dose < 0 || (!interval.doseAvailable && dose != 0) ||
                (interval.doseAvailable && !interval.a.available)) {
                error = QStringLiteral("Invalid or unavailable integrated noise dose.");
                return false;
            }
        }
        const auto missing = interval.firstSample - state.nextSample;
        if (!(first && isolatedChunk) &&
            (missing != 0) != ((interval.quality & math::EnergyInterval::GapBefore) != 0)) {
            error =
                QStringLiteral("Sample gaps must be explicitly flagged, and gap flags must identify missing samples.");
            return false;
        }
        if (missing != 0 || interval.invalidSampleCount != 0 ||
            (interval.quality & (math::EnergyInterval::GapBefore | math::EnergyInterval::DeviceDiscontinuity)))
            state.zTimeResponseInterrupted = true;
        if (state.zTimeResponseInterrupted && interval.zTimeResponseAvailable) {
            error = QStringLiteral("Z time response cannot resume after an interrupted sample history.");
            return false;
        }
        if (interval.zTimeResponseAvailable) {
            if (interval.zFastMaximumSquaredFullScale < state.zFastMaximumSquaredFullScale ||
                interval.zSlowMaximumSquaredFullScale < state.zSlowMaximumSquaredFullScale) {
                error = QStringLiteral("Z time-response segment maxima cannot decrease.");
                return false;
            }
            state.zFastMaximumSquaredFullScale = interval.zFastMaximumSquaredFullScale;
            state.zSlowMaximumSquaredFullScale = interval.zSlowMaximumSquaredFullScale;
        }
        const auto finiteSamples = interval.sampleCount - interval.invalidSampleCount;
        if ((finiteSamples == 0 && (interval.sumSquaredFullScale != 0 || interval.peakFullScale != 0)) ||
            ((interval.sumSquaredFullScale == 0) != (interval.peakFullScale == 0))) {
            error = QStringLiteral("Energy and peak do not describe the interval's finite samples.");
            return false;
        }
        const double peakSquared = interval.peakFullScale * interval.peakFullScale;
        if (!std::isfinite(peakSquared) || peakSquared > interval.sumSquaredFullScale * (1.0 + 1e-12) ||
            (finiteSamples > 0 &&
             interval.sumSquaredFullScale / static_cast<double>(finiteSamples) > peakSquared * (1.0 + 1e-12))) {
            error = QStringLiteral("Energy and peak are inconsistent.");
            return false;
        }
        if (missing > maximum - state.missingSamples || interval.invalidSampleCount > maximum - state.invalidSamples ||
            interval.clippedSampleCount > maximum - state.clippedSamples ||
            ((interval.quality & (math::EnergyInterval::ClockUncertain | math::EnergyInterval::DeviceDiscontinuity)) &&
             state.uncertainIntervals == maximum)) {
            error = QStringLiteral("Time-series quality counters overflow.");
            return false;
        }
        if (!advanceWeighted(interval.a, interval, state.a, error) ||
            !advanceWeighted(interval.c, interval, state.c, error))
            return false;
        state.missingSamples += missing;
        state.invalidSamples += interval.invalidSampleCount;
        state.clippedSamples += interval.clippedSampleCount;
        const auto correctedEnergy = interval.sumSquaredFullScale - state.energyCompensation;
        const auto updatedEnergy = state.sumSquaredFullScale + correctedEnergy;
        state.energyCompensation = (updatedEnergy - state.sumSquaredFullScale) - correctedEnergy;
        state.sumSquaredFullScale = updatedEnergy;
        state.peakFullScale = std::max(state.peakFullScale, interval.peakFullScale);
        if (interval.quality & (math::EnergyInterval::ClockUncertain | math::EnergyInterval::DeviceDiscontinuity))
            ++state.uncertainIntervals;
        state.nextSample = interval.firstSample + interval.sampleCount;
        first = false;
    }
    return true;
}

QByteArray encode(const TimeSeriesFormat& format, const TimeSeriesRecovery& state,
                  const QVector<math::EnergyInterval>& intervals)
{
    QByteArray bytes;
    QDataStream out(&bytes, QIODevice::WriteOnly);
    configure(out);
    out.writeRawData(Magic, 8);
    out << SchemaVersion << format.sampleRate << format.pascalsPerFullScale;
    out.writeRawData(format.measurementId.toRfc4122().constData(), 16);
    out.writeRawData(format.measurementPointId.toRfc4122().constData(), 16);
    out << state.chunkCount;
    const auto previous = state.lastDigest.isEmpty() ? QByteArray(DigestSize, '\0') : state.lastDigest;
    out.writeRawData(previous.constData(), DigestSize);
    out << static_cast<quint32>(intervals.size());
    for (const auto& interval : intervals) {
        out << interval.firstSample << interval.sampleCount << interval.invalidSampleCount
            << interval.clippedSampleCount << interval.sumSquaredFullScale << interval.peakFullScale
            << interval.utcStartMs << interval.monotonicStartNs << interval.quality;
        out << quint32(interval.zTimeResponseAvailable ? 1 : 0) << interval.zFastSquaredFullScale
            << interval.zSlowSquaredFullScale << interval.zFastMaximumSquaredFullScale
            << interval.zSlowMaximumSquaredFullScale;
        for (const auto& weighted : {interval.a, interval.c})
            out << quint32((weighted.available ? 1 : 0) | (weighted.interpolatedPeakAvailable ? 2 : 0))
                << weighted.sumSquaredFullScale << weighted.peakFullScale << weighted.fastSquaredFullScale
                << weighted.slowSquaredFullScale << weighted.fastMaximumSquaredFullScale
                << weighted.slowMaximumSquaredFullScale << weighted.interpolatedPeakFullScale;
        out << quint32(interval.doseAvailable ? 1 : 0);
        for (const auto dose : interval.dosePercent)
            out << dose;
    }
    if (out.status() != QDataStream::Ok)
        return {};
    return bytes;
}

bool validClosure(const SourceArchiveClosure& closure, const TimeSeriesRecovery& state)
{
    const auto reason = static_cast<int>(closure.reason);
    if (closure.sourceId.isNull() || closure.sourceSnapshot.isEmpty() || closure.channelCount == 0 ||
        closure.channel >= closure.channelCount || reason < 1 || reason > 4 ||
        closure.observedFrames < state.nextSample ||
        (!closure.counterOverflow && closure.droppedFrames > closure.observedFrames) ||
        (!closure.counterOverflow && closure.droppedFrames != 0 && closure.rejectedBlocks == 0))
        return false;
    const auto missing = state.missingSamples + (closure.observedFrames - state.nextSample);
    return closure.counterOverflow ? closure.droppedFrames >= missing : closure.droppedFrames == missing;
}

QJsonObject sourceObject(const SourceArchiveStart& source, const TimeSeriesFormat& format)
{
    return {{"schema", 1},
            {"measurement", format.measurementId.toString(QUuid::WithoutBraces)},
            {"point", format.measurementPointId.toString(QUuid::WithoutBraces)},
            {"sampleRate", double(format.sampleRate)},
            {"pascalsPerFullScale", format.pascalsPerFullScale},
            {"source", source.sourceId.toString(QUuid::WithoutBraces)},
            {"sourceSnapshot", source.sourceSnapshot},
            {"channels", double(source.channelCount)},
            {"channel", double(source.channel)}};
}

QJsonObject checkConfigurationObject(const math::FieldCheckConfiguration& configuration)
{
    return {{"phase", configuration.phase == math::FieldCheckConfiguration::Phase::Pre ? "pre" : "post"},
            {"referenceDb", configuration.referenceDb},
            {"nominalFrequencyHz", configuration.nominalFrequencyHz}};
}

QJsonObject sourceStartObject(const SourceArchiveStart& source, const TimeSeriesFormat& format)
{
    auto object = sourceObject(source, format);
    if (source.fieldCheck) {
        object.insert("schema", 2);
        object.insert("fieldCheck", checkConfigurationObject(*source.fieldCheck));
    }
    return object;
}

bool matchesRequestedCheck(const SourceArchiveStart& source, const math::FieldCheckResult& result)
{
    return !source.fieldCheck ||
           checkConfigurationObject(*source.fieldCheck) == checkConfigurationObject(result.configuration);
}

bool validSource(const SourceArchiveStart& source)
{
    return !source.sourceId.isNull() && !source.sourceSnapshot.isEmpty() && source.channelCount > 0 &&
           source.channel < source.channelCount;
}

bool decodeSource(const QJsonObject& object, SourceArchiveStart& source)
{
    source.sourceId = QUuid(object.value("source").toString());
    source.sourceSnapshot = object.value("sourceSnapshot").toObject();
    const auto channels = object.value("channels").toDouble(-1);
    const auto channel = object.value("channel").toDouble(-1);
    if (channels < 1 || channels > std::numeric_limits<quint32>::max() || channel < 0 || channel >= channels ||
        std::floor(channels) != channels || std::floor(channel) != channel)
        return false;
    source.channelCount = static_cast<quint32>(channels);
    source.channel = static_cast<quint32>(channel);
    return validSource(source);
}

bool writeEvidence(const QString& path, const QJsonObject& object, QByteArray& digest, QString& error)
{
    if (QFileInfo::exists(path) || QFileInfo(path).isSymLink()) {
        error = QStringLiteral("Refusing to overwrite existing source evidence.");
        return false;
    }
    auto bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);
    const auto hash = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    bytes.append(hash);
    if (bytes.size() > MaximumClosureBytes) {
        error = QStringLiteral("Source evidence exceeds the supported size.");
        return false;
    }
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        error = QStringLiteral("Cannot commit source evidence: %1").arg(file.errorString());
        return false;
    }
    digest = hash;
    return true;
}

bool readEvidence(const QString& path, QJsonObject& object, QByteArray& digest, QString& error)
{
    if (QFileInfo(path).isSymLink()) {
        error = QStringLiteral("Linked source evidence is not supported.");
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        error = QStringLiteral("Cannot read source evidence: %1").arg(file.errorString());
        return false;
    }
    if (file.size() <= DigestSize || file.size() > MaximumClosureBytes) {
        error = QStringLiteral("Invalid source evidence size.");
        return false;
    }
    const auto bytes = file.read(MaximumClosureBytes + 1);
    if (file.error() != QFileDevice::NoError || bytes.size() != file.size() || bytes.size() > MaximumClosureBytes ||
        bytes.size() <= DigestSize) {
        error = QStringLiteral("Cannot finish bounded source evidence read.");
        return false;
    }
    const auto payload = bytes.first(bytes.size() - DigestSize);
    if (QCryptographicHash::hash(payload, QCryptographicHash::Sha256) != bytes.last(DigestSize)) {
        error = QStringLiteral("Source evidence checksum does not match.");
        return false;
    }
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(payload, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        error = QStringLiteral("Invalid source evidence JSON.");
        return false;
    }
    object = document.object();
    digest = bytes.last(DigestSize);
    return true;
}

QJsonObject closureObject(const SourceArchiveClosure& closure, const TimeSeriesFormat& format,
                          const TimeSeriesRecovery& state, const QByteArray& startDigest)
{
    // Decimal strings preserve all 64-bit counters; JSON numbers cannot.
    QJsonObject object{{"schema", startDigest.isEmpty() ? 1 : 2},
                       {"measurement", format.measurementId.toString(QUuid::WithoutBraces)},
                       {"point", format.measurementPointId.toString(QUuid::WithoutBraces)},
                       {"sampleRate", double(format.sampleRate)},
                       {"pascalsPerFullScale", format.pascalsPerFullScale},
                       {"chunks", QString::number(state.chunkCount)},
                       {"nextSample", QString::number(state.nextSample)},
                       {"lastDigest", QString::fromLatin1(state.lastDigest.toHex())},
                       {"missingSamples", QString::number(state.missingSamples)},
                       {"invalidSamples", QString::number(state.invalidSamples)},
                       {"source", closure.sourceId.toString(QUuid::WithoutBraces)},
                       {"sourceSnapshot", closure.sourceSnapshot},
                       {"channels", double(closure.channelCount)},
                       {"channel", double(closure.channel)},
                       {"reason", static_cast<int>(closure.reason)},
                       {"observedFrames", QString::number(closure.observedFrames)},
                       {"droppedFrames", QString::number(closure.droppedFrames)},
                       {"rejectedBlocks", QString::number(closure.rejectedBlocks)},
                       {"counterOverflow", closure.counterOverflow}};
    if (!startDigest.isEmpty())
        object.insert("startDigest", QString::fromLatin1(startDigest.toHex()));
    return object;
}

bool decodeClosure(const QJsonObject& object, SourceArchiveClosure& closure, const TimeSeriesFormat& format,
                   const TimeSeriesRecovery& state, const QByteArray& startDigest)
{
    SourceArchiveStart source;
    if (!decodeSource(object, source))
        return false;
    closure.sourceId = source.sourceId;
    closure.sourceSnapshot = source.sourceSnapshot;
    closure.channelCount = source.channelCount;
    closure.channel = source.channel;
    const auto reason = object.value("reason").toInt(-1);
    if (reason < 1 || reason > 4)
        return false;
    closure.reason = static_cast<SourceArchiveClosure::Reason>(reason);
    bool observedOk = false, droppedOk = false, rejectedOk = false;
    closure.observedFrames = object.value("observedFrames").toString().toULongLong(&observedOk);
    closure.droppedFrames = object.value("droppedFrames").toString().toULongLong(&droppedOk);
    closure.rejectedBlocks = object.value("rejectedBlocks").toString().toULongLong(&rejectedOk);
    closure.counterOverflow = object.value("counterOverflow").toBool();
    return observedOk && droppedOk && rejectedOk && validClosure(closure, state) &&
           object == closureObject(closure, format, state, startDigest);
}

QJsonValue levelValue(double value)
{
    if (std::isnan(value))
        return QJsonValue(QJsonValue::Null);
    if (value == -std::numeric_limits<double>::infinity())
        return QStringLiteral("-inf");
    return value;
}

double decodeLevel(const QJsonValue& value)
{
    if (value.isDouble())
        return value.toDouble();
    if (value == QJsonValue(QStringLiteral("-inf")))
        return -std::numeric_limits<double>::infinity();
    return std::numeric_limits<double>::quiet_NaN();
}

bool equalLevel(double a, double b)
{
    return a == b || (std::isnan(a) && std::isnan(b)) ||
           (std::isfinite(a) && std::isfinite(b) && std::abs(a - b) <= 1e-10);
}

bool validFieldCheck(const math::FieldCheckResult& result, const TimeSeriesFormat& format,
                     const TimeSeriesRecovery& state)
{
    const auto& energy = result.energy;
    if (!result.configuration.isValid(format.sampleRate) ||
        energy.sampleCount != state.nextSample - state.missingSamples ||
        energy.invalidSampleCount != state.invalidSamples || energy.clippedSampleCount != state.clippedSamples ||
        energy.peakFullScale != state.peakFullScale || !std::isfinite(energy.sumSquaredFullScale) ||
        std::abs(energy.sumSquaredFullScale - state.sumSquaredFullScale) > state.sumSquaredFullScale * 1e-12 ||
        result.completeWindows != energy.sampleCount / format.sampleRate ||
        result.partialWindowSamples != energy.sampleCount % format.sampleRate ||
        energy.durationSeconds != static_cast<double>(energy.sampleCount) / format.sampleRate ||
        (result.continuous &&
         (state.missingSamples != 0 || (state.zTimeResponseInterrupted && state.invalidSamples == 0))))
        return false;
    math::EnergyInterval interval;
    interval.sampleCount = energy.sampleCount;
    interval.invalidSampleCount = energy.invalidSampleCount;
    interval.clippedSampleCount = energy.clippedSampleCount;
    interval.sumSquaredFullScale = energy.sumSquaredFullScale;
    interval.peakFullScale = energy.peakFullScale;
    TimeSeriesRecovery validation;
    QString error;
    if (energy.sampleCount == 0) {
        if (energy.invalidSampleCount != 0 || energy.clippedSampleCount != 0 || energy.sumSquaredFullScale != 0 ||
            energy.peakFullScale != 0)
            return false;
    } else if (!advance({interval}, validation, error)) {
        return false;
    }
    const auto finiteSamples = energy.sampleCount - energy.invalidSampleCount;
    double leq = std::numeric_limits<double>::quiet_NaN(), peak = leq;
    if (finiteSamples > 0) {
        const auto scaleDb =
            20 * (std::log10(format.pascalsPerFullScale) - std::log10(math::EnergyAccumulator::referencePressurePa));
        leq = energy.sumSquaredFullScale == 0
                  ? -std::numeric_limits<double>::infinity()
                  : 10 * std::log10(energy.sumSquaredFullScale / static_cast<double>(finiteSamples)) + scaleDb;
        peak = energy.peakFullScale == 0 ? -std::numeric_limits<double>::infinity()
                                         : 20 * std::log10(energy.peakFullScale) + scaleDb;
    }
    const bool validEnergy = energy.sampleCount > 0 && energy.invalidSampleCount == 0;
    const bool levelsAvailable =
        result.continuous && validEnergy && energy.clippedSampleCount == 0 && std::isfinite(leq);
    if (energy.valid != validEnergy || !equalLevel(energy.leqDb, leq) || !equalLevel(energy.peakDb, peak) ||
        result.levelsAvailable != levelsAvailable ||
        !equalLevel(result.deviationDb, levelsAvailable ? leq - result.configuration.referenceDb
                                                        : std::numeric_limits<double>::quiet_NaN()))
        return false;
    if (!result.stabilityAvailable)
        return std::isnan(result.minimumWindowDb) && std::isnan(result.maximumWindowDb) &&
               std::isnan(result.stabilityRangeDb);
    return levelsAvailable && result.completeWindows >= 2 && std::isfinite(result.minimumWindowDb) &&
           std::isfinite(result.maximumWindowDb) && std::isfinite(result.stabilityRangeDb) &&
           result.stabilityRangeDb >= 0 && result.minimumWindowDb <= result.maximumWindowDb &&
           result.maximumWindowDb <= energy.peakDb + 1e-10 &&
           (result.partialWindowSamples != 0 ||
            (energy.leqDb >= result.minimumWindowDb - 1e-10 && energy.leqDb <= result.maximumWindowDb + 1e-10)) &&
           equalLevel(result.stabilityRangeDb, result.maximumWindowDb - result.minimumWindowDb);
}

QJsonObject fieldCheckObject(const math::FieldCheckResult& result, const TimeSeriesFormat& format,
                             const TimeSeriesRecovery& state, const QByteArray& startDigest,
                             const SourceArchiveClosure& closure)
{
    const auto closureBytes =
        QJsonDocument(closureObject(closure, format, state, startDigest)).toJson(QJsonDocument::Compact);
    const auto& energy = result.energy;
    return {{"schema", 1},
            {"kind", "captured-unweighted-field-check"},
            {"measurement", format.measurementId.toString(QUuid::WithoutBraces)},
            {"point", format.measurementPointId.toString(QUuid::WithoutBraces)},
            {"startDigest", QString::fromLatin1(startDigest.toHex())},
            {"closureDigest",
             QString::fromLatin1(QCryptographicHash::hash(closureBytes, QCryptographicHash::Sha256).toHex())},
            {"phase", result.configuration.phase == math::FieldCheckConfiguration::Phase::Pre ? "pre" : "post"},
            {"referenceDb", result.configuration.referenceDb},
            {"nominalFrequencyHz", result.configuration.nominalFrequencyHz},
            {"sampleCount", QString::number(energy.sampleCount)},
            {"invalidSampleCount", QString::number(energy.invalidSampleCount)},
            {"clippedSampleCount", QString::number(energy.clippedSampleCount)},
            {"sumSquaredFullScale", energy.sumSquaredFullScale},
            {"peakFullScale", energy.peakFullScale},
            {"leqDb", levelValue(energy.leqDb)},
            {"peakDb", levelValue(energy.peakDb)},
            {"completeWindows", QString::number(result.completeWindows)},
            {"partialWindowSamples", QString::number(result.partialWindowSamples)},
            {"minimumWindowDb", levelValue(result.minimumWindowDb)},
            {"maximumWindowDb", levelValue(result.maximumWindowDb)},
            {"stabilityRangeDb", levelValue(result.stabilityRangeDb)},
            {"deviationDb", levelValue(result.deviationDb)},
            {"continuous", result.continuous},
            {"levelsAvailable", result.levelsAvailable},
            {"stabilityAvailable", result.stabilityAvailable},
            {"assessment", "unassessed"}};
}

bool decodeFieldCheck(const QJsonObject& object, math::FieldCheckResult& result, const TimeSeriesFormat& format,
                      const TimeSeriesRecovery& state, const QByteArray& startDigest,
                      const SourceArchiveClosure& closure)
{
    const auto phase = object.value("phase").toString();
    if (phase != "pre" && phase != "post")
        return false;
    result.configuration = {phase == "pre" ? math::FieldCheckConfiguration::Phase::Pre
                                           : math::FieldCheckConfiguration::Phase::Post,
                            object.value("referenceDb").toDouble(-1), object.value("nominalFrequencyHz").toDouble(-1)};
    for (const auto& field : {std::pair<const char*, std::size_t*>{"sampleCount", &result.energy.sampleCount},
                              {"invalidSampleCount", &result.energy.invalidSampleCount},
                              {"clippedSampleCount", &result.energy.clippedSampleCount},
                              {"completeWindows", &result.completeWindows},
                              {"partialWindowSamples", &result.partialWindowSamples}}) {
        bool ok = false;
        const auto value = object.value(field.first).toString().toULongLong(&ok);
        if (!ok || value > std::numeric_limits<std::size_t>::max())
            return false;
        *field.second = static_cast<std::size_t>(value);
    }
    auto& energy = result.energy;
    energy.durationSeconds = static_cast<double>(energy.sampleCount) / format.sampleRate;
    energy.sumSquaredFullScale = object.value("sumSquaredFullScale").toDouble(-1);
    energy.peakFullScale = object.value("peakFullScale").toDouble(-1);
    energy.leqDb = decodeLevel(object.value("leqDb"));
    energy.peakDb = decodeLevel(object.value("peakDb"));
    energy.valid = energy.sampleCount > 0 && energy.invalidSampleCount == 0;
    result.minimumWindowDb = decodeLevel(object.value("minimumWindowDb"));
    result.maximumWindowDb = decodeLevel(object.value("maximumWindowDb"));
    result.stabilityRangeDb = decodeLevel(object.value("stabilityRangeDb"));
    result.deviationDb = decodeLevel(object.value("deviationDb"));
    result.continuous = object.value("continuous").toBool();
    result.levelsAvailable = object.value("levelsAvailable").toBool();
    result.stabilityAvailable = object.value("stabilityAvailable").toBool();
    return validFieldCheck(result, format, state) &&
           object == fieldCheckObject(result, format, state, startDigest, closure);
}

struct TimelineBucket {
    long double first = 0, end = 0, count = 0;
    long double aEnergy = 0, cEnergy = 0, zEnergy = 0;
    double cPeak = 0, resolution = 0;
    bool aValid = true, cValid = true, peakValid = true;
    bool clean = true, utcValid = true, gapBefore = false, hasGap = false;
    bool boundaryEstimated = false;
    quint32 quality = 0;
    quint64 invalid = 0, clipped = 0;
    qint64 utc = 0;
    //! Running values at the end of the last whole interval ending in this bucket.
    std::optional<math::TimelineCurveValues> curves;
    //! Running LAeq of the bucket's clock window at the bucket end, for a report timeline with a time zone.
    std::optional<double> windowLeqA;

    void consume(const math::EnergyInterval& interval, const TimeSeriesFormat& format, long double start,
                 long double finish, bool gap = false)
    {
        const auto samples = finish - start;
        const bool partial = start != interval.firstSample ||
                             finish != static_cast<long double>(interval.firstSample) + interval.sampleCount;
        if (!count) {
            first = end = start;
            const long double mappedUtc =
                interval.utcStartMs + (start - interval.firstSample) * 1000 / format.sampleRate;
            utcValid = mappedUtc > 0 && mappedUtc < static_cast<long double>(std::numeric_limits<qint64>::max());
            utc = utcValid ? qint64(mappedUtc) : 0;
            gapBefore = gap || (interval.quality & math::EnergyInterval::GapBefore);
        }
        const bool missing = gap || start != end || (interval.quality & math::EnergyInterval::GapBefore);
        hasGap |= missing;
        clean &= interval.invalidSampleCount == 0 && !missing &&
                 !(interval.quality & math::EnergyInterval::DeviceDiscontinuity);
        utcValid &= interval.utcStartMs > 0 && !(interval.quality & math::EnergyInterval::ClockUncertain);
        aValid &= interval.a.available;
        cValid &= interval.c.available;
        peakValid &= interval.c.available && interval.c.interpolatedPeakAvailable;
        const auto fraction = samples / interval.sampleCount;
        aEnergy += interval.a.sumSquaredFullScale * fraction;
        cEnergy += interval.c.sumSquaredFullScale * fraction;
        zEnergy += interval.sumSquaredFullScale * fraction;
        cPeak = std::max(cPeak, interval.c.interpolatedPeakFullScale);
        resolution = std::max(resolution, double(interval.sampleCount) / format.sampleRate);
        boundaryEstimated |= partial;
        quality |= interval.quality;
        invalid += interval.invalidSampleCount;
        clipped += interval.clippedSampleCount;
        count += samples;
        end = finish;
    }

    QJsonObject row(const TimeSeriesFormat& format) const
    {
        const auto firstSample = static_cast<quint64>(first);
        const auto endSample = static_cast<quint64>(end);
        const auto sampleCount = endSample - firstSample;
        const auto canonicalScale = format.pascalsPerFullScale / math::Calibration::pressureScaleFromGainDb(0);
        const auto canonicalEnergyScale = canonicalScale * canonicalScale;
        const auto db = [&](long double squared) -> QJsonValue {
            if (squared == 0)
                return "-inf";
            const auto value = 10 * std::log10(double(squared)) + 20 * std::log10(format.pascalsPerFullScale / 20e-6);
            return std::isfinite(value) ? QJsonValue(value) : QJsonValue(QJsonValue::Null);
        };
        math::EnergyInterval display;
        display.firstSample = firstSample;
        display.sampleCount = sampleCount;
        display.invalidSampleCount = invalid;
        display.clippedSampleCount = clipped;
        display.utcStartMs = utc;
        display.quality = quality | (gapBefore ? math::EnergyInterval::GapBefore : math::EnergyInterval::None);
        display.a.available = aValid;
        display.a.sumSquaredFullScale = double(aEnergy * canonicalEnergyScale);
        display.c.available = cValid;
        display.c.sumSquaredFullScale = double(cEnergy * canonicalEnergyScale);
        auto result = common::timelineIntervalToJson(display, format.sampleRate);
        const QJsonObject details{
            {"recordedSeconds", double(count / format.sampleRate)},
            {"startUtc",
             utcValid && utc > 0
                 ? QJsonValue(QDateTime::fromMSecsSinceEpoch(utc, QTimeZone::UTC).toString(Qt::ISODateWithMs))
                 : QJsonValue(QJsonValue::Null)},
            {"inputClean", clean && clipped == 0},
            {"clockKnown", utcValid},
            {"valid", clean},
            {"gapBefore", gapBefore},
            {"hasGap", hasGap},
            {"quality", int(quality)},
            {"invalidSamples", QString::number(invalid)},
            {"clippedSamples", QString::number(clipped)},
            {"aAvailable", aValid},
            {"cAvailable", cValid},
            {"interpolatedPeakAvailable", peakValid},
            {"boundaryEstimated", boundaryEstimated},
            {"interpolatedPeakTimeBasis", "decision-sample"},
            {"interpolatedPeakMaxLookBehindSamples", 1.5},
            {"timeResolutionSeconds", resolution},
            {"leqADb", clean && aValid ? db(aEnergy / count) : QJsonValue(QJsonValue::Null)},
            {"leqCDb", clean && cValid ? db(cEnergy / count) : QJsonValue(QJsonValue::Null)},
            {"leqZDb", clean ? db(zEnergy / count) : QJsonValue(QJsonValue::Null)},
            {"lcpeakInterpolatedEstimateDb", clean && peakValid ? db(cPeak * cPeak) : QJsonValue(QJsonValue::Null)}};
        for (auto it = details.begin(); it != details.end(); ++it)
            result.insert(it.key(), it.value());
        if (curves)
            result.insert("curves", common::timelineCurvesToJson(*curves));
        if (windowLeqA)
            result.insert("windowLeqADb", levelValue(*windowLeqA));
        return result;
    }
};

} // namespace

struct TimeSeriesArchive::ProfileState {
    using Clock = math::ClockWindow;
    struct CompleteClock {
        qint64 start = 0;
        quint64 firstFrame = 0;
        quint64 endFrame = 0;
        double db = std::numeric_limits<double>::quiet_NaN();
    };
    QByteArray zone;
    bool captured = false;
    std::optional<math::EnergyInterval> previousInterval;
    // Every supported rolling window for A and C, created with the first interval.
    std::optional<math::RollingLeqSet> rolling;
    std::array<Clock, 2> clocks;
    std::array<double, 2> maximumClock{
        {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::quiet_NaN()}};
    std::array<double, 2> maximumCompleteClock{
        {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::quiet_NaN()}};
    std::array<CompleteClock, 2> latestCompleteClock;
    // The windows that hold the maximum (any valid window) and the maximum of the complete windows.
    std::array<CompleteClock, 2> maximumClockWindow;
    std::array<CompleteClock, 2> maximumCompleteClockWindow;
    std::array<double, 2> maximumLowerBoundClock{
        {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::quiet_NaN()}};
    std::array<bool, 2> maximumClockComplete{{false, false}};
    double resolution = 0;
    bool hostMappedUtc = false;
    bool includeRolling = true;
    // Input clock against the UTC clock over the longest run of intervals with sound timing.
    struct ClockRun {
        quint64 firstSample = 0;
        qint64 firstUtcMs = 0;
        quint64 lastSample = 0;
        qint64 lastUtcMs = 0;
        double sampleSeconds(quint32 rate) const { return double(lastSample - firstSample) / rate; }
        double utcSeconds() const { return double(lastUtcMs - firstUtcMs) / 1000.0; }
    };
    ClockRun currentRun;
    ClockRun longestRun;
    bool runOpen = false;

    explicit ProfileState(bool includeRollingWindows = true) : includeRolling(includeRollingWindows) {}

    static void maximize(double& maximum, double value)
    {
        if (!std::isnan(value) && (std::isnan(maximum) || value > maximum))
            maximum = value;
    }

    static double db(long double energy, quint64 samples, const TimeSeriesFormat& format)
    {
        return samples ? math::EnergyAccumulator::levelFromMeanSquare(static_cast<double>(energy / samples),
                                                                      format.pascalsPerFullScale)
                       : std::numeric_limits<double>::quiet_NaN();
    }

    // Windows with invalid samples keep their value for display; only valid
    // windows enter maxima and assessments.
    double clockDb(const Clock& clock, const TimeSeriesFormat& format) const
    {
        const auto meanSquare = clock.meanSquare();
        return captured && !zone.isEmpty() && !std::isnan(meanSquare)
                   ? math::EnergyAccumulator::levelFromMeanSquare(meanSquare, format.pascalsPerFullScale)
                   : std::numeric_limits<double>::quiet_NaN();
    }

    double validClockDb(const Clock& clock, const TimeSeriesFormat& format) const
    {
        return clock.valid() ? clockDb(clock, format) : std::numeric_limits<double>::quiet_NaN();
    }

    // Observed valid energy over the full window length; also defined for
    // windows with invalid samples, because missing energy only lowers it.
    double lowerBoundDb(const Clock& clock, const TimeSeriesFormat& format) const
    {
        const auto meanSquare = clock.lowerBoundMeanSquare(format.sampleRate);
        return captured && !zone.isEmpty() && !std::isnan(meanSquare)
                   ? math::EnergyAccumulator::levelFromMeanSquare(meanSquare, format.pascalsPerFullScale)
                   : std::numeric_limits<double>::quiet_NaN();
    }

    bool clockComplete(const Clock& clock, const TimeSeriesFormat& format) const
    {
        return clock.complete(format.sampleRate);
    }

    // The current clock block for the timeline curves.
    void readClockCurves(const TimeSeriesFormat& format, math::TimelineCurveValues& result) const
    {
        using Value = math::TimelineCurveValues;
        result.values[Value::ClockA] = clockDb(clocks[0], format);
        result.values[Value::ClockC] = clockDb(clocks[1], format);
        if (clocks[0].samples() && !std::isnan(result.values[Value::ClockA]))
            result.values[Value::ClockStartSeconds] = double(clocks[0].firstFrame()) / format.sampleRate;
    }

    // Rolling Leq of every supported window that is full and valid after the last interval.
    void readRollingCurves(const TimeSeriesFormat& format, math::TimelineCurveValues& result) const
    {
        using Value = math::TimelineCurveValues;
        if (!rolling)
            return;
        for (std::size_t i = 0; i < Value::rollingMinutes.size(); ++i) {
            for (const bool c : {false, true}) {
                const auto* window = rolling->find(Value::rollingMinutes[i] * 60, c);
                if (!window || !window->currentFull())
                    continue;
                result.values[(c ? Value::RollingCFirst : Value::RollingAFirst) + i] =
                    math::EnergyAccumulator::levelFromMeanSquare(window->meanSquare(), format.pascalsPerFullScale);
            }
        }
    }

    void consume(const QVector<math::EnergyInterval>& intervals, const TimeSeriesFormat& format,
                 const QTimeZone& timeZone, const std::function<void(const Clock&, const Clock&)>& closedClocks = {},
                 QVector<CompletedClockWindow>* completedClockWindows = nullptr)
    {
        for (const auto& interval : intervals) {
            const long double durationMs = static_cast<long double>(interval.sampleCount) * 1000 / format.sampleRate;
            resolution = std::max(resolution, double(durationMs / 1000));
            hostMappedUtc |= (interval.quality & math::EnergyInterval::UtcFromHostClock) != 0;
            const bool timingBad = math::intervalHasUncertainClock(
                interval, previousInterval ? &*previousInterval : nullptr, format.sampleRate);
            if (timingBad) {
                runOpen = false;
            } else if (interval.utcStartMs > 0) {
                if (!runOpen) {
                    currentRun = {interval.firstSample, interval.utcStartMs, interval.firstSample, interval.utcStartMs};
                    runOpen = true;
                } else {
                    currentRun.lastSample = interval.firstSample;
                    currentRun.lastUtcMs = interval.utcStartMs;
                }
                if (currentRun.sampleSeconds(format.sampleRate) > longestRun.sampleSeconds(format.sampleRate))
                    longestRun = currentRun;
            }
            const auto bad = [&](bool c) {
                // Clipped intervals stay in the windows; assessments mark their levels as lower bounds.
                return timingBad || interval.invalidSampleCount || !(c ? interval.c.available : interval.a.available);
            };
            const quint64 end = interval.firstSample + interval.sampleCount;
            if (includeRolling) {
                if (!rolling) {
                    std::vector<math::RollingLeqSet::Request> requests;
                    for (const auto minutes : math::Leq::supportedWindowMinutes)
                        for (const bool c : {false, true})
                            requests.push_back({minutes * 60, c});
                    rolling.emplace(format.sampleRate, requests);
                }
                rolling->add(interval.firstSample, interval.sampleCount, interval.a.sumSquaredFullScale,
                             interval.c.sumSquaredFullScale, bad(false), bad(true), interval.utcStartMs);
            }

            const qint64 start = timeZone.isValid() && interval.utcStartMs > 0
                                     ? math::ClockWindow::startUtcMs(interval.utcStartMs, timeZone, 30)
                                     : 0;
            for (size_t curve = 0; curve < clocks.size(); ++curve) {
                auto& clock = clocks[curve];
                if (clock.startsNew(start)) {
                    // Both curves close together; the C clock still holds the window of the A clock.
                    if (!curve && clock.samples() && closedClocks)
                        closedClocks(clock, clocks[1]);
                    const auto previous = validClockDb(clock, format);
                    if (!std::isnan(previous) && (std::isnan(maximumClock[curve]) || previous > maximumClock[curve])) {
                        maximumClock[curve] = previous;
                        maximumClockComplete[curve] = clockComplete(clock, format);
                        maximumClockWindow[curve] = {clock.start(), clock.firstFrame(), clock.endFrame(), previous};
                    }
                    if (clock.samples())
                        maximize(maximumLowerBoundClock[curve], lowerBoundDb(clock, format));
                    if (clockComplete(clock, format) && !std::isnan(previous)) {
                        if (std::isnan(maximumCompleteClock[curve]) || previous > maximumCompleteClock[curve])
                            maximumCompleteClockWindow[curve] = {clock.start(), clock.firstFrame(), clock.endFrame(),
                                                                 previous};
                        maximize(maximumCompleteClock[curve], previous);
                        latestCompleteClock[curve] = {clock.start(), clock.firstFrame(), clock.endFrame(), previous};
                    }
                    clock.begin(start, interval);
                }
                const auto& weighted = curve ? interval.c : interval.a;
                clock.add(interval, weighted.sumSquaredFullScale, weighted.available, timingBad, format.sampleRate);
            }
            // Both curves share the window timing; each is reported when it is complete.
            const bool completeA = clockComplete(clocks[0], format);
            const bool completeC = clockComplete(clocks[1], format);
            if (completedClockWindows && (completeA || completeC)) {
                const auto a = completeA ? validClockDb(clocks[0], format) : std::numeric_limits<double>::quiet_NaN();
                const auto c = completeC ? validClockDb(clocks[1], format) : std::numeric_limits<double>::quiet_NaN();
                {
                    completedClockWindows->append({clocks[0].start(), clocks[0].firstFrame(), end,
                                                   std::isnan(a) ? std::nullopt : std::optional<double>(a),
                                                   std::isnan(c) ? std::nullopt : std::optional<double>(c)});
                }
            }
            previousInterval = interval;
        }
    }
};

namespace
{

// Running values of the recording after the last consumed interval, read from
// the archive's own recovery state with the validity and formulas of
// levelMetrics() and the occupational assessment.
void readRecoveryCurves(const TimeSeriesRecovery& recovery, const TimeSeriesFormat& format,
                        math::TimelineCurveValues& result)
{
    using Value = math::TimelineCurveValues;
    auto& values = result.values;
    result.seconds = double(recovery.nextSample) / format.sampleRate;
    const auto count = recovery.nextSample - recovery.missingSamples;
    const auto& a = recovery.a;
    if (!count || recovery.missingSamples || recovery.invalidSamples || !a.complete || a.sampleCount != count)
        return;
    const auto level = [&](double squared) {
        return math::EnergyAccumulator::levelFromMeanSquare(squared, format.pascalsPerFullScale);
    };
    values[Value::SlowMaximumA] = level(a.slowMaximumSquaredFullScale);
    values[Value::FastMaximumA] = level(a.fastMaximumSquaredFullScale);
    values[Value::FastA] = level(a.fastSquaredFullScale);
    values[Value::SlowA] = level(a.slowSquaredFullScale);
    if (const auto& c = recovery.c; c.complete && c.sampleCount == count) {
        values[Value::FastC] = level(c.fastSquaredFullScale);
        values[Value::SlowC] = level(c.slowSquaredFullScale);
    }
    const double leqA = level(a.sumSquaredFullScale / double(count));
    const double seconds = double(count) / format.sampleRate;
    values[Value::Lex8hA] = math::Leq::lex8h(leqA, seconds);
    values[Value::LaeA] = math::Leq::exposureLevel(leqA, seconds);
    if (!recovery.doseComplete)
        return;
    for (std::size_t i = 0; i < math::occupationalDoseCount; ++i)
        result.setDose(i, recovery.dosePercent[i]);
}

} // namespace

// Archive state, dose and profile windows advance one interval at a time, which
// gives the same state as whole chunks; the curves read the state after each.
bool TimeSeriesArchive::consumeInterval(const math::EnergyInterval& interval, const TimeSeriesFormat& format,
                                        const QTimeZone& timeZone, TimeSeriesRecovery& state, ProfileState& profile,
                                        math::TimelineCurveValues& values, QString& error)
{
    const QVector<math::EnergyInterval> single{interval};
    if (!advance(single, state, error))
        return false;
    accumulateDose(single, state);
    profile.consume(single, format, timeZone);
    values = {};
    readRecoveryCurves(state, format, values);
    profile.readClockCurves(format, values);
    profile.readRollingCurves(format, values);
    return true;
}

struct TimeSeriesArchive::TimelineState {
    struct Entry {
        quint64 index;
        TimelineBucket bucket;
    };
    std::deque<Entry> buckets;
    quint64 previousEnd = 0;

    void consume(const math::EnergyInterval& interval, const math::TimelineCurveValues& curves,
                 const TimeSeriesFormat& format)
    {
        const quint64 width = quint64(format.sampleRate) * 5;
        {
            const auto end = interval.firstSample + interval.sampleCount;
            const auto lastIndex = (end - 1) / width;
            const auto oldestIndex = lastIndex > 359 ? lastIndex - 359 : 0;
            while (!buckets.empty() && buckets.front().index < oldestIndex)
                buckets.pop_front();
            quint64 start = std::max(interval.firstSample, oldestIndex * width);
            bool gap = interval.firstSample != previousEnd;
            while (start < end) {
                const auto index = start / width;
                // Subtraction avoids overflow at the uint64 sample frontier.
                const auto finish = start + std::min(end - start, width - start % width);
                if (buckets.empty() || buckets.back().index != index)
                    buckets.push_back({index, {}});
                buckets.back().bucket.consume(interval, format, start, finish, gap);
                gap = false;
                start = finish;
            }
            buckets.back().bucket.curves = curves;
            previousEnd = end;
        }
    }
};

TimeSeriesArchive::TimeSeriesArchive(const QString& directory, const TimeSeriesFormat& format)
    : m_directory(directory), m_format(format)
{
}

TimeSeriesArchive::~TimeSeriesArchive() = default;

QString TimeSeriesArchive::lastError() const
{
    return m_lastError;
}
bool TimeSeriesArchive::isOpen() const
{
    return m_open;
}
QString TimeSeriesArchive::directory() const
{
    return m_directory;
}
TimeSeriesFormat TimeSeriesArchive::format() const
{
    return m_format;
}
TimeSeriesRecovery TimeSeriesArchive::recovery() const
{
    return m_recovery;
}
std::optional<SourceArchiveClosure> TimeSeriesArchive::closure() const
{
    return m_closure;
}
std::optional<SourceArchiveStart> TimeSeriesArchive::sourceStart() const
{
    return m_sourceStart;
}
std::optional<math::FieldCheckResult> TimeSeriesArchive::fieldCheck() const
{
    return m_fieldCheck;
}
QJsonObject TimeSeriesArchive::fieldCheckEvidence() const
{
    return m_fieldCheck && m_closure ? fieldCheckObject(*m_fieldCheck, m_format, m_recovery, m_startDigest, *m_closure)
                                     : QJsonObject{};
}
TimeSeriesArchive::FieldCheckState TimeSeriesArchive::fieldCheckState() const
{
    if (m_fieldCheck)
        return FieldCheckState::Recorded;
    return m_sourceStart && m_sourceStart->fieldCheck ? FieldCheckState::Pending : FieldCheckState::NotRequested;
}

bool TimeSeriesArchive::inputComplete() const
{
    return m_closure && m_closure->reason == SourceArchiveClosure::Reason::Stopped && m_closure->observedFrames != 0 &&
           !m_closure->counterOverflow && m_closure->droppedFrames == 0 && m_closure->rejectedBlocks == 0 &&
           m_closure->observedFrames == m_recovery.nextSample && m_recovery.invalidSamples == 0 &&
           !m_recovery.zTimeResponseInterrupted;
}

bool TimeSeriesArchive::recoveredWithoutClosure() const
{
    return m_open && !m_closure && m_recovery.nextSample != 0 && m_recovery.missingSamples == 0 &&
           m_recovery.invalidSamples == 0 && !m_recovery.zTimeResponseInterrupted;
}

bool TimeSeriesArchive::fail(const QString& message)
{
    m_lastError = message;
    qWarning().noquote() << "Time-series archive:" << message;
    return false;
}

bool TimeSeriesArchive::open()
{
    m_lastError.clear();
    if (m_open)
        return true;
    if (m_directory.isEmpty() || !validFormat(m_format))
        return fail(
            QStringLiteral("A directory and valid measurement, point, sample rate and pressure scaling are required."));
    if (!QDir().mkpath(m_directory))
        return fail(QStringLiteral("Cannot create the time-series directory."));
    m_lock = std::make_unique<QLockFile>(QDir(m_directory).filePath(".writer.lock"));
    m_lock->setStaleLockTime(0);
    if (!m_lock->tryLock())
        return fail(
            QStringLiteral("The time-series archive is locked by another writer or its lock cannot be created."));
    if (!recover()) {
        m_lock.reset();
        return false;
    }
    m_open = true;
    return true;
}

bool TimeSeriesArchive::recover()
{
    TimeSeriesRecovery state;
    m_profile = std::make_unique<ProfileState>();
    m_timeline = std::make_unique<TimelineState>();
    const QDir directory(m_directory);
    const auto files = directory.entryInfoList({"*.ofmts"}, QDir::Files | QDir::Hidden, QDir::Name);
    for (const auto& file : files) {
        if (file.isSymLink() || file.fileName() != chunkName(state.chunkCount))
            return fail(QStringLiteral("Unexpected, missing or linked time-series chunk: %1").arg(file.fileName()));
        TimeSeriesChunk chunk;
        QString error;
        if (!readChunk(file.absoluteFilePath(), chunk, error))
            return fail(error);
        const auto previous = state.lastDigest.isEmpty() ? QByteArray(DigestSize, '\0') : state.lastDigest;
        if (chunk.sequence != state.chunkCount || chunk.previousDigest != previous ||
            !sameFormat(chunk.format, m_format))
            return fail(QStringLiteral("Time-series chain, sequence or measurement configuration does not match."));
        for (const auto& interval : chunk.intervals) {
            math::TimelineCurveValues curves;
            if (!consumeInterval(interval, m_format, QTimeZone(), state, *m_profile, curves, error))
                return fail(error);
            m_timeline->consume(interval, curves, m_format);
        }
        state.lastDigest = chunk.digest;
        ++state.chunkCount;
    }
    m_recovery = state;
    return recoverSourceStart() && recoverClosure() && recoverFieldCheck() && recoverLocationSpectrum();
}

bool TimeSeriesArchive::recordSourceStart(const SourceArchiveStart& start)
{
    m_lastError.clear();
    if (!m_open || !validSource(start) || m_closure ||
        (start.fieldCheck && !start.fieldCheck->isValid(m_format.sampleRate)))
        return fail(QStringLiteral("An open, unfinished archive and valid source configuration are required."));
    const auto object = sourceStartObject(start, m_format);
    if (m_sourceStart) {
        if (object == sourceStartObject(*m_sourceStart, m_format))
            return true;
        return fail(QStringLiteral("Refusing to change an existing source start."));
    }
    if (m_recovery.chunkCount != 0)
        return fail(QStringLiteral("Source configuration must be committed before the first interval."));
    QString error;
    if (!writeEvidence(QDir(m_directory).filePath(StartName), object, m_startDigest, error))
        return fail(error);
    m_sourceStart = start;
    return true;
}

bool TimeSeriesArchive::recoverSourceStart()
{
    m_sourceStart.reset();
    m_startDigest.clear();
    const auto path = QDir(m_directory).filePath(StartName);
    if (!QFileInfo::exists(path) && !QFileInfo(path).isSymLink())
        return true;
    QJsonObject object;
    QByteArray digest;
    QString error;
    if (!readEvidence(path, object, digest, error))
        return fail(error);
    SourceArchiveStart source;
    if (object.value("schema") == QJsonValue(2)) {
        const auto check = object.value("fieldCheck").toObject();
        const auto phase = check.value("phase").toString();
        if (phase != "pre" && phase != "post")
            return fail(QStringLiteral("Invalid requested field-check phase in source start."));
        source.fieldCheck = math::FieldCheckConfiguration{
            phase == "pre" ? math::FieldCheckConfiguration::Phase::Pre : math::FieldCheckConfiguration::Phase::Post,
            check.value("referenceDb").toDouble(-1), check.value("nominalFrequencyHz").toDouble(-1)};
        if (!source.fieldCheck->isValid(m_format.sampleRate))
            return fail(QStringLiteral("Invalid requested field-check configuration in source start."));
    }
    if (!decodeSource(object, source) || object != sourceStartObject(source, m_format))
        return fail(QStringLiteral("Source start schema or measurement configuration does not match."));
    m_sourceStart = source;
    m_startDigest = digest;
    return true;
}

bool TimeSeriesArchive::append(const QVector<math::EnergyInterval>& intervals,
                               QVector<CompletedClockWindow>* completedClockWindows)
{
    m_lastError.clear();
    if (completedClockWindows)
        completedClockWindows->clear();
    if (!m_open)
        return fail(QStringLiteral("Open the time-series archive before appending."));
    if (completedClockWindows && (!m_profile || !m_profile->captured || !QTimeZone(m_profile->zone).isValid()))
        return fail(QStringLiteral("A captured time zone is required for completed clock-window notifications."));
    const QFileInfo closureInfo(QDir(m_directory).filePath(ClosureName));
    if (m_closure || closureInfo.exists() || closureInfo.isSymLink())
        return fail(QStringLiteral("Cannot append to a finalized time-series archive."));
    if (intervals.isEmpty() || intervals.size() > MaximumIntervalsPerChunk ||
        m_recovery.chunkCount == std::numeric_limits<quint64>::max())
        return fail(QStringLiteral("A chunk must contain 1-65536 intervals and its sequence must not overflow."));
    auto next = m_recovery;
    QString error;
    // Validated per interval so the timeline keeps each interval's running values.
    QVector<math::TimelineCurveValues> curves(intervals.size());
    for (qsizetype i = 0; i < intervals.size(); ++i) {
        const QVector<math::EnergyInterval> single{intervals[i]};
        if (!advance(single, next, error))
            return fail(error);
        accumulateDose(single, next);
        readRecoveryCurves(next, m_format, curves[i]);
    }
    const auto path = QDir(m_directory).filePath(chunkName(m_recovery.chunkCount));
    if (QFileInfo::exists(path))
        return fail(QStringLiteral("Refusing to overwrite an existing time-series chunk."));
    auto bytes = encode(m_format, m_recovery, intervals);
    if (bytes.isEmpty())
        return fail(QStringLiteral("Cannot encode time-series chunk."));
    const auto digest = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    bytes.append(digest);
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        // A failed commit does not advance the in-memory durable frontier.
        return fail(QStringLiteral("Cannot commit time-series chunk: %1").arg(file.errorString()));
    }
    next.lastDigest = digest;
    ++next.chunkCount;
    m_recovery = next;
    const QTimeZone timeZone(m_profile->zone);
    for (qsizetype i = 0; i < intervals.size(); ++i) {
        m_profile->consume({intervals[i]}, m_format, timeZone, {}, completedClockWindows);
        m_profile->readClockCurves(m_format, curves[i]);
        m_timeline->consume(intervals[i], curves[i], m_format);
    }
    return true;
}

bool TimeSeriesArchive::finalize(const SourceArchiveClosure& closure)
{
    m_lastError.clear();
    if (!m_open || !validClosure(closure, m_recovery))
        return fail(QStringLiteral("An open archive and consistent terminal source accounting are required."));
    const SourceArchiveStart source{closure.sourceId, closure.sourceSnapshot, closure.channelCount, closure.channel,
                                    std::nullopt};
    if (m_sourceStart && sourceObject(source, m_format) != sourceObject(*m_sourceStart, m_format))
        return fail(QStringLiteral("Source closure does not match the recorded start configuration."));
    const auto object = closureObject(closure, m_format, m_recovery, m_startDigest);
    if (m_closure) {
        if (object == closureObject(*m_closure, m_format, m_recovery, m_startDigest))
            return true;
        return fail(QStringLiteral("Refusing to change an existing source closure."));
    }
    const auto path = QDir(m_directory).filePath(ClosureName);
    QByteArray digest;
    QString error;
    if (!writeEvidence(path, object, digest, error))
        return fail(error);
    m_closure = closure;
    return true;
}

bool TimeSeriesArchive::recoverClosure()
{
    m_closure.reset();
    const auto path = QDir(m_directory).filePath(ClosureName);
    const QFileInfo info(path);
    if (info.isSymLink())
        return fail(QStringLiteral("Linked source closures are not supported."));
    if (!info.exists())
        return true;
    QJsonObject object;
    QByteArray digest;
    QString error;
    if (!readEvidence(path, object, digest, error))
        return fail(error);
    SourceArchiveClosure decoded;
    if (!decodeClosure(object, decoded, m_format, m_recovery, m_startDigest))
        return fail(
            QStringLiteral("Source closure schema, configuration, accounting or archive frontier does not match."));
    const SourceArchiveStart source{decoded.sourceId, decoded.sourceSnapshot, decoded.channelCount, decoded.channel,
                                    std::nullopt};
    if (m_sourceStart && sourceObject(source, m_format) != sourceObject(*m_sourceStart, m_format))
        return fail(QStringLiteral("Source closure does not match the recorded start configuration."));
    m_closure = decoded;
    return true;
}

bool TimeSeriesArchive::recordFieldCheck(const math::FieldCheckResult& result)
{
    m_lastError.clear();
    if (!m_open || !m_sourceStart || !m_closure || !validFieldCheck(result, m_format, m_recovery))
        return fail(QStringLiteral(
            "A captured field check requires a finalized source archive and consistent observation statistics."));
    if (!matchesRequestedCheck(*m_sourceStart, result))
        return fail(QStringLiteral("Refusing to change the requested field-check configuration."));
    const auto object = fieldCheckObject(result, m_format, m_recovery, m_startDigest, *m_closure);
    if (m_fieldCheck) {
        if (object == fieldCheckObject(*m_fieldCheck, m_format, m_recovery, m_startDigest, *m_closure))
            return true;
        return fail(QStringLiteral("Refusing to change an existing captured field check."));
    }
    QByteArray digest;
    QString error;
    if (!writeEvidence(QDir(m_directory).filePath(FieldCheckName), object, digest, error))
        return fail(error);
    m_fieldCheck = result;
    return true;
}

bool TimeSeriesArchive::recoverFieldCheck()
{
    m_fieldCheck.reset();
    const auto path = QDir(m_directory).filePath(FieldCheckName);
    if (!QFileInfo::exists(path) && !QFileInfo(path).isSymLink())
        return true;
    QJsonObject object;
    QByteArray digest;
    QString error;
    if (!readEvidence(path, object, digest, error))
        return fail(error);
    math::FieldCheckResult decoded{};
    if (!m_sourceStart || !m_closure ||
        !decodeFieldCheck(object, decoded, m_format, m_recovery, m_startDigest, *m_closure) ||
        !matchesRequestedCheck(*m_sourceStart, decoded))
        return fail(QStringLiteral(
            "Captured field-check schema, source binding, archive frontier or observation statistics do not match."));
    m_fieldCheck = decoded;
    return true;
}

QJsonObject TimeSeriesArchive::locationSpectrumEvidence() const
{
    if (m_locationSpectrum.isEmpty() || !m_closure)
        return {};
    const auto closureBytes =
        QJsonDocument(closureObject(*m_closure, m_format, m_recovery, m_startDigest)).toJson(QJsonDocument::Compact);
    QJsonArray bands;
    for (const auto& band : m_locationSpectrum)
        bands.append(band.toJson());
    return {{"schema", 1},
            {"kind", "captured-location-spectrum"},
            {"measurement", m_format.measurementId.toString(QUuid::WithoutBraces)},
            {"point", m_format.measurementPointId.toString(QUuid::WithoutBraces)},
            {"startDigest", QString::fromLatin1(m_startDigest.toHex())},
            {"closureDigest",
             QString::fromLatin1(QCryptographicHash::hash(closureBytes, QCryptographicHash::Sha256).toHex())},
            {"sampleRate", double(m_format.sampleRate)},
            {"pascalsPerFullScale", m_format.pascalsPerFullScale},
            {"bands", bands}};
}

bool TimeSeriesArchive::recordLocationSpectrum(const QVector<math::LocationBand>& bands)
{
    m_lastError.clear();
    if (!m_open || !m_sourceStart || !m_closure || bands.isEmpty() ||
        bands.size() > int(math::LocationCorrection::BandFrequencies.size()))
        return fail(
            QStringLiteral("A captured location spectrum requires a finalized source archive and third-octave bands."));
    for (const auto& band : bands)
        if (!validLocationBand(band))
            return fail(QStringLiteral("Captured location spectrum bands must be finite and positive."));
    if (!m_locationSpectrum.isEmpty()) {
        if (bands == m_locationSpectrum)
            return true;
        return fail(QStringLiteral("Refusing to change an existing captured location spectrum."));
    }
    QByteArray digest;
    QString error;
    m_locationSpectrum = bands;
    if (!writeEvidence(QDir(m_directory).filePath(LocationSpectrumName), locationSpectrumEvidence(), digest, error)) {
        m_locationSpectrum.clear();
        return fail(error);
    }
    return true;
}

QVector<math::LocationBand> TimeSeriesArchive::locationSpectrum() const
{
    return m_locationSpectrum;
}

bool TimeSeriesArchive::recoverLocationSpectrum()
{
    m_locationSpectrum.clear();
    const auto path = QDir(m_directory).filePath(LocationSpectrumName);
    if (!QFileInfo::exists(path) && !QFileInfo(path).isSymLink())
        return true;
    QJsonObject object;
    QByteArray digest;
    QString error;
    if (!readEvidence(path, object, digest, error))
        return fail(error);
    const auto closureBytes = m_closure ? QJsonDocument(closureObject(*m_closure, m_format, m_recovery, m_startDigest))
                                              .toJson(QJsonDocument::Compact)
                                        : QByteArray{};
    if (!m_closure || object.value("schema") != QJsonValue(1) ||
        object.value("kind") != QJsonValue("captured-location-spectrum") ||
        object.value("measurement") != m_format.measurementId.toString(QUuid::WithoutBraces) ||
        object.value("point") != m_format.measurementPointId.toString(QUuid::WithoutBraces) ||
        object.value("startDigest") != QString::fromLatin1(m_startDigest.toHex()) ||
        object.value("closureDigest") !=
            QString::fromLatin1(QCryptographicHash::hash(closureBytes, QCryptographicHash::Sha256).toHex()) ||
        object.value("sampleRate") != QJsonValue(double(m_format.sampleRate)) ||
        object.value("pascalsPerFullScale") != QJsonValue(m_format.pascalsPerFullScale))
        return fail(QStringLiteral("Captured location spectrum does not match the archive identity."));
    QVector<math::LocationBand> bands;
    for (const auto& value : object.value("bands").toArray()) {
        const auto band = math::LocationBand::fromJson(value.toObject());
        if (!validLocationBand(band))
            return fail(QStringLiteral("Captured location spectrum bands are invalid."));
        bands.append(band);
    }
    if (bands.isEmpty())
        return fail(QStringLiteral("Captured location spectrum has no bands."));
    m_locationSpectrum = bands;
    return true;
}

bool TimeSeriesArchive::reportTimeline(QJsonObject& result, QString& error, quint64 preferredBucketSeconds,
                                       const QTimeZone& timeZone, bool timeZoneCaptured) const
{
    result = {};
    error.clear();
    if (!m_open || !m_closure) {
        error = QStringLiteral("A finalized archive is required for a report timeline.");
        return false;
    }
    const double recordedSeconds = double(m_recovery.nextSample) / m_format.sampleRate;
    const quint64 bucketSeconds =
        std::max<quint64>({10, quint64(std::ceil(recordedSeconds / ReportTimelineMaximumRows)),
                           std::min<quint64>(preferredBucketSeconds, quint64(std::ceil(recordedSeconds / 120)))});
    const quint64 bucketSamples = bucketSeconds * m_format.sampleRate;
    const quint64 bucketMilliseconds = bucketSeconds * 1000;
    // A bucket holds the whole intervals that start in the same bucket of the wall clock, so that its rows begin at
    // multiples of the bucket length. An interval whose clock is uncertain continues from the last trustworthy
    // time; before any, it follows its sample position.
    constexpr quint64 SamplePositionKey = quint64(1) << 62;
    quint64 previousClockKey = 0;
    bool anchored = false;
    qint64 anchorUtcMs = 0;
    quint64 anchorSample = 0;
    const auto keyOf = [&](const math::EnergyInterval& interval) {
        const bool clock = interval.utcStartMs > 0 && !(interval.quality & math::EnergyInterval::ClockUncertain);
        if (clock) {
            anchored = true;
            anchorUtcMs = interval.utcStartMs;
            anchorSample = interval.firstSample;
        }
        if (!anchored)
            return SamplePositionKey | (interval.firstSample / bucketSamples);
        const qint64 utcMs =
            anchorUtcMs + qint64((long double)(interval.firstSample - anchorSample) * 1000 / m_format.sampleRate);
        previousClockKey = std::max(previousClockKey, quint64(std::max<qint64>(0, utcMs)) / bucketMilliseconds);
        return previousClockKey;
    };
    // With a time zone the clock windows of halfHourLeqA() replay alongside: a bucket also ends where a window
    // ends, and carries the window's running LAeq.
    const bool windowed = timeZone.isValid();
    ProfileState profile(false);
    profile.zone = windowed ? timeZone.id() : QByteArray();
    profile.captured = timeZoneCaptured;
    QJsonArray rows;
    quint64 bucket = 0;
    qint64 window = 0;
    TimelineBucket aggregate;
    const auto flush = [&] {
        if (aggregate.count)
            rows.append(aggregate.row(m_format));
    };
    for (quint64 sequence = 0; sequence < m_recovery.chunkCount; ++sequence) {
        TimeSeriesChunk chunk;
        if (!readChunk(QDir(m_directory).filePath(chunkName(sequence)), chunk, error))
            return false;
        for (const auto& interval : chunk.intervals) {
            const auto nextBucket = keyOf(interval);
            // The window start as ProfileState::consume() derives it.
            const qint64 nextWindow = windowed && interval.utcStartMs > 0
                                          ? math::ClockWindow::startUtcMs(interval.utcStartMs, timeZone, 30)
                                          : 0;
            if (aggregate.count && (nextBucket != bucket || (windowed && nextWindow != window))) {
                flush();
                aggregate = {};
            }
            if (!aggregate.count) {
                bucket = nextBucket;
                window = nextWindow;
            }
            aggregate.consume(interval, m_format, interval.firstSample,
                              static_cast<long double>(interval.firstSample) + interval.sampleCount);
            if (windowed) {
                profile.consume({interval}, m_format, timeZone);
                aggregate.windowLeqA = profile.validClockDb(profile.clocks[0], m_format);
            }
        }
    }
    flush();
    result = {
        {"bucketSeconds", double(bucketSeconds)},
        {"method",
         "Whole archived intervals grouped by sample position; energy-weighted Leq, maximum interpolated C peak. Not regulatory assessment windows."},
        {"rows", rows}};
    return true;
}

// Replays the committed chunks for another time zone; profile windows and
// timeline curves are rebuilt together from the same archive state.
bool TimeSeriesArchive::rebuildProfile(const QByteArray& zone, bool captured, QString& error) const
{
    auto profile = std::make_unique<ProfileState>();
    profile->zone = zone;
    profile->captured = captured;
    auto timeline = std::make_unique<TimelineState>();
    const auto timeZone = zone.isEmpty() ? QTimeZone() : QTimeZone(zone);
    TimeSeriesRecovery state;
    for (quint64 sequence = 0; sequence < m_recovery.chunkCount; ++sequence) {
        TimeSeriesChunk chunk;
        if (!readChunk(QDir(m_directory).filePath(chunkName(sequence)), chunk, error))
            return false;
        for (const auto& interval : chunk.intervals) {
            math::TimelineCurveValues curves;
            if (!consumeInterval(interval, m_format, timeZone, state, *profile, curves, error))
                return false;
            timeline->consume(interval, curves, m_format);
        }
    }
    m_profile = std::move(profile);
    m_timeline = std::move(timeline);
    return true;
}

QJsonArray TimeSeriesArchive::liveTimeline(const QTimeZone& timeZone, bool timeZoneCaptured) const
{
    QJsonArray rows;
    const auto zone = timeZone.isValid() ? timeZone.id() : QByteArray();
    QString error;
    if (m_open && m_profile && (m_profile->zone != zone || m_profile->captured != timeZoneCaptured))
        rebuildProfile(zone, timeZoneCaptured, error);
    if (m_timeline)
        for (const auto& entry : m_timeline->buckets)
            rows.append(entry.bucket.row(m_format));
    return rows;
}

bool TimeSeriesArchive::timeline(const QString& directory, double fromSeconds, double toSeconds, int maxBuckets,
                                 QJsonArray& rows, QString& error, const QByteArray& expectedDigest,
                                 const QTimeZone& timeZone, bool timeZoneCaptured)
{
    rows = {};
    error.clear();
    if (!std::isfinite(fromSeconds) || !std::isfinite(toSeconds) || fromSeconds < 0 || toSeconds <= fromSeconds ||
        maxBuckets < 1 || maxBuckets > 720) {
        error = QStringLiteral("Timeline requires finite 0 <= fromSeconds < toSeconds and 1-720 buckets.");
        return false;
    }
    if (!expectedDigest.isEmpty() && expectedDigest.size() != DigestSize) {
        error = QStringLiteral("Expected timeline digest must contain 32 raw SHA-256 bytes.");
        return false;
    }
    const QDir dir(directory);
    if (directory.isEmpty() || !dir.exists()) {
        error = QStringLiteral("The time-series directory does not exist.");
        return false;
    }
    TimeSeriesChunk initial;
    if (!readChunk(dir.filePath(chunkName(0)), initial, error))
        return false;
    TimeSeriesArchive archive(directory, initial.format);
    TimeSeriesRecovery state;
    ProfileState profile;
    profile.zone = timeZone.isValid() ? timeZone.id() : QByteArray();
    profile.captured = timeZoneCaptured;
    QVector<TimelineBucket> buckets(maxBuckets);
    const auto frontier = static_cast<long double>(std::numeric_limits<quint64>::max());
    const long double from =
        std::floor(std::min(frontier, static_cast<long double>(fromSeconds) * initial.format.sampleRate));
    const long double to =
        std::ceil(std::min(frontier, static_cast<long double>(toSeconds) * initial.format.sampleRate));
    const auto bucketLayout = math::TimelineBuckets::forRange(from, to, maxBuckets);
    const auto files = dir.entryInfoList({"*.ofmts"}, QDir::Files | QDir::Hidden, QDir::Name);
    for (const auto& file : files) {
        if (file.isSymLink() || file.fileName() != chunkName(state.chunkCount)) {
            error = QStringLiteral("Unexpected, missing or linked time-series chunk: %1").arg(file.fileName());
            return false;
        }
        TimeSeriesChunk chunk;
        if (state.chunkCount == 0)
            chunk = initial;
        else if (!readChunk(file.absoluteFilePath(), chunk, error))
            return false;
        const auto previous = state.lastDigest.isEmpty() ? QByteArray(DigestSize, '\0') : state.lastDigest;
        if (chunk.sequence != state.chunkCount || chunk.previousDigest != previous ||
            !sameFormat(chunk.format, initial.format)) {
            error = QStringLiteral("Time-series chain, sequence or measurement configuration does not match.");
            return false;
        }
        auto previousEnd = state.nextSample;
        for (const auto& interval : chunk.intervals) {
            math::TimelineCurveValues curves;
            if (!consumeInterval(interval, initial.format, timeZone, state, profile, curves, error))
                return false;
            const long double end = static_cast<long double>(interval.firstSample) + interval.sampleCount;
            const auto start = std::max(from, static_cast<long double>(interval.firstSample));
            const auto finish = std::min(to, end);
            if (start < finish) {
                const auto firstBucket = bucketLayout.index(start);
                int lastBucket = firstBucket;
                for (int index = firstBucket; index < maxBuckets; ++index) {
                    const auto left = std::max(start, bucketLayout.startOf(index));
                    const auto right = std::min(finish, index == maxBuckets - 1 ? to : bucketLayout.endOf(index));
                    if (left >= right)
                        break;
                    buckets[index].consume(interval, initial.format, left, right,
                                           index == firstBucket && interval.firstSample != previousEnd);
                    lastBucket = index;
                }
                if (end <= to)
                    buckets[lastBucket].curves = curves;
            }
            previousEnd = interval.firstSample + interval.sampleCount;
        }
        state.lastDigest = chunk.digest;
        ++state.chunkCount;
    }
    archive.m_recovery = state;
    if (!expectedDigest.isEmpty() && state.lastDigest != expectedDigest) {
        error = QStringLiteral("Time-series archive does not match the frozen evidence digest.");
        return false;
    }
    if (!archive.recoverSourceStart() || !archive.recoverClosure() || !archive.recoverFieldCheck() ||
        !archive.recoverLocationSpectrum()) {
        error = archive.lastError();
        return false;
    }
    if (!archive.m_closure) {
        error = QStringLiteral("A finalized archive is required for a timeline.");
        return false;
    }
    for (const auto& bucket : buckets)
        if (bucket.count)
            rows.append(bucket.row(initial.format));
    return true;
}

QJsonArray TimeSeriesArchive::ClippingScan::occurrences() const
{
    auto result = events;
    if (openValid)
        result.append(QJsonObject{
            {"startSeconds", double(openFirst) / sampleRate},
            {"endSeconds", double(openEnd) / sampleRate},
            {"startFrame", QString::number(openFirst)},
            {"clippedSamples", QString::number(openClipped)},
            {"startUtc", openUtcStartMs > 0 ? QJsonValue(QDateTime::fromMSecsSinceEpoch(openUtcStartMs, QTimeZone::UTC)
                                                             .toString(Qt::ISODateWithMs))
                                            : QJsonValue(QJsonValue::Null)}});
    return result;
}

bool TimeSeriesArchive::clippingEvents(const QString& directory, QJsonArray& events, QString& error)
{
    events = {};
    ClippingScan scan;
    if (!scanClippingEvents(directory, scan, error))
        return false;
    events = scan.occurrences();
    return true;
}

bool TimeSeriesArchive::scanClippingEvents(const QString& directory, ClippingScan& scan, QString& error)
{
    error.clear();
    const QDir dir(directory);
    if (directory.isEmpty() || !dir.exists()) {
        error = QStringLiteral("The time-series directory does not exist.");
        return false;
    }
    const auto close = [&scan]() {
        if (!scan.openValid)
            return;
        scan.events.append(QJsonObject{
            {"startSeconds", double(scan.openFirst) / scan.sampleRate},
            {"endSeconds", double(scan.openEnd) / scan.sampleRate},
            {"startFrame", QString::number(scan.openFirst)},
            {"clippedSamples", QString::number(scan.openClipped)},
            {"startUtc",
             scan.openUtcStartMs > 0
                 ? QJsonValue(
                       QDateTime::fromMSecsSinceEpoch(scan.openUtcStartMs, QTimeZone::UTC).toString(Qt::ISODateWithMs))
                 : QJsonValue(QJsonValue::Null)}});
        scan.openValid = false;
    };
    const auto files = dir.entryInfoList({"*.ofmts"}, QDir::Files | QDir::Hidden, QDir::Name);
    if (files.size() < scan.nextSequence) {
        error = QStringLiteral("Committed time-series chunks disappeared behind the clipping scan.");
        return false;
    }
    for (qsizetype sequence = 0; sequence < files.size(); ++sequence) {
        const auto& file = files.at(sequence);
        if (file.isSymLink() || file.fileName() != chunkName(quint64(sequence))) {
            error = QStringLiteral("Unexpected, missing or linked time-series chunk: %1").arg(file.fileName());
            return false;
        }
        if (sequence < scan.nextSequence)
            continue;
        TimeSeriesChunk chunk;
        if (!readChunk(file.absoluteFilePath(), chunk, error))
            return false;
        scan.sampleRate = chunk.format.sampleRate;
        for (const auto& interval : chunk.intervals) {
            if (!interval.clippedSampleCount)
                continue;
            const auto end = interval.firstSample + interval.sampleCount;
            if (scan.openValid && interval.firstSample <= scan.openEnd + scan.sampleRate) {
                scan.openEnd = end;
                scan.openClipped += interval.clippedSampleCount;
                continue;
            }
            close();
            scan.openValid = true;
            scan.openFirst = interval.firstSample;
            scan.openEnd = end;
            scan.openClipped = interval.clippedSampleCount;
            scan.openUtcStartMs = interval.utcStartMs;
        }
        scan.nextSequence = sequence + 1;
    }
    return true;
}

bool TimeSeriesArchive::readChunkIdentity(const QString& path, TimeSeriesFormat& format, QString& error)
{
    QByteArray payload, digest;
    if (!readChunkPayload(path, payload, digest, error))
        return false;
    QDataStream in(payload);
    configure(in);
    quint16 version = 0;
    TimeSeriesFormat decoded;
    if (!readIdentityHeader(in, version, decoded, error))
        return false;
    if (version > SchemaVersion) {
        error = QStringLiteral("Unsupported time-series ownership schema %1.").arg(version);
        return false;
    }
    format = decoded;
    return true;
}

bool TimeSeriesArchive::readChunk(const QString& path, TimeSeriesChunk& chunk, QString& error)
{
    QByteArray payload, digest;
    if (!readChunkPayload(path, payload, digest, error))
        return false;
    QDataStream in(payload);
    configure(in);
    quint16 version = 0;
    quint32 count = 0;
    TimeSeriesChunk decoded;
    if (!readIdentityHeader(in, version, decoded.format, error))
        return false;
    in >> decoded.sequence;
    decoded.previousDigest.resize(DigestSize);
    in.readRawData(decoded.previousDigest.data(), DigestSize);
    in >> count;
    if (version != SchemaVersion) {
        error = QStringLiteral("Unsupported time-series schema %1; this build requires schema %2.")
                    .arg(version)
                    .arg(SchemaVersion);
        return false;
    }
    if (count == 0 || count > MaximumIntervalsPerChunk || payload.size() != HeaderSize + IntervalSize * count) {
        error = QStringLiteral("Time-series chunk format, interval count or size is invalid.");
        return false;
    }
    decoded.schemaVersion = version;
    decoded.intervals.reserve(count);
    for (quint32 index = 0; index < count; ++index) {
        math::EnergyInterval interval;
        in >> interval.firstSample >> interval.sampleCount >> interval.invalidSampleCount >>
            interval.clippedSampleCount >> interval.sumSquaredFullScale >> interval.peakFullScale >>
            interval.utcStartMs >> interval.monotonicStartNs >> interval.quality;
        quint32 flags = 0;
        in >> flags >> interval.zFastSquaredFullScale >> interval.zSlowSquaredFullScale >>
            interval.zFastMaximumSquaredFullScale >> interval.zSlowMaximumSquaredFullScale;
        if (flags > 1) {
            error = QStringLiteral("Unsupported Z time-response flags.");
            return false;
        }
        interval.zTimeResponseAvailable = flags == 1;
        for (auto* weighted : {&interval.a, &interval.c}) {
            in >> flags >> weighted->sumSquaredFullScale >> weighted->peakFullScale >> weighted->fastSquaredFullScale >>
                weighted->slowSquaredFullScale >> weighted->fastMaximumSquaredFullScale >>
                weighted->slowMaximumSquaredFullScale >> weighted->interpolatedPeakFullScale;
            if (flags > 3) {
                error = QStringLiteral("Unsupported A/C interval flags.");
                return false;
            }
            weighted->available = (flags & 1U) != 0;
            weighted->interpolatedPeakAvailable = (flags & 2U) != 0;
        }
        in >> flags;
        if (flags > 1) {
            error = QStringLiteral("Unsupported dosimeter flags.");
            return false;
        }
        interval.doseAvailable = flags == 1;
        for (auto& dose : interval.dosePercent)
            in >> dose;
        decoded.intervals.append(interval);
    }
    if (in.status() != QDataStream::Ok || !in.atEnd()) {
        error = QStringLiteral("Time-series chunk is truncated or contains trailing data.");
        return false;
    }
    TimeSeriesRecovery validation;
    validation.nextSample = decoded.intervals.first().firstSample;
    // The predecessor's end is checked by archive recovery, not an isolated chunk read.
    if (!advance(decoded.intervals, validation, error, true))
        return false;
    decoded.digest = digest;
    chunk = std::move(decoded);
    return true;
}

QJsonObject TimeSeriesArchive::levelMetrics(bool requireClosure) const
{
    const auto count = m_recovery.nextSample - m_recovery.missingSamples;
    const bool complete =
        count && !m_recovery.missingSamples && !m_recovery.invalidSamples && (!requireClosure || inputComplete());
    const auto level = [&](double squared, bool valid) -> QJsonValue {
        if (!valid)
            return QJsonValue::Null;
        const auto db = math::EnergyAccumulator::levelFromMeanSquare(squared, m_format.pascalsPerFullScale);
        return std::isfinite(db)                                ? QJsonValue(db)
               : db == -std::numeric_limits<double>::infinity() ? QJsonValue("-inf")
                                                                : QJsonValue(QJsonValue::Null);
    };
    QJsonObject result{{"leqZDb", level(count ? m_recovery.sumSquaredFullScale / double(count) : 0, complete)},
                       {"sampledPeakZDb", level(m_recovery.peakFullScale * m_recovery.peakFullScale, complete)}};
    for (const auto& entry : {std::pair<QString, const WeightedRecovery&>{"A", m_recovery.a}, {"C", m_recovery.c}}) {
        const auto& weighted = entry.second;
        const bool valid = complete && weighted.complete && weighted.sampleCount == count;
        result["weighted" + entry.first + "Available"] = valid;
        result["weighted" + entry.first + "Samples"] = QString::number(weighted.sampleCount);
        result["leq" + entry.first + "Db"] = level(count ? weighted.sumSquaredFullScale / double(count) : 0, valid);
        result["sampledPeak" + entry.first + "Db"] = level(weighted.peakFullScale * weighted.peakFullScale, valid);
        if (entry.first == "C") {
            result["lcpeakSampledEstimateDb"] = level(weighted.peakFullScale * weighted.peakFullScale, valid);
            result["lcpeakInterpolatedEstimateDb"] =
                level(weighted.interpolatedPeakFullScale * weighted.interpolatedPeakFullScale,
                      valid && weighted.interpolatedPeakAvailable);
            result["lcpeakPeakEstimateMethod"] = weighted.interpolatedPeakAvailable
                                                     ? QStringLiteral("parabolic-interpolation")
                                                     : QStringLiteral("sampled-only");
            // The time of the interval that holds the maximum; the estimate itself is attributed to
            // that interval's decision sample.
            const bool peakTimeValid =
                valid && weighted.interpolatedPeakAvailable && weighted.interpolatedPeakUtcMs > 0;
            result["lcpeakPeakSample"] = peakTimeValid ? QJsonValue(QString::number(weighted.interpolatedPeakSample))
                                                       : QJsonValue(QJsonValue::Null);
            result["lcpeakPeakUtc"] =
                peakTimeValid
                    ? QJsonValue(QDateTime::fromMSecsSinceEpoch(weighted.interpolatedPeakUtcMs, QTimeZone::UTC)
                                     .toString(Qt::ISODateWithMs))
                    : QJsonValue(QJsonValue::Null);
        }
        const auto maximumUtc = [&](qint64 ms) -> QJsonValue {
            return valid && ms > 0
                       ? QJsonValue(QDateTime::fromMSecsSinceEpoch(ms, QTimeZone::UTC).toString(Qt::ISODateWithMs))
                       : QJsonValue(QJsonValue::Null);
        };
        result["fastMaximum" + entry.first + "Utc"] = maximumUtc(weighted.fastMaximumUtcMs);
        result["slowMaximum" + entry.first + "Utc"] = maximumUtc(weighted.slowMaximumUtcMs);
        result["fast" + entry.first + "Db"] = level(weighted.fastSquaredFullScale, valid);
        result["slow" + entry.first + "Db"] = level(weighted.slowSquaredFullScale, valid);
        result["fastMaximum" + entry.first + "Db"] = level(weighted.fastMaximumSquaredFullScale, valid);
        result["slowMaximum" + entry.first + "Db"] = level(weighted.slowMaximumSquaredFullScale, valid);
    }
    QJsonObject doses;
    for (std::size_t i = 0; i < math::occupationalDoseCount; ++i)
        doses[QLatin1StringView(math::occupationalDoses[i].id)] =
            complete && m_recovery.a.complete && m_recovery.doseComplete ? QJsonValue(m_recovery.dosePercent[i])
                                                                         : QJsonValue(QJsonValue::Null);
    result["noiseDosePercent"] = doses;
    return result;
}

bool TimeSeriesArchive::profileLevels(const QTimeZone& timeZone, QJsonObject& result, QString& error,
                                      bool timeZoneCaptured) const
{
    result = {};
    error.clear();
    if (!m_open) {
        error = QStringLiteral("An open archive is required for profile levels.");
        return false;
    }
    // An unknown zone invalidates clock metrics, not sample-based rolling metrics.
    const auto zone = timeZone.isValid() ? timeZone.id() : QByteArray();
    if ((!m_profile || m_profile->zone != zone || m_profile->captured != timeZoneCaptured) &&
        !rebuildProfile(zone, timeZoneCaptured, error))
        return false;
    auto& profile = *m_profile;
    const bool terminalValid = !m_closure || inputComplete();
    const auto utc = [](qint64 ms) -> QJsonValue {
        return ms > 0 ? QJsonValue(QDateTime::fromMSecsSinceEpoch(ms, QTimeZone::UTC).toString(Qt::ISODateWithMs))
                      : QJsonValue(QJsonValue::Null);
    };
    for (size_t curve = 0; curve < profile.clocks.size(); ++curve) {
        const auto& clock = profile.clocks[curve];
        const auto clockLevel =
            terminalValid ? profile.clockDb(clock, m_format) : std::numeric_limits<double>::quiet_NaN();
        const bool valid = clock.valid() && !std::isnan(clockLevel);
        const auto validLevel = valid ? clockLevel : std::numeric_limits<double>::quiet_NaN();
        const bool complete = profile.clockComplete(clock, m_format);
        auto maximumClock = profile.maximumClock[curve];
        auto maximumClockComplete = profile.maximumClockComplete[curve];
        auto maximumComplete = profile.maximumCompleteClock[curve];
        auto latestComplete = profile.latestCompleteClock[curve];
        auto maximumWindow = profile.maximumClockWindow[curve];
        auto maximumCompleteWindow = profile.maximumCompleteClockWindow[curve];
        if (!std::isnan(validLevel) && (std::isnan(maximumClock) || validLevel > maximumClock)) {
            maximumClock = validLevel;
            maximumClockComplete = complete;
            maximumWindow = {clock.start(), clock.firstFrame(), clock.endFrame(), validLevel};
        }
        if (complete && !std::isnan(validLevel)) {
            if (std::isnan(maximumComplete) || validLevel > maximumComplete)
                maximumCompleteWindow = {clock.start(), clock.firstFrame(), clock.endFrame(), validLevel};
            ProfileState::maximize(maximumComplete, validLevel);
            latestComplete = {clock.start(), clock.firstFrame(), clock.endFrame(), validLevel};
        }
        const auto currentLowerBound = terminalValid && clock.samples() ? profile.lowerBoundDb(clock, m_format)
                                                                        : std::numeric_limits<double>::quiet_NaN();
        auto maximumLowerBound = profile.maximumLowerBoundClock[curve];
        ProfileState::maximize(maximumLowerBound, currentLowerBound);
        const auto remainingMs = clock.observedEndUtcMs() && clock.endUtcMs()
                                     ? std::max<qint64>(0, clock.endUtcMs() - clock.observedEndUtcMs())
                                     : qint64(-1);
        result[curve ? "clock30mC" : "clock30mA"] = QJsonObject{
            {"currentDb", levelValue(clockLevel)},
            {"maximumDb", levelValue(maximumClock)},
            {"maximumObservedDb", levelValue(maximumClock)},
            {"maximumCompleteDb", levelValue(maximumComplete)},
            {"maximumStartUtc", utc(maximumWindow.start)},
            {"maximumEndUtc", utc(maximumWindow.start ? maximumWindow.start + 1800000 : 0)},
            {"maximumCompleteStartUtc", utc(maximumCompleteWindow.start)},
            {"maximumCompleteEndUtc", utc(maximumCompleteWindow.start ? maximumCompleteWindow.start + 1800000 : 0)},
            {"latestCompleteDb", levelValue(latestComplete.db)},
            {"latestCompleteStartUtc", utc(latestComplete.start)},
            {"latestCompleteEndUtc", utc(latestComplete.start ? latestComplete.start + 1800000 : 0)},
            {"latestCompleteStartFrame", std::isnan(latestComplete.db)
                                             ? QJsonValue(QJsonValue::Null)
                                             : QJsonValue(QString::number(latestComplete.firstFrame))},
            {"latestCompleteEndFrame", std::isnan(latestComplete.db)
                                           ? QJsonValue(QJsonValue::Null)
                                           : QJsonValue(QString::number(latestComplete.endFrame))},
            {"currentStartUtc", utc(clock.start())},
            {"currentEndUtc", utc(clock.endUtcMs())},
            {"currentObservedSeconds", double(clock.samples()) / m_format.sampleRate},
            {"currentRemainingSeconds",
             remainingMs < 0 ? QJsonValue(QJsonValue::Null) : QJsonValue(double(remainingMs) / 1000.0)},
            {"currentLowerBoundDb", levelValue(currentLowerBound)},
            {"maximumLowerBoundDb", levelValue(maximumLowerBound)},
            {"complete", complete},
            {"valid", valid},
            {"currentBasis", std::isnan(clockLevel) ? "unavailable"
                             : !valid               ? "invalid-input"
                             : complete             ? "full-clock-block"
                                                    : "observed-only"},
            {"maximumBasis", std::isnan(maximumClock) ? "unavailable"
                             : maximumClockComplete   ? "full-clock-block"
                                                      : "observed-only"}};
    }
    // The input clock against the UTC clock: positive when the input delivers more samples than
    // nominal per second of UTC. Short runs are too imprecise to state a rate.
    {
        constexpr double minimumSeconds = 300;
        QJsonObject inputClock{{"available", false}};
        const double sampleSeconds = profile.longestRun.sampleSeconds(m_format.sampleRate);
        const double utcSeconds = profile.longestRun.utcSeconds();
        if (sampleSeconds >= minimumSeconds && utcSeconds > 0) {
            const double ratio = sampleSeconds / utcSeconds;
            inputClock = QJsonObject{{"available", true},
                                     {"driftPpm", (ratio - 1.0) * 1e6},
                                     {"effectiveSampleRate", ratio * m_format.sampleRate},
                                     {"spanSeconds", utcSeconds},
                                     {"utcFromHostClock", profile.hostMappedUtc}};
        }
        result["inputClock"] = inputClock;
    }
    if (profile.rolling) {
        const auto meanSquareDb = [&](double meanSquare) {
            return std::isnan(meanSquare)
                       ? meanSquare
                       : math::EnergyAccumulator::levelFromMeanSquare(meanSquare, m_format.pascalsPerFullScale);
        };
        for (const auto& window : profile.rolling->windows()) {
            const bool valid = terminalValid && window.valid();
            const auto current = valid ? meanSquareDb(window.meanSquare()) : std::numeric_limits<double>::quiet_NaN();
            const bool startup = m_recovery.nextSample < quint64(m_format.sampleRate) * window.seconds;
            const auto maximumObserved = meanSquareDb(window.maximumObserved);
            const auto maximumFull = meanSquareDb(window.maximumFull);
            const auto maximum = startup ? maximumObserved : maximumFull;
            result[QStringLiteral("rolling%1m%2").arg(window.seconds / 60).arg(window.c ? "C" : "A")] = QJsonObject{
                {"currentDb", levelValue(current)},
                {"maximumDb", levelValue(maximum)},
                {"maximumObservedDb", levelValue(maximumObserved)},
                {"maximumFullDb", levelValue(maximumFull)},
                {"maximumStartUtc", utc(startup ? window.maximumObservedStartUtcMs : window.maximumFullStartUtcMs)},
                {"maximumEndUtc", utc(startup ? window.maximumObservedEndUtcMs : window.maximumFullEndUtcMs)},
                {"observedSeconds", double(window.samples) / m_format.sampleRate},
                {"fullWindow", window.full},
                {"valid", valid},
                {"exactWindow", window.exact},
                {"currentBasis", !valid         ? "unavailable"
                                 : !window.full ? "observed-only"
                                 : window.exact ? "full-window"
                                                : "enclosing-window"},
                {"maximumBasis", std::isnan(maximum)       ? "unavailable"
                                 : startup                 ? "observed-only"
                                 : window.maximumFullExact ? "full-window"
                                                           : "enclosing-full-window"},
                {"maximumFullWindowExact",
                 std::isnan(window.maximumFull) ? QJsonValue(QJsonValue::Null) : QJsonValue(window.maximumFullExact)}};
        }
    }
    // The running clock windows forecast their end level with the recent minute,
    // like the live Leq raster.
    for (const auto* key : {"A", "C"}) {
        auto clock = result.value(QStringLiteral("clock30m") + key).toObject();
        clock["recentDb"] = result.value(QStringLiteral("rolling1m") + key).toObject().value("currentDb");
        result[QStringLiteral("clock30m") + key] = clock;
    }
    result["timeResolutionSeconds"] = profile.resolution;
    result["windowMethod"] = "conservative-enclosing-intervals";
    result["maximumSampling"] = "committed-interval-ends";
    result["timeZoneCaptured"] = timeZoneCaptured;
    result["utcProvenance"] = profile.hostMappedUtc ? "host-clock-mapped-system-utc" : "input-utc";
    return true;
}

bool TimeSeriesArchive::halfHourLeqA(const QTimeZone& timeZone, QJsonArray& windows, QString& error,
                                     bool timeZoneCaptured) const
{
    windows = {};
    error.clear();
    if (!m_open || !timeZone.isValid()) {
        error = QStringLiteral("An open archive and valid local time zone are required for half-hour Leq.");
        return false;
    }

    ProfileState profile(false);
    profile.zone = timeZone.id();
    profile.captured = timeZoneCaptured;
    QJsonArray decoded;
    const quint64 expectedSamples = quint64(m_format.sampleRate) * 1800;
    const auto appendWindow = [&](const ProfileState::Clock& window, const ProfileState::Clock& windowC) {
        if (window.start() <= 0 || !window.samples())
            return;
        const auto startUtc = QDateTime::fromMSecsSinceEpoch(window.start(), QTimeZone::UTC);
        const auto endUtc = startUtc.addSecs(1800);
        const auto startLocal = startUtc.toTimeZone(timeZone);
        const auto endLocal = endUtc.toTimeZone(timeZone);
        const auto value = profile.clockDb(window, m_format);
        const auto valueC = profile.clockDb(windowC, m_format);
        const bool complete = profile.clockComplete(window, m_format) && !std::isnan(value);
        const bool completeC = profile.clockComplete(windowC, m_format) && !std::isnan(valueC);
        // The C peak of the window's intervals, with the start of the interval that holds it.
        const bool peak = windowC.peakAvailable() && windowC.valid();
        const auto peakDb = peak ? math::EnergyAccumulator::levelFromMeanSquare(
                                       windowC.peakFullScale() * windowC.peakFullScale(), m_format.pascalsPerFullScale)
                                 : std::numeric_limits<double>::quiet_NaN();
        decoded.append(QJsonObject{
            {"startUtc", startUtc.toString(Qt::ISODateWithMs)},
            {"endUtc", endUtc.toString(Qt::ISODateWithMs)},
            {"startLocal", startLocal.toString(QStringLiteral("yyyy-MM-dd HH:mm t"))},
            {"endLocal", endLocal.toString(QStringLiteral("yyyy-MM-dd HH:mm t"))},
            {"timeZone", QString::fromUtf8(timeZone.id())},
            {"timeZoneCaptured", timeZoneCaptured},
            {"durationSeconds", 1800},
            {"recordedSamples", QString::number(window.samples())},
            {"expectedSamples", QString::number(expectedSamples)},
            {"firstSample", QString::number(window.firstFrame())},
            {"endSample", QString::number(window.endFrame())},
            {"invalidSamples", QString::number(window.invalidSamples())},
            {"clippedSamples", QString::number(window.clippedSamples())},
            {"qualityFlags", static_cast<qint64>(window.quality())},
            {"complete", complete},
            {"leqADb", complete ? levelValue(value) : QJsonValue(QJsonValue::Null)},
            // A partial window's level over its observed time; it never counts as a completed window.
            {"observedLeqADb", window.valid() ? levelValue(value) : QJsonValue(QJsonValue::Null)},
            {"completeC", completeC},
            {"leqCDb", completeC ? levelValue(valueC) : QJsonValue(QJsonValue::Null)},
            {"observedLeqCDb", windowC.valid() ? levelValue(valueC) : QJsonValue(QJsonValue::Null)},
            {"lcpeakDb", peak ? levelValue(peakDb) : QJsonValue(QJsonValue::Null)},
            {"lcpeakUtc",
             peak && windowC.peakUtcMs() > 0
                 ? QJsonValue(
                       QDateTime::fromMSecsSinceEpoch(windowC.peakUtcMs(), QTimeZone::UTC).toString(Qt::ISODateWithMs))
                 : QJsonValue(QJsonValue::Null)}});
    };
    for (quint64 sequence = 0; sequence < m_recovery.chunkCount; ++sequence) {
        TimeSeriesChunk chunk;
        if (!readChunk(QDir(m_directory).filePath(chunkName(sequence)), chunk, error))
            return false;
        profile.consume(chunk.intervals, m_format, timeZone, appendWindow);
    }
    appendWindow(profile.clocks[0], profile.clocks[1]);
    windows = std::move(decoded);
    return true;
}

} // namespace storage
