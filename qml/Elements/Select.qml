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

    property SourceList sources: Sources
    required property Plot dataObject
    property string checkedRole: "checked"
    property string colorRole: "color"
    property string tooltip: qsTr("show only selected sources")

    function updateDisplayText(): string {
        const checked = sourceModel.checked;
        const count = checked.length;
        const total = sourceModel.count;
        if (count === 0) {
            return qsTr("None");
        } else if (count === 1) {
            const selected = control.sources.getByUUid(sourceModel.firstChecked());
            return selected.data ? selected.data.name : qsTr("Unavailable");
        } else if (count === total) {
            return qsTr("All");
        } else {
            return qsTr("Many");
        }
    }

    function toggleSource(index: int): void {
        sourceModel.check(index, !sourceModel.checked.includes(sourceModel.get(index)));
        control.dataObject.selected = sourceModel.checked;
    }

    function handlesToggleKey(event: KeyEvent): bool {
        return control.popup.visible && (event.key === Qt.Key_Space || event.key === Qt.Key_Return || event.key === Qt.Key_Enter);
    }

    implicitWidth: 200
    Design.ToolTip.visible: tooltip ? hovered : false
    Design.ToolTip.text: tooltip
    textRole: "title"
    valueRole: "source"
    displayText: control.updateDisplayText()

    model: SourceModel {
        id: sourceModel

        addNone: true
        addAll: true
        unrollGroups: true
        list: control.sources
        checked: control.dataObject.selected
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
        highlighted: control.highlightedIndex === option.index

        MouseArea {
            anchors.fill: parent
            hoverEnabled: true

            onClicked: control.toggleSource(option.index)
        }
    }

    Keys.onPressed: function (event: KeyEvent): void {
        if (control.handlesToggleKey(event))
            event.accepted = true;
    }
    Keys.onReleased: function (event: KeyEvent): void {
        if (control.handlesToggleKey(event)) {
            event.accepted = true;
            if (!event.isAutoRepeat && control.highlightedIndex >= 0)
                control.toggleSource(control.highlightedIndex);
        }
    }
}
