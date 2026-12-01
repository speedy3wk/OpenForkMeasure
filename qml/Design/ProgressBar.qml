/**
 *  OFM
 *  Copyright (C) 2026  OpenForkMeasure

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
import QtQuick.Controls.Basic as Basic

// Determinate progress bar in the accent color.
Basic.ProgressBar {
    id: control

    implicitHeight: 6

    background: Rectangle {
        implicitHeight: control.implicitHeight
        radius: Theme.radiusTiny
        color: Theme.surface
    }
    contentItem: Item {
        implicitHeight: control.implicitHeight

        Rectangle {
            width: control.visualPosition * parent.width
            height: parent.height
            radius: Theme.radiusTiny
            color: Theme.accent
        }
    }
}
