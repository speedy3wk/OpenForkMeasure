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
import QtQuick
import QtCore
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import QtQuick.Controls.Material

import OpenForkMeasure
import OpenForkMeasure.Elements
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Measurement as MeasureUI
import OpenForkMeasure.Menu as Menu

Item {
    id: measurementProperties
    property var dataObject
    // Serves both Measurement and remote::MeasurementItem, which share no
    // QML base type, so this stays untyped.
    readonly property var dataObjectData: dataObject.data
    readonly property int elementWidth: 132
    readonly property int controlHeight: 44
    readonly property bool isLocal : dataObjectData.objectName === "Measurement"
    readonly property Measurement localMeasurement: measurementProperties.dataObjectData as Measurement
    readonly property string inputGain: localMeasurement?.inputGain ?? ""
    readonly property string changesSinceCalibration: localMeasurement?.changesSinceCalibration ?? ""
    readonly property bool autoShotLocked: isLocal &&
        GeneratorModel.autoShot.lockedSource === String(dataObjectData.uuid)
    readonly property string setupSourceId: String(dataObjectData.uuid).replace(/[{}]/g, "")
    readonly property var setupWorkerStatus: MeasurementWorker.status
    readonly property var setupWorkerRecordings: MeasurementWorker.recordings
    readonly property string setupWorkerState: MeasurementWorker.connectionState
    readonly property bool sourceBusy: setupWorkerState && setupWorkerStatus && setupWorkerRecordings &&
        MeasurementWorker.sourceMayBeRecording(setupSourceId)

    function applyEstimatedDelay(): void {
        measurementProperties.dataObjectData.delay = measurementProperties.dataObjectData.estimated;
    }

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

            Design.Label {
                objectName: "recordingLockBanner"
                Layout.fillWidth: true
                visible: measurementProperties.sourceBusy
                wrapMode: Text.WordWrap
                color: Design.Theme.warning
                text: qsTr("This measurement is being recorded. Device, channel, input filter, level response and calibration are locked until the recording stops.")
            }

            Flow {
                spacing: 8
                Layout.fillWidth: true
                Layout.preferredHeight: childrenRect.height
                enabled: !measurementProperties.autoShotLocked && !calibrationAssistant.busy

            DropDown {
                objectName: "measurementLevelResponse"
                enabled: !measurementProperties.sourceBusy
                width: measurementProperties.elementWidth * 2 + 8
                height: measurementProperties.controlHeight
                model: [qsTr("Moving average"), qsTr("Fast / Slow: exponential")]
                currentIndex: measurementProperties.dataObjectData.levelResponse
                onActivated: measurementProperties.dataObjectData.levelResponse = currentIndex
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Moving average: all samples within the last 125 ms (Fast) or 1 s (Slow) have equal weight. Exponential Fast/Slow: older samples contribute progressively less, with time constants of 125 ms or 1 s; Leq uses sample energy. FFT windowing and averaging are unchanged. Switching resets level history.")
            }

            DropDown {
                id: averageType
                width: measurementProperties.elementWidth
                height: measurementProperties.controlHeight
                model: ["off", "LPF", "FIFO"]
                currentIndex: measurementProperties.dataObjectData.averageType
                ToolTip.visible: hovered
                ToolTip.text: qsTr("average type")
                onActivated: function(index: int) { measurementProperties.dataObjectData.averageType = index; }
            }

            SelectableSpinBox {
                objectName: "measurementAverageCount"
                width: measurementProperties.elementWidth
                height: measurementProperties.controlHeight
                value: measurementProperties.dataObjectData.average
                from: 1
                to: 100
                editable: true
                onValueModified: measurementProperties.dataObjectData.average = value

                ToolTip.visible: hovered
                ToolTip.text: qsTr("average count")

                visible: measurementProperties.dataObjectData.averageType === MeasurementOptions.FIFO;
            }

            DropDown {
                objectName: "measurementLowPassFrequency"
                width: measurementProperties.elementWidth
                height: measurementProperties.controlHeight
                model: [ "0.25Hz", "0.5Hz", "1Hz" ]
                currentIndex: measurementProperties.dataObjectData.filtersFrequency
                onActivated: function(index: int) { measurementProperties.dataObjectData.filtersFrequency = index; }

                ToolTip.visible: hovered
                ToolTip.text: qsTr("LPF frequency")

                visible: measurementProperties.dataObjectData.averageType === MeasurementOptions.LPF;
            }

            Rectangle {
                objectName: "measurementAverageOffPlaceholder"
                width: measurementProperties.elementWidth
                height: measurementProperties.controlHeight
                color: "transparent"
                visible: measurementProperties.dataObjectData.averageType === MeasurementOptions.Off;
            }

            Design.Button {
                id: polarityButton
                text: "Ø"
                checkable: true
                checked: measurementProperties.dataObjectData.polarity
                onCheckedChanged: measurementProperties.dataObjectData.polarity = checked
                width: 48
                height: measurementProperties.controlHeight
                padding: 0
                flat: true
                font.pixelSize: Design.Theme.fontSizeTitle
                background: Rectangle {
                    radius: Design.Theme.radiusSmall
                    color: polarityButton.checked
                           ? measurementProperties.alpha(polarityButton.Material.accentColor, 0.22)
                           : polarityButton.hovered
                             ? measurementProperties.alpha(polarityButton.Material.accentColor, 0.10)
                             : measurementProperties.alpha(polarityButton.Material.foreground, 0.06)
                }

                ToolTip.visible: hovered
                ToolTip.text: qsTr("inverse polarity at measurement chanel")
            }

            Design.Button {
                id: resetAverageButton
                font.family: Design.Theme.iconFontFamily
                text: "\ue808"
                onClicked: measurementProperties.dataObjectData.resetAverage()
                width: 48
                height: measurementProperties.controlHeight
                padding: 0
                flat: true
                font.pixelSize: Design.Theme.fontSizeHeading
                background: Rectangle {
                    radius: Design.Theme.radiusSmall
                    color: resetAverageButton.hovered
                           ? measurementProperties.alpha(resetAverageButton.Material.accentColor, 0.10)
                           : measurementProperties.alpha(resetAverageButton.Material.foreground, 0.06)
                }

                ToolTip.visible: hovered
                ToolTip.text: qsTr("reset buffers")
            }

            ColorPicker {
                width: 32
                height: 32
                color: measurementProperties.dataObjectData.color

                onColorEdited: function(selectedColor: color) { measurementProperties.dataObjectData.color = selectedColor; }
                ToolTip.visible: hovered
                ToolTip.text: qsTr("series color")
            }

            NameField {
                target: measurementProperties.dataObject
                width: 150
                height: measurementProperties.controlHeight
            }

            Row {
                spacing: 4

                SelectableSpinBox {
                    id: delaySpin
                    objectName: "measurementDelay"
                    width: 112
                    height: measurementProperties.controlHeight
                    value: measurementProperties.dataObjectData.delay
                    from: -96000
                    to: 96000
                    editable: true
                    spacing: 0
                    leftPadding: 10
                    rightPadding: 10
                    down.indicator.visible: false
                    up.indicator.visible: false
                    onValueModified: measurementProperties.dataObjectData.delay = delaySpin.value

                    textFromValue: function(value: int, locale: var): string {
                        return Number(1000 * value / measurementProperties.dataObjectData.sampleRate).toLocaleString(locale, 'f', 2) + "ms";
                    }

                    valueFromText: function(text: string, locale: var): int {
                        return Number.fromLocaleString(locale, text.replace("ms", "")) * measurementProperties.dataObjectData.sampleRate / 1000;
                    }

                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("estimated delay delta: <b>%L1ms</b>")
                        .arg(Number(1000 * measurementProperties.dataObjectData.estimatedDelta / measurementProperties.dataObjectData.sampleRate).toLocaleString(delaySpin.locale, 'f', 2));
                }

                Design.Button {
                    id: resetDelayButton
                    objectName: "resetMeasurementDelay"
                    font.family: Design.Theme.iconFontFamily
                    text: "\ue808"
                    onClicked: measurementProperties.dataObjectData.delay = 0
                    width: 36
                    height: measurementProperties.controlHeight
                    padding: 0
                    flat: true
                    font.pixelSize: Design.Theme.fontSizeHeading
                    background: Rectangle {
                        radius: Design.Theme.radiusSmall
                        color: resetDelayButton.hovered
                               ? measurementProperties.alpha(resetDelayButton.Material.accentColor, 0.10)
                               : measurementProperties.alpha(resetDelayButton.Material.foreground, 0.06)
                    }
                    Accessible.name: qsTr("Reset delay to zero")
                    ToolTip.visible: hovered
                    ToolTip.text: Accessible.name
                }
            }

            Design.Button {
                id: applyDelayButton
                objectName: "applyEstimatedMeasurementDelay"
                text: qsTr("%L1 ms")
                    .arg(Number(1000 * measurementProperties.dataObjectData.estimated / measurementProperties.dataObjectData.sampleRate).toLocaleString(applyDelayButton.locale, 'f', 2));
                onClicked: measurementProperties.applyEstimatedDelay()
                width: 112
                height: measurementProperties.controlHeight
                leftPadding: 8
                rightPadding: 8
                font.pixelSize: Design.Theme.fontSizeLabel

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
                objectName: "measurementTransformMode"
                model: measurementProperties.dataObjectData.modes
                currentIndex: measurementProperties.dataObjectData.mode
                displayText: (measurementProperties.dataObjectData.mode === MeasurementOptions.LFT ? "LTW" : (modeSelect.width > 120 ? "Power:" : "") + currentText)
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Transfrom mode")
                onActivated: function(index: int) { measurementProperties.dataObjectData.mode = index; }
                width: measurementProperties.elementWidth
                height: measurementProperties.controlHeight
            }

            DropDown {
                id: windowSelect
                model: measurementProperties.dataObjectData.windows
                currentIndex: measurementProperties.dataObjectData.window
                onActivated: function(index: int) { measurementProperties.dataObjectData.window = index; }
                ToolTip.visible: hovered
                ToolTip.text: qsTr("window function")
                width: measurementProperties.elementWidth
                height: measurementProperties.controlHeight
            }

            DropDown {
                objectName: "measurementInputFilter"
                enabled: !measurementProperties.sourceBusy
                model: measurementProperties.dataObjectData.inputFilters
                currentIndex: measurementProperties.dataObjectData.inputFilter
                onActivated: function(index: int) { measurementProperties.dataObjectData.inputFilter = index; }
                ToolTip.visible: hovered
                ToolTip.text: qsTr("apply filter on M input")
                width: measurementProperties.elementWidth
                height: measurementProperties.controlHeight
            }

            DropDown {
                id: measurementChannel
                enabled: measurementProperties.isLocal && !measurementProperties.sourceBusy
                currentIndex: {
                    const channelCount = model ? model.length : 0;
                    const channel = measurementProperties.dataObjectData.dataChanel;
                    return channel < channelCount ? channel : -1;
                }
                onActivated: function(index: int) { measurementProperties.dataObjectData.dataChanel = index; }
                displayText: "M: " + currentText
                ToolTip.visible: hovered
                ToolTip.text: qsTr("measurement chanel number")
                width: measurementProperties.elementWidth
                height: measurementProperties.controlHeight
            }

            DropDown {
                id: referenceChannel
                enabled: measurementProperties.isLocal
                currentIndex: {
                    const channelCount = model ? model.length : 0;
                    const channel = measurementProperties.dataObjectData.referenceChanel;
                    return channel < channelCount ? channel : -1;
                }
                onActivated: function(index: int) { measurementProperties.dataObjectData.referenceChanel = index; }
                displayText: "R: " + currentText
                ToolTip.visible: hovered
                ToolTip.text: qsTr("reference chanel number")
                width: measurementProperties.elementWidth
                height: measurementProperties.controlHeight
            }

            DropDown {
                id: deviceSelect
                enabled: measurementProperties.isLocal && !measurementProperties.sourceBusy
                width: Math.max(240, Math.min(360, measurementProperties.width * 0.32))
                height: measurementProperties.controlHeight
                model: DeviceModel {
                    id: deviceModel
                    scope: DeviceModel.InputOnly
                }
                textRole: "name"
                valueRole: "id"
                currentIndex: { model.indexOf(measurementProperties.dataObjectData.deviceId) }
                ToolTip.visible: hovered
                ToolTip.text: qsTr("audio input device")
                onActivated: function(index: int) {
                    measurementProperties.dataObjectData.deviceId = deviceModel.deviceId(index);
                    updateChannelModels(index);
                }
                onCurrentIndexChanged: updateChannelModels(currentIndex)

                function updateChannelModels(index: int): void {
                    const channelNames = deviceModel.channelNames(index);
                    channelNames.push("Loop");
                    measurementChannel.model = channelNames;
                    referenceChannel.model = channelNames;
                }

                function bindDeviceIndex(): void {
                    deviceSelect.currentIndex = Qt.binding(function(): int {
                        return deviceModel.indexOf(measurementProperties.dataObjectData.deviceId);
                    });
                }

                Connections {
                    target: deviceModel
                    function onModelReset() {
                        deviceSelect.bindDeviceIndex();
                        deviceSelect.updateChannelModels(deviceSelect.currentIndex);
                    }
                }
            }

            Design.Label {
                width: Math.max(240, measurementProperties.width - 24)
                wrapMode: Text.WordWrap
                visible: measurementProperties.isLocal && deviceSelect.currentIndex >= 0 &&
                         deviceModel.inputMayBeProcessed(deviceSelect.currentIndex)
                color: Design.Theme.warning
                text: qsTr("Unprocessed microphone capture is unavailable. Android may apply automatic gain or filtering, so measured levels may be affected.")
            }

            Design.Button {
                text: qsTr("Store");
                width: 86
                height: measurementProperties.controlHeight
                onClicked: measurementProperties.store()
                ToolTip.visible: hovered
                ToolTip.text: qsTr("store current measurement")
                implicitWidth: 75
            }

            Menu.ActionShortcut {
                actionId: "analysis.storeCurrent"
                enabled: measurementProperties.visible
                onActivated: measurementProperties.store()
            }

            Menu.ActionShortcut {
                actionId: "analysis.applyDelay"
                enabled: measurementProperties.visible && !measurementProperties.autoShotLocked && !calibrationAssistant.busy
                onActivated: measurementProperties.applyEstimatedDelay()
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
                        enabled: measurementProperties.isLocal && measurementProperties.dataObjectData.calibrationLoaded &&
                            !measurementProperties.sourceBusy
                        checked: measurementProperties.isLocal && measurementProperties.dataObjectData.calibration
                        onClicked: measurementProperties.dataObjectData.calibration = checked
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
                                height: measurementProperties.controlHeight
                                text: qsTr("94 dB")
                                enabled: measurementProperties.isLocal && measurementProperties.dataObjectData.active && !measurementProperties.sourceBusy
                                onClicked: measurementProperties.dataObjectData.applyAutoGain(94 - 140)
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("Quick SPL alignment: fit and switch on the 94 dB calibrator, wait for a settled signal, then apply. Uses unweighted raw input; no stability check or recording evidence.")
                                Accessible.name: qsTr("Quick SPL calibration to 94 dB")
                            }
                            Design.Button {
                                id: quick114
                                objectName: "quickCalibration114"
                                height: measurementProperties.controlHeight
                                text: qsTr("114 dB")
                                enabled: measurementProperties.isLocal && measurementProperties.dataObjectData.active && !measurementProperties.sourceBusy
                                onClicked: measurementProperties.dataObjectData.applyAutoGain(114 - 140)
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
                                height: measurementProperties.controlHeight
                                value: measurementProperties.dataObjectData.gain
                                from: -90
                                to: 90
                                decimals: 1
                                units: " dB"
                                onValueModified: function(newValue: real) {
                                    if (Math.abs(newValue - measurementProperties.dataObjectData.gain) > 0.0001)
                                        measurementProperties.dataObjectData.gain = newValue;
                                }
                                tooltiptext: qsTr("SPL calibration gain of the measurement input. Affects absolute levels and transfer magnitude; not microphone frequency response or reference offset.")
                                Accessible.name: qsTr("SPL calibration gain in dB")
                            }
                            Design.Button {
                                id: guidedCalibration
                                objectName: "guidedSourceCalibration"
                                height: measurementProperties.controlHeight
                                text: qsTr("Guided…")
                                enabled: measurementProperties.isLocal
                                onClicked: calibrationAssistant.openForSource(measurementProperties.setupSourceId, measurementProperties.dataObjectData.name)
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("Measure the calibrator level and stability and apply the gain correction.")
                                Accessible.name: qsTr("Open guided source SPL calibration")
                            }
                        }
                    }
                }
                Design.SettingRow {
                    visible: measurementProperties.inputGain.length > 0
                    label: qsTr("Input volume (system)")
                    value: measurementProperties.inputGain
                    valueObjectName: "sourceInputGain"
                }
                Design.Label {
                    objectName: "sourceChangedSinceCalibration"
                    Layout.fillWidth: true
                    Layout.bottomMargin: 6
                    visible: measurementProperties.changesSinceCalibration.length > 0
                    text: qsTr("Changed since calibration: %1").arg(measurementProperties.changesSinceCalibration)
                    color: Design.Theme.warning
                    wrapMode: Text.WordWrap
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
                        Layout.preferredHeight: measurementProperties.controlHeight
                        value: measurementProperties.dataObjectData.offset
                        from: -90
                        to: 90
                        decimals: 1
                        units: " dB"
                        onValueModified: function(newValue: real) { measurementProperties.dataObjectData.offset = newValue; }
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
                text: measurementProperties.dataObjectData.configurationError || gainSpinBox.inputError || referenceOffsetSpinBox.inputError
            }
        }
    }

    FileDialog {
        id: openCalibrationFileDialog
        fileMode: FileDialog.OpenFile
        title: qsTr("Choose microphone frequency-response file")
        currentFolder: StandardPaths.standardLocations(StandardPaths.HomeLocation)[0]
        onAccepted: measurementProperties.dataObjectData.calibration = measurementProperties.dataObjectData.loadCalibrationFile(selectedFile)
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
        background: Rectangle { color: "transparent"; radius: Design.Theme.radiusXLarge }
        Overlay.modal: Rectangle { color: Design.Theme.scrim }
        contentItem: MeasureUI.CapturedCheck {
            id: calibrationAssistant
            // Analysis always works on the local measurement computer.
            backend: WorkspaceProxy {
                localWorkspace: MeasurementWorkspace
                localWorker: MeasurementWorker
            }
            sourceLocked: measurementProperties.autoShotLocked
            maximumHeight: Math.max(160, sourceCalibrationSheet.parent.height - 32)
            onOpened: sourceCalibrationSheet.open()
            onClosed: sourceCalibrationSheet.close()
        }
    }

    function alpha(color: color, opacity: real): color {
        return Qt.rgba(color.r, color.g, color.b, opacity)
    }

    function store() {
        if (!Sources.storeInOrigin(dataObject))
            Notifier.showError(Sources.traceError);
    }
}
