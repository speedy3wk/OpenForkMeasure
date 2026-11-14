/**
 *  OSM
 *  Copyright (C) 2022  Pavel Smokotnin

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
import OpenForkMeasure

Source {
    id: filterItem
    dataModel: ({ data: null })
    property FilterSource dataModelData: dataModel.data as FilterSource
    propertiesComponent: FilterProperties {}
    height: 50
    width: parent.width

    RowLayout {
        width: parent.width

        MulticolorCheckBox {
            id: checkbox
            Layout.alignment: Qt.AlignVCenter

            checkedColor: (filterItem.dataModelData ? filterItem.dataModelData.color : "")

            onCheckStateChanged: {
                filterItem.dataModelData.active = checked
            }
            Component.onCompleted: {
                checked = filterItem.dataModelData ? filterItem.dataModelData.active : false
            }
        }

        ColumnLayout {
            Layout.fillWidth: true

            Design.Label {
                Layout.fillWidth: true
                font.weight: filterItem.highlight ? Font.DemiBold : Font.Normal
                text:  (filterItem.dataModelData ? filterItem.dataModelData.name : "")
            }

        }

        Connections {
            target: filterItem.dataModelData
            function onColorChanged() {
                checkbox.checkedColor = filterItem.dataModelData.color;
            }
        }
    }
}
