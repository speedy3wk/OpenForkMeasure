#ifndef SOUNDLEVEL_MEASUREMENTTIMELINESOURCE_H
#define SOUNDLEVEL_MEASUREMENTTIMELINESOURCE_H

#include "abstract/source.h"

#include <deque>
#include <memory>

namespace soundlevel {

class MeasurementTimelineSource final : public Abstract::Source
{
    Q_OBJECT
    Q_PROPERTY(Meter::Response levelResponse READ levelResponse CONSTANT FINAL)

public:
    MeasurementTimelineSource();

    Shared::Source clone() const override;
    bool cloneable() const override;

    bool update(const QVariantMap &point, const QVariantList &intervals, bool historical = false,
                double correctionADb = 0, double correctionCDb = 0);
    MetricReading measurementMetric(const QString &metric) const override;
    std::shared_ptr<const EnergyTimeline> timelineSnapshot() const override;
    float level(Weighting::Curve curve, Meter::Time time) const override;
    float peak(Weighting::Curve curve, Meter::Time time) const override;
    float referenceLevel() const override;

    Meter::Response levelResponse() const noexcept;

private:
    struct Snapshot : EnergyTimeline
    {
        QVariantMap point;
        bool historical = false;
    };

    std::shared_ptr<const Snapshot> snapshot() const;

    std::shared_ptr<const Snapshot> m_snapshot;
};

} // namespace soundlevel

#endif // SOUNDLEVEL_MEASUREMENTTIMELINESOURCE_H
