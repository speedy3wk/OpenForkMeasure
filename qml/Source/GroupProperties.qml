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

import QtQuick
import OpenForkMeasure.Design as Design
import QtQuick.Layouts
import OpenForkMeasure
import OpenForkMeasure.Elements

Item {
    id: groupProperties

    property var dataObject
    readonly property SourceGroup dataObjectData: dataObject.data
    readonly property int elementWidth: 200

    RowLayout {
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        spacing: 8

        ColorPicker {
            Layout.preferredWidth: 25
            Layout.preferredHeight: 25
            Layout.margins: 0
            color: groupProperties.dataObjectData.color
            Design.ToolTip.visible: hovered
            Design.ToolTip.text: qsTr("series color")

            onColorEdited: function (selectedColor: color) {
                groupProperties.dataObjectData.color = selectedColor;
            }
        }

        NameField {
            target: groupProperties.dataObject
            Layout.preferredWidth: groupProperties.elementWidth - 30
            Layout.minimumWidth: 100
            Layout.alignment: Qt.AlignVCenter
        }

        Item {
            Layout.fillWidth: true
        }
    }
}
