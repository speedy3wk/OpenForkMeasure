#include "blockenergywriter.h"

#include <QDateTime>
#include <QDebug>
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

namespace audio
{
namespace
{

constexpr quint32 KnownTiming = SampleTiming::DevicePositionValid | SampleTiming::MonotonicTimeValid |
                                SampleTiming::UtcTimeValid | SampleTiming::DeviceDiscontinuity |
                                SampleTiming::TimestampError | SampleTiming::InputRejectedBefore |
                                SampleTiming::UtcFromHostClock;

} // namespace

BlockEnergyWriter::BlockEnergyWriter(storage::TimeSeriesArchive& archive, unsigned int channel,
                                     unsigned int channelCount, quint32 maximumBufferedIntervals,
                                     const std::optional<math::FieldCheckConfiguration>& fieldCheck,
                                     bool alignIntervalsToHalfHour, const QTimeZone& timeZone,
                                     IntervalObserver intervalObserver, ClockObserver clockObserver,
                                     bool locationSpectrum)
    : m_archive(archive), m_channel(channel), m_channels(channelCount), m_capacity(maximumBufferedIntervals),
      m_energy(archive.format().sampleRate, archive.format().pascalsPerFullScale),
      m_levels(archive.format().sampleRate, archive.format().pascalsPerFullScale),
      m_a(archive.format().sampleRate, archive.format().pascalsPerFullScale, Weighting::A),
      m_c(archive.format().sampleRate, archive.format().pascalsPerFullScale, Weighting::C), m_timeZone(timeZone),
      m_alignIntervalsToHalfHour(alignIntervalsToHalfHour), m_intervalObserver(std::move(intervalObserver)),
      m_clockObserver(std::move(clockObserver)), m_nextFrame(archive.recovery().nextSample),
      m_committedLevels{m_nextFrame, m_levels.result(), m_a.result(), m_c.result()},
      m_recovered(archive.recovery().chunkCount != 0)
{
    if (!archive.isOpen() || m_channels == 0 || m_channel >= m_channels || m_capacity == 0 ||
        m_capacity > storage::TimeSeriesArchive::MaximumIntervalsPerChunk ||
        (m_alignIntervalsToHalfHour && !m_timeZone.isValid()))
        throw std::invalid_argument(
            "Open the archive, select a valid input channel and 1-65536 buffered intervals before creating an energy writer.");
    if (fieldCheck)
        m_fieldCheck = std::make_unique<math::FieldCheckAccumulator>(archive.format().sampleRate,
                                                                     archive.format().pascalsPerFullScale, *fieldCheck);
    if (locationSpectrum)
        m_locationSpectrum = std::make_unique<math::LocationSpectrumAccumulator>(archive.format().sampleRate,
                                                                                 archive.format().pascalsPerFullScale);
    m_pending.reserve(m_capacity);
    m_segments.reserve(std::min<quint32>(m_capacity, 2));
}

BlockEnergyWriter::~BlockEnergyWriter()
{
    if (!m_pending.isEmpty())
        qWarning() << "Block energy writer destroyed with" << m_pending.size()
                   << "uncommitted intervals. These intervals are NOT recorded.";
}

bool BlockEnergyWriter::fail(const QString& message)
{
    m_lastError = message;
    qWarning().noquote() << "Block energy writer:" << message;
    return false;
}

bool BlockEnergyWriter::bufferBlock(const SampleBlock& block)
{
    m_lastError.clear();
    const auto maximum = std::numeric_limits<quint64>::max();
    if (block.channelCount != m_channels || block.frameCount == 0 ||
        block.frameCount > block.interleaved.size() / block.channelCount ||
        block.frameCount * block.channelCount != block.interleaved.size() || block.firstFrame < m_nextFrame ||
        block.frameCount > maximum - block.firstFrame || (block.timing.flags & ~KnownTiming) != 0 ||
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
            const auto toBoundary = math::ClockWindow::framesUntilBoundary(
                segmentUtcStartMs, m_archive.format().sampleRate, m_timeZone, 30, millisecondsUntilBoundary);
            if (toBoundary <= remaining) {
                segmentFrames = static_cast<std::size_t>(toBoundary);
                splitAtBoundary = toBoundary < remaining;
                endsAtHalfHour = true;
            }
        }
        // Whole-second sample boundaries make rolling windows of whole seconds exact for any block size.
        const auto sampleRate = m_archive.format().sampleRate;
        const auto toSecond = sampleRate - (block.firstFrame + offset) % sampleRate;
        if (toSecond < segmentFrames) {
            segmentFrames = static_cast<std::size_t>(toSecond);
            splitAtBoundary = false;
            endsAtHalfHour = false;
        }
        if (m_segments.size() == m_capacity)
            return fail(QStringLiteral("The buffered interval limit is too small for this split input block."));
        m_segments.push_back({offset, segmentFrames, segmentUtcStartMs, endsAtHalfHour});
        offset += segmentFrames;
        if (splitAtBoundary)
            segmentUtcStartMs += millisecondsUntilBoundary;
        else if (utcValid)
            segmentUtcStartMs =
                block.timing.utcStartMs + qint64(quint64(offset) * 1000ULL / m_archive.format().sampleRate);
    }
    if (m_pending.size() + qsizetype(m_segments.size()) > m_capacity && !flush())
        return false;
    m_channelSamples.resize(block.frameCount);
    for (std::size_t frame = 0; frame < block.frameCount; ++frame)
        m_channelSamples[frame] = block.interleaved[frame * block.channelCount + m_channel];
    quint32 quality = 0;
    if (block.timing.flags & SampleTiming::UtcFromHostClock)
        quality |= math::EnergyInterval::UtcFromHostClock;
    if (block.firstFrame > m_nextFrame)
        quality |= math::EnergyInterval::GapBefore;
    if (!(block.timing.flags & SampleTiming::UtcTimeValid) ||
        !(block.timing.flags & SampleTiming::MonotonicTimeValid) || (block.timing.flags & SampleTiming::TimestampError))
        quality |= math::EnergyInterval::ClockUncertain;
    if (block.timing.flags & (SampleTiming::DeviceDiscontinuity | SampleTiming::InputRejectedBefore))
        quality |= math::EnergyInterval::DeviceDiscontinuity;
    if (m_recovered)
        quality |= math::EnergyInterval::DeviceDiscontinuity | math::EnergyInterval::ClockUncertain;
    const bool deviceValid = (block.timing.flags & SampleTiming::DevicePositionValid) != 0;
    if (deviceValid && m_devicePositionValid) {
        const auto queueGap = block.firstFrame - m_nextFrame;
        if (queueGap > maximum - m_previousDeviceEnd || block.timing.devicePosition != m_previousDeviceEnd + queueGap)
            quality |= math::EnergyInterval::DeviceDiscontinuity | math::EnergyInterval::ClockUncertain;
    }
    if (quality & (math::EnergyInterval::GapBefore | math::EnergyInterval::DeviceDiscontinuity)) {
        m_levels.markDiscontinuity();
        m_a.markDiscontinuity();
        m_c.markDiscontinuity();
    }
    for (const auto& segment : m_segments) {
        const auto offset = segment.offset;
        const auto segmentFrames = segment.frames;
        const auto samples = m_channelSamples.data() + offset;
        m_energy.reset();
        m_energy.addSamples(samples, segmentFrames);
        const auto energy = m_energy.result();
        math::EnergyInterval interval;
        interval.firstSample = block.firstFrame + offset;
        interval.sampleCount = energy.sampleCount;
        interval.invalidSampleCount = energy.invalidSampleCount;
        interval.clippedSampleCount = energy.clippedSampleCount;
        interval.sumSquaredFullScale = energy.sumSquaredFullScale;
        interval.peakFullScale = energy.peakFullScale;
        interval.utcStartMs = segment.utcStartMs;
        interval.monotonicStartNs = block.timing.flags & SampleTiming::MonotonicTimeValid
                                        ? block.timing.monotonicStartNs +
                                              qint64(quint64(offset) * 1000000000ULL / m_archive.format().sampleRate)
                                        : 0;
        interval.quality =
            offset == 0 ? quality
                        : (quality & (math::EnergyInterval::ClockUncertain | math::EnergyInterval::UtcFromHostClock));
        m_levels.addSamples(samples, segmentFrames);
        const auto levels = m_levels.result();
        if (levels.valid) {
            interval.zTimeResponseAvailable = true;
            interval.zFastSquaredFullScale = levels.fastSquaredFullScale;
            interval.zSlowSquaredFullScale = levels.slowSquaredFullScale;
            interval.zFastMaximumSquaredFullScale = levels.fastMaximumSquaredFullScale;
            interval.zSlowMaximumSquaredFullScale = levels.slowMaximumSquaredFullScale;
        }
        const auto weighted = [&](math::LevelDetector& detector) {
            m_energy.reset();
            detector.addSamples(samples, segmentFrames, &m_energy);
            const auto weightedEnergy = m_energy.result();
            const auto response = detector.result();
            if (!weightedEnergy.valid || !response.valid)
                return math::WeightedInterval{};
            math::WeightedInterval result{true,
                                          weightedEnergy.sumSquaredFullScale,
                                          weightedEnergy.peakFullScale,
                                          response.fastSquaredFullScale,
                                          response.slowSquaredFullScale,
                                          response.fastMaximumSquaredFullScale,
                                          response.slowMaximumSquaredFullScale};
            result.interpolatedPeakAvailable = true;
            result.interpolatedPeakFullScale = response.blockInterpolatedPeakFullScale;
            return result;
        };
        interval.a = weighted(m_a);
        interval.c = weighted(m_c);
        interval.doseAvailable = interval.a.available;
        if (interval.doseAvailable)
            interval.dosePercent = m_a.result().blockDosePercent;
        m_pending.append(interval);
        m_clockBoundaryBuffered |= segment.endsAtHalfHour;
        m_nextFrame = block.firstFrame + offset + segmentFrames;
        if (m_intervalObserver)
            m_intervalObserver(interval, samples);
    }
    if (m_fieldCheck) {
        if (m_recovered || (quality & (math::EnergyInterval::GapBefore | math::EnergyInterval::DeviceDiscontinuity)))
            m_fieldCheck->markDiscontinuity();
        m_fieldCheck->addSamples(m_channelSamples.data(), m_channelSamples.size());
    }
    if (m_locationSpectrum) {
        if (m_recovered || (quality & (math::EnergyInterval::GapBefore | math::EnergyInterval::DeviceDiscontinuity)))
            m_locationSpectrum->markDiscontinuity();
        m_locationSpectrum->addSamples(m_channelSamples.data(), m_channelSamples.size());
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
    QVector<storage::CompletedClockWindow> completed;
    if (!m_archive.append(m_pending, m_clockObserver ? &completed : nullptr))
        return fail(m_archive.lastError());
    m_committedLevels = bufferedInputLevels();
    m_pending.clear();
    m_clockBoundaryBuffered = false;
    if (m_clockObserver)
        for (const auto& window : completed)
            m_clockObserver(window);
    return true;
}

qsizetype BlockEnergyWriter::bufferedIntervals() const
{
    return m_pending.size();
}
bool BlockEnergyWriter::clockBoundaryBuffered() const
{
    return m_clockBoundaryBuffered;
}
QString BlockEnergyWriter::lastError() const
{
    return m_lastError;
}
InputLevelSnapshot BlockEnergyWriter::bufferedInputLevels() const
{
    return {m_nextFrame, m_levels.result(), m_a.result(), m_c.result()};
}
InputLevelSnapshot BlockEnergyWriter::committedInputLevels() const
{
    return m_committedLevels;
}
std::optional<math::FieldCheckResult> BlockEnergyWriter::fieldCheckResult() const
{
    return m_fieldCheck ? std::optional<math::FieldCheckResult>(m_fieldCheck->result()) : std::nullopt;
}
QVector<math::LocationBand> BlockEnergyWriter::locationBands() const
{
    return m_locationSpectrum ? m_locationSpectrum->bands() : QVector<math::LocationBand>{};
}
void BlockEnergyWriter::clearEventObservers()
{
    m_intervalObserver = {};
    m_clockObserver = {};
}

} // namespace audio
