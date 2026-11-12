/**
 *  OSM
 *  Copyright (C) 2024  Pavel Smokotnin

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
import QtQuick.Layouts
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Elements

Source {
    id: group

    dataModel: []
    property var sharedGroup : dataModel.data
    propertiesComponent: GroupProperties {}

    width: parent.width
    height: 50

    RowLayout {
        width: parent.width

        MulticolorCheckBox {
            id: checkbox
            Layout.alignment: Qt.AlignVCenter

            checkedColor: (group.sharedGroup ? group.sharedGroup.color : "")

            onCheckStateChanged: {
                if (group.sharedGroup) {
                    group.sharedGroup.active = checked
                }
            }
            Component.onCompleted: {
                checked = group.sharedGroup ? group.sharedGroup.active : false
            }

            Connections {
                target: group.sharedGroup
                function onColorChanged() {
                    checkbox.checkedColor = group.sharedGroup.color;
                }
                function onActiveChanged() {
                    checkbox.checked = group.sharedGroup ? group.sharedGroup.active : false;
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true

            RowLayout {
                Design.Label {
                    font.family: "Osm"
                    text: "\uf114"
                }

                Design.Label {
                    Layout.fillWidth: true
                    font.bold: group.highlight
                    text:  (group.sharedGroup ? group.sharedGroup.name : "")
                }
            }

            RowLayout {
                Layout.maximumHeight: 7

                Repeater {
                    model: group.sharedGroup ? group.sharedGroup.sourceList.count : 0

                    Rectangle {
                        required property int index
                        property var source: group.sharedGroup ? group.sharedGroup.sourceList.get(index) : null
                        color: (source && source.data ? source.data.color : "transparent")
                        width: 7
                        height: 7
                        visible: (source ? true : false)
                    }
                }
            }

        }
    }
}
