/**
 *  OSM
 *  Copyright (C) 2021  Pavel Smokotnin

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
#ifndef NOTIFIER_H
#define NOTIFIER_H

#include <QtQml/qqmlregistration.h>
#include <QObject>

class QJSEngine;
class QQmlEngine;

class Notifier : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    static Notifier *getInstance();
    static Notifier *create(QQmlEngine *qmlEngine, QJSEngine *jsEngine);

    Q_INVOKABLE void showError(const QString &text);

signals:
    void newMessage(QString title, QString text);
    void errorReported(QString text);

private:
    // A public default constructor would bypass the QML singleton factory.
    explicit Notifier();
    static Notifier *m_instance;
};

#endif // NOTIFIER_H
