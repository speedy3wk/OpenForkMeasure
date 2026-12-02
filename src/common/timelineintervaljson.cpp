#include "timelineintervaljson.h"
#include "math/calibration.h"
#include "math/leq.h"

#include <array>
#include <cmath>
#include <limits>

namespace common
{

static_assert(math::TimelineCurveValues::rollingMinutes.size() == math::Leq::supportedWindowMinutes.size(),
              "The timeline curves carry every supported rolling window.");

namespace
{

// JSON keys of the running values in the order of TimelineCurveValues::Value; the
// dose keys follow math::occupationalDoses ("twaNioshDb", "doseNioshPercent", ...).
const QStringList& curveKeys()
{
    static const QStringList keys = [] {
        QStringList result{"clock30mADb", "clock30mCDb", "clockStartSeconds", "slowMaximumADb", "fastMaximumADb",
                           "lex8hDb",     "laeDb",       "fastADb",           "slowADb",        "fastCDb",
                           "slowCDb"};
        for (const char weighting : {'A', 'C'})
            for (const auto minutes : math::TimelineCurveValues::rollingMinutes)
                result << QStringLiteral("rolling%1m%2Db").arg(minutes).arg(weighting);
        const auto name = [](std::size_t i) {
            auto id = QString::fromLatin1(math::occupationalDoses[i].id);
            id[0] = id[0].toUpper();
            return id;
        };
        for (std::size_t i = 0; i < math::occupationalDoseCount; ++i)
            result << QStringLiteral("twa%1Db").arg(name(i));
        for (std::size_t i = 0; i < math::occupationalDoseCount; ++i)
            result << QStringLiteral("dose%1Percent").arg(name(i));
        Q_ASSERT(result.size() == int(math::TimelineCurveValues::PeakC));
        return result;
    }();
    return keys;
}

QJsonValue curveValue(double value)
{
    if (value == -std::numeric_limits<double>::infinity())
        return QStringLiteral("-inf");
    return std::isfinite(value) ? QJsonValue(value) : QJsonValue(QJsonValue::Null);
}

double curveValue(const QJsonValue& value)
{
    if (value == QJsonValue(QStringLiteral("-inf")))
        return -std::numeric_limits<double>::infinity();
    return value.isDouble() ? value.toDouble() : math::TimelineCurveValues::unavailable;
}

} // namespace

QJsonObject timelineCurvesToJson(const math::TimelineCurveValues& values)
{
    QJsonObject result{{"seconds", curveValue(values.seconds)}};
    // Unavailable values are left out: readers treat a missing key as unavailable, and a row
    // carries more than forty keys.
    for (int i = 0; i < curveKeys().size(); ++i) {
        const auto value = curveValue(values.values[std::size_t(i)]);
        if (!value.isNull())
            result.insert(curveKeys().at(i), value);
    }
    return result;
}

QJsonObject timelineIntervalToJson(const math::EnergyInterval& interval, unsigned int sampleRate)
{
    Q_ASSERT(sampleRate > 0);
    const auto level = [&](const math::WeightedInterval& weighted) -> QJsonValue {
        if (!weighted.available || interval.invalidSampleCount || !interval.sampleCount)
            return QJsonValue::Null;
        if (weighted.sumSquaredFullScale == 0)
            return QStringLiteral("-inf");
        return 10 * std::log10(weighted.sumSquaredFullScale / interval.sampleCount) + math::Calibration::splOffsetDb;
    };
    return {{"firstSample", QString::number(interval.firstSample)},
            {"sampleCount", QString::number(interval.sampleCount)},
            {"startSeconds", double(interval.firstSample) / sampleRate},
            {"endSeconds", double(interval.firstSample + interval.sampleCount) / sampleRate},
            {"utcStartMs", interval.utcStartMs},
            {"quality", qint64(interval.quality)},
            {"invalidSamples", QString::number(interval.invalidSampleCount)},
            {"clippedSamples", QString::number(interval.clippedSampleCount)},
            {"sumSquaredFullScale", interval.sumSquaredFullScale},
            {"aAvailable", interval.a.available},
            {"aEnergy", interval.a.sumSquaredFullScale},
            {"cAvailable", interval.c.available},
            {"cEnergy", interval.c.sumSquaredFullScale},
            {"valid", interval.invalidSampleCount == 0 && (interval.a.available || interval.c.available)},
            {"gapBefore", (interval.quality & math::EnergyInterval::GapBefore) != 0},
            {"leqADb", level(interval.a)},
            {"leqCDb", level(interval.c)}};
}

QJsonObject timelineIntervalToJson(const math::EnergyInterval& interval, unsigned int sampleRate,
                                   const math::TimelineCurveValues& curves)
{
    auto result = timelineIntervalToJson(interval, sampleRate);
    result.insert("curves", timelineCurvesToJson(curves));
    result.insert("lcpeakInterpolatedEstimateDb", curveValue(curves.values[math::TimelineCurveValues::PeakC]));
    return result;
}

bool timelineIntervalFromJson(const QJsonObject& object, math::EnergyInterval& interval, QString& error)
{
    math::EnergyInterval result;
    const auto count = [&](const char* key, quint64& value, bool required) {
        const auto entry = object.value(QLatin1StringView(key));
        if (entry.isUndefined())
            return !required;
        bool ok = false;
        value = entry.toString().toULongLong(&ok);
        return ok;
    };
    const auto energy = [&](const char* key, double& value, bool required) {
        const auto entry = object.value(QLatin1StringView(key));
        if (entry.isUndefined())
            return !required;
        value = entry.toDouble(-1);
        return entry.isDouble() && std::isfinite(value) && value >= 0;
    };
    const auto aAvailable = object.value("aAvailable");
    const auto cAvailable = object.value("cAvailable");
    const auto valid = object.value("valid");
    const auto gapBefore = object.value("gapBefore");
    const auto hasGap = object.value("hasGap");
    const auto utcValue = object.value("utcStartMs");
    const auto utc = utcValue.toInteger();
    const auto optionalBool = [](const QJsonValue& value) { return value.isUndefined() || value.isBool(); };
    result.a.available = aAvailable.toBool();
    result.c.available = cAvailable.toBool();
    const auto qualityValue = object.value("quality");
    const auto quality = qualityValue.toInteger();
    if (!count("firstSample", result.firstSample, true) || !count("sampleCount", result.sampleCount, true) ||
        !result.sampleCount || result.sampleCount > std::numeric_limits<quint64>::max() - result.firstSample ||
        !count("invalidSamples", result.invalidSampleCount, false) ||
        !count("clippedSamples", result.clippedSampleCount, false) ||
        !energy("aEnergy", result.a.sumSquaredFullScale, result.a.available) ||
        !energy("cEnergy", result.c.sumSquaredFullScale, result.c.available) ||
        !energy("sumSquaredFullScale", result.sumSquaredFullScale, false) || !optionalBool(aAvailable) ||
        !optionalBool(cAvailable) || !optionalBool(valid) || !optionalBool(gapBefore) || !optionalBool(hasGap) ||
        (!utcValue.isUndefined() && (!utcValue.isDouble() || utcValue.toDouble() != double(utc))) ||
        (!qualityValue.isUndefined() && (!qualityValue.isDouble() || qualityValue.toDouble() != double(quality))) ||
        quality < 0 || quint64(quality) > std::numeric_limits<quint32>::max()) {
        error = QStringLiteral(
            "Invalid sample positions, counts, timing, quality, availability or energy in a timeline interval.");
        return false;
    }
    result.quality = quint32(quality);
    if (gapBefore.toBool() || hasGap.toBool())
        result.quality |= math::EnergyInterval::GapBefore;
    // A display bucket can be invalid because of a gap, without invalid samples.
    if (valid == QJsonValue(false) && result.invalidSampleCount == 0) {
        result.a.available = false;
        result.c.available = false;
    }
    result.utcStartMs = utc;
    interval = result;
    error.clear();
    return true;
}

bool appendTimelineIntervalFromJson(const QJsonObject& object, math::EnergyTimeline& timeline, QString& error)
{
    math::EnergyInterval interval;
    if (!timelineIntervalFromJson(object, interval, error))
        return false;
    if (!timeline.intervals.empty()) {
        const auto& previous = timeline.intervals.back();
        const auto previousEnd = previous.firstSample + previous.sampleCount;
        if (interval.firstSample < previousEnd) {
            error = QStringLiteral("Out-of-order timeline intervals.");
            return false;
        }
        if (interval.firstSample != previousEnd)
            interval.quality |= math::EnergyInterval::GapBefore;
    }
    const auto curves = object.value("curves");
    const auto peak = object.value("lcpeakInterpolatedEstimateDb");
    if (curves.isObject() || !peak.isUndefined()) {
        timeline.curves.resize(timeline.intervals.size());
        math::TimelineCurveValues values;
        const auto entries = curves.toObject();
        values.seconds = curveValue(entries.value("seconds"));
        for (int i = 0; i < curveKeys().size(); ++i)
            values.values[std::size_t(i)] = curveValue(entries.value(curveKeys().at(i)));
        values.values[math::TimelineCurveValues::PeakC] = curveValue(peak);
        timeline.curves.push_back(values);
    } else if (!timeline.curves.empty()) {
        timeline.curves.emplace_back();
    }
    timeline.intervals.push_back(interval);
    return true;
}

} // namespace common
