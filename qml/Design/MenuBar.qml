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

// Menu bar of the main window; macOS still uses the native menu bar.
Basic.MenuBar {
    id: control

    background: Rectangle {
        implicitHeight: Theme.controlHeightRow
        color: Theme.surface

        Rectangle {
            anchors.bottom: parent.bottom
            width: parent.width
            height: 1
            color: Theme.border
        }
    }

    Binding {
        target: control
        property: "palette.window"
        value: Theme.surface
        when: Qt.platform.os !== "osx"
    }

    Binding {
        target: control
        property: "palette.button"
        value: Theme.surface
        when: Qt.platform.os !== "osx"
    }

    Binding {
        target: control
        property: "palette.mid"
        value: Theme.border
        when: Qt.platform.os !== "osx"
    }

    Binding {
        target: control
        property: "palette.highlight"
        value: Theme.selection
        when: Qt.platform.os !== "osx"
    }

    Binding {
        target: control
        property: "palette.highlightedText"
        value: Theme.foreground
        when: Qt.platform.os !== "osx"
    }
}
