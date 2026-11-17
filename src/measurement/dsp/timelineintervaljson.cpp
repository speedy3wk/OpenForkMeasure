#include "timelineintervaljson.h"
#include "math/calibration.h"

#include <cmath>
#include <limits>

namespace soundlevel {

QJsonObject timelineIntervalToJson(const EnergyInterval &interval, unsigned int sampleRate)
{
    Q_ASSERT(sampleRate > 0);
    const auto level = [&](const WeightedInterval &weighted) -> QJsonValue {
        if (!weighted.available || interval.invalidSampleCount || !interval.sampleCount)
            return QJsonValue::Null;
        if (weighted.sumSquaredFullScale == 0)
            return QStringLiteral("-inf");
        return 10 * std::log10(weighted.sumSquaredFullScale / interval.sampleCount) +
            math::Calibration::splOffsetDb;
    };
    return {{"firstSample", QString::number(interval.firstSample)},
        {"sampleCount", QString::number(interval.sampleCount)},
        {"startSeconds", double(interval.firstSample) / sampleRate},
        {"endSeconds", double(interval.firstSample + interval.sampleCount) / sampleRate},
        {"utcStartMs", interval.utcStartMs}, {"quality", qint64(interval.quality)},
        {"invalidSamples", QString::number(interval.invalidSampleCount)},
        {"clippedSamples", QString::number(interval.clippedSampleCount)},
        {"sumSquaredFullScale", interval.sumSquaredFullScale},
        {"aAvailable", interval.a.available}, {"aEnergy", interval.a.sumSquaredFullScale},
        {"cAvailable", interval.c.available}, {"cEnergy", interval.c.sumSquaredFullScale},
        {"valid", interval.invalidSampleCount == 0},
        {"gapBefore", (interval.quality & EnergyInterval::GapBefore) != 0},
        {"leqADb", level(interval.a)}, {"leqCDb", level(interval.c)}};
}

bool timelineIntervalFromJson(const QJsonObject &object, EnergyInterval &interval, QString &error)
{
    EnergyInterval result;
    const auto count = [&](const char *key, quint64 &value, bool required) {
        const auto entry = object.value(QLatin1StringView(key));
        if (entry.isUndefined())
            return !required;
        bool ok = false;
        value = entry.toString().toULongLong(&ok);
        return ok;
    };
    const auto energy = [&](const char *key, double &value, bool required) {
        const auto entry = object.value(QLatin1StringView(key));
        if (entry.isUndefined())
            return !required;
        value = entry.toDouble(-1);
        return entry.isDouble() && std::isfinite(value) && value >= 0;
    };
    const auto aAvailable = object.value("aAvailable");
    const auto cAvailable = object.value("cAvailable");
    result.a.available = aAvailable.toBool();
    result.c.available = cAvailable.toBool();
    const auto qualityValue = object.value("quality");
    const auto quality = qualityValue.toInteger();
    if (!count("firstSample", result.firstSample, true) ||
        !count("sampleCount", result.sampleCount, true) || !result.sampleCount ||
        result.sampleCount > std::numeric_limits<quint64>::max() - result.firstSample ||
        !count("invalidSamples", result.invalidSampleCount, false) ||
        !count("clippedSamples", result.clippedSampleCount, false) ||
        !energy("aEnergy", result.a.sumSquaredFullScale, result.a.available) ||
        !energy("cEnergy", result.c.sumSquaredFullScale, result.c.available) ||
        !energy("sumSquaredFullScale", result.sumSquaredFullScale, false) ||
        (!aAvailable.isUndefined() && !aAvailable.isBool()) ||
        (!cAvailable.isUndefined() && !cAvailable.isBool()) ||
        (!qualityValue.isUndefined() &&
         (!qualityValue.isDouble() || qualityValue.toDouble() != double(quality))) ||
        quality < 0 || quint64(quality) > std::numeric_limits<quint32>::max()) {
        error = QStringLiteral("Invalid sample positions, counts, quality, availability or energy in a timeline interval.");
        return false;
    }
    result.quality = quint32(quality);
    if (object.value("gapBefore").toBool() || object.value("hasGap").toBool())
        result.quality |= EnergyInterval::GapBefore;
    if (object.value("valid") == QJsonValue(false))
        result.invalidSampleCount = result.sampleCount;
    result.utcStartMs = object.value("utcStartMs").toInteger();
    interval = result;
    error.clear();
    return true;
}

} // namespace soundlevel
