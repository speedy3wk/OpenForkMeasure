#ifndef SOUNDLEVEL_ASSESSMENT_H
#define SOUNDLEVEL_ASSESSMENT_H

#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>
#include <QVector>
#include <optional>

namespace soundlevel::Assessment {

enum class EventTriggerMetric {
    Unavailable,
    SampledPeakC,
    InterpolatedPeakC,
    SlidingLeqA,
    ClockLeqA,
    ClockLeqC
};

struct EventTriggerRule
{
    QString id;
    QString metric;
    EventTriggerMetric trigger;
    double limitDb;
    QString comparison;
    double correctionDb;
};

QJsonArray profileCatalog();
QJsonArray metricCatalog();

// Empty means the supported profile schema and saved rules are valid.
QString validateProfile(const QJsonObject &profile);
QString validateAudienceLocation(const QJsonObject &location);
QString correctionCurve(const QString &metric);
std::optional<bool> exceedsLimit(double value, double limit, const QString &comparison);
// Unsupported rules are reported separately; no lifetime maximum is used as a trigger.
bool eventTriggerRules(const QJsonObject &profile, const QJsonObject &location,
                       QVector<EventTriggerRule> &rules, QStringList &unavailable, QString &error);
QJsonObject evaluate(const QJsonObject &profile, const QJsonArray &points);
QJsonArray previewRules(const QJsonObject &profile, const QJsonObject &point, bool current);

} // namespace soundlevel::Assessment

#endif // SOUNDLEVEL_ASSESSMENT_H
