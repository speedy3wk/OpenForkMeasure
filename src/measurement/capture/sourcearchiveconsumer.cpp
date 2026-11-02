#include "sourcearchiveconsumer.h"

#include <QDebug>
#include <QScopeGuard>
#include <stdexcept>

namespace soundlevel {

SourceArchiveConsumer::SourceArchiveConsumer(std::shared_ptr<SourceCapture> capture,
                                           TimeSeriesArchive &archive, quint32 maximumBufferedIntervals,
                                           const std::optional<FieldCheckConfiguration> &fieldCheck,
                                           unsigned int shortLeqWindowMinutes,
                                           bool alignIntervalsToHalfHour,
                                           const QTimeZone &timeZone)
    : m_capture(std::move(capture)), m_archive(archive)
{
    if (!m_capture || !archive.isOpen() || archive.sourceStart() || archive.closure() ||
        archive.recovery().chunkCount != 0 ||
        archive.format().sampleRate != m_capture->format().sampleRate)
        throw std::invalid_argument("Source consumption requires an opened, empty archive matching the existing input sample rate.");
    m_writer = std::make_unique<BlockEnergyWriter>(
        archive, m_capture->channel(), m_capture->format().channelCount, maximumBufferedIntervals, fieldCheck,
        shortLeqWindowMinutes, alignIntervalsToHalfHour, timeZone);
    if (!m_capture->claimConsumer())
        throw std::invalid_argument("The existing source attachment already has an archive consumer.");
    auto releaseOnFailure = qScopeGuard([this] { m_capture->releaseConsumer(); });
    const SourceArchiveStart start{m_capture->sourceId(), m_capture->sourceSnapshot(),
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

bool SourceArchiveConsumer::fail(const QString &message)
{
    m_error = message;
    qWarning().noquote() << "Source archive consumer:" << message;
    return false;
}

bool SourceArchiveConsumer::drain(quint32 maximumBlocks)
{
    m_error.clear();
    if (maximumBlocks == 0 || maximumBlocks > TimeSeriesArchive::MaximumIntervalsPerChunk)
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
                    SourceArchiveClosure closure;
                    closure.sourceId = m_capture->sourceId();
                    closure.sourceSnapshot = m_capture->sourceSnapshot();
                    closure.channelCount = m_capture->format().channelCount;
                    closure.channel = m_capture->channel();
                    switch (sourceState) {
                    case SourceCapture::State::Stopped:
                        closure.reason = SourceArchiveClosure::Reason::Stopped;
                        break;
                    case SourceCapture::State::SourceChanged:
                        closure.reason = SourceArchiveClosure::Reason::SourceChanged;
                        break;
                    case SourceCapture::State::InvalidInput:
                        closure.reason = SourceArchiveClosure::Reason::InvalidInput;
                        break;
                    case SourceCapture::State::CounterOverflow:
                        closure.reason = SourceArchiveClosure::Reason::CounterOverflow;
                        break;
                    case SourceCapture::State::Running:
                        return fail(QStringLiteral("Cannot finalize a running source."));
                    }
                    const auto input = m_capture->statistics();
                    closure.observedFrames = input.nextFrame;
                    closure.droppedFrames = input.droppedFrames;
                    closure.rejectedBlocks = input.rejectedBlocks;
                    closure.counterOverflow = input.counterOverflow;
                    if (!m_archive.finalize(closure))
                        return fail(m_archive.lastError());
                    if (const auto observation = m_writer->fieldCheckResult()) {
                        if (!m_archive.recordFieldCheck(*observation))
                            return fail(m_archive.lastError());
                    }
                    m_finished = true;
                    if (!status().inputComplete)
                        qWarning() << "Source archive finished with incomplete, invalid or interrupted input; inspect source state and loss counters.";
                }
                return true;
            }
            m_hasRetry = true;
        }
        if (!m_writer->bufferBlock(m_retry))
            return fail(m_writer->lastError());
        m_hasRetry = false;
    }
    return true;
}

bool SourceArchiveConsumer::flush()
{
    m_error.clear();
    if (!m_writer->flush())
        return fail(m_writer->lastError());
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
        fieldCheck = SourceFieldCheckObservation{
            m_archive.format(),
            *m_archive.sourceStart(),
            *result, complete, m_archive.fieldCheck().has_value()};
    return {m_finished, complete, sourceState, input, committed.nextFrame,
            m_finished ? trailing : 0, committed, fieldCheck};
}

QString SourceArchiveConsumer::lastError() const { return m_error; }

} // namespace soundlevel
