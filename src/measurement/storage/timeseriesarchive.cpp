#include "timeseriesarchive.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QSaveFile>
#include <cmath>
#include <limits>

namespace soundlevel {
namespace {

constexpr quint16 SchemaVersion = 2;
constexpr qsizetype HeaderSize = 98;
constexpr qsizetype LegacyIntervalSize = 68;
constexpr qsizetype IntervalSize = 104;
constexpr qsizetype DigestSize = 32;
constexpr char Magic[] = "OFMSLTS";
constexpr quint32 KnownQuality = EnergyInterval::GapBefore | EnergyInterval::ClockUncertain |
                                 EnergyInterval::DeviceDiscontinuity;

void configure(QDataStream &stream)
{
    stream.setVersion(QDataStream::Qt_6_8);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream.setFloatingPointPrecision(QDataStream::DoublePrecision);
}

bool validFormat(const TimeSeriesFormat &format)
{
    return !format.sessionId.isNull() && !format.sessionPointId.isNull() &&
           format.sampleRate > 0 && std::isfinite(format.pascalsPerFullScale) &&
           format.pascalsPerFullScale > 0;
}

bool sameFormat(const TimeSeriesFormat &a, const TimeSeriesFormat &b)
{
    return a.sessionId == b.sessionId && a.sessionPointId == b.sessionPointId &&
           a.sampleRate == b.sampleRate && a.pascalsPerFullScale == b.pascalsPerFullScale;
}

QString chunkName(quint64 sequence)
{
    return QString("%1.ofmts").arg(sequence, 20, 10, QLatin1Char('0'));
}

bool validTimeResponse(const EnergyInterval &interval)
{
    const double maximum = static_cast<double>(std::numeric_limits<float>::max()) *
                           std::numeric_limits<float>::max();
    for (const auto value : {interval.zFastSquaredFullScale, interval.zSlowSquaredFullScale,
                             interval.zFastMaximumSquaredFullScale, interval.zSlowMaximumSquaredFullScale}) {
        if (!std::isfinite(value) || value < 0 || value > maximum ||
            (!interval.zTimeResponseAvailable && value != 0))
            return false;
    }
    return !interval.zTimeResponseAvailable ||
           (interval.invalidSampleCount == 0 &&
            !(interval.quality & (EnergyInterval::GapBefore | EnergyInterval::DeviceDiscontinuity)) &&
            interval.zFastSquaredFullScale <= interval.zFastMaximumSquaredFullScale &&
            interval.zSlowSquaredFullScale <= interval.zSlowMaximumSquaredFullScale);
}

bool advance(const QVector<EnergyInterval> &intervals, TimeSeriesRecovery &state, QString &error,
             bool isolatedChunk = false)
{
    bool first = true;
    for (const auto &interval : intervals) {
        const auto maximum = std::numeric_limits<quint64>::max();
        if (interval.sampleCount == 0 || interval.sampleCount > maximum - interval.firstSample ||
            interval.firstSample < state.nextSample ||
            interval.invalidSampleCount > interval.sampleCount ||
            interval.clippedSampleCount > interval.sampleCount - interval.invalidSampleCount ||
            !std::isfinite(interval.sumSquaredFullScale) || interval.sumSquaredFullScale < 0 ||
            !std::isfinite(interval.peakFullScale) || interval.peakFullScale < 0 ||
            interval.peakFullScale > std::numeric_limits<float>::max() ||
            ((interval.peakFullScale >= 1) != (interval.clippedSampleCount != 0)) ||
            interval.monotonicStartNs < 0 || (interval.quality & ~KnownQuality) != 0) {
            error = QStringLiteral("Invalid time-series interval, sample range, counters, energy or quality flags.");
            return false;
        }
        if (!validTimeResponse(interval)) {
            error = QStringLiteral("Invalid, unavailable or discontinuous Z time-response values.");
            return false;
        }
        const auto missing = interval.firstSample - state.nextSample;
        if (!(first && isolatedChunk) &&
            (missing != 0) != ((interval.quality & EnergyInterval::GapBefore) != 0)) {
            error = QStringLiteral("Sample gaps must be explicitly flagged, and gap flags must identify missing samples.");
            return false;
        }
        if (missing != 0 || interval.invalidSampleCount != 0 ||
            (interval.quality & (EnergyInterval::GapBefore | EnergyInterval::DeviceDiscontinuity)))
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
        if (!std::isfinite(peakSquared) ||
            peakSquared > interval.sumSquaredFullScale * (1.0 + 1e-12) ||
            (finiteSamples > 0 && interval.sumSquaredFullScale / static_cast<double>(finiteSamples) >
             peakSquared * (1.0 + 1e-12))) {
            error = QStringLiteral("Energy and peak are inconsistent.");
            return false;
        }
        if (missing > maximum - state.missingSamples ||
            ((interval.quality & (EnergyInterval::ClockUncertain | EnergyInterval::DeviceDiscontinuity)) &&
             state.uncertainIntervals == maximum)) {
            error = QStringLiteral("Time-series quality counters overflow.");
            return false;
        }
        state.missingSamples += missing;
        if (interval.quality & (EnergyInterval::ClockUncertain | EnergyInterval::DeviceDiscontinuity))
            ++state.uncertainIntervals;
        state.nextSample = interval.firstSample + interval.sampleCount;
        first = false;
    }
    return true;
}

QByteArray encode(const TimeSeriesFormat &format, const TimeSeriesRecovery &state,
                  const QVector<EnergyInterval> &intervals)
{
    QByteArray bytes;
    QDataStream out(&bytes, QIODevice::WriteOnly);
    configure(out);
    out.writeRawData(Magic, 8);
    out << SchemaVersion << format.sampleRate << format.pascalsPerFullScale;
    out.writeRawData(format.sessionId.toRfc4122().constData(), 16);
    out.writeRawData(format.sessionPointId.toRfc4122().constData(), 16);
    out << state.chunkCount;
    const auto previous = state.lastDigest.isEmpty() ? QByteArray(DigestSize, '\0') : state.lastDigest;
    out.writeRawData(previous.constData(), DigestSize);
    out << static_cast<quint32>(intervals.size());
    for (const auto &interval : intervals) {
        out << interval.firstSample << interval.sampleCount << interval.invalidSampleCount
            << interval.clippedSampleCount << interval.sumSquaredFullScale << interval.peakFullScale
            << interval.utcStartMs << interval.monotonicStartNs << interval.quality;
        out << quint32(interval.zTimeResponseAvailable ? 1 : 0)
            << interval.zFastSquaredFullScale << interval.zSlowSquaredFullScale
            << interval.zFastMaximumSquaredFullScale << interval.zSlowMaximumSquaredFullScale;
    }
    if (out.status() != QDataStream::Ok)
        return {};
    return bytes;
}

} // namespace

TimeSeriesArchive::TimeSeriesArchive(const QString &directory, const TimeSeriesFormat &format)
    : m_directory(directory), m_format(format)
{
}

TimeSeriesArchive::~TimeSeriesArchive() = default;

QString TimeSeriesArchive::lastError() const { return m_lastError; }
bool TimeSeriesArchive::isOpen() const { return m_open; }
TimeSeriesFormat TimeSeriesArchive::format() const { return m_format; }
TimeSeriesRecovery TimeSeriesArchive::recovery() const { return m_recovery; }

bool TimeSeriesArchive::fail(const QString &message)
{
    m_lastError = message;
    qWarning().noquote() << "Sound-level archive:" << message;
    return false;
}

bool TimeSeriesArchive::open()
{
    m_lastError.clear();
    if (m_open)
        return true;
    if (m_directory.isEmpty() || !validFormat(m_format))
        return fail(QStringLiteral("A directory and valid session, point, sample rate and pressure scaling are required."));
    if (!QDir().mkpath(m_directory))
        return fail(QStringLiteral("Cannot create the time-series directory."));
    m_lock = std::make_unique<QLockFile>(QDir(m_directory).filePath(".writer.lock"));
    m_lock->setStaleLockTime(0);
    if (!m_lock->tryLock())
        return fail(QStringLiteral("The time-series archive is locked by another writer or its lock cannot be created."));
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
    const QDir directory(m_directory);
    const auto files = directory.entryInfoList({"*.ofmts"}, QDir::Files | QDir::Hidden, QDir::Name);
    for (const auto &file : files) {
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
        if (!advance(chunk.intervals, state, error))
            return fail(error);
        state.lastDigest = chunk.digest;
        ++state.chunkCount;
    }
    m_recovery = state;
    return true;
}

bool TimeSeriesArchive::append(const QVector<EnergyInterval> &intervals)
{
    m_lastError.clear();
    if (!m_open)
        return fail(QStringLiteral("Open the time-series archive before appending."));
    if (intervals.isEmpty() || intervals.size() > MaximumIntervalsPerChunk ||
        m_recovery.chunkCount == std::numeric_limits<quint64>::max())
        return fail(QStringLiteral("A chunk must contain 1-65536 intervals and its sequence must not overflow."));
    auto next = m_recovery;
    QString error;
    if (!advance(intervals, next, error))
        return fail(error);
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
    return true;
}

bool TimeSeriesArchive::readChunk(const QString &path, TimeSeriesChunk &chunk, QString &error)
{
    error.clear();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        error = QStringLiteral("Cannot read time-series chunk: %1").arg(file.errorString());
        return false;
    }
    if (file.size() < HeaderSize + LegacyIntervalSize + DigestSize ||
        file.size() > HeaderSize + IntervalSize * MaximumIntervalsPerChunk + DigestSize) {
        error = QStringLiteral("Time-series chunk has an invalid or unsupported size.");
        return false;
    }
    const auto bytes = file.read(HeaderSize + IntervalSize * MaximumIntervalsPerChunk + DigestSize + 1);
    if (file.error() != QFileDevice::NoError || bytes.size() != file.size()) {
        error = QStringLiteral("Cannot finish reading time-series chunk: %1").arg(file.errorString());
        return false;
    }
    const auto payload = bytes.first(bytes.size() - DigestSize);
    const auto digest = bytes.last(DigestSize);
    if (QCryptographicHash::hash(payload, QCryptographicHash::Sha256) != digest) {
        error = QStringLiteral("Time-series chunk checksum does not match.");
        return false;
    }
    QDataStream in(payload);
    configure(in);
    char magic[8], session[16], point[16];
    quint16 version = 0;
    quint32 count = 0;
    TimeSeriesChunk decoded;
    in.readRawData(magic, 8);
    in >> version >> decoded.format.sampleRate >> decoded.format.pascalsPerFullScale;
    in.readRawData(session, 16);
    in.readRawData(point, 16);
    decoded.format.sessionId = QUuid::fromRfc4122(QByteArray(session, 16));
    decoded.format.sessionPointId = QUuid::fromRfc4122(QByteArray(point, 16));
    in >> decoded.sequence;
    decoded.previousDigest.resize(DigestSize);
    in.readRawData(decoded.previousDigest.data(), DigestSize);
    in >> count;
    const auto intervalSize = version == 1 ? LegacyIntervalSize : IntervalSize;
    if (QByteArray(magic, 8) != QByteArray(Magic, 8) || (version != 1 && version != SchemaVersion) ||
        !validFormat(decoded.format) || count == 0 || count > MaximumIntervalsPerChunk ||
        payload.size() != HeaderSize + intervalSize * count) {
        error = QStringLiteral("Time-series chunk header, schema, format or interval count is invalid.");
        return false;
    }
    decoded.schemaVersion = version;
    decoded.intervals.reserve(count);
    for (quint32 index = 0; index < count; ++index) {
        EnergyInterval interval;
        in >> interval.firstSample >> interval.sampleCount >> interval.invalidSampleCount
           >> interval.clippedSampleCount >> interval.sumSquaredFullScale >> interval.peakFullScale
           >> interval.utcStartMs >> interval.monotonicStartNs >> interval.quality;
        if (version >= 2) {
            quint32 flags = 0;
            in >> flags >> interval.zFastSquaredFullScale >> interval.zSlowSquaredFullScale
               >> interval.zFastMaximumSquaredFullScale >> interval.zSlowMaximumSquaredFullScale;
            if (flags > 1) {
                error = QStringLiteral("Unsupported Z time-response flags.");
                return false;
            }
            interval.zTimeResponseAvailable = flags == 1;
        }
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

} // namespace soundlevel
