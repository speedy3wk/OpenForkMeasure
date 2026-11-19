#ifndef SOUNDLEVEL_MEASUREMENTTIMELINESOURCE_H
#define SOUNDLEVEL_MEASUREMENTTIMELINESOURCE_H

#include "abstract/source.h"

#include <atomic>
#include <deque>
#include <memory>

namespace soundlevel {

class MeasurementTimelineSource final : public Abstract::Source
{
    Q_OBJECT
    Q_PROPERTY(Meter::Response levelResponse READ levelResponse NOTIFY levelResponseChanged FINAL)

public:
    MeasurementTimelineSource();

    Shared::Source clone() const override;
    bool cloneable() const override;

    bool update(const QVariantMap &point, const QVariantList &intervals, bool historical = false,
                double correctionADb = 0, double correctionCDb = 0);
    Abstract::StatisticReading levelStatistic(Abstract::LevelStatistic statistic, Weighting::Curve curve,
                                              Meter::Time time, unsigned int minutes) const override;
    bool resetLevelStatistics() override;
    bool canResetLevelStatistics() const override;
    std::shared_ptr<const EnergyTimeline> timelineSnapshot() const override;
    float level(Weighting::Curve curve, Meter::Time time) const override;
    float peak(Weighting::Curve curve, Meter::Time time) const override;
    float referenceLevel() const override;
    math::Leq::LiveValue liveLeq(Weighting::Curve curve, const QString &time) const override;
    math::Leq::LiveValue liveLeqWindow(Weighting::Curve curve, unsigned int minutes) const override;

    Meter::Response levelResponse() const;

    //! While a measurement is observed live, current levels, peaks and live
    //! Leq values come from it; recorded and archived points do not hold them.
    //! For a recording point the source only adds peaks and live Leq meters:
    //! levels and profile values stay those reported by the recording.
    void setLiveSource(const std::shared_ptr<Abstract::Source> &source, bool recording = false);

signals:
    void levelResponseChanged();
    // Block-rate updates of the observed source; readyRead stays at the
    // timeline refresh rate so the timeline is not rebuilt per audio block.
    void liveLevelsReady();

private slots:
    void liveLevelResponseChanged();

private:
    struct Snapshot : EnergyTimeline
    {
        QVariantMap point;
        bool historical = false;
    };

    std::shared_ptr<const Snapshot> snapshot() const;

    std::shared_ptr<const Snapshot> m_snapshot;
    std::shared_ptr<Abstract::Source> m_live;
    std::atomic<bool> m_liveRecording = false;
    QList<QMetaObject::Connection> m_liveConnections;
};

} // namespace soundlevel

#endif // SOUNDLEVEL_MEASUREMENTTIMELINESOURCE_H
