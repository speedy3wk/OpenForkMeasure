/**
 *  OSM
 *  Copyright (C) 2022  Pavel Smokotnin

 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.

 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.

 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
#include "inputitem.h"
#include "common/timelineintervaljson.h"

namespace remote
{

namespace
{
double decodeLevel(const QJsonValue& value)
{
    if (value.isDouble())
        return value.toDouble();
    if (value.toString() == "-inf")
        return -std::numeric_limits<double>::infinity();
    return std::numeric_limits<double>::quiet_NaN();
}
}

InputItem::InputItem(QObject* parent) : Item(parent), Meta::Input(), m_estimated(0), m_estimatedDelta(0)
{
    setObjectName("RemoteInput");
    setSampleRate(0);
}

void InputItem::setLiveLeq(const QJsonObject& values)
{
    m_liveLeq = values;
}

void InputItem::setTimeline(const QJsonArray& intervals, unsigned int rate)
{
    auto next = std::make_shared<math::EnergyTimeline>();
    next->sampleRate = rate ? rate : sampleRate();
    for (const auto& entry : intervals) {
        QString error;
        if (!common::appendTimelineIntervalFromJson(entry.toObject(), *next, error)) {
            qWarning() << "Invalid remote measurement timeline:" << error;
            next->intervals.clear();
            next->curves.clear();
            break;
        }
    }
    std::atomic_store_explicit(&m_timeline, std::shared_ptr<const math::EnergyTimeline>(std::move(next)),
                               std::memory_order_release);
}

std::shared_ptr<const math::EnergyTimeline> InputItem::timelineSnapshot() const
{
    return std::atomic_load_explicit(&m_timeline, std::memory_order_acquire);
}

math::Leq::LiveValue InputItem::liveLeq(Weighting::Curve curve, const QString& time) const
{
    const auto value = m_liveLeq.value(Weighting::curveName(curve)).toObject().value(time).toObject();
    math::Leq::LiveValue result;
    result.db = decodeLevel(value.value("db"));
    result.seconds = value.value("seconds").toDouble();
    result.complete = value.value("complete").toBool();
    result.windowStartUtcMs = value.value("windowStartUtcMs").toInteger();
    result.windowEndUtcMs = value.value("windowEndUtcMs").toInteger();
    result.sampleUtcMs = value.value("sampleUtcMs").toInteger();
    result.minimumEndDb = decodeLevel(value.value("minimumEndDb"));
    result.projectedEndDb = decodeLevel(value.value("projectedEndDb"));
    result.windowDb = decodeLevel(value.value("windowDb"));
    result.windowSeconds = value.value("windowSeconds").toDouble();
    result.windowCovered = value.value("windowCovered").toBool();
    result.windowValid = value.value("windowValid").toBool();
    result.windowComplete = value.value("windowComplete").toBool();
    return result;
}

math::Leq::LiveValue InputItem::liveLeqWindow(Weighting::Curve curve, unsigned int minutes) const
{
    const auto value =
        m_liveLeqWindows.value(Weighting::curveName(curve)).toObject().value(QString::number(minutes)).toObject();
    math::Leq::LiveValue result;
    result.windowStartUtcMs = value.value("windowStartUtcMs").toInteger();
    result.windowEndUtcMs = value.value("windowEndUtcMs").toInteger();
    result.sampleUtcMs = value.value("sampleUtcMs").toInteger();
    result.minimumEndDb = decodeLevel(value.value("minimumEndDb"));
    result.projectedEndDb = decodeLevel(value.value("projectedEndDb"));
    result.windowDb = decodeLevel(value.value("windowDb"));
    result.windowSeconds = value.value("windowSeconds").toDouble();
    result.windowCovered = value.value("windowCovered").toBool();
    result.windowValid = value.value("windowValid").toBool();
    result.windowComplete = value.value("windowComplete").toBool();
    return result;
}

long InputItem::estimated() const
{
    return m_estimated;
}

void InputItem::setEstimated(long estimated)
{
    m_estimated = estimated;
}

long InputItem::estimatedDelta() const
{
    return m_estimatedDelta;
}

void InputItem::setEstimatedDelta(long estimatedDelta)
{
    m_estimatedDelta = estimatedDelta;
    m_hasEstimatedDelay = true;
    emit estimatedChanged();
}

void InputItem::resetAverage() noexcept
{
    emit sourceCommand("resetAverage", QJsonValue(QJsonValue::Null));
}

Shared::Source InputItem::store()
{
    emit sourceCommand("store", QJsonValue(QJsonValue::Null));
    return {nullptr};
}

void InputItem::applyAutoGain(const float reference)
{
    emit sourceCommand("autoGain", reference);
}

} // namespace remote
