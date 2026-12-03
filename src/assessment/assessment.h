#ifndef ASSESSMENT_ASSESSMENT_H
#define ASSESSMENT_ASSESSMENT_H

#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>
#include <QVector>
#include <optional>

namespace math
{
struct LocationCorrection;
}

namespace assessment
{

enum class EventTriggerMetric {
    Unavailable,
    SampledPeakC,
    InterpolatedPeakC,
    SlidingLeqA,
    SlidingLeqC,
    ClockLeqA,
    ClockLeqC
};

struct EventTriggerRule {
    QString id;
    QString metric;
    EventTriggerMetric trigger;
    double limitDb;
    QString comparison;
    double correctionDb;
    // Length of a rolling window; 0 for triggers without one.
    int windowMinutes = 0;
};

QJsonArray profileCatalog();
QJsonArray metricCatalog();

// Chart types a measurement view may offer for a profile. The list is derived
// from the profile's rules and the metric catalog, so a view never offers a
// chart that cannot show the profile's metrics.
QStringList availableChartTypes(const QJsonObject& profile);

// Empty means the supported profile schema and saved rules are valid.
QString validateProfile(const QJsonObject& profile);
QString validateAudienceLocation(const QJsonObject& location);
QString validateAudienceLocation(const math::LocationCorrection& location);
QString correctionCurve(const QString& metric);
// Level meter configuration showing a catalog metric: type, curve, time,
// maximum and interpolated. Empty when no meter shows the metric.
QJsonObject meterConfiguration(const QString& metric, int windowMinutes = 0);
std::optional<bool> exceedsLimit(double value, double limit, const QString& comparison);
// Unsupported rules are reported separately; no lifetime maximum is used as a trigger.
bool eventTriggerRules(const QJsonObject& profile, const QJsonObject& location, QVector<EventTriggerRule>& rules,
                       QStringList& unavailable, QString& error);
// How a metric is evaluated: "recording", "recording-maximum", "clock-30-minute", "sliding", "recording-dose",
// "recording-contribution" or "recording-exposure"; empty for an unknown metric.
QString metricBasis(const QString& metric);
// Whether a rule of the profile compares a clock-aligned 30-minute window.
bool usesClockWindows(const QJsonObject& profile);
QJsonObject evaluate(const QJsonObject& profile, const QJsonArray& points);
QJsonArray previewRules(const QJsonObject& profile, const QJsonObject& point, bool current);
// Compares the clip level of a pressure scale (Pa at digital full scale) with the
// microphone levels the profile limits require. Peak rules use the clip level;
// energy rules use the highest unclipped sine level, 3 dB below it.
QJsonObject measurementRange(const QJsonObject& profile, const QJsonObject& location, double pascalsPerFullScale);

} // namespace assessment

#endif // ASSESSMENT_ASSESSMENT_H
