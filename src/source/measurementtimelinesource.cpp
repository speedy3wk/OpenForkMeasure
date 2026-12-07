#include "measurementtimelinesource.h"

#include "math/calibration.h"
#include "common/timelineintervaljson.h"

#include <QDateTime>
#include <QMetaMethod>
#include <QMetaProperty>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace source
{

namespace
{

bool readFinite(const QJsonValue& value, double& result)
{
    if (!value.isDouble())
        return false;
    result = value.toDouble();
    return true;
}

bool readLevel(const QJsonValue& value, double& result)
{
    if (value.toString() == QStringLiteral("-inf")) {
        result = -std::numeric_limits<double>::infinity();
        return true;
    }
    return readFinite(value, result);
}

} // namespace

MeasurementTimelineSource::MeasurementTimelineSource() : m_snapshot(std::make_shared<const Snapshot>())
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

bool MeasurementTimelineSource::update(const workspace::RecordingPoint& point, const QJsonArray& intervals,
                                       bool historical, const workspace::LocationCorrection& location)
{
    if (point.rate.value_or(0) <= 0) {
        setActive(false);
        qWarning() << "Cannot update the measurement timeline source with an invalid sample rate.";
        return false;
    }
    const auto sampleRate = static_cast<unsigned int>(*point.rate);

    auto next = std::make_shared<Snapshot>();
    next->point = point;
    next->sampleRate = sampleRate;
    next->historical = historical;

    for (const auto& entry : intervals) {
        QString error;
        if (!common::appendTimelineIntervalFromJson(entry.toObject(), *next, error)) {
            qWarning() << "Cannot update the measurement timeline source:" << error;
            setActive(false);
            return false;
        }
    }

    setName(point.name.isEmpty() ? tr("Measurement") : point.name);
    setSampleRate(sampleRate);
    std::atomic_store_explicit(&m_snapshot, std::shared_ptr<const Snapshot>(std::move(next)),
                               std::memory_order_release);
    setSplCorrections(location.acoustics());
    setActive(true);
    emit readyRead();
    return true;
}

std::shared_ptr<const math::EnergyTimeline> MeasurementTimelineSource::timelineSnapshot() const
{
    return snapshot();
}

QByteArray MeasurementTimelineSource::timelineTimeZoneId() const
{
    const auto current = snapshot();
    return current ? current->point.measurementTimeZone().toUtf8() : QByteArray();
}

Abstract::StatisticReading MeasurementTimelineSource::levelStatistic(Abstract::LevelStatistic statistic,
                                                                     Weighting::Curve curve, Meter::Time time,
                                                                     unsigned int minutes) const
{
    using Abstract::LevelStatistic;
    if (const auto live = std::atomic_load_explicit(&m_live, std::memory_order_acquire);
        live && !m_liveRecording.load(std::memory_order_acquire))
        return live->levelStatistic(statistic, curve, time, minutes);

    // Recorded points: the recorder's own statistics over the whole recording.
    const auto current = snapshot();
    if (Abstract::StatisticReading atCursor;
        current->historical && cursorStatistic(*current, statistic, curve, time, minutes, atCursor))
        return atCursor;
    const auto& point = current->point;
    Abstract::StatisticReading result;
    result.historical = current->historical;
    result.complete = current->historical;
    result.observedSeconds = point.durationSeconds();
    // A running recording reports committed frames instead of a final duration.
    if (!point.duration && current->sampleRate > 0)
        result.observedSeconds = point.committedFrames() / current->sampleRate;
    const QString weighting = curve == Weighting::A   ? QStringLiteral("A")
                              : curve == Weighting::C ? QStringLiteral("C")
                                                      : QStringLiteral("Z");
    double value = std::numeric_limits<double>::quiet_NaN();
    switch (statistic) {
    case LevelStatistic::Maximum:
        value = point.level((time == Meter::Fast ? QStringLiteral("fastMaximum") : QStringLiteral("slowMaximum")) +
                            weighting + QStringLiteral("Db"));
        break;
    case LevelStatistic::SampledPeak:
        value = point.level(QStringLiteral("sampledPeak") + weighting + QStringLiteral("Db"));
        break;
    case LevelStatistic::InterpolatedPeak:
        if (curve == Weighting::C)
            value = point.level(QStringLiteral("lcpeakInterpolatedEstimateDb"));
        break;
    case LevelStatistic::Leq:
        value = point.level(QStringLiteral("leq") + weighting + QStringLiteral("Db"));
        break;
    case LevelStatistic::LeqMaximum: {
        result.observedSeconds = std::min(result.observedSeconds, minutes * 60.0);
        const auto rolling =
            point.profileLevels.value(QStringLiteral("rolling%1m%2").arg(minutes).arg(weighting)).toObject();
        result.complete = readLevel(rolling.value(QStringLiteral("maximumFullDb")), value);
        if (!result.complete)
            readLevel(rolling.value(QStringLiteral("maximumDb")), value);
        result.valid = current->historical || rolling.isEmpty() || rolling.value(QStringLiteral("valid")).toBool();
        break;
    }
    case LevelStatistic::RasterMaximum: {
        const auto clock =
            point.profileLevels.value(QStringLiteral("clock%1m%2").arg(minutes).arg(weighting)).toObject();
        result.observedSeconds = clock.value(QStringLiteral("currentObservedSeconds")).toDouble();
        // The observed maximum also covers partial windows; the complete one wins on a tie.
        double completeValue = 0;
        const bool hasComplete = readLevel(clock.value(QStringLiteral("maximumCompleteDb")), completeValue);
        const bool hasObserved = readLevel(clock.value(QStringLiteral("maximumObservedDb")), value);
        result.complete = hasComplete && (!hasObserved || completeValue >= value);
        if (result.complete)
            value = completeValue;
        result.valid = current->historical || clock.isEmpty() || clock.value(QStringLiteral("valid")).toBool();
        break;
    }
    }
    result.value = value - math::Calibration::splOffsetDb;
    return result;
}

void MeasurementTimelineSource::setCursorSeconds(double seconds)
{
    if (!std::isfinite(seconds))
        seconds = std::numeric_limits<double>::quiet_NaN();
    const auto previous = m_cursorSeconds.exchange(seconds);
    if (previous == seconds || (std::isnan(previous) && std::isnan(seconds)))
        return;
    emit cursorMoved();
}

const math::TimelineCurveValues* MeasurementTimelineSource::cursorCurves(const Snapshot& current,
                                                                         std::size_t& index) const
{
    const double cursor = m_cursorSeconds.load();
    if (!std::isfinite(cursor) || current.sampleRate == 0 || current.intervals.empty() ||
        current.curves.size() != current.intervals.size())
        return nullptr;
    const auto sample = quint64(std::llround(std::max(0.0, cursor) * double(current.sampleRate)));
    const auto next = std::upper_bound(
        current.intervals.begin(), current.intervals.end(), sample,
        [](quint64 value, const math::EnergyInterval& interval) { return value < interval.firstSample; });
    if (next == current.intervals.begin())
        return nullptr;
    index = std::size_t(next - current.intervals.begin()) - 1;
    const auto selected = index;
    // Fine display buckets may end before an audio interval does. Keep the last
    // recorded running state, not a future value or a recalculated window.
    while (!std::isfinite(current.curves[index].seconds)) {
        const auto& interval = current.intervals[index];
        if (index == 0 || (interval.quality & (math::EnergyInterval::GapBefore | math::EnergyInterval::ClockUncertain |
                                               math::EnergyInterval::DeviceDiscontinuity))) {
            index = selected;
            break;
        }
        --index;
    }
    return &current.curves[index];
}

// Statistics at the History cursor come from the archive's running values at the bucket the
// cursor falls in (their resolution is the timeline bucket), never recalculated profile windows.
// False when the archive holds nothing for the request; the whole-recording value applies then.
bool MeasurementTimelineSource::cursorStatistic(const Snapshot& current, Abstract::LevelStatistic statistic,
                                                Weighting::Curve curve, Meter::Time time, unsigned int minutes,
                                                Abstract::StatisticReading& result, bool currentWindow) const
{
    using Abstract::LevelStatistic;
    using Value = math::TimelineCurveValues;
    const double cursor = m_cursorSeconds.load();
    if (!std::isfinite(cursor) || current.sampleRate == 0 || current.intervals.empty() ||
        (curve != Weighting::A && curve != Weighting::C))
        return false;

    const double rate = double(current.sampleRate);
    const auto sample = quint64(std::llround(std::max(0.0, cursor) * rate));
    const auto next = std::upper_bound(
        current.intervals.begin(), current.intervals.end(), sample,
        [](quint64 value, const math::EnergyInterval& interval) { return value < interval.firstSample; });
    if (next == current.intervals.begin())
        return false;
    auto index = std::size_t(next - current.intervals.begin()) - 1;
    const bool curves = current.curves.size() == current.intervals.size();
    const math::TimelineCurveValues* running = nullptr;
    if (statistic == LevelStatistic::Maximum || statistic == LevelStatistic::LeqMaximum ||
        statistic == LevelStatistic::RasterMaximum)
        running = cursorCurves(current, index);
    const double offset = math::Calibration::splOffsetDb;
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const auto& end = current.intervals[index];

    result = {};
    result.historical = true;
    result.atSeconds = running && std::isfinite(running->seconds) ? running->seconds
                                                                  : double(end.firstSample + end.sampleCount) / rate;
    result.value = nan;

    switch (statistic) {
    case LevelStatistic::Maximum: {
        if (!curves || curve != Weighting::A)
            return false;
        const double db = current.curves[index].values[time == Meter::Fast ? Value::FastMaximumA : Value::SlowMaximumA];
        result.observedSeconds = result.atSeconds;
        result.value = std::isnan(db) ? nan : db - offset;
        return true;
    }
    case LevelStatistic::InterpolatedPeak: {
        if (!curves || curve != Weighting::C)
            return false;
        double highest = -std::numeric_limits<double>::infinity();
        bool any = false;
        for (std::size_t i = 0; i <= index; ++i) {
            const double db = current.curves[i].values[Value::PeakC];
            if (!std::isnan(db)) {
                highest = std::max(highest, db);
                any = true;
            }
        }
        result.observedSeconds = result.atSeconds;
        result.value = any ? highest - offset : nan;
        return true;
    }
    case LevelStatistic::Leq: {
        double energy = 0;
        quint64 samples = 0;
        quint64 total = 0;
        for (std::size_t i = 0; i <= index; ++i) {
            const auto& interval = current.intervals[i];
            const auto& weighted = curve == Weighting::C ? interval.c : interval.a;
            total += interval.sampleCount;
            if (!weighted.available || interval.invalidSampleCount)
                continue;
            energy += weighted.sumSquaredFullScale;
            samples += interval.sampleCount;
        }
        if (!samples)
            return true;
        result.observedSeconds = double(samples) / rate;
        result.valid = samples == total;
        result.value =
            energy > 0 ? 10 * std::log10(energy / double(samples)) : -std::numeric_limits<double>::infinity();
        return true;
    }
    case LevelStatistic::LeqMaximum: {
        const auto& windows = Value::rollingMinutes;
        const auto window = std::find(windows.begin(), windows.end(), minutes);
        if (!curves || window == windows.end())
            return false;
        const auto first = curve == Weighting::C ? Value::RollingCFirst : Value::RollingAFirst;
        const auto slot = first + std::size_t(window - windows.begin());
        double highest = nan;
        for (std::size_t i = 0; i <= index; ++i) {
            const double db = current.curves[i].values[slot];
            if (!std::isnan(db) && (std::isnan(highest) || db > highest))
                highest = db;
        }
        result.observedSeconds = std::min(result.atSeconds, minutes * 60.0);
        result.complete = !std::isnan(highest);
        result.value = std::isnan(highest) ? nan : highest - offset;
        return true;
    }
    case LevelStatistic::RasterMaximum: {
        // The archive's running clock curve covers the 30-minute raster only.
        if (!curves || minutes != 30)
            return false;
        const auto clockSlot = curve == Weighting::C ? Value::ClockC : Value::ClockA;
        const double windowSeconds = minutes * 60.0;
        struct Block {
            double db;
            double observed;
        };
        // The window the cursor lies in, or the last row of every window up to it: complete windows
        // take precedence, otherwise the highest observed one counts.
        std::vector<Block> blocks;
        for (std::size_t i = currentWindow ? index : 0; i <= index; ++i) {
            const auto& values = current.curves[i].values;
            const double db = values[clockSlot];
            const double start = values[Value::ClockStartSeconds];
            if (std::isnan(start))
                continue;
            const Block block{db, std::max(0.0, current.curves[i].seconds - start)};
            if (!blocks.empty() && blocks.back().observed < block.observed)
                blocks.back() = block;
            else
                blocks.push_back(block);
        }
        const Block* best = nullptr;
        bool bestComplete = false;
        for (const auto& block : blocks) {
            if (std::isnan(block.db))
                continue;
            const bool complete = block.observed + 0.5 >= windowSeconds;
            if (!best || (complete && !bestComplete) || (complete == bestComplete && block.db > best->db)) {
                best = &block;
                bestComplete = complete;
            }
        }
        if (!best)
            return true;
        result.value = best->db - offset;
        result.observedSeconds = best->observed;
        result.complete = bestComplete;
        return true;
    }
    default:
        return false;
    }
}

bool MeasurementTimelineSource::resetLevelStatistics()
{
    const auto live = std::atomic_load_explicit(&m_live, std::memory_order_acquire);
    return live && !m_liveRecording.load(std::memory_order_acquire) && live->resetLevelStatistics();
}

bool MeasurementTimelineSource::canResetLevelStatistics() const
{
    const auto live = std::atomic_load_explicit(&m_live, std::memory_order_acquire);
    return live && !m_liveRecording.load(std::memory_order_acquire) && live->canResetLevelStatistics();
}

void MeasurementTimelineSource::setLiveSource(const std::shared_ptr<Abstract::Source>& source, bool recording)
{
    recording = recording && source;
    if (std::atomic_load_explicit(&m_live, std::memory_order_acquire) == source &&
        m_liveRecording.load(std::memory_order_acquire) == recording)
        return;
    m_liveRecording.store(recording, std::memory_order_release);
    for (const auto& connection : std::as_const(m_liveConnections))
        disconnect(connection);
    m_liveConnections.clear();
    std::atomic_store_explicit(&m_live, source, std::memory_order_release);
    if (source) {
        m_liveConnections.append(
            connect(source.get(), &Abstract::Source::readyRead, this, &MeasurementTimelineSource::liveLevelsReady));
        const auto index = source->metaObject()->indexOfProperty("levelResponse");
        const auto slot = metaObject()->method(metaObject()->indexOfSlot("liveLevelResponseChanged()"));
        if (index >= 0 && source->metaObject()->property(index).hasNotifySignal())
            m_liveConnections.append(
                connect(source.get(), source->metaObject()->property(index).notifySignal(), this, slot));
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
    if (const auto current = snapshot(); current->historical && (curve == Weighting::A || curve == Weighting::C)) {
        std::size_t index = 0;
        if (const auto* curves = cursorCurves(*current, index)) {
            using Value = math::TimelineCurveValues;
            const double db =
                curves->values[curve == Weighting::A ? (time == Meter::Fast ? Value::FastA : Value::SlowA)
                                                     : (time == Meter::Fast ? Value::FastC : Value::SlowC)];
            return std::isnan(db) ? std::numeric_limits<float>::quiet_NaN()
                                  : float(db - math::Calibration::splOffsetDb);
        }
    }
    const auto response = time == Meter::Fast ? QStringLiteral("fast") : QStringLiteral("slow");
    const auto weighting = curve == Weighting::A   ? QStringLiteral("A")
                           : curve == Weighting::C ? QStringLiteral("C")
                                                   : QStringLiteral("Z");
    const auto key = response + weighting + QStringLiteral("Db");
    return float(snapshot()->point.level(key) - math::Calibration::splOffsetDb);
}

float MeasurementTimelineSource::peak(Weighting::Curve curve, Meter::Time time) const
{
    if (const auto live = std::atomic_load_explicit(&m_live, std::memory_order_acquire))
        return live->peak(curve, time);
    const auto current = snapshot();
    // A live recording point only holds the running maximum, not a windowed peak.
    if (!current->historical)
        return std::numeric_limits<float>::quiet_NaN();
    const auto key = curve == Weighting::A   ? QStringLiteral("sampledPeakADb")
                     : curve == Weighting::C ? QStringLiteral("sampledPeakCDb")
                                             : QStringLiteral("sampledPeakZDb");
    return float(current->point.level(key) - math::Calibration::splOffsetDb);
}

float MeasurementTimelineSource::referenceLevel() const
{
    return std::numeric_limits<float>::quiet_NaN();
}

math::Leq::LiveValue MeasurementTimelineSource::liveLeq(Weighting::Curve curve, const QString& time) const
{
    if (const auto live = std::atomic_load_explicit(&m_live, std::memory_order_acquire))
        return live->liveLeq(curve, time);
    // History cursor: the rolling window of that length ending at the cursor's bucket.
    if (const auto current = snapshot(); current->historical && (curve == Weighting::A || curve == Weighting::C)) {
        std::size_t index = 0;
        if (const auto* curves = cursorCurves(*current, index)) {
            using Value = math::TimelineCurveValues;
            const auto minutes = time.trimmed().split(QLatin1Char(' ')).first().toUInt();
            const auto& windows = Value::rollingMinutes;
            if (const auto window = std::find(windows.begin(), windows.end(), minutes); window != windows.end()) {
                math::Leq::LiveValue result;
                const auto first = curve == Weighting::C ? Value::RollingCFirst : Value::RollingAFirst;
                const double db = curves->values[first + std::size_t(window - windows.begin())];
                result.db = std::isnan(db) ? db : db - math::Calibration::splOffsetDb;
                result.seconds = minutes * 60.0;
                result.complete = !std::isnan(db);
                result.atSeconds =
                    std::isfinite(curves->seconds)
                        ? curves->seconds
                        : double(current->intervals[index].firstSample + current->intervals[index].sampleCount) /
                              current->sampleRate;
                return result;
            }
        }
    }
    return Abstract::Source::liveLeq(curve, time);
}

double MeasurementTimelineSource::cursorLevelSeconds(Weighting::Curve curve) const
{
    const auto current = snapshot();
    std::size_t index = 0;
    if (!current->historical || (curve != Weighting::A && curve != Weighting::C))
        return std::numeric_limits<double>::quiet_NaN();
    const auto* curves = cursorCurves(*current, index);
    if (!curves)
        return std::numeric_limits<double>::quiet_NaN();
    return std::isfinite(curves->seconds)
               ? curves->seconds
               : double(current->intervals[index].firstSample + current->intervals[index].sampleCount) /
                     current->sampleRate;
}

math::Leq::LiveValue MeasurementTimelineSource::liveLeqWindow(Weighting::Curve curve, unsigned int minutes) const
{
    const auto current = snapshot();
    const auto clock = current->point.profileLevels
                           .value(QStringLiteral("clock%1m%2").arg(minutes).arg(curve == Weighting::C ? 'C' : 'A'))
                           .toObject();
    if (curve != Weighting::Z && !current->historical && m_liveRecording.load(std::memory_order_acquire) &&
        !clock.isEmpty()) {
        // The recorder reports this window itself; its value, not the GUI input, is authoritative.
        math::Leq::LiveValue result;
        const auto offset = math::Calibration::splOffsetDb;
        result.windowStartUtcMs =
            QDateTime::fromString(clock.value(QStringLiteral("currentStartUtc")).toString(), Qt::ISODateWithMs)
                .toMSecsSinceEpoch();
        result.windowEndUtcMs =
            QDateTime::fromString(clock.value(QStringLiteral("currentEndUtc")).toString(), Qt::ISODateWithMs)
                .toMSecsSinceEpoch();
        result.windowSeconds = clock.value(QStringLiteral("currentObservedSeconds")).toDouble();
        result.windowComplete = clock.value(QStringLiteral("complete")).toBool();
        result.windowValid = clock.value(QStringLiteral("valid")).toBool();
        // A recording started inside the clock block observes only part of it.
        double remaining = 0;
        const bool timed = readFinite(clock.value(QStringLiteral("currentRemainingSeconds")), remaining) &&
                           result.windowStartUtcMs > 0 && result.windowEndUtcMs > result.windowStartUtcMs;
        result.sampleUtcMs = timed ? result.windowEndUtcMs - qint64(std::llround(remaining * 1000.0)) : 0;
        const auto resolution = current->point.profileLevels.value(QStringLiteral("timeResolutionSeconds")).toDouble();
        result.windowCovered = result.windowValid && timed &&
                               double(result.sampleUtcMs - result.windowStartUtcMs) / 1000.0 - result.windowSeconds <=
                                   std::max(0.0, resolution);
        double value = 0;
        if (readLevel(clock.value(QStringLiteral("currentDb")), value))
            result.windowDb = value - offset;
        if (readLevel(clock.value(QStringLiteral("currentLowerBoundDb")), value))
            result.minimumEndDb = value - offset;
        double recent = 0;
        if (timed && readLevel(clock.value(QStringLiteral("recentDb")), recent) && std::isfinite(result.windowDb)) {
            const auto energySeconds = std::pow(10.0, result.windowDb / 10.0) * result.windowSeconds;
            result.projectedEndDb =
                math::Leq::projectedWindowDb(energySeconds, recent - offset, remaining, minutes * 60.0);
        }
        return result;
    }
    if (Abstract::StatisticReading atCursor; current->historical && curve != Weighting::Z &&
                                             cursorStatistic(*current, Abstract::LevelStatistic::RasterMaximum, curve,
                                                             Meter::Fast, minutes, atCursor, true)) {
        // History cursor: the archive's running clock window at that time.
        math::Leq::LiveValue result;
        result.windowDb = atCursor.value;
        result.windowSeconds = atCursor.observedSeconds;
        result.windowComplete = atCursor.complete;
        result.windowCovered = atCursor.complete;
        result.windowValid = !std::isnan(atCursor.value);
        result.atSeconds = atCursor.atSeconds;
        return result;
    }
    if (current->historical && !clock.isEmpty()) {
        // Recorded point: read the clock-aligned window value from the archive.
        math::Leq::LiveValue result;
        const auto offset = math::Calibration::splOffsetDb;
        result.windowStartUtcMs =
            QDateTime::fromString(clock.value(QStringLiteral("currentStartUtc")).toString(), Qt::ISODateWithMs)
                .toMSecsSinceEpoch();
        result.windowEndUtcMs =
            QDateTime::fromString(clock.value(QStringLiteral("currentEndUtc")).toString(), Qt::ISODateWithMs)
                .toMSecsSinceEpoch();
        result.windowSeconds = clock.value(QStringLiteral("currentObservedSeconds")).toDouble();
        result.windowComplete = clock.value(QStringLiteral("complete")).toBool();
        result.windowValid = clock.value(QStringLiteral("valid")).toBool();
        double value = 0;
        if (readLevel(clock.value(QStringLiteral("currentDb")), value))
            result.windowDb = value - offset;
        return result;
    }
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

} // namespace source
