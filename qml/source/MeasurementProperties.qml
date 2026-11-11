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
import "../Measurement" as MeasureUI
import "../menu" as Menu

Item {
    id: measurementProperties
    property var dataObject
    readonly property var workspaceBackend: measurementWorkspace
    property var dataObjectData : dataObject.data
    readonly property int elementWidth: 132
    readonly property int controlHeight: 44
    readonly property bool isLocal : dataObjectData.objectName === "Measurement"
    readonly property bool autoShotLocked: isLocal && typeof generatorModel !== "undefined" && generatorModel !== null &&
        generatorModel.autoShot.lockedSource === String(dataObjectData.uuid)
    readonly property string setupSourceId: String(dataObjectData.uuid).replace(/[{}]/g, "")
    readonly property var setupWorkerStatus: measurementWorker.status
    readonly property var setupWorkerRecordings: measurementWorker.recordings
    readonly property string setupWorkerState: measurementWorker.connectionState
    readonly property bool sourceBusy: setupWorkerState && setupWorkerStatus && setupWorkerRecordings &&
        measurementWorker.sourceMayBeRecording(setupSourceId)

    ScrollView {
        id: settingsScroll
        anchors.fill: parent
        clip: true
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

        ColumnLayout {
            width: settingsScroll.availableWidth
            spacing: 8

            Design.Label {
                objectName: "autoShotLockBanner"
                Layout.fillWidth: true
                visible: measurementProperties.autoShotLocked
                wrapMode: Text.WordWrap
                color: Design.Theme.warning
                text: qsTr("The generator automation is using this measurement. Its settings are locked until the run ends or is stopped.")
            }

            Flow {
                spacing: 8
                Layout.fillWidth: true
                Layout.preferredHeight: childrenRect.height
                enabled: !measurementProperties.autoShotLocked && !calibrationAssistant.busy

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

            ColorPicker {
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
                target: dataObject
                width: 150
                height: controlHeight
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
                enabled: !measurementProperties.autoShotLocked && !calibrationAssistant.busy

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

            Design.Label {
                width: Math.max(240, measurementProperties.width - 24)
                wrapMode: Text.WordWrap
                visible: isLocal && deviceSelect.currentIndex >= 0 &&
                         deviceModel.inputMayBeProcessed(deviceSelect.currentIndex)
                color: Design.Theme.warning
                text: qsTr("Unprocessed microphone capture is unavailable. Android may apply automatic gain or filtering, so measured levels may be affected.")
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

            Menu.ActionShortcut {
                actionId: "analysis.storeCurrent"
                enabled: !applicationWindow.measurementMode
                onActivated: measurementProperties.store()
            }

            Menu.ActionShortcut {
                actionId: "analysis.applyDelay"
                enabled: !applicationWindow.measurementMode && !measurementProperties.autoShotLocked && !calibrationAssistant.busy
                onActivated: {
                    delaySpin.value = dataObjectData.estimated;
                }
            }
            }

            Design.Card {
                id: calibrationSettings
                objectName: "analysisCalibrationSettings"
                enabled: !measurementProperties.autoShotLocked && !calibrationAssistant.busy
                Design.SettingRow {
                    label: qsTr("Microphone response file")
                    value: qsTr("Frequency response, not absolute SPL")
                    Design.CheckBox {
                        objectName: "microphoneResponseEnabled"
                        text: qsTr("Apply")
                        enabled: measurementProperties.isLocal && dataObjectData.calibrationLoaded &&
                            !measurementProperties.sourceBusy
                        checked: measurementProperties.isLocal && dataObjectData.calibration
                        onClicked: dataObjectData.calibration = checked
                        Accessible.name: qsTr("Apply microphone frequency-response file")
                    }
                    Design.Button {
                        objectName: "loadMicrophoneResponse"
                        text: qsTr("Load…")
                        enabled: measurementProperties.isLocal && !measurementProperties.sourceBusy
                        onClicked: openCalibrationFileDialog.open()
                        Accessible.name: qsTr("Load microphone frequency-response file")
                    }
                }
                Design.Divider {}
                Design.SettingRow {
                    label: qsTr("SPL calibration")
                    value: qsTr("Align with a calibrator or edit gain")
                    Item {
                        id: calibrationControls
                        Layout.preferredWidth: implicitWidth
                        Layout.preferredHeight: implicitHeight
                        implicitWidth: Math.min(Math.max(0, settingsScroll.availableWidth -
                            2 * calibrationSettings.horizontalPadding),
                            quick94.implicitWidth + quick114.implicitWidth + gainSpinBox.implicitWidth +
                            guidedCalibration.implicitWidth + 3 * controlFlow.spacing)
                        implicitHeight: controlFlow.implicitHeight
                        Flow {
                            id: controlFlow
                            width: calibrationControls.width
                            spacing: 8
                            Design.Button {
                                id: quick94
                                objectName: "quickCalibration94"
                                height: controlHeight
                                text: qsTr("94 dB")
                                enabled: measurementProperties.isLocal && dataObjectData.active && !measurementProperties.sourceBusy
                                onClicked: dataObjectData.applyAutoGain(94 - 140)
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("Quick SPL alignment: fit and switch on the 94 dB calibrator, wait for a settled signal, then apply. Uses unweighted raw input; no stability check or recording evidence.")
                                Accessible.name: qsTr("Quick SPL calibration to 94 dB")
                            }
                            Design.Button {
                                id: quick114
                                objectName: "quickCalibration114"
                                height: controlHeight
                                text: qsTr("114 dB")
                                enabled: measurementProperties.isLocal && dataObjectData.active && !measurementProperties.sourceBusy
                                onClicked: dataObjectData.applyAutoGain(114 - 140)
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("Quick SPL alignment: fit and switch on the 114 dB calibrator, wait for a settled signal, then apply. Uses unweighted raw input; no stability check or recording evidence.")
                                Accessible.name: qsTr("Quick SPL calibration to 114 dB")
                            }
                            FloatSpinBox {
                                id: gainSpinBox
                                objectName: "splCalibrationGain"
                                enabled: !measurementProperties.sourceBusy
                                width: 132
                                implicitWidth: 132
                                height: controlHeight
                                value: dataObjectData.gain
                                from: -90
                                to: 90
                                decimals: 1
                                units: " dB"
                                onValueChanged: {
                                    if (Math.abs(value - dataObjectData.gain) > 0.0001) {
                                        dataObjectData.gain = value
                                        if (Math.abs(value - dataObjectData.gain) > 0.0001)
                                            value = dataObjectData.gain
                                    }
                                }
                                tooltiptext: qsTr("SPL calibration gain of the measurement input. Affects absolute levels and transfer magnitude; not microphone frequency response or reference offset.")
                                Accessible.name: qsTr("SPL calibration gain in dB")
                            }
                            Design.Button {
                                id: guidedCalibration
                                objectName: "guidedSourceCalibration"
                                height: controlHeight
                                text: qsTr("Guided…")
                                enabled: measurementProperties.isLocal
                                onClicked: calibrationAssistant.openForSource(measurementProperties.setupSourceId, dataObjectData.name)
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("Measure the calibrator level and stability, apply the gain correction and verify again. No measurement preparation required.")
                                Accessible.name: qsTr("Open guided source SPL calibration")
                            }
                        }
                    }
                }
                Design.Divider {}
                Design.SettingRow {
                    label: qsTr("Reference channel offset")
                    value: qsTr("Reference input only, not SPL calibration")
                    FloatSpinBox {
                        id: referenceOffsetSpinBox
                        objectName: "referenceChannelOffset"
                        enabled: !measurementProperties.sourceBusy
                        implicitWidth: 132
                        Layout.preferredHeight: controlHeight
                        value: dataObjectData.offset
                        from: -90
                        to: 90
                        decimals: 1
                        units: " dB"
                        onValueChanged: dataObjectData.offset = value
                        tooltiptext: qsTr("Level offset of the reference input. Changes the transfer ratio; does not calibrate microphone SPL or correct the microphone location.")
                        Accessible.name: qsTr("Reference channel offset in dB")
                    }
                }
            }
            Design.Label {
                objectName: "analysisCalibrationError"
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                visible: text.length > 0
                color: Design.Theme.danger
                text: dataObjectData.configurationError || gainSpinBox.inputError || referenceOffsetSpinBox.inputError
            }
        }
    }

    Connections {
        target: dataObjectData
        function onGainChanged() { gainSpinBox.value = dataObjectData.gain }
        function onOffsetChanged() { referenceOffsetSpinBox.value = dataObjectData.offset }
    }

    FileDialog {
        id: openCalibrationFileDialog
        fileMode: FileDialog.OpenFile
        title: qsTr("Choose microphone frequency-response file")
        currentFolder: applicationWindow.homeFolder
        onAccepted: dataObjectData.calibration = dataObjectData.loadCalibrationFile(selectedFile)
    }

    Dialog {
        id: sourceCalibrationSheet
        objectName: "analysisCalibrationSheet"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent.width - 32, 620)
        height: Math.min(parent.height - 32, calibrationAssistant.implicitHeight)
        modal: true
        padding: 0
        closePolicy: Popup.NoAutoClose
        background: Rectangle { color: "transparent"; radius: 12 }
        Overlay.modal: Rectangle { color: Design.Theme.dark ? "#99000000" : "#55000000" }
        contentItem: MeasureUI.CapturedCheck {
            id: calibrationAssistant
            worker: measurementWorker
            workspaceBackend: measurementProperties.workspaceBackend
            sourceLocked: measurementProperties.autoShotLocked
            maximumHeight: Math.max(160, sourceCalibrationSheet.parent.height - 32)
            onOpened: sourceCalibrationSheet.open()
            onClosed: sourceCalibrationSheet.close()
        }
    }

    function alpha(color, opacity) {
        return Qt.rgba(color.r, color.g, color.b, opacity)
    }

    function store() {
        if (!sourceList.storeInOrigin(dataObject))
            applicationWindow.message.showError(sourceList.traceError);
    }
}
