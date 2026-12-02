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
#ifndef CLOCKFORMAT_H
#define CLOCKFORMAT_H

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QTimeZone>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <limits>

//! Wall-clock times of timelines. A timeline counts seconds from its first sample;
//! its clock origin is the time of that second 0, taken from the first interval
//! whose clock is trustworthy.
class ClockFormat : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    static constexpr double unavailable = std::numeric_limits<double>::quiet_NaN();

    explicit ClockFormat(QObject* parent = nullptr) : QObject(parent) {}

    //! The zone of an IANA id; this computer's zone for an empty or unknown id.
    static QTimeZone zone(const QByteArray& id);
    //! HH:mm, or HH:mm:ss with seconds; a time at midnight carries the date.
    static QString text(qint64 epochSeconds, const QTimeZone& zone, bool seconds = true);

    //! Clock time of an elapsed time, in milliseconds since the epoch; NaN without an origin.
    Q_INVOKABLE double epochMs(double originMs, double seconds) const;
    //! Rows with startSeconds, utcStartMs and quality; NaN when no row has a trustworthy clock.
    Q_INVOKABLE double origin(const QVariantList& rows) const;
    Q_INVOKABLE QString text(double originMs, double seconds, const QString& zoneId, bool withSeconds = true) const;
};

#endif // CLOCKFORMAT_H
