#include "measurementtimelinesource.h"

#include "math/calibration.h"
#include "common/timelineintervaljson.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace soundlevel {

namespace {

bool readFinite(const QVariant &value, double &result)
{
    if (!value.isValid() || value.isNull())
        return false;
    bool ok = false;
    const auto number = value.toDouble(&ok);
    if (!ok || !std::isfinite(number))
        return false;
    result = number;
    return true;
}

bool readLevel(const QVariant &value, double &result)
{
    if (value.toString() == QStringLiteral("-inf")) {
        result = -std::numeric_limits<double>::infinity();
        return true;
    }
    return readFinite(value, result);
}

} // namespace

MeasurementTimelineSource::MeasurementTimelineSource() :
    m_snapshot(std::make_shared<const Snapshot>())
{
    setActive(false);
    setName(tr("Measurement"));
}

Shared::Source MeasurementTimelineSource::clone() const
{
    return {};
}

bool MeasurementTimelineSource::cloneable() const
{
    return false;
}

bool MeasurementTimelineSource::update(const QVariantMap &point, const QVariantList &intervals,
                                       bool historical, double correctionADb, double correctionCDb)
{
    bool rateValid = false;
    const auto sampleRate = point.value(QStringLiteral("sampleRate")).toUInt(&rateValid);
    if (!rateValid || sampleRate == 0 || !std::isfinite(correctionADb) || !std::isfinite(correctionCDb)) {
        setActive(false);
        qWarning() << "Cannot update the measurement timeline source with an invalid sample rate or correction.";
        return false;
    }

    auto next = std::make_shared<Snapshot>();
    next->point = point;
    next->sampleRate = sampleRate;
    next->historical = historical;

    quint64 previousEnd = 0;
    for (const auto &entry : intervals) {
        EnergyInterval interval;
        QString error;
        if (!timelineIntervalFromJson(QJsonObject::fromVariantMap(entry.toMap()), interval, error) ||
            interval.firstSample < previousEnd) {
            qWarning() << "Cannot update the measurement timeline source:"
                       << (error.isEmpty() ? QStringLiteral("Out-of-order timeline intervals.") : error);
            setActive(false);
            return false;
        }
        if (!next->intervals.empty() && interval.firstSample != previousEnd)
            interval.quality |= EnergyInterval::GapBefore;
        previousEnd = interval.firstSample + interval.sampleCount;
        next->intervals.push_back(interval);
    }

    const auto name = point.value(QStringLiteral("name")).toString();
    setName(name.isEmpty() ? tr("Measurement") : name);
    setSampleRate(sampleRate);
    std::atomic_store_explicit(&m_snapshot, std::shared_ptr<const Snapshot>(std::move(next)),
                               std::memory_order_release);
    setSplCorrections(float(correctionADb), float(correctionCDb));
    setActive(true);
    emit readyRead();
    return true;
}

std::shared_ptr<const EnergyTimeline> MeasurementTimelineSource::timelineSnapshot() const
{
    return snapshot();
}

Abstract::Source::MetricReading MeasurementTimelineSource::measurementMetric(const QString &metric) const
{
    const auto current = snapshot();
    MetricReading result;
    result.historical = current->historical;
    if (metric == QLatin1StringView("clock30mA") || metric == QLatin1StringView("clock30mC")) {
        const auto clock = current->point.value(QStringLiteral("profileLevels")).toMap().value(metric).toMap();
        result.observedSeconds = clock.value(QStringLiteral("currentObservedSeconds")).toDouble();
        if (current->historical) {
            if (!readLevel(clock.value(QStringLiteral("maximumCompleteDb")), result.value)) {
                readLevel(clock.value(QStringLiteral("maximumObservedDb")), result.value);
                result.complete = false;
            }
        } else {
            readLevel(clock.value(QStringLiteral("currentDb")), result.value);
            result.complete = clock.value(QStringLiteral("complete")).toBool();
        }
    } else if (metric == QLatin1StringView("laeDb") || metric == QLatin1StringView("lex8hDb") ||
               metric == QLatin1StringView("twaDb")) {
        const auto assessment = current->point.value(QStringLiteral("assessment")).toMap();
        result.correctionApplied = assessment.value(QStringLiteral("metricsCorrected")).toBool();
        if (metric == QLatin1StringView("twaDb")) {
            result.correctionApplied = true;
            for (const auto &entry : assessment.value(QStringLiteral("rules")).toList()) {
                const auto rule = entry.toMap();
                if (rule.value(QStringLiteral("metric")).toString() == metric) {
                    readLevel(rule.value(QStringLiteral("observedDb")), result.value);
                    break;
                }
            }
        } else {
            readLevel(assessment.value(QStringLiteral("metrics")).toMap().value(metric), result.value);
        }
    } else {
        const auto key = current->historical && metric == QLatin1StringView("shortLeqADb")
            ? QStringLiteral("shortLeqMaximumADb") : metric;
        readLevel(current->point.value(key), result.value);
    }
    return result;
}

float MeasurementTimelineSource::level(Weighting::Curve curve, Meter::Time time) const
{
    const auto response = time == Meter::Fast ? QStringLiteral("fast") : QStringLiteral("slow");
    const auto weighting = curve == Weighting::A ? QStringLiteral("A") :
                           curve == Weighting::C ? QStringLiteral("C") : QStringLiteral("Z");
    const auto key = response + weighting + QStringLiteral("Db");
    const auto current = snapshot();
    double value = 0;
    if (!readLevel(current->point.value(key), value))
        return std::numeric_limits<float>::quiet_NaN();
    return float(value - math::Calibration::splOffsetDb);
}

float MeasurementTimelineSource::peak(Weighting::Curve curve, Meter::Time) const
{
    const auto current = snapshot();
    const auto key = curve == Weighting::A ? QStringLiteral("sampledPeakADb") :
                     curve == Weighting::C ? QStringLiteral("sampledPeakCDb") :
                                             QStringLiteral("sampledPeakZDb");
    double value = 0;
    if (!readFinite(current->point.value(key), value))
        return std::numeric_limits<float>::quiet_NaN();
    return float(value - math::Calibration::splOffsetDb);
}

float MeasurementTimelineSource::referenceLevel() const
{
    return std::numeric_limits<float>::quiet_NaN();
}

Meter::Response MeasurementTimelineSource::levelResponse() const noexcept
{
    return Meter::Exponential;
}

std::shared_ptr<const MeasurementTimelineSource::Snapshot> MeasurementTimelineSource::snapshot() const
{
    return std::atomic_load_explicit(&m_snapshot, std::memory_order_acquire);
}

} // namespace soundlevel
