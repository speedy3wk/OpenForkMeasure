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

    dataModel: []
    property Core.Windowing dataModelData: dataModel.data as Core.Windowing
    propertiesComponent: WindowingProperties {}
    height: 50
    width: parent.width

    RowLayout {
        width: parent.width

        MulticolorCheckBox {
            id: checkbox
            Layout.alignment: Qt.AlignVCenter

            checkedColor: (windowing.dataModelData ? windowing.dataModelData.color : "")

            onCheckStateChanged: {
                windowing.dataModelData.active = checked
            }
            Component.onCompleted: {
                checked = windowing.dataModelData ? windowing.dataModelData.active : false
            }

        }

        ColumnLayout {
            Layout.fillWidth: true

            Design.Label {
                Layout.fillWidth: true
                font.weight: windowing.highlight ? Font.DemiBold : Font.Normal
                text:  (windowing.dataModelData ? windowing.dataModelData.name : "")
            }

            Design.Label {
                Layout.fillWidth: true
                font.pixelSize: Design.Theme.fontSizeTiny
                text:  (windowing.dataModelData ? windowing.dataModelData.tipName : "")
            }

        }

        Connections {
            target: windowing.dataModelData
            function onColorChanged() {
                checkbox.checkedColor = windowing.dataModelData.color;
            }

            function onActiveChanged() {
                checkbox.checked = windowing.dataModelData ? windowing.dataModelData.active : false;
            }
        }
    }
}
