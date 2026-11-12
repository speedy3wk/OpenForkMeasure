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
import QtQuick.Controls
import OpenForkMeasure

DropDown {
    id: control
    property SourceList sources;
    property var dataObject
    property string checkedRole : "checked"
    property string colorRole   : "color"
    property string tooltip : ""

    ToolTip.visible: tooltip ? hovered : false
    ToolTip.text: tooltip

    textRole: "title"
    valueRole: "source"

    model: SourceModel {
        id: sourceModel
        addNone: true
        addAll: true
        unrollGroups: true
        list: control.sources
        checked: control.dataObject.selected
        onCheckedChanged: {
            control.dataObject.selected = checked;
        }
    }

    delegate: ColoredMenuItem {
        id: option
        required property int index
        required property var model

        width: ListView.view.width
        text: option.model[control.textRole]
        hoverEnabled: control.hoverEnabled
        checkable: option.model["source"] ? true : false
        checked: option.model[control.checkedRole]
        checkedColor: option.model[control.colorRole]

        MouseArea {
            anchors.fill: parent

            hoverEnabled: true;

            onClicked: {
                if (option.model["source"]) {
                    sourceModel.check(option.index, !option.checked);
                } else {
                    sourceModel.check(option.index, true);
                }
                control.updateDisplayText();
            }
        }

        Connections {
            target: sourceModel
            function onCheckedChanged() {
                option.checked = option.model[control.checkedRole];
            }
        }
    }

    Component.onCompleted: {
        updateDisplayText();
    }

    function updateDisplayText() {
        let count = sourceModel.checkedCount();
        if (count === 0) {
            control.displayText = qsTr("None");
        } else if (count === 1) {
            const selected = control.sources.getByUUid(sourceModel.firstChecked());
            control.displayText = selected.data ? selected.data.name : qsTr("Unavailable");
        } else if (count === sourceModel.count) {
            control.displayText = qsTr("All");
        } else {
            control.displayText = qsTr("Many");
        }
    }
}
