/**
 *  OSM
 *  Copyright (C) 2024  Pavel Smokotnin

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
#ifndef SHARED_SOURCE_H
#define SHARED_SOURCE_H

#include <QtQml/qqmlregistration.h>
#include <memory>

#include <QObject>
#include <QColor>
#include <QUuid>

namespace Abstract {
class Source;
}
Q_MOC_INCLUDE("abstract/source.h")

namespace Shared {

class Source final : public std::shared_ptr<Abstract::Source>
{
    Q_GADGET
    QML_VALUE_TYPE(sourceShared)
    QML_UNCREATABLE("sourceShared should not be created in QML")
    Q_PROPERTY(Abstract::Source *data READ get CONSTANT FINAL)
    Q_PROPERTY(QUuid uuid READ uuid CONSTANT FINAL)
    Q_PROPERTY(QString objectName READ objectName CONSTANT FINAL)

public:
    Source(std::shared_ptr<Abstract::Source> ptr = nullptr);
    ~Source();

    QUuid   uuid()       const;
    Q_INVOKABLE QColor  color()      const;
    QString objectName() const;
};

} // namespace Source

Q_DECLARE_METATYPE(Shared::Source)

#endif // SHARED_SOURCE_H
