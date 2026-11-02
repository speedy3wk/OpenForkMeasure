#include "blockenergywriter.h"

#include <QDebug>
#include <limits>
#include <stdexcept>

namespace soundlevel {
namespace {

constexpr quint32 KnownTiming = SampleTiming::DevicePositionValid | SampleTiming::MonotonicTimeValid |
                               SampleTiming::UtcTimeValid | SampleTiming::DeviceDiscontinuity |
                               SampleTiming::TimestampError | SampleTiming::InputRejectedBefore;

} // namespace

BlockEnergyWriter::BlockEnergyWriter(TimeSeriesArchive &archive, unsigned int channel, unsigned int channelCount,
                                   quint32 maximumBufferedIntervals,
                                   const std::optional<FieldCheckConfiguration> &fieldCheck)
    : m_archive(archive), m_channel(channel), m_channels(channelCount), m_capacity(maximumBufferedIntervals),
      m_energy(archive.format().sampleRate, archive.format().pascalsPerFullScale),
      m_levels(archive.format().sampleRate, archive.format().pascalsPerFullScale),
      m_a(archive.format().sampleRate, archive.format().pascalsPerFullScale, Weighting::A),
      m_c(archive.format().sampleRate, archive.format().pascalsPerFullScale, Weighting::C),
      m_nextFrame(archive.recovery().nextSample),
      m_committedLevels{m_nextFrame, m_levels.result(), m_a.result(), m_c.result()},
      m_recovered(archive.recovery().chunkCount != 0)
{
    if (!archive.isOpen() || m_channels == 0 || m_channel >= m_channels ||
        m_capacity == 0 || m_capacity > TimeSeriesArchive::MaximumIntervalsPerChunk)
        throw std::invalid_argument("Open the archive, select a valid input channel and 1-65536 buffered intervals before creating an energy writer.");
    if (fieldCheck)
        m_fieldCheck = std::make_unique<FieldCheckAccumulator>(
            archive.format().sampleRate, archive.format().pascalsPerFullScale, *fieldCheck);
    m_pending.reserve(m_capacity);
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
    if (m_pending.size() == m_capacity && !flush())
        return false;
    m_channelSamples.resize(block.frameCount);
    for (std::size_t frame = 0; frame < block.frameCount; ++frame)
        m_channelSamples[frame] = block.interleaved[frame * block.channelCount + m_channel];
    m_energy.reset();
    m_energy.addSamples(m_channelSamples.data(), m_channelSamples.size());
    const auto energy = m_energy.result();
    EnergyInterval interval;
    interval.firstSample = block.firstFrame;
    interval.sampleCount = energy.sampleCount;
    interval.invalidSampleCount = energy.invalidSampleCount;
    interval.clippedSampleCount = energy.clippedSampleCount;
    interval.sumSquaredFullScale = energy.sumSquaredFullScale;
    interval.peakFullScale = energy.peakFullScale;
    interval.utcStartMs = block.timing.flags & SampleTiming::UtcTimeValid ? block.timing.utcStartMs : 0;
    interval.monotonicStartNs = block.timing.flags & SampleTiming::MonotonicTimeValid ?
                                   block.timing.monotonicStartNs : 0;
    if (block.firstFrame > m_nextFrame)
        interval.quality |= EnergyInterval::GapBefore;
    if (!(block.timing.flags & SampleTiming::UtcTimeValid) ||
        !(block.timing.flags & SampleTiming::MonotonicTimeValid) ||
        (block.timing.flags & SampleTiming::TimestampError))
        interval.quality |= EnergyInterval::ClockUncertain;
    if (block.timing.flags & (SampleTiming::DeviceDiscontinuity | SampleTiming::InputRejectedBefore))
        interval.quality |= EnergyInterval::DeviceDiscontinuity;
    if (m_recovered)
        interval.quality |= EnergyInterval::DeviceDiscontinuity | EnergyInterval::ClockUncertain;
    const bool deviceValid = (block.timing.flags & SampleTiming::DevicePositionValid) != 0;
    if (deviceValid && m_devicePositionValid) {
        const auto queueGap = block.firstFrame - m_nextFrame;
        if (queueGap > maximum - m_previousDeviceEnd ||
            block.timing.devicePosition != m_previousDeviceEnd + queueGap)
            interval.quality |= EnergyInterval::DeviceDiscontinuity | EnergyInterval::ClockUncertain;
    }
    if (interval.quality & (EnergyInterval::GapBefore | EnergyInterval::DeviceDiscontinuity)) {
        m_levels.markDiscontinuity();
        m_a.markDiscontinuity();
        m_c.markDiscontinuity();
    }
    m_levels.addSamples(m_channelSamples.data(), m_channelSamples.size());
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
        detector.addSamples(m_channelSamples.data(), m_channelSamples.size(), &m_energy);
        const auto energy = m_energy.result();
        const auto response = detector.result();
        if (!energy.valid || !response.valid)
            return WeightedInterval{};
        return WeightedInterval{true, energy.sumSquaredFullScale, energy.peakFullScale,
            response.fastSquaredFullScale, response.slowSquaredFullScale,
            response.fastMaximumSquaredFullScale, response.slowMaximumSquaredFullScale};
    };
    interval.a = weighted(m_a);
    interval.c = weighted(m_c);
    m_pending.append(interval);
    if (m_fieldCheck) {
        if (m_recovered || (interval.quality & (EnergyInterval::GapBefore | EnergyInterval::DeviceDiscontinuity)))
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
    if (!m_archive.append(m_pending))
        return fail(m_archive.lastError());
    m_committedLevels = bufferedInputLevels();
    m_pending.clear();
    return true;
}

qsizetype BlockEnergyWriter::bufferedIntervals() const { return m_pending.size(); }
QString BlockEnergyWriter::lastError() const { return m_lastError; }
InputLevelSnapshot BlockEnergyWriter::bufferedInputLevels() const
{
    return {m_nextFrame, m_levels.result(), m_a.result(), m_c.result()};
}
InputLevelSnapshot BlockEnergyWriter::committedInputLevels() const { return m_committedLevels; }
std::optional<FieldCheckResult> BlockEnergyWriter::fieldCheckResult() const
{
    return m_fieldCheck ? std::optional<FieldCheckResult>(m_fieldCheck->result()) : std::nullopt;
}

} // namespace soundlevel
