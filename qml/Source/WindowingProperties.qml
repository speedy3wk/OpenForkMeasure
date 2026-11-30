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
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

import OpenForkMeasure
import OpenForkMeasure.Elements
import OpenForkMeasure.Design as Design

Item {
    id: windowingProperties
    property var dataObject
    readonly property Windowing dataObjectData: dataObject.data
    readonly property int elementWidth: Math.max(140, Math.min(200, width / 5))

    Design.ScrollView {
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
                    currentIndex: windowingProperties.dataObjectData.domain
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("Take data from")
                    onActivated: function(index: int) { windowingProperties.dataObjectData.domain = index; }
                    implicitWidth: windowingProperties.elementWidth
                }

                FloatSpinBox {
                    id: wideSpinBox
                    from: 0.1
                    to: 10000
                    units: "ms"
                    value: windowingProperties.dataObjectData.wide
                    onValueModified: function(newValue: real) { windowingProperties.dataObjectData.wide = newValue; }
                    tooltiptext: qsTr("Wide of Tukey window, ms")
                    Layout.alignment: Qt.AlignVCenter
                    implicitWidth: windowingProperties.elementWidth
                    visible: windowingProperties.dataObjectData.domain === 0
                }

                FloatSpinBox {
                    id: offsetSpinBox
                    from: -2000
                    to: 2000
                    units: "ms"
                    value: windowingProperties.dataObjectData.offset
                    onValueModified: function(newValue: real) { windowingProperties.dataObjectData.offset = newValue; }
                    tooltiptext: qsTr("offset zero point, ms")
                    Layout.alignment: Qt.AlignVCenter
                    implicitWidth: windowingProperties.elementWidth
                    visible: windowingProperties.dataObjectData.domain === 0
                }

                FloatSpinBox {
                    value: windowingProperties.dataObjectData.minFrequency
                    from: 0
                    to: 96000
                    decimals: 1
                    step: 1
                    units: "Hz"
                    onValueModified: function(newValue: real) { windowingProperties.dataObjectData.minFrequency = newValue; }

                    tooltiptext: qsTr("min frequency")
                    implicitWidth: windowingProperties.elementWidth

                    visible: windowingProperties.dataObjectData.domain === 1
                }

                FloatSpinBox {
                    value: windowingProperties.dataObjectData.maxFrequency
                    from: 0
                    to: 96000
                    decimals: 1
                    step: 1
                    units: "Hz"
                    onValueModified: function(newValue: real) { windowingProperties.dataObjectData.maxFrequency = newValue; }

                    tooltiptext: qsTr("max frequency")
                    implicitWidth: windowingProperties.elementWidth

                    visible: windowingProperties.dataObjectData.domain === 1
                }

                Item {
                    Layout.fillWidth: true
                }

                ColorPicker {
                    id: colorPicker

                    Layout.margins: 5
                    color: windowingProperties.dataObjectData.color

                    onColorEdited: function(selectedColor: color) { windowingProperties.dataObjectData.color = selectedColor; }
                }

                NameField {
                    implicitWidth: 130
                    target: windowingProperties.dataObject
                    Layout.alignment: Qt.AlignVCenter
                }
            }

            ResponsiveFlow {

                DropDown {
                    model: SourceModel {
                        id: sourceModel
                        addNone: false
                        filter: windowingProperties.dataObjectData.uuid
                        noneTitle: "None"
                        unrollGroups: true
                        list: Sources
                    }
                    currentIndex: {
                        model.indexOf(windowingProperties.dataObjectData.sourceId)
                    }
                    textRole: "title"
                    valueRole: "source"
                    implicitWidth: windowingProperties.elementWidth
                    onActivated: function(index: int) { windowingProperties.dataObjectData.source = model.getShared(index); }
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

                        { text: "LTW 1", enabled: windowingProperties.dataObjectData.domain === 0 },
                        { text: "LTW 2", enabled: windowingProperties.dataObjectData.domain === 0 },
                        { text: "LTW 3", enabled: windowingProperties.dataObjectData.domain === 0 },
                    ]
                    textRole: "text"
                    delegate: ColoredMenuItem {
                        required property var modelData
                        required property int index

                        width: ListView.view.width
                        text: modelData[modeSelect.textRole]
                        enabled: modelData["enabled"]
                        font.weight: modeSelect.currentIndex === index ? Font.DemiBold : Font.Normal
                        highlighted: modeSelect.highlightedIndex === index
                        hoverEnabled: modeSelect.hoverEnabled
                    }

                    currentIndex: windowingProperties.dataObjectData.mode
                    onActivated: function(index: int) { windowingProperties.dataObjectData.mode = index; }
                    implicitWidth: windowingProperties.elementWidth
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("Transfrom mode")
                }

                DropDown {
                    id: windowSelect
                    model: windowingProperties.dataObjectData.windows
                    currentIndex: windowingProperties.dataObjectData.window
                    onActivated: function(index: int) { windowingProperties.dataObjectData.window = index; }
                    visible: windowingProperties.dataObjectData.domain === 0
                    implicitWidth: windowingProperties.elementWidth
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("window function")
                }

                Item {
                    Layout.fillWidth: true
                }

                Design.Button {
                    implicitHeight: 44
                    text: qsTr("Store");
                    onClicked: {
                        if (!Sources.storeInOrigin(windowingProperties.dataObject))
                            Notifier.showError(Sources.traceError);
                    }
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("store current result")
                }
            }
        }
    }
}
