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
    id: store

    property Core.Stored dataModelData: dataModel.data as Core.Stored

    dataModel: []
    height: 50
    width: parent.width

    propertiesComponent: StoredProperties {
    }

    RowLayout {
        anchors.fill: parent
        anchors.rightMargin: 76

        MulticolorCheckBox {
            id: checkbox

            Layout.alignment: Qt.AlignVCenter
            checked: store.dataModelData ? store.dataModelData.active : false
            checkedColor: store.dataModelData ? store.dataModelData.color : ""

            onToggled: {
                if (store.dataModelData)
                    store.dataModelData.active = checked;
            }
        }

        Design.Label {
            Layout.fillWidth: true
            Layout.fillHeight: true
            topPadding: 3
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
            font.weight: store.highlight ? Font.DemiBold : Font.Normal
            text: (store.dataModelData ? store.dataModelData.name : "")
        }
    }
}
