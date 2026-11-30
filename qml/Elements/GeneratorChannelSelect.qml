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
pragma ComponentBehavior: Bound

import QtQuick
import OpenForkMeasure.Design as Design
import OpenForkMeasure

DropDown {
    id: control

    property alias dataObject: channelModel.generator
    property string tooltip : ""
    property string checkedRole : "checked"
    property alias list: channelModel.list

    textRole: "name"
    valueRole: "name"

    Design.ToolTip.visible: tooltip ? hovered : false
    Design.ToolTip.text: tooltip

    model: GeneratorChannelModel {
        id: channelModel
    }

    delegate: ColoredMenuItem {
        id: option
        required property int index
        required property var model

        width: ListView.view.width
        text: option.model[control.textRole]
        hoverEnabled: control.hoverEnabled
        checkable: option.model["checkable"]
        checked: option.model[control.checkedRole]

        MouseArea {
            anchors.fill: parent
            hoverEnabled: true;

            onClicked: {
                if (option.model["checkable"]) {
                    channelModel.check(option.index, !option.checked);
                } else {
                    channelModel.check(option.index, true);
                }
                channelModel.generator.channels = channelModel.checkedIndexes;
            }
        }
    }

    displayText: {
        const checked = channelModel.checked;
        const count = checked.length;
        if (count === 0) {
            return qsTr("None");
        } else if (count === channelModel.list.length) {
            return qsTr("All");
        } else {
            return checked.join(', ');
        }
    }
}
