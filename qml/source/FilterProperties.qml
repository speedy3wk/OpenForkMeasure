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
import QtQuick.Controls
import QtQuick.Layouts

import OpenForkMeasure
import OpenForkMeasure.Elements
import OpenForkMeasure.Design as Design

Item {
    id: filterProperties
    property var dataObject
    property var dataObjectData : dataObject.data
    readonly property int elementWidth: Math.max(140, Math.min(200, width / 6))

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
                Layout.fillWidth: true

                DropDown {
                    id: modeSelect
                    model: filterProperties.dataObjectData.modes
                    currentIndex: filterProperties.dataObjectData.mode
                    displayText: (filterProperties.dataObjectData.mode === MeasurementOptions.LFT ? "LTW" : (modeSelect.width > 120 ? "Power:" : "") + currentText)
                    enabled: !filterProperties.dataObjectData.limited
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Transfrom mode")
                    onCurrentIndexChanged: filterProperties.dataObjectData.mode = currentIndex;
                    implicitWidth: filterProperties.elementWidth

                }

                DropDown {
                    model: [44100, 48000, 96000, 192000]
                    currentIndex: model.indexOf(filterProperties.dataObjectData.sampleRate)
                    onCurrentValueChanged: filterProperties.dataObjectData.sampleRate = currentValue;
                    enabled: !filterProperties.dataObjectData.limited

                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Sample rate")
                    implicitWidth: filterProperties.elementWidth
                }

                Design.Button {
                    implicitHeight: 44
                    text: "On"
                    checkable: true
                    checked: filterProperties.dataObjectData.active
                    onCheckedChanged: filterProperties.dataObjectData.active = checked
                    visible: filterProperties.dataObjectData.limited

                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("active")
                }

                Design.Button {
                    implicitHeight: 44
                    text: "+/–"
                    checkable: true
                    checked: filterProperties.dataObjectData.polarity
                    onCheckedChanged: filterProperties.dataObjectData.polarity = checked
                    visible: !filterProperties.dataObjectData.limited

                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("inverse polarity")
                }

                FloatSpinBox {
                    id: delaySpinBox
                    implicitWidth: 170
                    value: filterProperties.dataObjectData.delay
                    from: -100
                    to: 100
                    units: "ms"
                    visible: !filterProperties.dataObjectData.limited
                    onValueChanged: filterProperties.dataObjectData.delay = value
                    tooltiptext: qsTr("adjust delay")
                    Layout.alignment: Qt.AlignVCenter
                }

                ColorPicker {
                    Layout.margins: 0

                    onColorChanged: {
                        filterProperties.dataObjectData.color = color
                    }

                    Component.onCompleted: {
                        color = filterProperties.dataObjectData.color
                    }
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("series color")
                }

                NameField {
                    target: filterProperties.dataObject
                    onTextEdited: filterProperties.dataObjectData.autoName = false;
                    implicitWidth: filterProperties.elementWidth - 30
                    Layout.minimumWidth: 100
                    Layout.alignment: Qt.AlignVCenter
                }

                ResponsiveFlow {
                    Layout.fillWidth: true
                }
            }

            ResponsiveFlow {
                Layout.fillWidth: true

                DropDown {
                    model: filterProperties.dataObjectData.types
                    currentIndex: filterProperties.dataObjectData.type
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Filter type")
                    onCurrentIndexChanged: {
                        filterProperties.dataObjectData.type = currentIndex;
                        selectOrder.updateModel();
                    }
                    implicitWidth: filterProperties.elementWidth
                }

                DropDown {
                    id: selectOrder
                    model: filterProperties.dataObjectData.orders
                    currentIndex: model.indexOf(filterProperties.dataObjectData.order)
                    onCurrentValueChanged: filterProperties.dataObjectData.order = currentValue;

                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("order")
                    implicitWidth: filterProperties.elementWidth

                    function updateModel() {
                        model = filterProperties.dataObjectData.orders;
                    }

                    Component.onCompleted: updateModel();
                }

                FloatSpinBox {
                    id: cornerFrequency
                    width: 240
                    implicitWidth: 240
                    value: filterProperties.dataObjectData.cornerFrequency
                    from: 1
                    to: 96000
                    decimals: 1
                    step: 1
                    units: "Hz"
                    onValueChanged: filterProperties.dataObjectData.cornerFrequency = value

                    tooltiptext: qsTr("frequency")
                }

                FloatSpinBox {
                    id: gain
                    width: 180
                    implicitWidth: 180
                    value: filterProperties.dataObjectData.gain
                    from: -90
                    to: 90
                    decimals: 1
                    step: 0.1
                    units: "dB"
                    onValueChanged: filterProperties.dataObjectData.gain = value

                    visible: filterProperties.dataObjectData.gainAvailable

                    tooltiptext: qsTr("gain")
                }

                FloatSpinBox {
                    id: q
                    width: 150
                    implicitWidth: 150
                    value: filterProperties.dataObjectData.q
                    from: 0.1
                    to: 20
                    decimals: 2
                    step: 0.1
                    units: ""
                    onValueChanged: filterProperties.dataObjectData.q = value

                    visible: filterProperties.dataObjectData.qAvailable

                    tooltiptext: qsTr("Q")
                }

                Connections {
                    target: filterProperties.dataObjectData
                    function onCornerFrequencyChanged() {
                        cornerFrequency.value = filterProperties.dataObjectData.cornerFrequency
                    }
                    function onGainChanged() {
                        gain.value = filterProperties.dataObjectData.gain
                    }
                    function onQChanged() {
                        q.value = filterProperties.dataObjectData.q
                    }
                }

                Item {
                    Layout.fillWidth: true
                }

                Design.Button {
                    implicitHeight: 44
                    text: qsTr("Store");
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("store current measurement")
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
