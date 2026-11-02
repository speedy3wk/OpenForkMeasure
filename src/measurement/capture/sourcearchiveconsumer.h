#pragma once

#include "sourcecapture.h"
#include "blockenergywriter.h"

#include <memory>
#include <QTimeZone>

namespace soundlevel {

struct SourceFieldCheckObservation
{
    TimeSeriesFormat format;
    SourceArchiveStart source;
    FieldCheckResult result;
    bool archiveComplete;
    bool persisted;
};

struct SourceArchiveStatus
{
    bool finished;
    bool inputComplete;
    SourceCapture::State sourceState;
    SampleQueueStatistics input;
    quint64 committedNextFrame;
    quint64 trailingMissingFrames;
    InputLevelSnapshot committedLevels;
    // Machine observation only; not operator confirmation or normative acceptance.
    std::optional<SourceFieldCheckObservation> fieldCheck;
};

// Single consumer thread. Does not open devices, alter a source or own its lifetime.
class SourceArchiveConsumer
{
public:
    SourceArchiveConsumer(std::shared_ptr<SourceCapture> capture, TimeSeriesArchive &archive,
                          quint32 maximumBufferedIntervals = 128,
                          const std::optional<FieldCheckConfiguration> &fieldCheck = std::nullopt,
                          unsigned int shortLeqWindowMinutes = 0,
                          bool alignIntervalsToHalfHour = false,
                          const QTimeZone &timeZone = QTimeZone::systemTimeZone());
    ~SourceArchiveConsumer();
    SourceArchiveConsumer(const SourceArchiveConsumer &) = delete;
    SourceArchiveConsumer &operator=(const SourceArchiveConsumer &) = delete;

    // At most maximumBlocks are accepted per call. A failed block remains here for retry.
    bool drain(quint32 maximumBlocks = 128);
    bool flush();
    SourceArchiveStatus status() const;
    QString lastError() const;

private:
    bool fail(const QString &message);

    std::shared_ptr<SourceCapture> m_capture;
    TimeSeriesArchive &m_archive;
    std::unique_ptr<BlockEnergyWriter> m_writer;
    SampleBlock m_retry;
    bool m_hasRetry = false;
    bool m_finished = false;
    QString m_error;
};

} // namespace soundlevel
