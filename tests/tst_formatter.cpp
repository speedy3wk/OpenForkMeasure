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
#include <QtTest>

#include "common/formatter.h"

class FormatterTest : public QObject
{
    Q_OBJECT

private slots:
    void formatsEnglish()
    {
        Formatter formatter;
        QCOMPARE(formatter.number(1234.5, 2, QStringLiteral("dB"), QStringLiteral("en_US")),
                 QStringLiteral("1,234.50 dB"));
        QCOMPARE(formatter.signedDb(2.5, 1, QStringLiteral("en_US")), QStringLiteral("+2.5 dB"));
        QCOMPARE(formatter.duration(1.25, 2, QStringLiteral("en_US")), QStringLiteral("1.25 s"));
        const auto stamp = QDateTime::fromString(QStringLiteral("2024-02-01T13:45:00"),
                                                 Qt::ISODate);
        QCOMPARE(formatter.dateTime(stamp, QStringLiteral("en_US")),
                 QLocale(QStringLiteral("en_US")).toString(stamp, QLocale::ShortFormat));
    }

    void formatsGerman()
    {
        Formatter formatter;
        QCOMPARE(formatter.number(1234.5, 2, QStringLiteral("dB"), QStringLiteral("de_DE")),
                 QStringLiteral("1.234,50 dB"));
        QCOMPARE(formatter.signedDb(-2.5, 1, QStringLiteral("de_DE")), QStringLiteral("−2,5 dB"));
        QCOMPARE(formatter.duration(1.25, 2, QStringLiteral("de_DE")), QStringLiteral("1,25 s"));
        const auto stamp = QDateTime::fromString(QStringLiteral("2024-02-01T13:45:00"),
                                                 Qt::ISODate);
        QCOMPARE(formatter.dateTime(stamp, QStringLiteral("de_DE")),
                 QLocale(QStringLiteral("de_DE")).toString(stamp, QLocale::ShortFormat));
    }
};

QTEST_MAIN(FormatterTest)
#include "tst_formatter.moc"
