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
#include "common/formatter.h"

#include <QLocale>
#include <cmath>

namespace {

QLocale formatterLocale(const QString &localeName)
{
    return localeName.isEmpty() ? QLocale() : QLocale(localeName);
}

QString withUnit(QString value, const QString &unit)
{
    if (!unit.isEmpty())
        value += QLatin1Char(' ') + unit;
    return value;
}

} // namespace

QString Formatter::number(double value, int decimals, const QString &unit,
                          const QString &localeName) const
{
    return withUnit(formatterLocale(localeName).toString(value, 'f', std::max(0, decimals)), unit);
}

QString Formatter::signedNumber(double value, int decimals, const QString &unit,
                                const QString &localeName) const
{
    const auto locale = formatterLocale(localeName);
    auto result = locale.toString(std::abs(value), 'f', std::max(0, decimals));
    if (value < 0)
        result.prepend(QStringLiteral("\u2212"));
    else if (value > 0)
        result.prepend(locale.positiveSign());
    return withUnit(result, unit);
}

QString Formatter::signedDb(double value, int decimals, const QString &localeName) const
{
    return signedNumber(value, decimals, QStringLiteral("dB"), localeName);
}

QString Formatter::duration(double seconds, int decimals, const QString &localeName) const
{
    return number(seconds, decimals, QStringLiteral("s"), localeName);
}

QString Formatter::dateTime(const QDateTime &value, const QString &localeName) const
{
    return formatterLocale(localeName).toString(value, QLocale::ShortFormat);
}
