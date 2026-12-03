#ifndef STORAGE_TIMESERIESARCHIVE_H
#define STORAGE_TIMESERIESARCHIVE_H

#include <QByteArray>
#include <QString>
#include <QUuid>
#include <QVector>
#include <QJsonObject>
#include <QJsonArray>
#include <QTimeZone>
#include <array>
#include <memory>
#include <optional>
#include "math/clockwindow.h"
#include "math/energyinterval.h"
#include "math/fieldcheckaccumulator.h"
#include "math/locationcorrection.h"

class QLockFile;

namespace storage
{

struct TimeSeriesFormat {
    QUuid measurementId;
    QUuid measurementPointId;
    quint32 sampleRate = 0;
    double pascalsPerFullScale = 0;
};

struct TimeSeriesChunk {
    quint16 schemaVersion = 0;
    TimeSeriesFormat format;
    quint64 sequence = 0;
    QByteArray previousDigest;
    QByteArray digest;
    QVector<math::EnergyInterval> intervals;
};

struct CompletedClockWindow {
    qint64 startUtcMs = 0;
    quint64 firstSample = 0;
    quint64 endSample = 0;
    std::optional<double> leqADb;
    std::optional<double> leqCDb;
};

struct WeightedRecovery {
    bool complete = true;
    bool interrupted = false;
    quint64 sampleCount = 0;
    double sumSquaredFullScale = 0;
    double peakFullScale = 0;
    bool interpolatedPeakAvailable = true;
    double interpolatedPeakFullScale = 0;
    //! Sample and UTC time of the interval that raised interpolatedPeakFullScale.
    quint64 interpolatedPeakSample = 0;
    qint64 interpolatedPeakUtcMs = 0;
    //! UTC start of the interval in which the running fast / slow maximum last rose; 0 when unknown.
    qint64 fastMaximumUtcMs = 0;
    qint64 slowMaximumUtcMs = 0;
    double fastSquaredFullScale = 0;
    double slowSquaredFullScale = 0;
    double fastMaximumSquaredFullScale = 0;
    double slowMaximumSquaredFullScale = 0;
    double energyCompensation = 0;
};

struct TimeSeriesRecovery {
    quint64 chunkCount = 0;
    quint64 nextSample = 0;
    quint64 missingSamples = 0;
    quint64 uncertainIntervals = 0;
    QByteArray lastDigest;
    bool zTimeResponseInterrupted = false;
    double zFastMaximumSquaredFullScale = 0;
    double zSlowMaximumSquaredFullScale = 0;
    quint64 invalidSamples = 0;
    quint64 clippedSamples = 0;
    double sumSquaredFullScale = 0;
    double peakFullScale = 0;
    double energyCompensation = 0;
    WeightedRecovery a;
    WeightedRecovery c;
    bool doseComplete = true;
    math::DosePercents dosePercent{};
    math::DosePercents doseCompensation{};
};

struct SourceArchiveStart {
    QUuid sourceId;
    QJsonObject sourceSnapshot;
    quint32 channelCount = 0;
    quint32 channel = 0;
    std::optional<math::FieldCheckConfiguration> fieldCheck;
};

struct SourceArchiveClosure {
    enum class Reason { Stopped = 1, SourceChanged = 2, InvalidInput = 3, CounterOverflow = 4 };

    QUuid sourceId;
    QJsonObject sourceSnapshot;
    quint32 channelCount = 0;
    quint32 channel = 0;
    Reason reason = Reason::Stopped;
    quint64 observedFrames = 0;
    quint64 droppedFrames = 0;
    quint64 rejectedBlocks = 0;
    bool counterOverflow = false;
};

class TimeSeriesArchive
{
public:
    enum class FieldCheckState { NotRequested, Pending, Recorded };
    static constexpr quint32 MaximumIntervalsPerChunk = 65536;
    //! Most rows of a report timeline; longer recordings use longer buckets (10 s up to six hours).
    static constexpr double ReportTimelineMaximumRows = 2160;

    TimeSeriesArchive(const QString& directory, const TimeSeriesFormat& format);
    ~TimeSeriesArchive();
    TimeSeriesArchive(const TimeSeriesArchive&) = delete;
    TimeSeriesArchive& operator=(const TimeSeriesArchive&) = delete;

    bool open();
    bool recordSourceStart(const SourceArchiveStart& start);
    std::optional<SourceArchiveStart> sourceStart() const;
    // Completion notifications describe every newly committed valid clock
    // window, including multiple windows in one chunk. Configure profileLevels
    // with the captured time zone before requesting them.
    bool append(const QVector<math::EnergyInterval>& intervals,
                QVector<CompletedClockWindow>* completedClockWindows = nullptr);
    bool finalize(const SourceArchiveClosure& closure);
    std::optional<SourceArchiveClosure> closure() const;
    bool recordFieldCheck(const math::FieldCheckResult& result);
    std::optional<math::FieldCheckResult> fieldCheck() const;
    QJsonObject fieldCheckEvidence() const;
    FieldCheckState fieldCheckState() const;
    //! Third-octave bands of a location capture, stored beside the field check.
    bool recordLocationSpectrum(const QVector<math::LocationBand>& bands);
    QVector<math::LocationBand> locationSpectrum() const;
    QJsonObject locationSpectrumEvidence() const;
    bool inputComplete() const;
    //! An archive without a closure whose recovered chunks hold no gap or invalid sample: all that was
    //! written is consistent, but nothing proves that the input ended there.
    bool recoveredWithoutClosure() const;
    bool isOpen() const;
    QString directory() const;
    TimeSeriesFormat format() const;
    QString lastError() const;
    TimeSeriesRecovery recovery() const;
    QJsonObject levelMetrics(bool requireClosure = false) const;
    // The clock-aligned 30-minute windows: A and C level, C peak with its time, clipped samples and coverage.
    bool halfHourLeqA(const QTimeZone& timeZone, QJsonArray& windows, QString& error,
                      bool timeZoneCaptured = true) const;
    // Archive-interval-end metrics, not per-sample rolling maxima. A fractional
    // trailing boundary includes the whole overlapping interval without scaling
    // its energy; observedSeconds and exactWindow disclose that enclosure.
    // maximumDb switches from startup observed maxima to full (possibly
    // enclosing) window maxima once the recording reaches the requested length.
    // maximumObservedDb retains all observed endpoint maxima separately.
    // currentBasis/maximumBasis label observed-only, full or enclosing values.
    // Invalid current windows have null levels; earlier valid maxima survive.
    // timeResolutionSeconds is the largest committed interval duration.
    // Both clock30mA/C expose maximumCompleteDb for clean full blocks and
    // maximumObservedDb (also maximumDb) for completed/partial observed blocks.
    // Clock maxima compare finalized block means and the replaceable current
    // mean, never successive prefixes of the same block.
    // currentLowerBoundDb/maximumLowerBoundDb spread the observed valid energy
    // over the whole 30 minutes: certain lower bounds of the block level, also
    // for partial blocks. currentRemainingSeconds runs to the block end.
    // A missing/unfrozen zone invalidates clock metrics, not rolling metrics.
    bool profileLevels(const QTimeZone& timeZone, QJsonObject& result, QString& error,
                       bool timeZoneCaptured = true) const;
    // Overview bins of at least preferredBucketSeconds (but at least 10 s and at most about 720 bins); a short
    // recording keeps about 120 bins so its chart stays detailed. With a valid time zone no bin crosses a
    // 30-minute clock window and every bin carries windowLeqADb, the running LAeq of its clock window up to the
    // bin's end as halfHourLeqA() computes it (null where that window has no valid value).
    bool reportTimeline(QJsonObject& result, QString& error, quint64 preferredBucketSeconds = 0,
                        const QTimeZone& timeZone = {}, bool timeZoneCaptured = true) const;
    // Read-only finalized-archive query. Requires finite 0 <= from < to and
    // 1..720 buckets; no negative "latest" sentinel. Empty coverage succeeds.
    // Boundaries are clipped to the requested range. Overlapping intervals'
    // energy is apportioned by sample duration; their peaks are conservative
    // enclosing estimates. boundaryEstimated/timeResolutionSeconds disclose
    // this, not a claim of sub-interval precision. Quality flags and invalid/
    // clipped sample counters describe whole overlapping source intervals.
    // interpolatedPeakTimeBasis and interpolatedPeakMaxLookBehindSamples disclose timing.
    // Missing coverage is never
    // interpolated; gapBefore/hasGap and null levels disclose quality failures.
    // On failure rows are empty and error is set. No writer lock is acquired.
    // A nonempty expectedDigest must be a raw 32-byte SHA-256 final chunk
    // digest matching the verified chain, binding the query to frozen evidence.
    // Its chain includes chunk sequence/count. Integrity is verified per query;
    // callers do not need a separate open()/recovery pass.
    // Rows carry "curves": running recording values at the end of the last whole
    // interval ending in the bucket (clock windows need the captured zone).
    static bool timeline(const QString& directory, double fromSeconds, double toSeconds, int maxBuckets,
                         QJsonArray& rows, QString& error, const QByteArray& expectedDigest = {},
                         const QTimeZone& timeZone = {}, bool timeZoneCaptured = false);
    // Committed-only incremental cache: <=360 five-second buckets, covering
    // at most the latest 30 minutes (the oldest partial bucket may be omitted).
    // Same row schema as timeline(); rereads chunks only when the zone changes.
    QJsonArray liveTimeline(const QTimeZone& timeZone = {}, bool timeZoneCaptured = false) const;

    // Committed clipping occurrences in recording order. Clipped intervals closer
    // than one second are merged; each row carries its first and last affected time.
    static bool clippingEvents(const QString& directory, QJsonArray& events, QString& error);
    // Incremental cursor for repeated scans of the same append-only directory.
    // Chunks consumed by an earlier pass were verified then and are trusted
    // afterwards; each pass reads and checksum-verifies only new chunks, so a
    // fresh cursor reproduces clippingEvents() exactly. A failed pass leaves
    // the cursor at the last fully consumed chunk and may be retried.
    struct ClippingScan {
        QJsonArray occurrences() const;

        QJsonArray events;
        qsizetype nextSequence = 0;
        quint32 sampleRate = 0;
        bool openValid = false;
        quint64 openFirst = 0;
        quint64 openEnd = 0;
        quint64 openClipped = 0;
        qint64 openUtcStartMs = 0;
    };
    static bool scanClippingEvents(const QString& directory, ClippingScan& scan, QString& error);

    static bool readChunk(const QString& path, TimeSeriesChunk& chunk, QString& error);
    // Checks the fixed ownership envelope, not the schema-dependent measurement data.
    static bool readChunkIdentity(const QString& path, TimeSeriesFormat& format, QString& error);

private:
    bool fail(const QString& message);
    bool recover();
    bool recoverClosure();
    bool recoverSourceStart();
    bool recoverFieldCheck();
    bool recoverLocationSpectrum();
    struct ProfileState;
    struct TimelineState;
    static bool consumeInterval(const math::EnergyInterval& interval, const TimeSeriesFormat& format,
                                const QTimeZone& timeZone, TimeSeriesRecovery& state, ProfileState& profile,
                                math::TimelineCurveValues& values, QString& error);
    bool rebuildProfile(const QByteArray& zone, bool captured, QString& error) const;

    QString m_directory;
    TimeSeriesFormat m_format;
    std::unique_ptr<QLockFile> m_lock;
    TimeSeriesRecovery m_recovery;
    mutable std::unique_ptr<ProfileState> m_profile;
    mutable std::unique_ptr<TimelineState> m_timeline;
    QString m_lastError;
    bool m_open = false;
    std::optional<SourceArchiveClosure> m_closure;
    std::optional<SourceArchiveStart> m_sourceStart;
    QByteArray m_startDigest;
    std::optional<math::FieldCheckResult> m_fieldCheck;
    QVector<math::LocationBand> m_locationSpectrum;
};

} // namespace storage

#endif
