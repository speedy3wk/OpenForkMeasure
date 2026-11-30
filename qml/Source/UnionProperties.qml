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
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

import OpenForkMeasure
import OpenForkMeasure.Elements
import OpenForkMeasure.Design as Design

Item {
    id: unionProperties
    property var dataObject
    readonly property UnionSource dataObjectData: dataObject.data

    Design.ScrollView {
        id: unionScroll
        spacing: 0
        anchors.fill: parent
        clip: true
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

        ColumnLayout {
        width: unionScroll.availableWidth
        spacing: 8

        ResponsiveFlow {

            DropDown {
                model: ["Summation", "Subtract", "Average", "Min", "Max", "Diff", "Apply"]
                currentIndex: unionProperties.dataObjectData.operation
                onActivated: function(index: int) {
                    unionProperties.dataObjectData.operation = index;
                    if (index === UnionSource.Apply) {
                        unionProperties.dataObjectData.type = UnionSource.Vector;
                    }
                }
                implicitWidth: 150

                Design.ToolTip.visible: hovered
                Design.ToolTip.text: qsTr("Math operation")
            }

            DropDown {
                model: ["Vector", "Polar", "dB", "Power"]
                currentIndex: unionProperties.dataObjectData.type
                onActivated: function(index: int) { unionProperties.dataObjectData.type = index; }
                enabled: unionProperties.dataObjectData.operation !== UnionSource.Apply

                Design.ToolTip.visible: hovered
                Design.ToolTip.text: qsTr("Complex numbers behaviour")
            }

            DropDown {
                id: countSelect
                model: {
                    const counts = [];
                    for (let i = 2; i <= Math.max(10, unionProperties.dataObjectData.count); ++i)
                        counts.push(i);
                    return counts;
                }
                currentIndex: unionProperties.dataObjectData.count - 2
                onActivated: unionProperties.dataObjectData.count = currentValue
                displayText: unionProperties.dataObjectData.count

                Design.ToolTip.visible: hovered
                Design.ToolTip.text: qsTr("count")
            }

            Design.Label {
                text: qsTr("Sources must have the same transform mode")
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
            }

            ColorPicker {
                Layout.margins: 0
                color: unionProperties.dataObjectData.color

                onColorEdited: function(selectedColor: color) { unionProperties.dataObjectData.color = selectedColor; }
                Design.ToolTip.visible: hovered
                Design.ToolTip.text: qsTr("series color")
            }

            NameField {
                target: unionProperties.dataObject
                implicitWidth: 120
                Layout.alignment: Qt.AlignVCenter
                onTextEdited: unionProperties.dataObjectData.autoName = false;
            }

            Design.Button {
                implicitHeight: 44
                text: qsTr("Store");
                onClicked: {
                    if (!Sources.storeInOrigin(unionProperties.dataObject))
                        Notifier.showError(Sources.traceError);
                }
                Design.ToolTip.visible: hovered
                Design.ToolTip.text: qsTr("store the current result")
            }
        }

        ResponsiveFlow {

            Repeater {
                model: countSelect.currentValue

                DropDown {
                    id: sourceSelect
                    required property int index

                    model: SourceModel {
                        id: sourceModel
                        addNone: sourceSelect.index > 1
                        filter: unionProperties.dataObjectData.uuid
                        unrollGroups: true
                        noneTitle: "None"
                        list: Sources
                    }
                    currentIndex: sourceModel.indexOf(unionProperties.dataObjectData.getSourceId(index))
                    textRole: "title"
                    valueRole: "source"
                    Layout.fillWidth: true
                    onActivated: function(index: int) {
                        if (!unionProperties.dataObjectData.setSource(sourceSelect.index, sourceModel.getShared(index))) {
                            sourceSelect.currentIndex = Qt.binding(function(): int {
                                return sourceModel.indexOf(unionProperties.dataObjectData.getSourceId(sourceSelect.index));
                            });
                            return;
                        }
                    }
                }
            }
        }
    }
    }
}
