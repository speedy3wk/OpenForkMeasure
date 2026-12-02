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
    compact: true
    leftPadding: 12
    rightPadding: 36

    background: Rectangle {
        radius: Design.Theme.radiusMedium
        color: control.enabled ? Design.Theme.background : Design.Theme.surface
        border.color: control.activeFocus || control.hovered || control.down ? Design.Theme.accent : Design.Theme.border
        border.width: control.activeFocus ? 2 : 1
    }

    // Padding and icon installation require the control's contentItem.
    Component.onCompleted: {
        if (!editable) {
            const input = control.contentItem as TextInput;
            input.leftPadding = 0;
            input.rightPadding = 0;
        }
    }
    popup.onOpened: {
        let maxWidth = control.width;
        for (let i = 0; i < control.count; ++i) {
            textMetrics.text = control.textAt(i);
            maxWidth = Math.max(maxWidth, textMetrics.advanceWidth + popup.padding * 2 + 32);
        }
        const window = control.Window.window;
        if (window) {
            const x = control.mapToItem(window.contentItem, 0, 0).x;
            const windowWidth = window.width;
            control.popup.width = Math.min(maxWidth, windowWidth);
            control.popup.x = Math.max(0, Math.min(x, windowWidth - control.popup.width)) - x;
        } else {
            control.popup.width = maxWidth;
        }
    }

    Connections {
        function onRunningChanged() {
            if (!control.popup.exit.running) {
                control.popup.scale = 1.0;
            }
        }

        target: control.popup.exit
    }

    TextMetrics {
        id: textMetrics

        font: control.font
    }
}
