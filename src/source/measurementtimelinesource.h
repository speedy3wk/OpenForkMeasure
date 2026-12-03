#ifndef SOURCE_MEASUREMENTTIMELINESOURCE_H
#define SOURCE_MEASUREMENTTIMELINESOURCE_H

#include "abstract/source.h"
#include "workspace/workspacevalues.h"

#include <atomic>
#include <deque>
#include <limits>
#include <memory>

namespace source
{

class MeasurementTimelineSource final : public Abstract::Source
{
    Q_OBJECT
    Q_PROPERTY(Meter::Response levelResponse READ levelResponse NOTIFY levelResponseChanged FINAL)

public:
    MeasurementTimelineSource();

    Shared::Source clone() const override;
    bool cloneable() const override;

    bool update(const workspace::RecordingPoint& point, const QJsonArray& intervals, bool historical = false,
                const workspace::LocationCorrection& location = {});
    Abstract::StatisticReading levelStatistic(Abstract::LevelStatistic statistic, Weighting::Curve curve,
                                              Meter::Time time, unsigned int minutes) const override;
    bool resetLevelStatistics() override;
    bool canResetLevelStatistics() const override;
    std::shared_ptr<const math::EnergyTimeline> timelineSnapshot() const override;
    QByteArray timelineTimeZoneId() const override;
    float level(Weighting::Curve curve, Meter::Time time) const override;
    float peak(Weighting::Curve curve, Meter::Time time) const override;
    float referenceLevel() const override;
    math::Leq::LiveValue liveLeq(Weighting::Curve curve, const QString& time) const override;
    math::Leq::LiveValue liveLeqWindow(Weighting::Curve curve, unsigned int minutes) const override;
    double cursorLevelSeconds(Weighting::Curve curve) const override;

    Meter::Response levelResponse() const;

    //! History cursor in recording seconds: level statistics that the archive's running values
    //! cover are read at that time instead of for the whole recording. NaN selects the whole
    //! recording.
    void setCursorSeconds(double seconds);

    //! While a measurement is observed live, current levels, peaks and live
    //! Leq values come from it; recorded and archived points do not hold them.
    //! For a recording point the source only adds peaks and live Leq meters:
    //! levels and profile values stay those reported by the recording.
    void setLiveSource(const std::shared_ptr<Abstract::Source>& source, bool recording = false);

signals:
    void levelResponseChanged();
    // Block-rate updates of the observed source; readyRead stays at the
    // timeline refresh rate so the timeline is not rebuilt per audio block.
    void liveLevelsReady();
    //! The History cursor moved; only meters that read it need to refresh.
    void cursorMoved();

private slots:
    void liveLevelResponseChanged();

private:
    struct Snapshot : math::EnergyTimeline {
        workspace::RecordingPoint point;
        bool historical = false;
    };

    std::shared_ptr<const Snapshot> snapshot() const;
    //! The archive's running values at the History cursor's bucket; nullptr without a cursor or curves.
    const math::TimelineCurveValues* cursorCurves(const Snapshot& current, std::size_t& index) const;
    //! currentWindow reads the clock window the cursor lies in instead of the highest one so far.
    bool cursorStatistic(const Snapshot& current, Abstract::LevelStatistic statistic, Weighting::Curve curve,
                         Meter::Time time, unsigned int minutes, Abstract::StatisticReading& result,
                         bool currentWindow = false) const;

    std::shared_ptr<const Snapshot> m_snapshot;
    std::shared_ptr<Abstract::Source> m_live;
    std::atomic<bool> m_liveRecording = false;
    std::atomic<double> m_cursorSeconds = std::numeric_limits<double>::quiet_NaN();
    QList<QMetaObject::Connection> m_liveConnections;
};

} // namespace source

#endif // SOURCE_MEASUREMENTTIMELINESOURCE_H
