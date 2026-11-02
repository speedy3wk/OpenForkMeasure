#include "timeseriesarchive.h"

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
constexpr qsizetype MaximumClosureBytes = 1024 * 1024;
const QString ClosureName = QStringLiteral("source-closure.ofmsc");
const QString StartName = QStringLiteral("source-start.ofmss");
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
            interval.invalidSampleCount > maximum - state.invalidSamples ||
            ((interval.quality & (EnergyInterval::ClockUncertain | EnergyInterval::DeviceDiscontinuity)) &&
             state.uncertainIntervals == maximum)) {
            error = QStringLiteral("Time-series quality counters overflow.");
            return false;
        }
        state.missingSamples += missing;
        state.invalidSamples += interval.invalidSampleCount;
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

bool validClosure(const SourceArchiveClosure &closure, const TimeSeriesRecovery &state)
{
    const auto reason = static_cast<int>(closure.reason);
    if (closure.sourceId.isNull() || closure.sourceSnapshot.isEmpty() ||
        closure.channelCount == 0 || closure.channel >= closure.channelCount ||
        reason < 1 || reason > 4 || closure.observedFrames < state.nextSample ||
        (!closure.counterOverflow && closure.droppedFrames > closure.observedFrames) ||
        (!closure.counterOverflow && closure.droppedFrames != 0 && closure.rejectedBlocks == 0))
        return false;
    const auto missing = state.missingSamples + (closure.observedFrames - state.nextSample);
    return closure.counterOverflow ? closure.droppedFrames >= missing : closure.droppedFrames == missing;
}

QJsonObject sourceObject(const SourceArchiveStart &source, const TimeSeriesFormat &format)
{
    return {{"schema", 1}, {"session", format.sessionId.toString(QUuid::WithoutBraces)},
            {"point", format.sessionPointId.toString(QUuid::WithoutBraces)},
            {"sampleRate", double(format.sampleRate)}, {"pascalsPerFullScale", format.pascalsPerFullScale},
            {"source", source.sourceId.toString(QUuid::WithoutBraces)},
            {"sourceSnapshot", source.sourceSnapshot},
            {"channels", double(source.channelCount)}, {"channel", double(source.channel)}};
}

bool validSource(const SourceArchiveStart &source)
{
    return !source.sourceId.isNull() && !source.sourceSnapshot.isEmpty() &&
           source.channelCount > 0 && source.channel < source.channelCount;
}

bool decodeSource(const QJsonObject &object, SourceArchiveStart &source)
{
    source.sourceId = QUuid(object.value("source").toString());
    source.sourceSnapshot = object.value("sourceSnapshot").toObject();
    const auto channels = object.value("channels").toDouble(-1);
    const auto channel = object.value("channel").toDouble(-1);
    if (channels < 1 || channels > std::numeric_limits<quint32>::max() ||
        channel < 0 || channel >= channels || std::floor(channels) != channels || std::floor(channel) != channel)
        return false;
    source.channelCount = static_cast<quint32>(channels);
    source.channel = static_cast<quint32>(channel);
    return validSource(source);
}

bool writeEvidence(const QString &path, const QJsonObject &object, QByteArray &digest, QString &error)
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

bool readEvidence(const QString &path, QJsonObject &object, QByteArray &digest, QString &error)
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
    if (file.error() != QFileDevice::NoError || bytes.size() != file.size() ||
        bytes.size() > MaximumClosureBytes || bytes.size() <= DigestSize) {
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

QJsonObject closureObject(const SourceArchiveClosure &closure, const TimeSeriesFormat &format,
                          const TimeSeriesRecovery &state, const QByteArray &startDigest)
{
    // Decimal strings preserve all 64-bit counters; JSON numbers cannot.
    QJsonObject object{{"schema", startDigest.isEmpty() ? 1 : 2},
            {"session", format.sessionId.toString(QUuid::WithoutBraces)},
            {"point", format.sessionPointId.toString(QUuid::WithoutBraces)},
            {"sampleRate", double(format.sampleRate)}, {"pascalsPerFullScale", format.pascalsPerFullScale},
            {"chunks", QString::number(state.chunkCount)}, {"nextSample", QString::number(state.nextSample)},
            {"lastDigest", QString::fromLatin1(state.lastDigest.toHex())},
            {"missingSamples", QString::number(state.missingSamples)},
            {"invalidSamples", QString::number(state.invalidSamples)},
            {"source", closure.sourceId.toString(QUuid::WithoutBraces)},
            {"sourceSnapshot", closure.sourceSnapshot},
            {"channels", double(closure.channelCount)}, {"channel", double(closure.channel)},
            {"reason", static_cast<int>(closure.reason)},
            {"observedFrames", QString::number(closure.observedFrames)},
            {"droppedFrames", QString::number(closure.droppedFrames)},
            {"rejectedBlocks", QString::number(closure.rejectedBlocks)},
            {"counterOverflow", closure.counterOverflow}};
    if (!startDigest.isEmpty())
        object.insert("startDigest", QString::fromLatin1(startDigest.toHex()));
    return object;
}

bool decodeClosure(const QJsonObject &object, SourceArchiveClosure &closure,
                   const TimeSeriesFormat &format, const TimeSeriesRecovery &state, const QByteArray &startDigest)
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
std::optional<SourceArchiveClosure> TimeSeriesArchive::closure() const { return m_closure; }
std::optional<SourceArchiveStart> TimeSeriesArchive::sourceStart() const { return m_sourceStart; }

bool TimeSeriesArchive::inputComplete() const
{
    return m_closure && m_closure->reason == SourceArchiveClosure::Reason::Stopped &&
           m_closure->observedFrames != 0 && !m_closure->counterOverflow &&
           m_closure->droppedFrames == 0 && m_closure->rejectedBlocks == 0 &&
           m_closure->observedFrames == m_recovery.nextSample && m_recovery.invalidSamples == 0 &&
           !m_recovery.zTimeResponseInterrupted;
}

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
    return recoverSourceStart() && recoverClosure();
}

bool TimeSeriesArchive::recordSourceStart(const SourceArchiveStart &start)
{
    m_lastError.clear();
    if (!m_open || !validSource(start) || m_closure)
        return fail(QStringLiteral("An open, unfinished archive and valid source configuration are required."));
    const auto object = sourceObject(start, m_format);
    if (m_sourceStart) {
        if (object == sourceObject(*m_sourceStart, m_format))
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
    if (!decodeSource(object, source) || object != sourceObject(source, m_format))
        return fail(QStringLiteral("Source start schema or measurement configuration does not match."));
    m_sourceStart = source;
    m_startDigest = digest;
    return true;
}

bool TimeSeriesArchive::append(const QVector<EnergyInterval> &intervals)
{
    m_lastError.clear();
    if (!m_open)
        return fail(QStringLiteral("Open the time-series archive before appending."));
    const QFileInfo closureInfo(QDir(m_directory).filePath(ClosureName));
    if (m_closure || closureInfo.exists() || closureInfo.isSymLink())
        return fail(QStringLiteral("Cannot append to a finalized time-series archive."));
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

bool TimeSeriesArchive::finalize(const SourceArchiveClosure &closure)
{
    m_lastError.clear();
    if (!m_open || !validClosure(closure, m_recovery))
        return fail(QStringLiteral("An open archive and consistent terminal source accounting are required."));
    const SourceArchiveStart source{closure.sourceId, closure.sourceSnapshot, closure.channelCount, closure.channel};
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
        return fail(QStringLiteral("Source closure schema, configuration, accounting or archive frontier does not match."));
    const SourceArchiveStart source{decoded.sourceId, decoded.sourceSnapshot, decoded.channelCount, decoded.channel};
    if (m_sourceStart && sourceObject(source, m_format) != sourceObject(*m_sourceStart, m_format))
        return fail(QStringLiteral("Source closure does not match the recorded start configuration."));
    m_closure = decoded;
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
