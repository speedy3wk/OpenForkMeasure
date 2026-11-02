#ifndef SOUNDLEVEL_BLOCKENERGYWRITER_H
#define SOUNDLEVEL_BLOCKENERGYWRITER_H

#include "sampleblockqueue.h"
#include "measurement/dsp/energyaccumulator.h"
#include "measurement/dsp/zleveldetector.h"
#include "measurement/dsp/fieldcheckaccumulator.h"
#include "measurement/storage/timeseriesarchive.h"
#include <QTimeZone>

namespace soundlevel {

struct InputLevelSnapshot
{
    quint64 nextFrame;
    LevelResult levels;
    LevelResult a;
    LevelResult c;
    double shortLeqADb;
};

class BlockEnergyWriter
{
public:
    BlockEnergyWriter(TimeSeriesArchive &archive, unsigned int channel, unsigned int channelCount,
                      quint32 maximumBufferedIntervals = 128,
                      const std::optional<FieldCheckConfiguration> &fieldCheck = std::nullopt,
                      unsigned int shortLeqWindowMinutes = 0,
                      bool alignIntervalsToHalfHour = false,
                      const QTimeZone &timeZone = QTimeZone::systemTimeZone());
    ~BlockEnergyWriter();
    BlockEnergyWriter(const BlockEnergyWriter &) = delete;
    BlockEnergyWriter &operator=(const BlockEnergyWriter &) = delete;

    // Success means buffered, not committed. Failure never consumes the new block.
    bool bufferBlock(const SampleBlock &block);
    bool flush();
    qsizetype bufferedIntervals() const;
    QString lastError() const;
    InputLevelSnapshot bufferedInputLevels() const;
    // Runtime input summary; schema-3 interval states are committed separately.
    InputLevelSnapshot committedInputLevels() const;
    std::optional<FieldCheckResult> fieldCheckResult() const;

private:
    bool fail(const QString &message);

    TimeSeriesArchive &m_archive;
    unsigned int m_channel;
    unsigned int m_channels;
    quint32 m_capacity;
    EnergyAccumulator m_energy;
    LevelDetector m_levels;
    LevelDetector m_a;
    LevelDetector m_c;
    QTimeZone m_timeZone;
    bool m_alignIntervalsToHalfHour;
    std::unique_ptr<FieldCheckAccumulator> m_fieldCheck;
    QVector<EnergyInterval> m_pending;
    std::vector<float> m_channelSamples;
    quint64 m_nextFrame;
    InputLevelSnapshot m_committedLevels;
    quint64 m_previousDeviceEnd = 0;
    bool m_devicePositionValid = false;
    bool m_recovered;
    QString m_lastError;
};

} // namespace soundlevel

#endif
