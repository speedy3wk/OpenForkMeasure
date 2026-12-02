/**
 *  OSM
 *  Copyright (C) 2018  Pavel Smokotnin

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
import QtQuick
import QtQuick.Layouts
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Elements
import OpenForkMeasure as Core

Source {
    id: standardLineItem

    property Core.StandardLine dataModelData: dataModel.data as Core.StandardLine

    height: 50
    width: parent.width

    propertiesComponent: StandardLineProperties {
    }

    RowLayout {
        width: parent.width

        MulticolorCheckBox {
            id: checkbox

            Layout.alignment: Qt.AlignVCenter
            checked: standardLineItem.dataModelData ? standardLineItem.dataModelData.active : false
            checkedColor: standardLineItem.dataModel ? standardLineItem.dataModelData.color : ""

            onToggled: {
                if (standardLineItem.dataModelData)
                    standardLineItem.dataModelData.active = checked;
            }
        }

        ColumnLayout {
            Layout.fillWidth: true

            Design.Label {
                Layout.fillWidth: true
                font.weight: standardLineItem.highlight ? Font.DemiBold : Font.Normal
                text: (standardLineItem.dataModel ? standardLineItem.dataModelData.name : "")
            }
        }

        Connections {
            target: standardLineItem.dataModelData
        }
    }
}
