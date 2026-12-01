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
import QtQml
import QtQuick
import OpenForkMeasure.Design as Design

Design.ComboBox {
    id: control
    implicitWidth: 140
    implicitHeight: 44
    leftPadding: 12
    rightPadding: 36

    // Padding and icon installation require the control's contentItem.
    Component.onCompleted: {
        if (!editable) {
            const input = control.contentItem as TextInput;
            input.leftPadding = 0;
            input.rightPadding = 0;
        }
    }

    background: Rectangle {
        radius: Design.Theme.radiusMedium
        color: control.enabled ? Design.Theme.background : Design.Theme.surface
        border.color: control.activeFocus || control.hovered || control.down ? Design.Theme.accent : Design.Theme.border
        border.width: control.activeFocus ? 2 : 1
    }

    Connections {
        target: control.popup.exit
        function onRunningChanged() {
            if (!control.popup.exit.running) {
                control.popup.scale = 1.0;
            }
        }
    }

    popup.onOpened: {
        let maxWidth = control.width;
        for (let i = 0; i < control.count; ++i) {
            text.text = control.textAt(i);
            maxWidth = Math.max(maxWidth, text.paintedWidth + popup.padding * 2 + 32);
        }
        popup.width = maxWidth;
        const window = control.Window.window;
        if (window) {
            const x = control.mapToItem(window.contentItem, 0, 0).x + 2;
            popup.x = Math.min(0, window.width - x - popup.width);
        }
    }

    Text {
        id: text
        text: ""
        font.pointSize: Design.Theme.fontSizeHeading
        visible: false
    }
}
