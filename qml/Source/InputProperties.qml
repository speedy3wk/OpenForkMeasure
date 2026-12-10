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
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Dialogs

import OpenForkMeasure
import OpenForkMeasure.Elements
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Checks as Checks
import OpenForkMeasure.Menu as Menu

Item {
    id: inputProperties

    property var dataObject
    // Serves both InputSource and remote::InputItem, which share no
    // QML base type, so this stays untyped.
    readonly property var dataObjectData: dataObject.data
    readonly property int elementWidth: 132
    readonly property InputSource localInput: inputProperties.dataObjectData as InputSource
    readonly property bool isLocal: inputProperties.localInput !== null
    readonly property string inputGain: localInput?.inputGain ?? ""
    readonly property string changesSinceCalibration: localInput?.changesSinceCalibration ?? ""
    readonly property bool autoShotLocked: isLocal && GeneratorModel.autoShot.lockedSource === String(dataObjectData.uuid)
    readonly property string setupSourceId: String(dataObjectData.uuid).replace(/[{}]/g, "")
    readonly property workerStatus setupWorkerStatus: Worker.status
    readonly property recordings setupWorkerRecordings: Worker.recordings
    readonly property string setupWorkerState: Worker.connectionState
    readonly property bool sourceBusy: setupWorkerState && setupWorkerStatus && setupWorkerRecordings && Worker.sourceMayBeRecording(setupSourceId)

    function applyEstimatedDelay(): void {
        inputProperties.dataObjectData.delay = inputProperties.dataObjectData.estimated;
    }

    function store(): void {
        if (!Sources.storeInOrigin(dataObject))
            Notifier.showError(Sources.traceError);
    }

    Design.ScrollView {
        id: settingsScroll

        anchors.fill: parent
        clip: true
        contentWidth: settingsScroll.availableWidth
        contentHeight: settingsColumn.implicitHeight
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

        ColumnLayout {
            id: settingsColumn

            width: settingsScroll.availableWidth
            spacing: 8

            Design.Label {
                objectName: "autoShotLockBanner"
                Layout.fillWidth: true
                visible: inputProperties.autoShotLocked
                wrapMode: Text.WordWrap
                color: Design.Theme.warning
                text: qsTr("The generator automation is using this input. Its settings are locked until the run ends or is stopped.")
            }

            Design.Label {
                objectName: "recordingLockBanner"
                Layout.fillWidth: true
                visible: inputProperties.sourceBusy
                wrapMode: Text.WordWrap
                color: Design.Theme.warning
                text: qsTr("This input is being recorded. Device, channel, input filter, level response and calibration are locked until the recording stops.")
            }

            Flow {
                spacing: 8
                Layout.fillWidth: true
                Layout.preferredHeight: childrenRect.height
                enabled: !inputProperties.autoShotLocked && !calibrationAssistant.busy

                DropDown {
                    objectName: "inputLevelResponse"
                    enabled: !inputProperties.sourceBusy
                    width: inputProperties.elementWidth * 2 + 8
                    model: [qsTr("Moving average"), qsTr("Fast / Slow: exponential")]
                    currentIndex: inputProperties.dataObjectData.levelResponse
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("Moving average: all samples within the last 125 ms (Fast) or 1 s (Slow) have equal weight. Exponential Fast/Slow: older samples contribute progressively less, with time constants of 125 ms or 1 s; Leq uses sample energy. FFT windowing and averaging are unchanged. Switching resets level history.")

                    onActivated: inputProperties.dataObjectData.levelResponse = currentIndex
                }

                DropDown {
                    id: averageType

                    width: inputProperties.elementWidth
                    model: ["off", "LPF", "FIFO"]
                    currentIndex: inputProperties.dataObjectData.averageType
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("average type")

                    onActivated: function (index: int) {
                        inputProperties.dataObjectData.averageType = index;
                    }
                }

                Design.SpinBox {
                    objectName: "inputAverageCount"
                    width: inputProperties.elementWidth
                    value: inputProperties.dataObjectData.average
                    from: 1
                    to: 100
                    editable: true
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("average count")
                    visible: inputProperties.dataObjectData.averageType === InputOptions.FIFO

                    onValueModified: inputProperties.dataObjectData.average = value
                }

                DropDown {
                    objectName: "inputLowPassFrequency"
                    width: inputProperties.elementWidth
                    model: ["0.25Hz", "0.5Hz", "1Hz"]
                    currentIndex: inputProperties.dataObjectData.filtersFrequency
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("LPF frequency")
                    visible: inputProperties.dataObjectData.averageType === InputOptions.LPF

                    onActivated: function (index: int) {
                        inputProperties.dataObjectData.filtersFrequency = index;
                    }
                }

                Rectangle {
                    objectName: "inputAverageOffPlaceholder"
                    width: inputProperties.elementWidth
                    height: averageType.height
                    color: "transparent"
                    visible: inputProperties.dataObjectData.averageType === InputOptions.Off
                }

                Design.Button {
                    id: polarityButton

                    compact: true
                    text: "Ø"
                    checkable: true
                    checked: inputProperties.dataObjectData.polarity
                    width: 48
                    padding: 0
                    flat: true
                    font.pointSize: Design.Theme.fontSizeTitle
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("inverse polarity at measurement chanel")

                    background: Rectangle {
                        radius: Design.Theme.radiusSmall
                        color: polarityButton.checked ? Color.transparent(Design.Theme.accent, 0.22) : polarityButton.hovered ? Color.transparent(Design.Theme.accent, 0.10) : Color.transparent(Design.Theme.foreground, 0.06)
                    }

                    onToggled: inputProperties.dataObjectData.polarity = checked
                }

                Design.Button {
                    id: resetAverageButton

                    compact: true
                    font.family: Design.Theme.iconFontFamily
                    text: "\ue808"
                    width: 48
                    padding: 0
                    flat: true
                    font.pointSize: Design.Theme.fontSizeHeading
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("reset buffers")

                    background: Rectangle {
                        radius: Design.Theme.radiusSmall
                        color: resetAverageButton.hovered ? Color.transparent(Design.Theme.accent, 0.10) : Color.transparent(Design.Theme.foreground, 0.06)
                    }

                    onClicked: inputProperties.dataObjectData.resetAverage()
                }

                ColorPicker {
                    compact: true
                    color: inputProperties.dataObjectData.color
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("series color")

                    onColorEdited: function (selectedColor: color) {
                        inputProperties.dataObjectData.color = selectedColor;
                    }
                }

                NameField {
                    target: inputProperties.dataObject
                    width: 150
                }

                Row {
                    spacing: 4

                    Design.SpinBox {
                        id: delaySpin

                        objectName: "inputDelay"
                        width: 112
                        value: inputProperties.dataObjectData.delay
                        from: -96000
                        to: 96000
                        editable: true
                        spacing: 0
                        leftPadding: 10
                        rightPadding: 10
                        down.indicator.visible: false
                        up.indicator.visible: false
                        textFromValue: function (value: int, locale: var): string {
                            return Number(1000 * value / inputProperties.dataObjectData.sampleRate).toLocaleString(locale, 'f', 2) + "ms";
                        }
                        valueFromText: function (text: string, locale: var): int {
                            return Number.fromLocaleString(locale, text.replace("ms", "")) * inputProperties.dataObjectData.sampleRate / 1000;
                        }
                        Design.ToolTip.visible: hovered
                        Design.ToolTip.text: qsTr("estimated delay delta: <b>%L1ms</b>").arg(Number(1000 * inputProperties.dataObjectData.estimatedDelta / inputProperties.dataObjectData.sampleRate).toLocaleString(delaySpin.locale, 'f', 2))

                        onValueModified: inputProperties.dataObjectData.delay = delaySpin.value
                    }

                    Design.Button {
                        id: resetDelayButton

                        compact: true
                        objectName: "resetInputDelay"
                        font.family: Design.Theme.iconFontFamily
                        text: "\ue808"
                        width: 36
                        padding: 0
                        flat: true
                        font.pointSize: Design.Theme.fontSizeHeading
                        Accessible.name: qsTr("Reset delay to zero")
                        Design.ToolTip.visible: hovered
                        Design.ToolTip.text: Accessible.name

                        background: Rectangle {
                            radius: Design.Theme.radiusSmall
                            color: resetDelayButton.hovered ? Color.transparent(Design.Theme.accent, 0.10) : Color.transparent(Design.Theme.foreground, 0.06)
                        }

                        onClicked: inputProperties.dataObjectData.delay = 0
                    }
                }

                Design.Button {
                    id: applyDelayButton

                    compact: true
                    objectName: "applyEstimatedInputDelay"
                    text: qsTr("%L1 ms").arg(Number(1000 * inputProperties.dataObjectData.estimated / inputProperties.dataObjectData.sampleRate).toLocaleString(applyDelayButton.locale, 'f', 2))
                    width: 112
                    leftPadding: 8
                    rightPadding: 8
                    font.pointSize: Design.Theme.fontSizeLabel
                    font.capitalization: Font.AllLowercase
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("apply estimated delay")

                    onClicked: inputProperties.applyEstimatedDelay()
                }
            }

            Flow {
                spacing: 8
                Layout.fillWidth: true
                Layout.preferredHeight: childrenRect.height
                enabled: !inputProperties.autoShotLocked && !calibrationAssistant.busy

                DropDown {
                    id: modeSelect

                    objectName: "inputTransformMode"
                    model: inputProperties.dataObjectData.modes
                    currentIndex: inputProperties.dataObjectData.mode
                    displayText: (inputProperties.dataObjectData.mode === InputOptions.LFT ? "LTW" : (modeSelect.width > 120 ? "Power:" : "") + currentText)
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("Transfrom mode")
                    width: inputProperties.elementWidth

                    onActivated: function (index: int) {
                        inputProperties.dataObjectData.mode = index;
                    }
                }

                DropDown {
                    id: windowSelect

                    model: inputProperties.dataObjectData.windows
                    currentIndex: inputProperties.dataObjectData.window
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("window function")
                    width: inputProperties.elementWidth

                    onActivated: function (index: int) {
                        inputProperties.dataObjectData.window = index;
                    }
                }

                DropDown {
                    objectName: "inputInputFilter"
                    enabled: !inputProperties.sourceBusy
                    model: inputProperties.dataObjectData.inputFilters
                    currentIndex: inputProperties.dataObjectData.inputFilter
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("apply filter on M input")
                    width: inputProperties.elementWidth

                    onActivated: function (index: int) {
                        inputProperties.dataObjectData.inputFilter = index;
                    }
                }

                Design.Button {
                    compact: true
                    text: qsTr("Store")
                    width: 86
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("store the current result")
                    implicitWidth: 75

                    onClicked: inputProperties.store()
                }
            }

            Design.Divider {
            }

            Design.SectionHeader {
                text: qsTr("Device and channels")
            }

            Item {
                Layout.fillWidth: true
                implicitHeight: deviceControls.implicitHeight
                enabled: !inputProperties.autoShotLocked && !calibrationAssistant.busy

                Flow {
                    id: deviceControls

                    objectName: "inputDeviceAndChannels"
                    width: settingsScroll.availableWidth
                    spacing: 8

                    DropDown {
                        id: deviceSelect

                        property list<string> channels: []

                        function updateChannelModels(index: int): void {
                            const channelNames = deviceModel.channelNames(index);
                            channelNames.push("Loop");
                            deviceSelect.channels = channelNames;
                        }

                        function bindDeviceIndex(): void {
                            deviceSelect.currentIndex = Qt.binding(function (): int {
                                return inputProperties.localInput ? deviceModel.indexOf(inputProperties.localInput.deviceId) : -1;
                            });
                        }

                        objectName: "inputAudioDevice"
                        enabled: inputProperties.isLocal && !inputProperties.sourceBusy
                        width: Math.min(deviceControls.width, Math.max(240, Math.min(360, inputProperties.width * 0.32)))
                        textRole: "name"
                        valueRole: "id"
                        currentIndex: inputProperties.localInput ? deviceModel.indexOf(inputProperties.localInput.deviceId) : -1
                        Design.ToolTip.visible: hovered
                        Design.ToolTip.text: qsTr("audio input device")

                        model: DeviceModel {
                            id: deviceModel

                            scope: DeviceModel.InputOnly
                        }

                        onActivated: function (index: int): void {
                            inputProperties.localInput.deviceId = deviceModel.deviceId(index);
                            updateChannelModels(index);
                        }
                        onCurrentIndexChanged: updateChannelModels(currentIndex)
                        Component.onCompleted: updateChannelModels(currentIndex)

                        Connections {
                            function onModelReset() {
                                deviceSelect.bindDeviceIndex();
                                deviceSelect.updateChannelModels(deviceSelect.currentIndex);
                            }

                            target: deviceModel
                        }
                    }

                    Design.DoubleSpinBox {
                        objectName: "inputHardwareGain"
                        visible: inputProperties.isLocal && (inputProperties.localInput?.inputGainSettable ?? false)
                        enabled: !inputProperties.sourceBusy
                        width: inputProperties.elementWidth
                        from: inputProperties.localInput ? inputProperties.localInput.inputGainMin : 0
                        to: inputProperties.localInput ? inputProperties.localInput.inputGainMax : 100
                        step: inputProperties.localInput ? inputProperties.localInput.inputGainStep : 0.5
                        decimals: inputProperties.localInput ? inputProperties.localInput.inputGainDecimals : 1
                        units: inputProperties.localInput ? inputProperties.localInput.inputGainUnit : ""
                        value: inputProperties.localInput ? inputProperties.localInput.inputGainValue : 0
                        tooltiptext: qsTr("System input gain")

                        onValueModified: function (newValue: real): void {
                            if (inputProperties.localInput)
                                inputProperties.localInput.inputGainValue = newValue;
                        }
                    }

                    DropDown {
                        objectName: "inputMeasurementChannel"
                        enabled: inputProperties.isLocal && !inputProperties.sourceBusy
                        model: deviceSelect.channels
                        currentIndex: {
                            const channel = inputProperties.dataObjectData.dataChanel;
                            return channel < deviceSelect.channels.length ? channel : -1;
                        }
                        displayText: "M: " + currentText
                        Design.ToolTip.visible: hovered
                        Design.ToolTip.text: qsTr("measurement channel number")
                        width: inputProperties.elementWidth

                        onActivated: function (index: int): void {
                            inputProperties.dataObjectData.dataChanel = index;
                        }
                    }

                    DropDown {
                        objectName: "inputReferenceChannel"
                        enabled: inputProperties.isLocal
                        model: deviceSelect.channels
                        currentIndex: {
                            const channel = inputProperties.dataObjectData.referenceChanel;
                            return channel < deviceSelect.channels.length ? channel : -1;
                        }
                        displayText: "R: " + currentText
                        Design.ToolTip.visible: hovered
                        Design.ToolTip.text: qsTr("reference channel number")
                        width: inputProperties.elementWidth

                        onActivated: function (index: int): void {
                            inputProperties.dataObjectData.referenceChanel = index;
                        }
                    }

                    Design.Label {
                        width: deviceControls.width
                        wrapMode: Text.WordWrap
                        visible: inputProperties.isLocal && deviceSelect.currentIndex >= 0 && deviceModel.inputMayBeProcessed(deviceSelect.currentIndex)
                        color: Design.Theme.warning
                        text: qsTr("Unprocessed microphone capture is unavailable. Android may apply automatic gain or filtering, so measured levels may be affected.")
                    }
                }
            }

            Menu.ActionShortcut {
                actionId: "analysis.storeCurrent"
                enabled: inputProperties.visible

                onActivated: inputProperties.store()
            }

            Menu.ActionShortcut {
                actionId: "analysis.applyDelay"
                enabled: inputProperties.visible && !inputProperties.autoShotLocked && !calibrationAssistant.busy

                onActivated: inputProperties.applyEstimatedDelay()
            }

            Item {
                id: calibrationSettings

                objectName: "analysisCalibrationSettings"
                Layout.fillWidth: true
                implicitHeight: calibrationRows.implicitHeight
                enabled: !inputProperties.autoShotLocked && !calibrationAssistant.busy

                ColumnLayout {
                    id: calibrationRows

                    width: calibrationSettings.width
                    spacing: Design.Theme.spacingSmall

                    Design.Divider {
                    }

                    Design.SectionHeader {
                        text: qsTr("Calibration")
                    }

                    CalibrationRow {
                        label: qsTr("Microphone response file")
                        value: qsTr("Frequency response, not absolute SPL")

                        Design.CheckBox {
                            objectName: "microphoneResponseEnabled"
                            text: qsTr("Apply")
                            enabled: (inputProperties.localInput?.calibrationLoaded ?? false) && !inputProperties.sourceBusy
                            checked: inputProperties.localInput?.calibration ?? false
                            Accessible.name: qsTr("Apply microphone frequency-response file")

                            onToggled: inputProperties.localInput.calibration = checked
                        }

                        Design.Button {
                            compact: true
                            objectName: "loadMicrophoneResponse"
                            text: qsTr("Load…")
                            enabled: inputProperties.isLocal && !inputProperties.sourceBusy
                            Accessible.name: qsTr("Load microphone frequency-response file")

                            onClicked: openCalibrationFileDialog.open()
                        }
                    }

                    CalibrationRow {
                        label: qsTr("SPL calibration")
                        value: qsTr("Align with a calibrator or edit gain")

                        Item {
                            id: calibrationControls

                            Layout.preferredWidth: implicitWidth
                            Layout.preferredHeight: implicitHeight
                            implicitWidth: Math.min(calibrationSettings.width, quick94.implicitWidth + quick114.implicitWidth + gainSpinBox.implicitWidth + guidedCalibration.implicitWidth + 3 * controlFlow.spacing)
                            implicitHeight: controlFlow.implicitHeight

                            Flow {
                                id: controlFlow

                                width: calibrationControls.width
                                spacing: 8

                                Design.Button {
                                    id: quick94

                                    compact: true
                                    objectName: "quickCalibration94"
                                    text: qsTr("94 dB")
                                    enabled: inputProperties.isLocal && inputProperties.dataObjectData.active && !inputProperties.sourceBusy
                                    Design.ToolTip.visible: hovered
                                    Design.ToolTip.text: qsTr("Quick SPL alignment: fit and switch on the 94 dB calibrator, wait for a settled signal, then apply. Uses unweighted raw input; no stability check or recording evidence.")
                                    Accessible.name: qsTr("Quick SPL calibration to 94 dB")

                                    onClicked: inputProperties.dataObjectData.applyAutoGain(94 - 140)
                                }

                                Design.Button {
                                    id: quick114

                                    compact: true
                                    objectName: "quickCalibration114"
                                    text: qsTr("114 dB")
                                    enabled: inputProperties.isLocal && inputProperties.dataObjectData.active && !inputProperties.sourceBusy
                                    Design.ToolTip.visible: hovered
                                    Design.ToolTip.text: qsTr("Quick SPL alignment: fit and switch on the 114 dB calibrator, wait for a settled signal, then apply. Uses unweighted raw input; no stability check or recording evidence.")
                                    Accessible.name: qsTr("Quick SPL calibration to 114 dB")

                                    onClicked: inputProperties.dataObjectData.applyAutoGain(114 - 140)
                                }

                                Design.DoubleSpinBox {
                                    id: gainSpinBox

                                    objectName: "splCalibrationGain"
                                    enabled: !inputProperties.sourceBusy
                                    width: 132
                                    implicitWidth: 132
                                    value: inputProperties.dataObjectData.gain
                                    from: -90
                                    to: 90
                                    decimals: 1
                                    units: " dB"
                                    tooltiptext: qsTr("SPL calibration gain of the input. Affects absolute levels and transfer magnitude; not microphone frequency response or reference offset.")
                                    Accessible.name: qsTr("SPL calibration gain in dB")

                                    onValueModified: function (newValue: real) {
                                        if (Math.abs(newValue - inputProperties.dataObjectData.gain) > 0.0001)
                                            inputProperties.dataObjectData.gain = newValue;
                                    }
                                }

                                Design.Button {
                                    id: guidedCalibration

                                    compact: true
                                    objectName: "guidedSourceCalibration"
                                    text: qsTr("Guided…")
                                    enabled: inputProperties.isLocal
                                    Design.ToolTip.visible: hovered
                                    Design.ToolTip.text: qsTr("Measure the calibrator level and stability and apply the gain correction.")
                                    Accessible.name: qsTr("Open guided source SPL calibration")

                                    onClicked: calibrationAssistant.openForSource(inputProperties.setupSourceId, inputProperties.dataObjectData.name)
                                }
                            }
                        }
                    }

                    CalibrationRow {
                        visible: inputProperties.inputGain.length > 0
                        label: qsTr("Input volume (system)")
                        value: inputProperties.inputGain
                        valueObjectName: "sourceInputGain"
                    }

                    Design.Label {
                        objectName: "sourceChangedSinceCalibration"
                        Layout.fillWidth: true
                        Layout.bottomMargin: 6
                        visible: inputProperties.changesSinceCalibration.length > 0
                        text: qsTr("Changed since calibration: %1").arg(inputProperties.changesSinceCalibration)
                        color: Design.Theme.warning
                        wrapMode: Text.WordWrap
                    }

                    CalibrationRow {
                        label: qsTr("Reference channel offset")
                        value: qsTr("Reference input only, not SPL calibration")

                        Design.DoubleSpinBox {
                            id: referenceOffsetSpinBox

                            objectName: "referenceChannelOffset"
                            enabled: !inputProperties.sourceBusy
                            implicitWidth: 132
                            value: inputProperties.dataObjectData.offset
                            from: -90
                            to: 90
                            decimals: 1
                            units: " dB"
                            tooltiptext: qsTr("Level offset of the reference input. Changes the transfer ratio; does not calibrate microphone SPL or correct the microphone location.")
                            Accessible.name: qsTr("Reference channel offset in dB")

                            onValueModified: function (newValue: real) {
                                inputProperties.dataObjectData.offset = newValue;
                            }
                        }
                    }
                }
            }

            Design.Label {
                objectName: "analysisCalibrationError"
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                visible: text.length > 0
                color: Design.Theme.danger
                text: inputProperties.localInput?.configurationError || gainSpinBox.inputError || referenceOffsetSpinBox.inputError
            }
        }
    }

    FileDialog {
        id: openCalibrationFileDialog

        fileMode: FileDialog.OpenFile
        title: qsTr("Choose microphone frequency-response file")
        currentFolder: StandardPaths.standardLocations(StandardPaths.HomeLocation)[0]

        onAccepted: {
            if (inputProperties.localInput)
                inputProperties.localInput.calibration = inputProperties.localInput.loadCalibrationFile(openCalibrationFileDialog.selectedFile);
        }
    }

    Design.Popup {
        id: sourceCalibrationSheet

        objectName: "analysisCalibrationSheet"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent.width - 32, 620)
        height: calibrationAssistant.implicitHeight
        modal: true
        focus: true
        padding: 0
        closePolicy: Popup.NoAutoClose
        background: null

        Overlay.modal: Rectangle {
            color: Design.Theme.scrim
        }
        contentItem: Checks.CapturedCheck {
            id: calibrationAssistant

            sourceLocked: inputProperties.autoShotLocked
            maximumHeight: Math.max(0, sourceCalibrationSheet.parent.height - 32)

            // Analysis always works on the local host.
            backend: LocalHost

            onOpened: sourceCalibrationSheet.open()
            onClosed: sourceCalibrationSheet.close()
        }
    }

    component CalibrationRow: Design.SettingRow {
        Layout.maximumWidth: 640
    }
}
