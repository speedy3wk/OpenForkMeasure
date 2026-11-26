/**
 *  OSM
 *  Copyright (C) 2025  Pavel Smokotnin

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

#include "source.h"
#include "math/leq.h"
#include <QDebug>
#include <QDateTime>
#include <QJsonArray>
#include <QMetaMethod>
#include <limits>

namespace {

QJsonValue levelValue(float value)
{
    return std::isfinite(value) ? QJsonValue(value) :
        std::isinf(value) && value < 0 ? QJsonValue("-inf") : QJsonValue(QJsonValue::Null);
}

float readLevelValue(const QJsonValue &value)
{
    if (value == QJsonValue("-inf"))
        return -std::numeric_limits<float>::infinity();
    if (value.isDouble() && std::abs(value.toDouble()) <= std::numeric_limits<float>::max())
        return value.toDouble();
    if (!value.isNull() && !value.isUndefined())
        qWarning() << "Invalid remote level value:" << value;
    return std::numeric_limits<float>::quiet_NaN();
}

}

namespace Abstract {

Source::Source(QObject *parent) : QObject{ parent },
    m_name          {},
    m_color         {},
    m_uuid          { QUuid::createUuid() },
    m_sampleRate    { 48000 },
    m_active        { false },
    m_cloneable     { true  }
{
    qRegisterMetaType<::Abstract::Source *>("AbstractSource*");
}

Source::~Source() = default;

Shared::Source Source::store()
{
    return {};
}

void Source::destroy()
{
    emit beforeDestroy(this);
    const auto *meta = metaObject();
    for (int i = 0; i < meta->methodCount(); ++i) {
        const auto method = meta->method(i);
        // Qt relies on QObject::destroyed for its own lifetime bookkeeping.
        if (method.methodType() != QMetaMethod::Signal ||
            (i < QObject::staticMetaObject.methodCount() && method.name() == "destroyed"))
            continue;
        QObject::disconnect(this, method, nullptr, QMetaMethod());
    }
}

QJsonObject Source::toJSON() const noexcept
{
    QJsonObject object;
    object["uuid"]      = uuid().toString();
    object["active"]    = active();
    object["name"]      = name();
    object["sampleRate"] = static_cast<int>(sampleRate());

    auto m_color = color();
    QJsonObject jscolor;
    jscolor["red"]    = m_color.red();
    jscolor["green"]  = m_color.green();
    jscolor["blue"]   = m_color.blue();
    jscolor["alpha"]  = m_color.alpha();
    object["color"] = jscolor;

    return object;
}

void Source::fromJSON(QJsonObject data, const SourceList *) noexcept
{
    auto uuid = QUuid::fromString(data["uuid"].toString());
    if (!uuid.isNull()) {
        setUuid(uuid);
    }
    setActive(    data["active"].toBool(active()));
    setName(      data["name"].toString());
    setSampleRate(data["sampleRate"].toInt(       sampleRate()));

    auto jsonColor = data["color"].toObject();
    QColor c(
        jsonColor["red"  ].toInt(0),
        jsonColor["green"].toInt(0),
        jsonColor["blue" ].toInt(0),
        jsonColor["alpha"].toInt(1));
    setColor(c);
}

std::shared_ptr<const math::EnergyTimeline> Source::timelineSnapshot() const
{
    static const auto empty = std::make_shared<const math::EnergyTimeline>();
    return empty;
}

QByteArray Source::timelineTimeZoneId() const
{
    return {};
}

bool Source::liveInputTimeline() const
{
    return false;
}

QJsonObject Source::levels()
{
    QJsonObject levels;
    for (auto &&[key, value] : m_levelsData) {

        auto curve = Weighting::curveName(key.curve);
        auto time = Meter::timeName(key.time);

        auto curveData = levels[curve].toObject();
        curveData[time] = levelValue(level(key.curve, key.time));
        auto peaks = curveData["Peak"].toObject();
        peaks[time] = levelValue(peak(key.curve, key.time));
        curveData["Peak"] = peaks;
        curveData["SPLCorrectionDb"] = splCorrection(key.curve);
        if (!curveData.contains("Leq") && property("levelResponse").toInt() == Meter::Exponential) {
            QJsonObject leq;
            for (const auto &window : math::Leq::availableTimes().toStringList()) {
                leq[window] = levelValue(sampleLeq(key.curve, window));
            }
            curveData["Leq"] = leq;
        }
        if (!curveData.contains("Statistics")) {
            QJsonObject statistics;
            const auto statisticCurve = key.curve;
            forEachStatistic([&](LevelStatistic statistic, Meter::Time time, unsigned int minutes) {
                const auto reading = levelStatistic(statistic, statisticCurve, time, minutes);
                if (std::isnan(reading.value) && reading.observedSeconds == 0)
                    return;
                statistics[statisticKey(statistic, time, minutes)] = QJsonArray{
                    levelValue(float(reading.value)), reading.observedSeconds,
                    reading.historical, reading.complete, reading.valid};
            });
            curveData["Statistics"] = statistics;
        }
        levels[curve] = curveData;
    }
    return levels;
}

void Source::setLevels(const QJsonObject &data)
{
    math::LocationCorrection correction;
    correction.method = QStringLiteral("transfer");
    correction.enabled = true;
    bool invalid = false;
    for (const auto curve : Weighting::allCurves) {
        const auto value = data.value(Weighting::curveName(curve)).toObject().value("SPLCorrectionDb");
        if (value.isUndefined())
            continue;
        if (!value.isDouble() || !std::isfinite(value.toDouble()) || std::abs(value.toDouble()) > 60) {
            qWarning() << "Invalid source SPL correction received.";
            invalid = true;
            break;
        }
        // A peer reports one correction per curve; keep them as explicit values
        // so every curve keeps its own correction.
        correction.curveDb.insert(int(curve), value.toDouble());
    }
    if (invalid) {
        // An unusable correction must not read as "uncorrected": the levels stay unavailable.
        setSplCorrectionsUnavailable();
    } else {
        setSplCorrections(correction);
    }
    m_levelsData.m_sampleLeq.clear();
    m_levelsData.m_peaks.clear();
    m_levelsData.m_statistics.clear();
    for (auto &&[key, value] : m_levelsData) {

        auto curve = Weighting::curveName(key.curve);
        auto time = Meter::timeName(key.time);

        auto curveData = data[curve].toObject();
        value = readLevelValue(curveData[time]);
        m_levelsData.m_peaks[key] = readLevelValue(curveData["Peak"].toObject()[time]);
        if (key.time == Meter::Fast) {
            const auto leq = curveData["Leq"].toObject();
            for (const auto &window : math::Leq::availableTimes().toStringList())
                m_levelsData.m_sampleLeq[key.curve][window] = readLevelValue(leq[window]);
            const auto statistics = curveData["Statistics"].toObject();
            for (auto it = statistics.begin(); it != statistics.end(); ++it) {
                const auto entry = it.value().toArray();
                if (entry.size() != 5)
                    continue;
                StatisticReading reading;
                reading.value = readLevelValue(entry[0]);
                reading.observedSeconds = entry[1].toDouble();
                reading.historical = entry[2].toBool();
                reading.complete = entry[3].toBool();
                reading.valid = entry[4].toBool();
                m_levelsData.m_statistics[key.curve][it.key()] = reading;
            }
        }

    }
}

float Source::splCorrection(Weighting::Curve curve) const
{
    const auto index = std::size_t(curve);
    return index < m_splCorrection.size() ? m_splCorrection[index].load() : 0.0f;
}

void Source::setSplCorrections(const math::LocationCorrection &correction)
{
    if (correction.toJson() == m_locationCorrection.toJson())
        return;
    m_locationCorrection = correction;
    for (const auto curve : Weighting::allCurves)
        m_splCorrection[std::size_t(curve)].store(float(correction.correctionDb(curve)));
    emit splCorrectionChanged();
}

void Source::setSplCorrectionsUnavailable()
{
    m_locationCorrection = {};
    for (auto &correction : m_splCorrection)
        correction.store(std::numeric_limits<float>::quiet_NaN());
    emit splCorrectionChanged();
}

math::Leq::LiveValue Source::currentLeq(Weighting::Curve curve, const QString &time,
                                       const math::Leq &snapshots) const
{
    if (!active())
        return {};
    if (property("levelResponse").toInt() != Meter::Exponential)
        return snapshots.liveValue(time);
    const auto result = liveLeq(curve, time);
    if (result.sampleUtcMs && std::abs(QDateTime::currentMSecsSinceEpoch() - result.sampleUtcMs) > 2000)
        return {};
    return result;
}

QString Source::name() const
{
    return m_name;
}

void Source::setName(const QString &newName)
{
    if (m_name == newName)
        return;
    m_name = newName;
    emit nameChanged(m_name);
}

QColor Source::color() const
{
    return m_color;
}

void Source::setColor(const QColor &newColor)
{
    if (m_color == newColor)
        return;
    m_color = newColor;
    emit colorChanged(m_color);
}

bool Source::isColorValid()
{
    return m_color.isValid();
}

QUuid Source::uuid() const
{
    return m_uuid;
}

void Source::setUuid(const QUuid &newUuid)
{
    m_uuid = newUuid;
}

unsigned int Source::sampleRate() const
{
    return m_sampleRate;
}

void Source::setSampleRate(unsigned int newSampleRate)
{
    if (setSampleRateWithoutNotification(newSampleRate))
        emit sampleRateChanged(newSampleRate);
}

bool Source::setSampleRateWithoutNotification(unsigned int newSampleRate)
{
    return m_sampleRate.exchange(newSampleRate) != newSampleRate;
}

bool Source::active() const
{
    return m_active;
}

void Source::setActive(bool newActive)
{
    if (setActiveWithoutNotification(newActive))
        emit activeChanged();
}

bool Source::setActiveWithoutNotification(bool newActive)
{
    return m_active.exchange(newActive) != newActive;
}

bool Source::cloneable() const
{
    return m_cloneable;
}

void Source::setGlobalColor(int globalValue)
{
    if (globalValue < 19) {
        setColor(Qt::GlobalColor(globalValue));
    }
}

} // namespace Abstract
