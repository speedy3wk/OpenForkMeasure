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

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

import OpenForkMeasure
import OpenForkMeasure.Elements
import OpenForkMeasure.Design as Design

Item {
    id: filterProperties

    property var dataObject
    readonly property FilterSource dataObjectData: dataObject.data
    readonly property int elementWidth: Math.max(140, Math.min(200, width / 6))

    Design.ScrollView {
        id: propertiesScroll

        anchors.fill: parent
        clip: true
        contentWidth: availableWidth
        contentHeight: filterColumn.implicitHeight
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

        ColumnLayout {
            id: filterColumn

            spacing: 8
            width: propertiesScroll.availableWidth

            ResponsiveFlow {
                Layout.fillWidth: true

                DropDown {
                    id: modeSelect

                    model: filterProperties.dataObjectData.modes
                    currentIndex: filterProperties.dataObjectData.mode
                    displayText: (filterProperties.dataObjectData.mode === InputOptions.LFT ? "LTW" : (modeSelect.width > 120 ? "Power:" : "") + currentText)
                    enabled: !filterProperties.dataObjectData.limited
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("Transfrom mode")
                    implicitWidth: filterProperties.elementWidth

                    onActivated: function (index: int) {
                        filterProperties.dataObjectData.mode = index;
                    }
                }

                DropDown {
                    model: [44100, 48000, 96000, 192000]
                    currentIndex: model.indexOf(filterProperties.dataObjectData.sampleRate)
                    enabled: !filterProperties.dataObjectData.limited
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("Sample rate")
                    implicitWidth: filterProperties.elementWidth

                    onActivated: function (index: int) {
                        filterProperties.dataObjectData.sampleRate = valueAt(index);
                    }
                }

                Design.Button {
                    compact: true
                    text: qsTr("On")
                    checkable: true
                    checked: filterProperties.dataObjectData.active
                    visible: filterProperties.dataObjectData.limited
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("active")

                    onCheckedChanged: filterProperties.dataObjectData.active = checked
                }

                Design.Button {
                    compact: true
                    text: "+/–"
                    checkable: true
                    checked: filterProperties.dataObjectData.polarity
                    visible: !filterProperties.dataObjectData.limited
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("inverse polarity")

                    onCheckedChanged: filterProperties.dataObjectData.polarity = checked
                }

                Design.DoubleSpinBox {
                    id: delaySpinBox

                    implicitWidth: 170
                    value: filterProperties.dataObjectData.delay
                    from: -100
                    to: 100
                    units: "ms"
                    visible: !filterProperties.dataObjectData.limited
                    tooltiptext: qsTr("adjust delay")

                    onValueModified: function (newValue: real) {
                        filterProperties.dataObjectData.delay = newValue;
                    }
                }

                ColorPicker {
                    color: filterProperties.dataObjectData.color
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("series color")

                    onColorEdited: function (selectedColor: color) {
                        filterProperties.dataObjectData.color = selectedColor;
                    }
                }

                NameField {
                    target: filterProperties.dataObject
                    implicitWidth: Math.max(100, filterProperties.elementWidth - 30)

                    onTextEdited: filterProperties.dataObjectData.autoName = false
                }

                ResponsiveFlow {
                    width: 1
                    height: 1
                }
            }

            Design.Divider {
            }

            Design.SectionHeader {
                text: qsTr("Filter")
            }

            ResponsiveFlow {
                Layout.fillWidth: true

                DropDown {
                    model: filterProperties.dataObjectData.types
                    currentIndex: filterProperties.dataObjectData.type
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("Filter type")
                    implicitWidth: filterProperties.elementWidth

                    onActivated: function (index: int) {
                        filterProperties.dataObjectData.type = index;
                    }
                }

                DropDown {
                    id: selectOrder

                    model: filterProperties.dataObjectData.orders
                    currentIndex: model.indexOf(filterProperties.dataObjectData.order)
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("order")
                    implicitWidth: filterProperties.elementWidth

                    onActivated: function (index: int) {
                        filterProperties.dataObjectData.order = selectOrder.valueAt(index);
                    }
                }

                Design.DoubleSpinBox {
                    id: cornerFrequency

                    width: 240
                    implicitWidth: 240
                    value: filterProperties.dataObjectData.cornerFrequency
                    from: 1
                    to: 96000
                    decimals: 1
                    step: 1
                    units: "Hz"
                    tooltiptext: qsTr("frequency")

                    onValueModified: function (newValue: real) {
                        filterProperties.dataObjectData.cornerFrequency = newValue;
                    }
                }

                Design.DoubleSpinBox {
                    id: gain

                    width: 180
                    implicitWidth: 180
                    value: filterProperties.dataObjectData.gain
                    from: -90
                    to: 90
                    decimals: 1
                    step: 0.1
                    units: "dB"
                    visible: filterProperties.dataObjectData.gainAvailable
                    tooltiptext: qsTr("gain")

                    onValueModified: function (newValue: real) {
                        filterProperties.dataObjectData.gain = newValue;
                    }
                }

                Design.DoubleSpinBox {
                    id: q

                    width: 150
                    implicitWidth: 150
                    value: filterProperties.dataObjectData.q
                    from: 0.1
                    to: 20
                    decimals: 2
                    step: 0.1
                    units: ""
                    visible: filterProperties.dataObjectData.qAvailable
                    tooltiptext: qsTr("Q")

                    onValueModified: function (newValue: real) {
                        filterProperties.dataObjectData.q = newValue;
                    }
                }

                Connections {
                    function onCornerFrequencyChanged() {
                        cornerFrequency.value = filterProperties.dataObjectData.cornerFrequency;
                    }

                    function onGainChanged() {
                        gain.value = filterProperties.dataObjectData.gain;
                    }

                    function onQChanged() {
                        q.value = filterProperties.dataObjectData.q;
                    }

                    target: filterProperties.dataObjectData
                }

                Item {
                    width: 1
                    height: 1
                }

                Design.Button {
                    compact: true
                    text: qsTr("Store")
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("store the current result")
                    implicitWidth: 75
                    visible: !filterProperties.dataObjectData.limited

                    onClicked: {
                        if (!Sources.storeInOrigin(filterProperties.dataObject))
                            Notifier.showError(Sources.traceError);
                    }
                }
            }
        }
    }
}
