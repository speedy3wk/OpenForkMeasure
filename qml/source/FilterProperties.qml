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

import QtQuick 2.13
import QtQuick.Controls 2.13
import QtQuick.Layouts 1.3

import OpenForkMeasure 1.0
import Measurement 1.0
import "qrc:/elements"
import "../Design" as Design

Item {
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
                    model: dataObjectData.modes
                    currentIndex: dataObjectData.mode
                    displayText: (dataObjectData.mode === Measurement.LFT ? "LTW" : (modeSelect.width > 120 ? "Power:" : "") + currentText)
                    enabled: !dataObjectData.limited
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Transfrom mode")
                    onCurrentIndexChanged: dataObjectData.mode = currentIndex;
                    implicitWidth: elementWidth

                }

                DropDown {
                    model: [44100, 48000, 96000, 192000]
                    currentIndex: model.indexOf(dataObjectData.sampleRate)
                    onCurrentValueChanged: dataObjectData.sampleRate = currentValue;
                    enabled: !dataObjectData.limited

                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Sample rate")
                    implicitWidth: elementWidth
                }

                Design.Button {
                    implicitHeight: 44
                    text: "On"
                    checkable: true
                    checked: dataObjectData.active
                    onCheckedChanged: dataObjectData.active = checked
                    visible: dataObjectData.limited

                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("active")
                }

                Design.Button {
                    implicitHeight: 44
                    text: "+/–"
                    checkable: true
                    checked: dataObjectData.polarity
                    onCheckedChanged: dataObjectData.polarity = checked
                    visible: !dataObjectData.limited

                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("inverse polarity")
                }

                FloatSpinBox {
                    id: delaySpinBox
                    implicitWidth: 170
                    value: dataObjectData.delay
                    from: -100
                    to: 100
                    units: "ms"
                    visible: !dataObjectData.limited
                    onValueChanged: dataObjectData.delay = value
                    tooltiptext: qsTr("adjust delay")
                    Layout.alignment: Qt.AlignVCenter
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
                    onTextEdited: dataObjectData.autoName = false;
                    implicitWidth: elementWidth - 30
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
                    model: dataObjectData.types
                    currentIndex: dataObjectData.type
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Filter type")
                    onCurrentIndexChanged: {
                        dataObjectData.type = currentIndex;
                        selectOrder.updateModel();
                    }
                    implicitWidth: elementWidth
                }

                DropDown {
                    id: selectOrder
                    model: dataObjectData.orders
                    currentIndex: model.indexOf(dataObjectData.order)
                    onCurrentValueChanged: dataObjectData.order = currentValue;

                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("order")
                    implicitWidth: elementWidth

                    function updateModel() {
                        model = dataObjectData.orders;
                    }

                    Component.onCompleted: updateModel();
                }

                FloatSpinBox {
                    id: cornerFrequency
                    width: 240
                    implicitWidth: 240
                    value: dataObjectData.cornerFrequency
                    from: 1
                    to: 96000
                    decimals: 1
                    step: 1
                    units: "Hz"
                    onValueChanged: dataObjectData.cornerFrequency = value

                    tooltiptext: qsTr("frequency")
                }

                FloatSpinBox {
                    id: gain
                    width: 180
                    implicitWidth: 180
                    value: dataObjectData.gain
                    from: -90
                    to: 90
                    decimals: 1
                    step: 0.1
                    units: "dB"
                    onValueChanged: dataObjectData.gain = value

                    visible: dataObjectData.gainAvailable

                    tooltiptext: qsTr("gain")
                }

                FloatSpinBox {
                    id: q
                    width: 150
                    implicitWidth: 150
                    value: dataObjectData.q
                    from: 0.1
                    to: 20
                    decimals: 2
                    step: 0.1
                    units: ""
                    onValueChanged: dataObjectData.q = value

                    visible: dataObjectData.qAvailable

                    tooltiptext: qsTr("Q")
                }

                Connections {
                    target: dataObjectData
                    function onCornerFrequencyChanged() {
                        cornerFrequency.value = dataObjectData.cornerFrequency
                    }
                    function onGainChanged() {
                        gain.value = dataObjectData.gain
                    }
                    function onQChanged() {
                        q.value = dataObjectData.q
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
                    visible: !dataObjectData.limited

                    onClicked: {
                        var stored = dataObjectData.store();
                        if (stored) {
                            stored.data.active = true;
                            sourceList.appendItem(stored, true);
                        }
                    }
                }
            }
        }
    }
}
