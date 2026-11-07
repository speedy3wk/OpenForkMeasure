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
import QtQuick.Layouts 1.3
import QtQuick.Dialogs
import QtQuick.Controls.Material 2.13

import OpenForkMeasure 1.0
import Measurement 1.0
import Audio 1.0
import "qrc:/elements"
import "../Design" as Design

Item {
    id: measurementProperties
    property var dataObject
    property var dataObjectData : dataObject.data
    readonly property int elementWidth: 132
    readonly property int spinboxWidth: 92
    readonly property int controlHeight: 44
    readonly property bool isLocal : dataObjectData.objectName === "Measurement"

    ScrollView {
        id: settingsScroll
        anchors.fill: parent
        clip: true
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

        ColumnLayout {
            width: settingsScroll.availableWidth
            spacing: 8

            Flow {
                spacing: 8
                Layout.fillWidth: true
                Layout.preferredHeight: childrenRect.height

            DropDown {
                objectName: "measurementLevelResponse"
                width: elementWidth * 2 + 8
                height: controlHeight
                model: [qsTr("Moving average"), qsTr("Fast / Slow: exponential")]
                currentIndex: dataObjectData.levelResponse
                onActivated: dataObjectData.levelResponse = currentIndex
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Moving average: all samples within the last 125 ms (Fast) or 1 s (Slow) have equal weight. Exponential Fast/Slow: older samples contribute progressively less, with time constants of 125 ms or 1 s; Leq uses sample energy. FFT windowing and averaging are unchanged. Switching resets level history.")
            }

            DropDown {
                id: averageType
                width: elementWidth
                height: controlHeight
                model: ["off", "LPF", "FIFO"]
                currentIndex: dataObjectData.averageType
                ToolTip.visible: hovered
                ToolTip.text: qsTr("average type")
                onCurrentIndexChanged: dataObjectData.averageType = currentIndex;
            }

            SelectableSpinBox {
                width: elementWidth
                height: controlHeight
                value: dataObjectData.average
                from: 1
                to: 100
                editable: true
                onValueChanged: dataObjectData.average = value

                ToolTip.visible: hovered
                ToolTip.text: qsTr("average count")

                visible: dataObjectData.averageType === Measurement.FIFO;
            }

            DropDown {
                width: elementWidth
                height: controlHeight
                model: [ "0.25Hz", "0.5Hz", "1Hz" ]
                currentIndex: dataObjectData.filtersFrequency
                onCurrentIndexChanged: dataObjectData.filtersFrequency = currentIndex;

                ToolTip.visible: hovered
                ToolTip.text: qsTr("LPF frequency")

                visible: dataObjectData.averageType === Measurement.LPF;
            }

            Rectangle {
                width: elementWidth
                height: controlHeight
                color: "transparent"
                visible: dataObjectData.averageType === Measurement.OFF;
            }

            Design.Button {
                text: "Ø"
                checkable: true
                checked: dataObjectData.polarity
                onCheckedChanged: dataObjectData.polarity = checked
                width: 48
                height: controlHeight
                padding: 0
                flat: true
                font.pixelSize: 17
                background: Rectangle {
                    radius: 4
                    color: parent.checked
                           ? measurementProperties.alpha(parent.Material.accentColor, 0.22)
                           : parent.hovered
                             ? measurementProperties.alpha(parent.Material.accentColor, 0.10)
                             : measurementProperties.alpha(parent.Material.foreground, 0.06)
                }

                ToolTip.visible: hovered
                ToolTip.text: qsTr("inverse polarity at measurement chanel")
            }

            Design.Button {
                font.family: "Osm"
                text: "\ue808"
                onClicked: dataObjectData.resetAverage()
                width: 48
                height: controlHeight
                padding: 0
                flat: true
                font.pixelSize: 18
                background: Rectangle {
                    radius: 4
                    color: parent.hovered
                           ? measurementProperties.alpha(parent.Material.accentColor, 0.10)
                           : measurementProperties.alpha(parent.Material.foreground, 0.06)
                }

                ToolTip.visible: hovered
                ToolTip.text: qsTr("reset buffers")
            }

            Item {
                id: calibartionGroup
                width: 140
                height: controlHeight

                Design.CheckBox {
                    id: calibrateOn
                    enabled: isLocal
                    text: qsTr("calibrate")
                    Layout.maximumWidth: elementWidth - 30
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.left: parent.left
                    anchors.right: calibrationFileButton.left
                    checked: isLocal ? dataObjectData.calibration : false
                    onCheckStateChanged: {
                        if (checked) {
                            if (dataObjectData.calibrationLoaded) {
                                dataObjectData.calibration = checked;
                            } else {
                                openCalibrationFileDialog.open();
                            }
                        } else {
                            dataObjectData.calibration = false;
                        }
                    }

                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("apply calibration")

                    contentItem: Text {
                        leftPadding: calibrateOn.indicator && !calibrateOn.mirrored ? calibrateOn.indicator.width + calibrateOn.spacing : 0
                        rightPadding: calibrateOn.indicator && calibrateOn.mirrored ? calibrateOn.indicator.width + calibrateOn.spacing : 0
                        text: calibrateOn.text
                        font: calibrateOn.font
                        color: calibrateOn.enabled ? calibrateOn.Material.foreground : calibrateOn.Material.hintTextColor
                        elide: Text.ElideNone
                        verticalAlignment: Text.AlignVCenter
                    }
                }
                Design.Button {
                    id: calibrationFileButton
                    enabled: isLocal
                    width: 32
                    height: 32
                    padding: 0
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.right: parent.right
                    flat: true
                    spacing: 0
                    text: "…"
                    font.pixelSize: 18
                    onClicked: {openCalibrationFileDialog.open();}
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("open calibration file")
                }
                FileDialog {
                    id: openCalibrationFileDialog
                    fileMode: FileDialog.OpenFile
                    title: qsTr("Please choose a file's name")
                    currentFolder: applicationWindow.homeFolder
                    onAccepted: function() {
                        if (dataObjectData.loadCalibrationFile(openCalibrationFileDialog.selectedFile)) {
                            dataObjectData.calibration = true;
                        } else {
                            dataObjectData.calibration = false;
                        }
                    }
                    onRejected: {
                        dataObjectData.calibration = false;
                        calibrateOn.checked = dataObjectData.calibration;
                    }
                }
            }

            ColorPicker {
                id: colorPicker
                width: 32
                height: 32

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
                id:titleField
                target: dataObject
                width: 150
                height: controlHeight
            }

            FloatSpinBox {
                id: offsetSpinBox
                width: spinboxWidth
                value: dataObjectData.offset
                from: -90
                to: 90
                decimals: 1
                units: "dB"
                indicators: false
                onValueChanged: dataObjectData.offset = value
                tooltiptext: qsTr("reference offset")
                height: controlHeight
            }

            FloatSpinBox {
                id: gainSpinBox
                width: spinboxWidth
                value: dataObjectData.gain
                from: -90
                to: 90
                decimals: 1
                units: "dB"
                indicators: false
                onValueChanged: dataObjectData.gain = value
                tooltiptext: qsTr("gain")
                height: controlHeight
            }

            Design.Button {
                text: qsTr("94 dB");
                width: 86
                height: controlHeight
                onClicked: {
                    dataObjectData.applyAutoGain(94 - 140);
                    gainSpinBox.value = dataObjectData.gain;
                }
                font.capitalization: Font.MixedCase
                ToolTip.visible: hovered
                ToolTip.text: qsTr("apply estimated gain for 94 dB SPL")
            }

            SelectableSpinBox {
                id: delaySpin
                width: 112
                height: controlHeight
                value: dataObjectData.delay
                from: -96000
                to: 96000
                editable: true
                spacing: 0
                leftPadding: 10
                rightPadding: 10
                down.indicator.visible: false
                up.indicator.visible: false
                onValueChanged: dataObjectData.delay = value

                textFromValue: function(value, locale) {
                    return Number(1000 * value / dataObjectData.sampleRate).toLocaleString(locale, 'f', 2) + "ms";
                }

                valueFromText: function(text, locale) {
                    return Number.fromLocaleString(locale, text.replace("ms", "")) * dataObjectData.sampleRate / 1000;
                }

                ToolTip.visible: hovered
                ToolTip.text: qsTr("estimated delay delta: <b>%L1ms</b>")
                    .arg(Number(1000 * dataObjectData.estimatedDelta / dataObjectData.sampleRate).toLocaleString(locale, 'f', 2));
            }

            Design.Button {
                text: qsTr("%L1 ms")
                    .arg(Number(1000 * dataObjectData.estimated / dataObjectData.sampleRate).toLocaleString(locale, 'f', 2));
                onClicked: {
                    delaySpin.value = dataObjectData.estimated;
                }
                width: 112
                height: controlHeight
                leftPadding: 8
                rightPadding: 8
                font.pixelSize: 13

                font.capitalization: Font.AllLowercase
                ToolTip.visible: hovered
                ToolTip.text: qsTr("apply estimated delay")
            }
        }

            Flow {
                spacing: 8
                Layout.fillWidth: true
                Layout.preferredHeight: childrenRect.height

            DropDown {
                id: modeSelect
                model: dataObjectData.modes
                currentIndex: dataObjectData.mode
                displayText: (dataObjectData.mode === Measurement.LFT ? "LTW" : (modeSelect.width > 120 ? "Power:" : "") + currentText)
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Transfrom mode")
                onCurrentIndexChanged: dataObjectData.mode = currentIndex;
                width: elementWidth
                height: controlHeight
            }

            DropDown {
                id: windowSelect
                model: dataObjectData.windows
                currentIndex: dataObjectData.window
                onCurrentIndexChanged: dataObjectData.window = currentIndex
                ToolTip.visible: hovered
                ToolTip.text: qsTr("window function")
                width: elementWidth
                height: controlHeight
            }

            DropDown {
                id: inputFilterSelect
                model: dataObjectData.inputFilters
                currentIndex: dataObjectData.inputFilter
                onCurrentIndexChanged: dataObjectData.inputFilter = currentIndex
                ToolTip.visible: hovered
                ToolTip.text: qsTr("apply filter on M input")
                width: elementWidth
                height: controlHeight
            }

            DropDown {
                id: measurementChannel
                enabled: isLocal
                currentIndex: dataObjectData.dataChanel
                onCurrentIndexChanged: dataObjectData.dataChanel = currentIndex
                displayText: "M: " + currentText
                ToolTip.visible: hovered
                ToolTip.text: qsTr("measurement chanel number")
                width: elementWidth
                height: controlHeight
            }

            DropDown {
                id: referenceChannel
                enabled: isLocal
                currentIndex: dataObjectData.referenceChanel
                onCurrentIndexChanged: dataObjectData.referenceChanel = currentIndex
                displayText: "R: " + currentText
                ToolTip.visible: hovered
                ToolTip.text: qsTr("reference chanel number")
                width: elementWidth
                height: controlHeight
            }

            DropDown {
                id: deviceSelect
                enabled: isLocal
                width: Math.max(240, Math.min(360, measurementProperties.width * 0.32))
                height: controlHeight
                model: DeviceModel {
                    id: deviceModel
                    scope: DeviceModel.InputOnly
                }
                textRole: "name"
                valueRole: "id"
                currentIndex: { model.indexOf(dataObjectData.deviceId) }
                ToolTip.visible: hovered
                ToolTip.text: qsTr("audio input device")
                onCurrentIndexChanged: {
                    var measurementIndex = measurementChannel.currentIndex;
                    var referenceIndex = referenceChannel.currentIndex;
                    var channelNames = deviceModel.channelNames(deviceSelect.currentIndex);
                    channelNames.push("Loop");
                    dataObjectData.deviceId = model.deviceId(currentIndex);
                    measurementChannel.model = channelNames;
                    referenceChannel.model   = channelNames;

                    measurementChannel.currentIndex = measurementIndex < channelNames.length + 1 ? measurementIndex : -1;
                    referenceChannel.currentIndex = referenceIndex < channelNames.length + 1 ? referenceIndex : -1;
                }

                Connections {
                    target: deviceModel
                    function onModelReset() {
                        deviceSelect.currentIndex = deviceModel.indexOf(dataObjectData.deviceId);
                        var measurementIndex = measurementChannel.currentIndex;
                        var referenceIndex = referenceChannel.currentIndex;
                        var channelNames = deviceModel.channelNames(deviceSelect.currentIndex);
                        channelNames.push("Loop");

                        measurementChannel.model = channelNames;
                        referenceChannel.model   = channelNames;

                        measurementChannel.currentIndex = measurementIndex < channelNames.length + 1 ? measurementIndex : -1;
                        referenceChannel.currentIndex = referenceIndex < channelNames.length + 1 ? referenceIndex : -1;
                    }
                }
            }

            Design.Button {
                text: qsTr("Store");
                width: 86
                height: controlHeight
                onClicked: measurementProperties.store()
                ToolTip.visible: hovered
                ToolTip.text: qsTr("store current measurement")
                implicitWidth: 75
            }

            Shortcut {
                sequence: "Ctrl+C"
                onActivated: measurementProperties.store()
            }

            Shortcut {
                sequence: "Ctrl+9"
                onActivated: {
                    delaySpin.value = dataObjectData.estimated;
                }
            }
            }
        }
    }

    function alpha(color, opacity) {
        return Qt.rgba(color.r, color.g, color.b, opacity)
    }

    function store() {
        var stored = dataObjectData.store();
        if (stored) {
            stored.data.active = true;
            sourceList.appendItem(stored, true);
        }
    }
}
