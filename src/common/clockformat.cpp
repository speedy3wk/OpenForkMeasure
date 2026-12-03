/**
 *  OpenForkMeasure
 *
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
#include "clockformat.h"

#include "math/energyinterval.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QVariantMap>
#include <cmath>

QTimeZone ClockFormat::zone(const QByteArray& id)
{
    static QMutex mutex;
    static QHash<QByteArray, QTimeZone> zones;
    static QElapsedTimer systemZoneAge;
    static QTimeZone systemZone;

    QMutexLocker lock(&mutex);
    if (!id.isEmpty()) {
        const auto cached = zones.constFind(id);
        if (cached != zones.cend())
            return cached.value();

        const QTimeZone requested(id);
        if (requested.isValid()) {
            zones.insert(id, requested);
            return requested;
        }
    }

    if (!systemZoneAge.isValid() || systemZoneAge.elapsed() >= 1000) {
        systemZone = QTimeZone::systemTimeZone();
        systemZoneAge.restart();
    }
    return systemZone;
}

QString ClockFormat::text(qint64 epochSeconds, const QTimeZone& zone, bool seconds)
{
    const auto time = QDateTime::fromSecsSinceEpoch(epochSeconds, zone);
    const bool midnight = time.time() == QTime(0, 0);
    return time.toString(midnight ? (seconds ? "dd.MM. HH:mm:ss" : "dd.MM. HH:mm") : (seconds ? "HH:mm:ss" : "HH:mm"));
}

double ClockFormat::epochMs(double originMs, double seconds) const
{
    return std::isfinite(originMs) && std::isfinite(seconds) ? originMs + seconds * 1000.0 : unavailable;
}

double ClockFormat::origin(const QVariantList& rows) const
{
    for (const auto& entry : rows) {
        const auto row = entry.toMap();
        const auto utcMs = row.value(QStringLiteral("utcStartMs")).toLongLong();
        const auto start = row.value(QStringLiteral("startSeconds")).toDouble();
        const auto quality = row.value(QStringLiteral("quality")).toLongLong();
        if (utcMs > 0 && std::isfinite(start) && !(quality & math::EnergyInterval::ClockUncertain))
            return double(utcMs) - start * 1000.0;
    }
    return unavailable;
}

QString ClockFormat::text(double originMs, double seconds, const QString& zoneId, bool withSeconds) const
{
    const auto ms = epochMs(originMs, seconds);
    if (!std::isfinite(ms))
        return {};
    return text(qint64(std::llround(ms / 1000.0)), zone(zoneId.toUtf8()), withSeconds);
}
