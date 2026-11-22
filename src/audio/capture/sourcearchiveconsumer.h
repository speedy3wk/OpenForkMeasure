#pragma once

#include "sourcecapture.h"
#include "blockenergywriter.h"
#include "eventaudiorecorder.h"

#include <memory>
#include <QTimeZone>

namespace audio {

struct SourceFieldCheckObservation
{
    storage::TimeSeriesFormat format;
    storage::SourceArchiveStart source;
    math::FieldCheckResult result;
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
    QVector<math::LocationBand> locationBands;
    QJsonObject eventAudio;
};

struct SourceEventAudioRequest
{
    QJsonObject profile;
    QJsonObject location;
    std::shared_ptr<EventAudioBudget> budget;
};

// Single consumer thread. Does not open devices, alter a source or own its lifetime.
class SourceArchiveConsumer
{
public:
    SourceArchiveConsumer(std::shared_ptr<SourceCapture> capture, storage::TimeSeriesArchive &archive,
                          quint32 maximumBufferedIntervals = 128,
                          const std::optional<math::FieldCheckConfiguration> &fieldCheck = std::nullopt,
                          bool alignIntervalsToHalfHour = false,
                          const QTimeZone &timeZone = QTimeZone::systemTimeZone(),
                          const std::optional<SourceEventAudioRequest> &eventAudio = std::nullopt,
                          bool timeZoneCaptured = true, bool locationSpectrum = false);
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
    bool bufferRetryBlock();

    std::shared_ptr<SourceCapture> m_capture;
    storage::TimeSeriesArchive &m_archive;
    std::unique_ptr<BlockEnergyWriter> m_writer;
    std::unique_ptr<EventAudioRecorder> m_eventAudio;
    SampleBlock m_retry;
    SampleBlock m_segment;
    std::size_t m_retryOffset = 0;
    bool m_hasRetry = false;
    bool m_eventAudioActive = false;
    bool m_eventAudioFinished = false;
    bool m_finished = false;
    QString m_error;
};

} // namespace audio
