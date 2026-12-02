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
import OpenForkMeasure.Design as Design

// Check box whose checked indicator is filled with a per-instance color.
Design.CheckBox {
    id: checkbox

    property color checkedColor
    property bool error: false

    indicator: Rectangle {
        x: checkbox.text ? (checkbox.mirrored ? checkbox.width - width - checkbox.rightPadding : checkbox.leftPadding) : checkbox.leftPadding + (checkbox.availableWidth - width) / 2
        y: checkbox.topPadding + (checkbox.availableHeight - height) / 2
        implicitWidth: 18
        implicitHeight: 18
        radius: Design.Theme.radiusTiny
        color: checkbox.checked ? checkbox.checkedColor : "transparent"
        border.width: checkbox.checked ? 0 : 2
        border.color: checkbox.visualFocus ? Design.Theme.accent : Design.Theme.secondary

        Rectangle {
            anchors.fill: parent
            radius: parent.radius
            color: Color.transparent(checkbox.checked ? checkbox.checkedColor : Design.Theme.foreground, 0.12)
            visible: checkbox.down || checkbox.hovered
        }

        Text {
            id: checkImage

            anchors.centerIn: parent
            text: "\u2713"
            color: Design.Theme.background
            font.pointSize: Design.Theme.fontSizeLabel
            scale: checkbox.checkState === Qt.Checked ? 1 : 0

            Behavior on scale {
                NumberAnimation {
                    duration: Design.Theme.durationFast
                }
            }
        }

        Text {
            anchors.centerIn: parent
            text: "X"
            color: Design.Theme.meterOver
            font.pointSize: Design.Theme.fontSizeCaption
            visible: checkbox.error
        }
    }
}
