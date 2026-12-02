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
import QtQuick
import QtQuick.Dialogs
import OpenForkMeasure.Design as Design
import OpenForkMeasure

Item {
    id: picker

    property color color
    final property bool compact: false
    readonly property bool hovered: mouseArea.containsMouse

    signal colorEdited(color selectedColor)

    implicitWidth: 44
    implicitHeight: (picker.compact ? Design.Theme.controlHeight : Design.Theme.controlHeightLarge) + 2 * Design.Theme.touchInset

    Rectangle {
        id: preview

        anchors.centerIn: parent
        width: Math.min(picker.width, picker.height, 28)
        height: width
        radius: Design.Theme.radiusMedium
        color: picker.color
        border.color: picker.hovered ? Design.Theme.accent : Design.Theme.border
    }

    MouseArea {
        id: mouseArea

        property int mouseButtonClicked: Qt.NoButton

        anchors.fill: picker
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        acceptedButtons: Qt.LeftButton | Qt.RightButton

        onPressed: {
            if (pressedButtons & Qt.LeftButton) {
                mouseButtonClicked = Qt.LeftButton;
            } else if (pressedButtons & Qt.RightButton) {
                mouseButtonClicked = Qt.RightButton;
            }
        }
        onClicked: function (e) {
            if (mouseButtonClicked === Qt.LeftButton) {
                colorDialog.open();
            } else if (mouseButtonClicked === Qt.RightButton) {
                picker.colorEdited(Sources.nextColor());
            }
        }
    }

    ColorDialog {
        id: colorDialog

        title: qsTr("Please choose a color")
        selectedColor: picker.color

        onAccepted: {
            picker.colorEdited(selectedColor);
        }
    }
}
