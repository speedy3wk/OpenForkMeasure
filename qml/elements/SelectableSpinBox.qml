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
import QtQuick 2.0
import QtQuick.Controls 2.2
import "../Design" as Design

SpinBox {
    palette.text: Design.Theme.foreground
    palette.buttonText: Design.Theme.foreground
    palette.base: Design.Theme.background
    palette.button: Design.Theme.raised
    palette.highlight: Design.Theme.accent
    leftPadding: mirrored ? (up.indicator.visible ? up.indicator.width : 0)
                          : (down.indicator.visible ? down.indicator.width : 0)
    rightPadding: mirrored ? (down.indicator.visible ? down.indicator.width : 0)
                           : (up.indicator.visible ? up.indicator.width : 0)

    Component.onCompleted: {
        up.indicator.width = 32;
        down.indicator.width = 32;
        contentItem.selectByMouse = true;
    }

    onFocusChanged: {
        if (focus) {
            contentItem.selectAll();
        }
    }

    Connections {
        target: contentItem
        function onEditingFinished() {
            focus = false;
        }
    }
    Keys.onEscapePressed: {
        focus = false;
    }
    Keys.onReturnPressed: {
        focus = false;
    }
}
