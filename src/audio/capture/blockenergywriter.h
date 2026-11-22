#ifndef AUDIO_BLOCKENERGYWRITER_H
#define AUDIO_BLOCKENERGYWRITER_H

#include "sampleblockqueue.h"
#include "math/energyaccumulator.h"
#include "math/zleveldetector.h"
#include "math/fieldcheckaccumulator.h"
#include "math/locationspectrumaccumulator.h"
#include "storage/timeseriesarchive.h"
#include <QTimeZone>
#include <functional>

namespace audio {

struct InputLevelSnapshot
{
    quint64 nextFrame;
    math::LevelResult levels;
    math::LevelResult a;
    math::LevelResult c;
};

class BlockEnergyWriter
{
public:
    using IntervalObserver = std::function<void(const math::EnergyInterval &, const float *)>;
    using ClockObserver = std::function<void(const storage::CompletedClockWindow &)>;

    BlockEnergyWriter(storage::TimeSeriesArchive &archive, unsigned int channel, unsigned int channelCount,
                      quint32 maximumBufferedIntervals = 128,
                      const std::optional<math::FieldCheckConfiguration> &fieldCheck = std::nullopt,
                      bool alignIntervalsToHalfHour = false,
                      const QTimeZone &timeZone = QTimeZone::systemTimeZone(),
                      IntervalObserver intervalObserver = {}, ClockObserver clockObserver = {},
                      bool locationSpectrum = false);
    ~BlockEnergyWriter();
    BlockEnergyWriter(const BlockEnergyWriter &) = delete;
    BlockEnergyWriter &operator=(const BlockEnergyWriter &) = delete;

    // Success means buffered, not committed. Failure never consumes the new block;
    // a block split at clock boundaries must fit the configured interval capacity.
    bool bufferBlock(const SampleBlock &block);
    bool flush();
    qsizetype bufferedIntervals() const;
    bool clockBoundaryBuffered() const;
    QString lastError() const;
    InputLevelSnapshot bufferedInputLevels() const;
    // Runtime input summary; interval states are committed separately.
    InputLevelSnapshot committedInputLevels() const;
    std::optional<math::FieldCheckResult> fieldCheckResult() const;
    //! Averaged third-octave bands of a location capture; empty unless requested.
    QVector<math::LocationBand> locationBands() const;
    void clearEventObservers();

private:
    struct Segment
    {
        std::size_t offset;
        std::size_t frames;
        qint64 utcStartMs;
        bool endsAtHalfHour;
    };

    bool fail(const QString &message);

    storage::TimeSeriesArchive &m_archive;
    unsigned int m_channel;
    unsigned int m_channels;
    quint32 m_capacity;
    math::EnergyAccumulator m_energy;
    math::LevelDetector m_levels;
    math::LevelDetector m_a;
    math::LevelDetector m_c;
    QTimeZone m_timeZone;
    bool m_alignIntervalsToHalfHour;
    IntervalObserver m_intervalObserver;
    ClockObserver m_clockObserver;
    std::unique_ptr<math::FieldCheckAccumulator> m_fieldCheck;
    std::unique_ptr<math::LocationSpectrumAccumulator> m_locationSpectrum;
    QVector<math::EnergyInterval> m_pending;
    std::vector<float> m_channelSamples;
    std::vector<Segment> m_segments;
    quint64 m_nextFrame;
    InputLevelSnapshot m_committedLevels;
    quint64 m_previousDeviceEnd = 0;
    bool m_devicePositionValid = false;
    bool m_recovered;
    bool m_clockBoundaryBuffered = false;
    QString m_lastError;
};

} // namespace audio

#endif
