#include "sourcearchiveconsumer.h"

#include <QDebug>
#include <QScopeGuard>
#include <algorithm>
#include <limits>
#include <stdexcept>

namespace audio
{

SourceArchiveConsumer::SourceArchiveConsumer(std::shared_ptr<SourceCapture> capture,
                                             storage::TimeSeriesArchive& archive, quint32 maximumBufferedIntervals,
                                             const std::optional<math::FieldCheckConfiguration>& fieldCheck,
                                             bool alignIntervalsToHalfHour, const QTimeZone& timeZone,
                                             const std::optional<SourceEventAudioRequest>& eventAudio,
                                             bool timeZoneCaptured, bool locationSpectrum)
    : m_capture(std::move(capture)), m_archive(archive)
{
    if (!m_capture || !archive.isOpen() || archive.sourceStart() || archive.closure() ||
        archive.recovery().chunkCount != 0 || archive.format().sampleRate != m_capture->format().sampleRate)
        throw std::invalid_argument(
            "Source consumption requires an opened, empty archive matching the existing input sample rate.");
    if (eventAudio) {
        if (fieldCheck || !alignIntervalsToHalfHour || !timeZoneCaptured)
            throw std::invalid_argument("Event audio requires a measurement recording with a captured time zone.");
        QJsonObject levels;
        QString error;
        if (!archive.profileLevels(timeZone, levels, error, true))
            throw std::invalid_argument(error.toStdString());
        m_eventAudio = std::make_unique<EventAudioRecorder>(
            EventAudioConfiguration{archive.directory(), archive.format(), m_capture->sourceId(), m_capture->channel(),
                                    eventAudio->profile, eventAudio->location},
            eventAudio->budget);
        if (!m_eventAudio->prepare())
            throw std::invalid_argument(m_eventAudio->lastError().toStdString());
        m_eventAudioActive = true;
    }
    const BlockEnergyWriter::IntervalObserver intervalObserver = m_eventAudio ?
        [this](const math::EnergyInterval &interval, const float *samples) {
            if (m_eventAudioActive && !m_eventAudio->consume(interval, samples))
                m_eventAudioActive = false;
        } : BlockEnergyWriter::IntervalObserver{};
    const BlockEnergyWriter::ClockObserver clockObserver = m_eventAudio ?
        [this](const storage::CompletedClockWindow &window) {
            if (m_eventAudioActive && !m_eventAudio->completedClockWindow(window))
                m_eventAudioActive = false;
        } : BlockEnergyWriter::ClockObserver{};
    m_writer = std::make_unique<BlockEnergyWriter>(archive, m_capture->channel(), m_capture->format().channelCount,
                                                   maximumBufferedIntervals, fieldCheck, alignIntervalsToHalfHour,
                                                   timeZone, intervalObserver, clockObserver, locationSpectrum);
    if (!m_capture->claimConsumer())
        throw std::invalid_argument("The existing source attachment already has an archive consumer.");
    auto releaseOnFailure = qScopeGuard([this] { m_capture->releaseConsumer(); });
    const storage::SourceArchiveStart start{m_capture->sourceId(), m_capture->sourceSnapshot(),
                                            m_capture->format().channelCount, m_capture->channel(), fieldCheck};
    if (!archive.recordSourceStart(start))
        throw std::runtime_error(archive.lastError().toStdString());
    releaseOnFailure.dismiss();
}

SourceArchiveConsumer::~SourceArchiveConsumer()
{
    if (!m_finished)
        qWarning() << "Source archive consumer destroyed before final drain/flush. Completion is NOT established.";
    m_capture->releaseConsumer();
}

bool SourceArchiveConsumer::fail(const QString& message)
{
    m_error = message;
    qWarning().noquote() << "Source archive consumer:" << message;
    return false;
}

bool SourceArchiveConsumer::drain(quint32 maximumBlocks)
{
    m_error.clear();
    if (maximumBlocks == 0 || maximumBlocks > storage::TimeSeriesArchive::MaximumIntervalsPerChunk)
        return fail(QStringLiteral("A drain budget of 1-65536 blocks is required."));
    if (m_finished)
        return true;
    for (quint32 index = 0; index < maximumBlocks; ++index) {
        // Acquire the source's terminal publication before checking the final empty queue.
        const auto sourceState = m_capture->state();
        if (!m_hasRetry) {
            if (!m_capture->tryPop(m_retry)) {
                if (sourceState != SourceCapture::State::Running) {
                    if (!flush())
                        return false;
                    storage::SourceArchiveClosure closure;
                    closure.sourceId = m_capture->sourceId();
                    closure.sourceSnapshot = m_capture->sourceSnapshot();
                    closure.channelCount = m_capture->format().channelCount;
                    closure.channel = m_capture->channel();
                    switch (sourceState) {
                    case SourceCapture::State::Stopped:
                        closure.reason = storage::SourceArchiveClosure::Reason::Stopped;
                        break;
                    case SourceCapture::State::SourceChanged:
                        closure.reason = storage::SourceArchiveClosure::Reason::SourceChanged;
                        break;
                    case SourceCapture::State::InvalidInput:
                        closure.reason = storage::SourceArchiveClosure::Reason::InvalidInput;
                        break;
                    case SourceCapture::State::CounterOverflow:
                        closure.reason = storage::SourceArchiveClosure::Reason::CounterOverflow;
                        break;
                    case SourceCapture::State::Running:
                        return fail(QStringLiteral("Cannot finalize a running source."));
                    }
                    const auto input = m_capture->statistics();
                    closure.observedFrames = input.nextFrame;
                    closure.droppedFrames = input.droppedFrames;
                    closure.rejectedBlocks = input.rejectedBlocks;
                    closure.counterOverflow = input.counterOverflow;
                    if (m_eventAudio && !m_eventAudioFinished) {
                        if (m_eventAudioActive) {
                            const bool inputComplete = sourceState == SourceCapture::State::Stopped &&
                                                       !input.droppedFrames && !input.rejectedBlocks &&
                                                       !input.counterOverflow &&
                                                       input.nextFrame == m_writer->committedInputLevels().nextFrame;
                            if (inputComplete) {
                                if (!m_eventAudio->finish())
                                    m_eventAudioActive = false;
                            } else {
                                m_eventAudio->interrupt(QStringLiteral(
                                    "Event audio is incomplete because the input ended with loss or a source change."));
                                m_eventAudioActive = false;
                            }
                        }
                        m_eventAudioFinished = true;
                    }
                    if (!m_archive.finalize(closure))
                        return fail(m_archive.lastError());
                    if (const auto observation = m_writer->fieldCheckResult()) {
                        if (!m_archive.recordFieldCheck(*observation))
                            return fail(m_archive.lastError());
                    }
                    if (const auto bands = m_writer->locationBands(); !bands.isEmpty()) {
                        if (!m_archive.recordLocationSpectrum(bands))
                            return fail(m_archive.lastError());
                    }
                    m_finished = true;
                    if (!status().inputComplete)
                        qWarning()
                            << "Source archive finished with incomplete, invalid or interrupted input; inspect source state and loss counters.";
                }
                return true;
            }
            m_hasRetry = true;
            m_retryOffset = 0;
        }
        if (!bufferRetryBlock())
            return false;
        m_hasRetry = false;
    }
    return true;
}

bool SourceArchiveConsumer::bufferRetryBlock()
{
    if (!m_eventAudioActive && m_retryOffset == 0) {
        if (!m_writer->bufferBlock(m_retry))
            return fail(m_writer->lastError());
        return true;
    }
    const auto rate = quint64(m_archive.format().sampleRate);
    const auto channels = m_retry.channelCount;
    while (m_retryOffset < m_retry.frameCount) {
        if (m_eventAudioActive && m_writer->clockBoundaryBuffered() && !flush())
            return false;
        const auto first = m_retry.firstFrame + m_retryOffset;
        const auto frames = std::min<quint64>(m_retry.frameCount - m_retryOffset, rate - first % rate);
        m_segment.firstFrame = first;
        m_segment.frameCount = static_cast<std::size_t>(frames);
        m_segment.channelCount = channels;
        m_segment.timing = m_retry.timing;
        if (m_retryOffset) {
            m_segment.timing.flags &= ~(SampleTiming::DeviceDiscontinuity | SampleTiming::InputRejectedBefore);
            if ((m_segment.timing.flags & SampleTiming::DevicePositionValid) &&
                m_retryOffset > std::numeric_limits<quint64>::max() - m_segment.timing.devicePosition)
                return fail(QStringLiteral("The event input's device position overflows."));
            if (m_segment.timing.flags & SampleTiming::DevicePositionValid)
                m_segment.timing.devicePosition += m_retryOffset;
            const auto nanoseconds = quint64(m_retryOffset) * 1000000000ULL / rate;
            const auto milliseconds = quint64(m_retryOffset) * 1000ULL / rate;
            if (((m_segment.timing.flags & SampleTiming::MonotonicTimeValid) &&
                 (m_segment.timing.monotonicStartNs < 0 ||
                  nanoseconds > quint64(std::numeric_limits<qint64>::max() - m_segment.timing.monotonicStartNs))) ||
                ((m_segment.timing.flags & SampleTiming::UtcTimeValid) && m_segment.timing.utcStartMs >= 0 &&
                 milliseconds > quint64(std::numeric_limits<qint64>::max() - m_segment.timing.utcStartMs)))
                return fail(QStringLiteral("The event input's timing metadata overflows."));
            if (m_segment.timing.flags & SampleTiming::MonotonicTimeValid)
                m_segment.timing.monotonicStartNs += qint64(nanoseconds);
            if (m_segment.timing.flags & SampleTiming::UtcTimeValid)
                m_segment.timing.utcStartMs += qint64(milliseconds);
        }
        const auto begin = m_retry.interleaved.cbegin() + m_retryOffset * channels;
        m_segment.interleaved.assign(begin, begin + frames * channels);
        const bool observed = m_eventAudioActive;
        if (!m_writer->bufferBlock(m_segment))
            return fail(m_writer->lastError());
        m_retryOffset += frames;
        if (observed && !m_eventAudioActive)
            m_writer->clearEventObservers();
        if (m_eventAudioActive && m_writer->clockBoundaryBuffered() && !flush())
            return false;
    }
    return true;
}

bool SourceArchiveConsumer::flush()
{
    m_error.clear();
    if (!m_writer->flush())
        return fail(m_writer->lastError());
    if (m_eventAudio && !m_eventAudioActive)
        m_writer->clearEventObservers();
    return true;
}

SourceArchiveStatus SourceArchiveConsumer::status() const
{
    const auto sourceState = m_capture->state();
    const auto input = m_capture->statistics();
    const auto committed = m_writer->committedInputLevels();
    const auto trailing = input.nextFrame > committed.nextFrame ? input.nextFrame - committed.nextFrame : 0;
    const bool complete = m_finished && m_archive.inputComplete();
    std::optional<SourceFieldCheckObservation> fieldCheck;
    if (const auto result = m_writer->fieldCheckResult())
        fieldCheck = SourceFieldCheckObservation{m_archive.format(), *m_archive.sourceStart(), *result, complete,
                                                 m_archive.fieldCheck().has_value()};
    return {m_finished,
            complete,
            sourceState,
            input,
            committed.nextFrame,
            m_finished ? trailing : 0,
            committed,
            fieldCheck,
            m_writer->locationBands(),
            m_eventAudio ? m_eventAudio->status() : QJsonObject{}};
}

QString SourceArchiveConsumer::lastError() const
{
    return m_error;
}

} // namespace audio
