#include "blockenergywriter.h"

#include <QDateTime>
#include <QDebug>
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

namespace soundlevel {
namespace {

constexpr quint32 KnownTiming = SampleTiming::DevicePositionValid | SampleTiming::MonotonicTimeValid |
                               SampleTiming::UtcTimeValid | SampleTiming::DeviceDiscontinuity |
                               SampleTiming::TimestampError | SampleTiming::InputRejectedBefore |
                               SampleTiming::UtcFromHostClock;

quint64 framesUntilHalfHourBoundary(qint64 utcStartMs, quint32 sampleRate, const QTimeZone &timeZone,
                                    qint64 &millisecondsUntilBoundary)
{
    millisecondsUntilBoundary = math::Leq::halfHourStartUtcMs(utcStartMs, timeZone) + 1800000 - utcStartMs;
    const quint64 frames = quint64(millisecondsUntilBoundary) * sampleRate;
    return std::max<quint64>(1, (frames + 999) / 1000);
}

} // namespace

BlockEnergyWriter::BlockEnergyWriter(TimeSeriesArchive &archive, unsigned int channel, unsigned int channelCount,
                                   quint32 maximumBufferedIntervals,
                                   const std::optional<FieldCheckConfiguration> &fieldCheck,
                                   unsigned int shortLeqWindowMinutes,
                                   bool alignIntervalsToHalfHour,
                                   const QTimeZone &timeZone,
                                   IntervalObserver intervalObserver, ClockObserver clockObserver)
    : m_archive(archive), m_channel(channel), m_channels(channelCount), m_capacity(maximumBufferedIntervals),
      m_energy(archive.format().sampleRate, archive.format().pascalsPerFullScale),
      m_levels(archive.format().sampleRate, archive.format().pascalsPerFullScale),
      m_a(archive.format().sampleRate, archive.format().pascalsPerFullScale, Weighting::A),
      m_c(archive.format().sampleRate, archive.format().pascalsPerFullScale, Weighting::C),
      m_timeZone(timeZone), m_alignIntervalsToHalfHour(alignIntervalsToHalfHour),
      m_intervalObserver(std::move(intervalObserver)), m_clockObserver(std::move(clockObserver)),
      m_nextFrame(archive.recovery().nextSample),
      m_committedLevels{m_nextFrame, m_levels.result(), m_a.result(), m_c.result(), m_a.shortLeqDb()},
      m_recovered(archive.recovery().chunkCount != 0)
{
    if (!archive.isOpen() || m_channels == 0 || m_channel >= m_channels ||
        m_capacity == 0 || m_capacity > TimeSeriesArchive::MaximumIntervalsPerChunk ||
        (m_alignIntervalsToHalfHour && !m_timeZone.isValid()) ||
        !m_a.setShortLeqWindowMinutes(shortLeqWindowMinutes))
        throw std::invalid_argument("Open the archive, select a valid input channel and 1-65536 buffered intervals before creating an energy writer.");
    if (fieldCheck)
        m_fieldCheck = std::make_unique<FieldCheckAccumulator>(
            archive.format().sampleRate, archive.format().pascalsPerFullScale, *fieldCheck);
    m_pending.reserve(m_capacity);
    m_segments.reserve(std::min<quint32>(m_capacity, 2));
}

BlockEnergyWriter::~BlockEnergyWriter()
{
    if (!m_pending.isEmpty())
        qWarning() << "Sound-level block energy writer destroyed with" << m_pending.size()
                   << "uncommitted intervals. These intervals are NOT recorded.";
}

bool BlockEnergyWriter::fail(const QString &message)
{
    m_lastError = message;
    qWarning().noquote() << "Sound-level block energy writer:" << message;
    return false;
}

bool BlockEnergyWriter::bufferBlock(const SampleBlock &block)
{
    m_lastError.clear();
    const auto maximum = std::numeric_limits<quint64>::max();
    if (block.channelCount != m_channels || block.frameCount == 0 ||
        block.frameCount > block.interleaved.size() / block.channelCount ||
        block.frameCount * block.channelCount != block.interleaved.size() ||
        block.firstFrame < m_nextFrame || block.frameCount > maximum - block.firstFrame ||
        (block.timing.flags & ~KnownTiming) != 0 ||
        ((block.timing.flags & SampleTiming::MonotonicTimeValid) && block.timing.monotonicStartNs < 0) ||
        ((block.timing.flags & SampleTiming::DevicePositionValid) &&
         block.frameCount > maximum - block.timing.devicePosition))
        return fail(QStringLiteral("Invalid sample block, channel, sample range or timing metadata."));
    const bool utcValid = (block.timing.flags & SampleTiming::UtcTimeValid) != 0;
    m_segments.clear();
    std::size_t offset = 0;
    qint64 segmentUtcStartMs = utcValid ? block.timing.utcStartMs : 0;
    while (offset < block.frameCount) {
        const auto remaining = block.frameCount - offset;
        std::size_t segmentFrames = remaining;
        qint64 millisecondsUntilBoundary = 0;
        bool splitAtBoundary = false;
        bool endsAtHalfHour = false;
        if (m_alignIntervalsToHalfHour && utcValid) {
            const auto toBoundary = framesUntilHalfHourBoundary(segmentUtcStartMs,
                m_archive.format().sampleRate, m_timeZone, millisecondsUntilBoundary);
            if (toBoundary <= remaining) {
                segmentFrames = static_cast<std::size_t>(toBoundary);
                splitAtBoundary = toBoundary < remaining;
                endsAtHalfHour = true;
            }
        }
        if (m_segments.size() == m_capacity)
            return fail(QStringLiteral("The buffered interval limit is too small for this split input block."));
        m_segments.push_back({offset, segmentFrames, segmentUtcStartMs, endsAtHalfHour});
        offset += segmentFrames;
        if (splitAtBoundary)
            segmentUtcStartMs += millisecondsUntilBoundary;
        else if (utcValid)
            segmentUtcStartMs = block.timing.utcStartMs +
                qint64(quint64(offset) * 1000ULL / m_archive.format().sampleRate);
    }
    if (m_pending.size() + qsizetype(m_segments.size()) > m_capacity && !flush())
        return false;
    m_channelSamples.resize(block.frameCount);
    for (std::size_t frame = 0; frame < block.frameCount; ++frame)
        m_channelSamples[frame] = block.interleaved[frame * block.channelCount + m_channel];
    quint32 quality = 0;
    if (block.timing.flags & SampleTiming::UtcFromHostClock)
        quality |= EnergyInterval::UtcFromHostClock;
    if (block.firstFrame > m_nextFrame)
        quality |= EnergyInterval::GapBefore;
    if (!(block.timing.flags & SampleTiming::UtcTimeValid) ||
        !(block.timing.flags & SampleTiming::MonotonicTimeValid) ||
        (block.timing.flags & SampleTiming::TimestampError))
        quality |= EnergyInterval::ClockUncertain;
    if (block.timing.flags & (SampleTiming::DeviceDiscontinuity | SampleTiming::InputRejectedBefore))
        quality |= EnergyInterval::DeviceDiscontinuity;
    if (m_recovered)
        quality |= EnergyInterval::DeviceDiscontinuity | EnergyInterval::ClockUncertain;
    const bool deviceValid = (block.timing.flags & SampleTiming::DevicePositionValid) != 0;
    if (deviceValid && m_devicePositionValid) {
        const auto queueGap = block.firstFrame - m_nextFrame;
        if (queueGap > maximum - m_previousDeviceEnd ||
            block.timing.devicePosition != m_previousDeviceEnd + queueGap)
            quality |= EnergyInterval::DeviceDiscontinuity | EnergyInterval::ClockUncertain;
    }
    if (quality & (EnergyInterval::GapBefore | EnergyInterval::DeviceDiscontinuity)) {
        m_levels.markDiscontinuity();
        m_a.markDiscontinuity();
        m_c.markDiscontinuity();
    }
    for (const auto &segment : m_segments) {
        const auto offset = segment.offset;
        const auto segmentFrames = segment.frames;
        const auto samples = m_channelSamples.data() + offset;
        m_energy.reset();
        m_energy.addSamples(samples, segmentFrames);
        const auto energy = m_energy.result();
        EnergyInterval interval;
        interval.firstSample = block.firstFrame + offset;
        interval.sampleCount = energy.sampleCount;
        interval.invalidSampleCount = energy.invalidSampleCount;
        interval.clippedSampleCount = energy.clippedSampleCount;
        interval.sumSquaredFullScale = energy.sumSquaredFullScale;
        interval.peakFullScale = energy.peakFullScale;
        interval.utcStartMs = segment.utcStartMs;
        interval.monotonicStartNs = block.timing.flags & SampleTiming::MonotonicTimeValid ?
            block.timing.monotonicStartNs + qint64(quint64(offset) * 1000000000ULL /
                                                   m_archive.format().sampleRate) : 0;
        interval.quality = offset == 0 ? quality :
            (quality & (EnergyInterval::ClockUncertain | EnergyInterval::UtcFromHostClock));
        m_levels.addSamples(samples, segmentFrames);
        const auto levels = m_levels.result();
        if (levels.valid) {
            interval.zTimeResponseAvailable = true;
            interval.zFastSquaredFullScale = levels.fastSquaredFullScale;
            interval.zSlowSquaredFullScale = levels.slowSquaredFullScale;
            interval.zFastMaximumSquaredFullScale = levels.fastMaximumSquaredFullScale;
            interval.zSlowMaximumSquaredFullScale = levels.slowMaximumSquaredFullScale;
        }
        const auto weighted = [&](LevelDetector &detector) {
            m_energy.reset();
            detector.addSamples(samples, segmentFrames, &m_energy);
            const auto weightedEnergy = m_energy.result();
            const auto response = detector.result();
            if (!weightedEnergy.valid || !response.valid)
                return WeightedInterval{};
            WeightedInterval result{true, weightedEnergy.sumSquaredFullScale, weightedEnergy.peakFullScale,
                response.fastSquaredFullScale, response.slowSquaredFullScale,
                response.fastMaximumSquaredFullScale, response.slowMaximumSquaredFullScale};
            result.interpolatedPeakAvailable = true;
            result.interpolatedPeakFullScale = response.blockInterpolatedPeakFullScale;
            return result;
        };
        interval.a = weighted(m_a);
        interval.c = weighted(m_c);
        interval.doseAvailable = interval.a.available;
        if (interval.doseAvailable)
            interval.dosePercent = m_a.result().blockDosePercent;
        interval.shortLeqWindowSeconds = m_a.shortLeqWindowMinutes() * 60;
        interval.shortLeqADb = m_a.shortLeqDb();
        interval.shortLeqAvailable = std::isfinite(interval.shortLeqADb) ||
            (std::isinf(interval.shortLeqADb) && interval.shortLeqADb < 0);
        if (!interval.shortLeqAvailable)
            interval.shortLeqADb = 0;
        interval.shortLeqMaximumADb = m_a.shortLeqMaximumDb();
        interval.shortLeqMaximumAvailable = std::isfinite(interval.shortLeqMaximumADb) ||
            (std::isinf(interval.shortLeqMaximumADb) && interval.shortLeqMaximumADb < 0);
        if (!interval.shortLeqMaximumAvailable)
            interval.shortLeqMaximumADb = 0;
        m_pending.append(interval);
        m_clockBoundaryBuffered |= segment.endsAtHalfHour;
        m_nextFrame = block.firstFrame + offset + segmentFrames;
        if (m_intervalObserver)
            m_intervalObserver(interval, samples);
    }
    if (m_fieldCheck) {
        if (m_recovered || (quality & (EnergyInterval::GapBefore | EnergyInterval::DeviceDiscontinuity)))
            m_fieldCheck->markDiscontinuity();
        m_fieldCheck->addSamples(m_channelSamples.data(), m_channelSamples.size());
    }
    m_recovered = false;
    m_nextFrame = block.firstFrame + block.frameCount;
    m_devicePositionValid = deviceValid;
    if (deviceValid)
        m_previousDeviceEnd = block.timing.devicePosition + block.frameCount;
    return true;
}

bool BlockEnergyWriter::flush()
{
    m_lastError.clear();
    if (m_pending.isEmpty())
        return true;
    QVector<CompletedClockWindow> completed;
    if (!m_archive.append(m_pending, m_clockObserver ? &completed : nullptr))
        return fail(m_archive.lastError());
    m_committedLevels = bufferedInputLevels();
    m_pending.clear();
    m_clockBoundaryBuffered = false;
    if (m_clockObserver)
        for (const auto &window : completed)
            m_clockObserver(window);
    return true;
}

qsizetype BlockEnergyWriter::bufferedIntervals() const { return m_pending.size(); }
bool BlockEnergyWriter::clockBoundaryBuffered() const { return m_clockBoundaryBuffered; }
QString BlockEnergyWriter::lastError() const { return m_lastError; }
InputLevelSnapshot BlockEnergyWriter::bufferedInputLevels() const
{
    return {m_nextFrame, m_levels.result(), m_a.result(), m_c.result(), m_a.shortLeqDb()};
}
InputLevelSnapshot BlockEnergyWriter::committedInputLevels() const { return m_committedLevels; }
std::optional<FieldCheckResult> BlockEnergyWriter::fieldCheckResult() const
{
    return m_fieldCheck ? std::optional<FieldCheckResult>(m_fieldCheck->result()) : std::nullopt;
}
void BlockEnergyWriter::clearEventObservers()
{
    m_intervalObserver = {};
    m_clockObserver = {};
}

} // namespace soundlevel
