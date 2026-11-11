/**
 *  OSM
 *  Copyright (C) 2023  Pavel Smokotnin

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
import QtQuick 2.7
import QtQuick.Controls 2.2
import QtQuick.Layouts 1.13
import QtQuick.Dialogs

import OpenForkMeasure 1.0
import SourceModel 1.0
import "qrc:/elements"
import "../Design" as Design

Item {
    property var dataObject
    property var dataObjectData : dataObject.data
    readonly property int elementWidth: Math.max(140, Math.min(200, width / 5))

    ScrollView {
        id: propertiesScroll
        anchors.fill: parent
        clip: true
        contentWidth: availableWidth
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

        ColumnLayout {
            spacing: 8
            width: propertiesScroll.availableWidth

            ResponsiveFlow {

                DropDown {
                    model: ["Time", "Frequency"]
                    currentIndex: dataObjectData.domain
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Take data from")
                    onCurrentIndexChanged: dataObjectData.domain = currentIndex;
                    implicitWidth: elementWidth
                }

                FloatSpinBox {
                    id: wideSpinBox
                    from: 0.1
                    to: 10000
                    units: "ms"
                    value: dataObjectData.wide
                    property bool completed: false
                    onValueChanged: {if (completed) { dataObjectData.wide = value; } }
                    tooltiptext: qsTr("Wide of Tukey window, ms")
                    Layout.alignment: Qt.AlignVCenter
                    implicitWidth: elementWidth
                    visible: dataObjectData.domain === 0
                    Connections {
                        target: dataObjectData
                        function onWideChanged() {
                            wideSpinBox.value = dataObjectData.wide;
                        }
                    }
                    Component.onCompleted: {
                        completed = true;
                        wideSpinBox.value = dataObjectData.wide;
                    }
                }

                FloatSpinBox {
                    id: offsetSpinBox
                    from: -2000
                    to: 2000
                    units: "ms"
                    value: dataObjectData.offset
                    onValueChanged: dataObjectData.offset = value
                    tooltiptext: qsTr("offset zero point, ms")
                    Layout.alignment: Qt.AlignVCenter
                    implicitWidth: elementWidth
                    visible: dataObjectData.domain === 0
                }

                FloatSpinBox {
                    value: dataObjectData.minFrequency
                    from: 0
                    to: 96000
                    decimals: 1
                    step: 1
                    units: "Hz"
                    onValueChanged: dataObjectData.minFrequency = value

                    tooltiptext: qsTr("min frequency")
                    implicitWidth: elementWidth

                    visible: dataObjectData.domain === 1
                }

                FloatSpinBox {
                    value: dataObjectData.maxFrequency
                    from: 0
                    to: 96000
                    decimals: 1
                    step: 1
                    units: "Hz"
                    onValueChanged: dataObjectData.maxFrequency = value

                    tooltiptext: qsTr("max frequency")
                    implicitWidth: elementWidth

                    visible: dataObjectData.domain === 1
                }

                Item {
                    Layout.fillWidth: true
                }

                ColorPicker {
                    id: colorPicker

                    Layout.margins: 5

                    onColorChanged: {
                        dataObjectData.color = color
                    }
                    Component.onCompleted: {
                        colorPicker.color = dataObjectData.color
                    }
                }

                NameField {
                    implicitWidth: 130
                    target: dataObject
                    Layout.alignment: Qt.AlignVCenter
                }
            }

            ResponsiveFlow {

                DropDown {
                    model: SourceModel {
                        id: sourceModel
                        addNone: false
                        filter: dataObjectData.uuid
                        noneTitle: "None"
                        unrollGroups: true
                        list: sourceList
                    }
                    currentIndex: {
                        model.indexOf(dataObjectData.sourceId)
                    }
                    textRole: "title"
                    valueRole: "source"
                    implicitWidth: elementWidth
                    onCurrentIndexChanged: {
                        dataObjectData.source = model.getShared(currentIndex);
                    }
                }

                DropDown {
                    id: modeSelect
                    model:[
                        { text: "FFT 8",  enabled: true },
                        { text: "FFT 9",  enabled: true },
                        { text: "FFT 10", enabled: true },
                        { text: "FFT 11", enabled: true },
                        { text: "FFT 12", enabled: true },
                        { text: "FFT 13", enabled: true },
                        { text: "FFT 14", enabled: true },
                        { text: "FFT 15", enabled: true },
                        { text: "FFT 16", enabled: true },

                        { text: "LTW 1", enabled: dataObjectData.domain === 0 },
                        { text: "LTW 2", enabled: dataObjectData.domain === 0 },
                        { text: "LTW 3", enabled: dataObjectData.domain === 0 },
                    ]
                    textRole: "text"
                    delegate: ColoredMenuItem {
                        width: ListView.view.width
                        text: modelData[modeSelect.textRole]
                        enabled: modelData["enabled"]
                        font.bold: modeSelect.currentIndex === index
                        highlighted: modeSelect.highlightedIndex === index
                        hoverEnabled: modeSelect.hoverEnabled
                    }

                    currentIndex: dataObjectData.mode
                    onCurrentIndexChanged: dataObjectData.mode = currentIndex;
                    implicitWidth: elementWidth
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Transfrom mode")
                }

                DropDown {
                    id: windowSelect
                    model: dataObjectData.windows
                    currentIndex: dataObjectData.window
                    onCurrentIndexChanged: dataObjectData.window = currentIndex
                    visible: dataObjectData.domain === 0
                    implicitWidth: elementWidth
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("window function")
                }

                Item {
                    Layout.fillWidth: true
                }

                Design.Button {
                    implicitHeight: 44
                    text: qsTr("Store");
                    onClicked: {
                        var stored = dataObjectData.store();
                        stored.data.active = true;
                        sourceList.appendItem(stored, true);
                    }
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("store current result")
                }
            }
        }
    }
}
