/**
 *  OSM
 *  Copyright (C) 2023  Pavel Smokotnin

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
    id: windowing

    property Core.Windowing dataModelData: dataModel.data as Core.Windowing

    dataModel: []
    height: 50
    width: parent.width

    propertiesComponent: WindowingProperties {
    }

    RowLayout {
        width: parent.width

        MulticolorCheckBox {
            id: checkbox

            Layout.alignment: Qt.AlignVCenter
            checked: windowing.dataModelData ? windowing.dataModelData.active : false
            checkedColor: windowing.dataModelData ? windowing.dataModelData.color : ""

            onToggled: {
                if (windowing.dataModelData)
                    windowing.dataModelData.active = checked;
            }
        }

        ColumnLayout {
            Layout.fillWidth: true

            Design.Label {
                Layout.fillWidth: true
                font.weight: windowing.highlight ? Font.DemiBold : Font.Normal
                text: (windowing.dataModelData ? windowing.dataModelData.name : "")
            }

            Design.Label {
                Layout.fillWidth: true
                font.pointSize: Design.Theme.fontSizeTiny
                text: (windowing.dataModelData ? windowing.dataModelData.tipName : "")
            }
        }

        Connections {
            target: windowing.dataModelData
        }
    }
}
