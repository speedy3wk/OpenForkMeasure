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
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Controls.Material.impl
import OpenForkMeasure.Design as Design

/**
 * Rewriting of QtQuick Controls 2 CheckBox
 * It puts colored rectangular under the original checkbox and check image
 * Also ripple effect is changed
 */
CheckBox {
    id: checkbox

    property color checkedColor;
    property bool error : false;

    //colored rectangular
    Rectangle {
        x: checkbox.text ? (checkbox.mirrored ? checkbox.width - width - checkbox.rightPadding : checkbox.leftPadding) : checkbox.leftPadding + (checkbox.availableWidth - width) / 2
        y: checkbox.topPadding + (checkbox.availableHeight - height) / 2
        z: 2

        width: 18
        height: 18
        opacity: checkbox.checked ? 1 : 0
        color: checkbox.checkedColor
    }

    //From source code. Only z value are changed
    Label {
        id: checkImage
        x: (parent.width - width) / 2
        y: (parent.height - height) / 2
        z: 3
        width: 14
        height: 14
        text: "\u2713"
        color: Material.backgroundColor
        font.pointSize: Design.Theme.fontSizeLabel
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter

        scale: checkbox.checkState === Qt.Checked ? 1 : 0
        Behavior on scale { NumberAnimation { duration: Design.Theme.durationFast } }
    }

    Label {
        x: checkImage.x + 3
        y: checkImage.y
        z: checkImage.z
        font.pointSize: Design.Theme.pointsForPixels(checkImage.height - 2)
        text: "X"
        color: Design.Theme.meterOver
        visible: checkbox.error
    }

    //From source code
    indicator: CheckIndicator {
        x: checkbox.text ? (checkbox.mirrored ? checkbox.width - width - checkbox.rightPadding : checkbox.leftPadding) : checkbox.leftPadding + (checkbox.availableWidth - width) / 2
        y: checkbox.topPadding + (checkbox.availableHeight - height) / 2
        control: checkbox

        Ripple {
            id: ripple
             x: (parent.width - width) / 2
             y: (parent.height - height) / 2
             width: 28; height: 28

             z: -1
             anchor: checkbox
             pressed: checkbox.pressed
             active: checkbox.down || checkbox.visualFocus || checkbox.hovered
         }
    }

    //Update Ripple color by checked state or color are changed
    function rippleColor() {
        var rippleCheckedColor = Qt.rgba(
                    checkbox.checkedColor.r,
                    checkbox.checkedColor.g,
                    checkbox.checkedColor.b,
                    0.1
                    );
        ripple.color = checkbox.checked ? rippleCheckedColor : checkbox.Material.rippleColor
    }

    onCheckStateChanged: rippleColor()
    Component.onCompleted: rippleColor()
    onCheckedColorChanged: rippleColor()
}
