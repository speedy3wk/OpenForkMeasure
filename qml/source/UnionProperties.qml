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
import QtQuick 2.13
import QtQuick.Controls 2.13
import QtQuick.Layouts 1.12
import QtQuick.Dialogs

import SourceModel 1.0
import OpenForkMeasure 1.0
import "qrc:/elements"
import "../Design" as Design

Item {
    property var dataObject
    property var dataObjectData : dataObject.data

    ScrollView {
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
                currentIndex: dataObjectData.operation
                onCurrentIndexChanged: {
                    dataObjectData.operation = currentIndex;
                    if (dataObjectData.operation === UnionSource.Apply) {
                        dataObjectData.type = UnionSource.Vector;
                    }
                }
                implicitWidth: 150

                ToolTip.visible: hovered
                ToolTip.text: qsTr("Math operation")
            }

            DropDown {
                model: ["Vector", "Polar", "dB", "Power"]
                currentIndex: dataObjectData.type
                onCurrentIndexChanged: dataObjectData.type = currentIndex;
                enabled: dataObjectData.operation !== UnionSource.Apply

                ToolTip.visible: hovered
                ToolTip.text: qsTr("Complex numbers behaviour")
            }

            DropDown {
                id: count
                model: {
                    const counts = [];
                    for (let i = 2; i <= Math.max(10, dataObjectData.count); ++i)
                        counts.push(i);
                    return counts;
                }
                currentIndex: dataObjectData.count - 2
                onActivated: dataObjectData.count = currentValue
                displayText: dataObjectData.count

                ToolTip.visible: hovered
                ToolTip.text: qsTr("count")
            }

            Design.Label {
                text: qsTr("Sources must have the same transform mode")
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
            }

            ColorPicker {
                Layout.margins: 0

                onColorChanged: {
                    dataObjectData.color = color
                }

                Component.onCompleted: {
                    color = dataObjectData.color
                }
                ToolTip.visible: hovered
                ToolTip.text: qsTr("series color")
            }

            NameField {
                target: dataObject
                implicitWidth: 120
                Layout.alignment: Qt.AlignVCenter
                onTextEdited: dataObjectData.autoName = false;
            }

            Design.Button {
                implicitHeight: 44
                text: qsTr("Store");
                onClicked: {
                    if (!sourceList.storeInOrigin(dataObject))
                        applicationWindow.message.showError(sourceList.traceError);
                }
                ToolTip.visible: hovered
                ToolTip.text: qsTr("store current measurement")
            }
        }

        ResponsiveFlow {

            Repeater {
                model: count.currentValue

                DropDown {
                    model: SourceModel {
                        id: sourceModel
                        addNone: (modelData > 1 ? true : false)
                        filter: dataObjectData.uuid
                        unrollGroups: true
                        noneTitle: "None"
                        list: sourceList
                    }
                    currentIndex: { model.indexOf(dataObjectData.getSourceId(index)) }
                    property int prevIndex: currentIndex
                    textRole: "title"
                    valueRole: "source"
                    Layout.fillWidth: true
                    onCurrentIndexChanged: {
                        if (!dataObjectData.setSource(index, model.getShared(currentIndex))) {
                            currentIndex = prevIndex;
                            return;
                        }
                        prevIndex = currentIndex;
                    }
                }
            }
        }
    }
    }
}
