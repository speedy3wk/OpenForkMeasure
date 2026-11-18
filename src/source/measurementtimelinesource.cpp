#include "measurementtimelinesource.h"

#include "math/calibration.h"
#include "common/timelineintervaljson.h"

#include <QMetaMethod>
#include <QMetaProperty>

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

    for (const auto &entry : intervals) {
        QString error;
        if (!appendTimelineIntervalFromJson(QJsonObject::fromVariantMap(entry.toMap()), *next, error)) {
            qWarning() << "Cannot update the measurement timeline source:" << error;
            setActive(false);
            return false;
        }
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
    const bool clockMetric = metric == QLatin1StringView("clock30mA") || metric == QLatin1StringView("clock30mC");
    const auto live = std::atomic_load_explicit(&m_live, std::memory_order_acquire);
    if (clockMetric && live && !current->historical && !m_liveRecording.load(std::memory_order_acquire)) {
        // While observing, the clock-aligned 30 min window comes from the
        // observed source's raster, the same energy average a recording reports.
        const auto window = live->liveLeqWindow(metric.endsWith(QLatin1Char('C')) ? Weighting::C : Weighting::A, 30);
        if (window.windowSeconds > 0 && std::isfinite(window.windowDb))
            result.value = window.windowDb + math::Calibration::splOffsetDb;
        result.observedSeconds = window.windowSeconds;
        result.complete = window.windowComplete;
        result.valid = window.windowValid;
    } else if (clockMetric) {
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
            result.valid = clock.value(QStringLiteral("valid")).toBool();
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

void MeasurementTimelineSource::setLiveSource(const std::shared_ptr<Abstract::Source> &source, bool recording)
{
    recording = recording && source;
    if (std::atomic_load_explicit(&m_live, std::memory_order_acquire) == source &&
        m_liveRecording.load(std::memory_order_acquire) == recording)
        return;
    m_liveRecording.store(recording, std::memory_order_release);
    for (const auto &connection : std::as_const(m_liveConnections))
        disconnect(connection);
    m_liveConnections.clear();
    std::atomic_store_explicit(&m_live, source, std::memory_order_release);
    if (source) {
        m_liveConnections.append(connect(source.get(), &Abstract::Source::readyRead,
                                         this, &MeasurementTimelineSource::liveLevelsReady));
        const auto index = source->metaObject()->indexOfProperty("levelResponse");
        const auto slot = metaObject()->method(metaObject()->indexOfSlot("liveLevelResponseChanged()"));
        if (index >= 0 && source->metaObject()->property(index).hasNotifySignal())
            m_liveConnections.append(connect(source.get(), source->metaObject()->property(index).notifySignal(),
                                             this, slot));
    }
    emit levelResponseChanged();
    emit readyRead();
}

void MeasurementTimelineSource::liveLevelResponseChanged()
{
    emit levelResponseChanged();
}

float MeasurementTimelineSource::level(Weighting::Curve curve, Meter::Time time) const
{
    if (const auto live = std::atomic_load_explicit(&m_live, std::memory_order_acquire);
        live && !m_liveRecording.load(std::memory_order_acquire))
        return live->level(curve, time);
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

float MeasurementTimelineSource::peak(Weighting::Curve curve, Meter::Time time) const
{
    if (const auto live = std::atomic_load_explicit(&m_live, std::memory_order_acquire))
        return live->peak(curve, time);
    const auto current = snapshot();
    // A live recording point only holds the running maximum, not a windowed peak.
    if (!current->historical)
        return std::numeric_limits<float>::quiet_NaN();
    const auto key = curve == Weighting::A ? QStringLiteral("sampledPeakADb") :
                     curve == Weighting::C ? QStringLiteral("sampledPeakCDb") :
                                             QStringLiteral("sampledPeakZDb");
    double value = 0;
    if (!readLevel(current->point.value(key), value))
        return std::numeric_limits<float>::quiet_NaN();
    return float(value - math::Calibration::splOffsetDb);
}

float MeasurementTimelineSource::referenceLevel() const
{
    return std::numeric_limits<float>::quiet_NaN();
}

math::Leq::LiveValue MeasurementTimelineSource::liveLeq(Weighting::Curve curve, const QString &time) const
{
    if (const auto live = std::atomic_load_explicit(&m_live, std::memory_order_acquire))
        return live->liveLeq(curve, time);
    return Abstract::Source::liveLeq(curve, time);
}

math::Leq::LiveValue MeasurementTimelineSource::liveLeqWindow(Weighting::Curve curve, unsigned int minutes) const
{
    if (const auto live = std::atomic_load_explicit(&m_live, std::memory_order_acquire))
        return live->liveLeqWindow(curve, minutes);
    return Abstract::Source::liveLeqWindow(curve, minutes);
}

Meter::Response MeasurementTimelineSource::levelResponse() const
{
    if (const auto live = std::atomic_load_explicit(&m_live, std::memory_order_acquire);
        live && !m_liveRecording.load(std::memory_order_acquire)) {
        const auto response = live->property("levelResponse");
        if (response.isValid())
            return response.value<Meter::Response>();
    }
    return Meter::Exponential;
}

std::shared_ptr<const MeasurementTimelineSource::Snapshot> MeasurementTimelineSource::snapshot() const
{
    return std::atomic_load_explicit(&m_snapshot, std::memory_order_acquire);
}

} // namespace soundlevel
