/**
 *  OFM
 *  Copyright (C) 2026  OpenForkMeasure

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
#ifndef COMMON_FORMATTER_H
#define COMMON_FORMATTER_H

#include <QObject>
#include <QDateTime>
#include <QString>

class Formatter : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;

    Q_INVOKABLE QString number(double value, int decimals,
                               const QString &unit = QString(),
                               const QString &localeName = QString()) const;
    Q_INVOKABLE QString signedNumber(double value, int decimals,
                                     const QString &unit = QString(),
                                     const QString &localeName = QString()) const;
    Q_INVOKABLE QString signedDb(double value, int decimals = 1,
                                 const QString &localeName = QString()) const;
    Q_INVOKABLE QString duration(double seconds, int decimals = 1,
                                 const QString &localeName = QString()) const;
    Q_INVOKABLE QString dateTime(const QDateTime &value,
                                 const QString &localeName = QString()) const;
};

#endif
