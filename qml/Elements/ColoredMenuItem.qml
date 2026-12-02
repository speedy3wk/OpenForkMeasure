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
import QtQuick.Controls.Basic
import OpenForkMeasure.Design as Design

MenuItem {
    id: control

    property color checkedColor: Design.Theme.accent

    contentItem: Text {
        leftPadding: 26
        text: control.text
        font: control.font
        color: Design.Theme.foreground
        opacity: control.enabled ? 1 : 0.4
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
    }
    background: Rectangle {
        radius: Design.Theme.radiusSmall
        color: control.highlighted ? Design.Theme.selection : control.hovered ? Design.Theme.surface : Design.Theme.raised
    }
    indicator: Rectangle {
        x: control.mirrored ? control.width - width - control.rightPadding : control.leftPadding
        y: control.topPadding + (control.availableHeight - height) / 2
        visible: control.checkable
        width: 18
        height: 18
        radius: Design.Theme.radiusSmall
        color: control.checked ? control.checkedColor : "transparent"
        border.color: control.checked ? control.checkedColor : Design.Theme.border

        Text {
            anchors.centerIn: parent
            text: "\u2713"
            color: Design.Theme.onSwatch
            font.pointSize: Design.Theme.fontSizeLabel
            scale: control.checked ? 1 : 0

            Behavior on scale {
                NumberAnimation {
                    duration: Design.Theme.durationFast
                }
            }
        }
    }
}
