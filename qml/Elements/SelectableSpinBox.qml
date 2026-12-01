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
import OpenForkMeasure.Design as Design

// Analysis spin fields share the measurement design, sized to the 44 px analysis dropdown rows.
Design.SpinBox {
    id: control
    implicitWidth: 140
    implicitHeight: 44
    leftPadding: down.indicator.visible ? down.indicator.width : 8
    rightPadding: up.indicator.visible ? up.indicator.width : 8

    // This adjusts the basic TextInput attached by the SpinBox after construction.
    Component.onCompleted: {
        (control.contentItem as TextInput).selectByMouse = true;
    }

    onFocusChanged: {
        if (control.focus) {
            (control.contentItem as TextInput).selectAll();
        }
    }

    Connections {
        target: control.contentItem
        function onEditingFinished() {
            control.focus = false;
        }
    }
    Keys.onEscapePressed: {
        control.focus = false;
    }
    Keys.onReturnPressed: {
        control.focus = false;
    }
}
