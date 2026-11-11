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

Item {
    id: measurementProperties
    property var dataObject
    property var dataObjectData : dataObject.data
    readonly property int elementWidth: 132
    readonly property int spinboxWidth: 92
    readonly property int controlHeight: 44
    readonly property bool isLocal : dataObjectData.objectName === "Measurement"
    readonly property bool autoShotLocked: isLocal && typeof generatorModel !== "undefined" && generatorModel !== null &&
        generatorModel.autoShot.lockedSource === String(dataObjectData.uuid)
    property bool sourceSetupVisible: false
    property string setupSessionId: ""
    readonly property string setupSourceId: String(dataObjectData.uuid).replace(/[{}]/g, "")
    readonly property var setupSessions: measurementWorkspace.sessions.filter(function(session) {
        return session.state === "preparing" && session.points.some(function(point) {
            return point.snapshot.sourceId === measurementProperties.setupSourceId;
        });
    })
    readonly property var setupSession: setupSessions.find(function(session) { return session.id === setupSessionId; }) || null
    readonly property var setupPoint: setupSession ? setupSession.points.find(function(point) {
        return point.snapshot.sourceId === measurementProperties.setupSourceId;
    }) : null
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
                enabled: !measurementProperties.autoShotLocked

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
                enabled: !measurementProperties.sourceBusy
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
                text: qsTr("Calibration…");
                width: 132
                height: controlHeight
                onClicked: measurementProperties.sourceSetupVisible = !measurementProperties.sourceSetupVisible
                font.capitalization: Font.MixedCase
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Guided microphone calibration and location correction")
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
                enabled: !measurementProperties.autoShotLocked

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

            Shortcut {
                sequence: "Ctrl+C"
                onActivated: measurementProperties.store()
            }

            Shortcut {
                sequence: "Ctrl+9"
                enabled: !measurementProperties.autoShotLocked
                onActivated: {
                    delaySpin.value = dataObjectData.estimated;
                }
            }
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: measurementProperties.isLocal && measurementProperties.sourceSetupVisible
                    spacing: 10
                    Design.Label { text: qsTr("Calibration & location"); font.bold: true; font.pixelSize: 17 }
                    Design.Label {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        text: qsTr("Source settings are shared. Each recording keeps its own calibration and location snapshot.")
                    }
                    Design.Label {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        text: dataObjectData.locationCorrection && dataObjectData.locationCorrection.enabled ?
                            qsTr("Location correction: A %1 / C %2 dB").arg(dataObjectData.locationCorrection.correctionADb)
                                .arg(dataObjectData.locationCorrection.correctionCDb) : qsTr("Location correction off")
                    }
                    Design.CheckBox {
                        text: qsTr("Use measured location correction")
                        visible: dataObjectData.locationCorrection && dataObjectData.locationCorrection.method === "transfer"
                        checked: dataObjectData.locationCorrection && dataObjectData.locationCorrection.enabled === true
                        enabled: !measurementProperties.sourceBusy
                        onClicked: dataObjectData.applyLocationCorrection(Object.assign({}, dataObjectData.locationCorrection, {enabled: checked}))
                    }
                    Design.ComboBox {
                        Layout.fillWidth: true
                        model: measurementProperties.setupSessions
                        textRole: "displayName"
                        currentIndex: measurementProperties.setupSessions.findIndex(function(s) { return s.id === measurementProperties.setupSessionId; })
                        Accessible.name: qsTr("Measurement receiving the guided calibration evidence")
                        onActivated: measurementProperties.setupSessionId = measurementProperties.setupSessions[currentIndex].id
                    }
                    Design.Label {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        visible: !measurementProperties.setupPoint
                        text: qsTr("Select a prepared measurement for this source, or create one in Measurements.")
                    }
                    Design.Button {
                        text: qsTr("Open measurement preparation")
                        visible: !measurementProperties.setupPoint
                        onClicked: {
                            applicationWindow.measurementMode = true;
                            applicationWindow.openMeasurementPreparation();
                        }
                    }
                    Design.Button {
                        text: qsTr("Measure calibration")
                        enabled: !!measurementProperties.setupPoint && !measurementProperties.sourceBusy && !locationInline.busy
                        onClicked: calibrationInline.openFor(measurementProperties.setupPoint)
                    }
                    Design.Button {
                        text: qsTr("Determine location correction")
                        enabled: !!measurementProperties.setupPoint && !measurementProperties.sourceBusy && !calibrationInline.busy
                        onClicked: locationInline.openFor(measurementProperties.setupPoint)
                    }
                    MeasureUI.CapturedCheck {
                        id: calibrationInline
                        Layout.fillWidth: true
                        worker: measurementWorker
                        workspaceBackend: measurementWorkspace
                    }
                    MeasureUI.LocationCheck {
                        id: locationInline
                        Layout.fillWidth: true
                        worker: measurementWorker
                        workspaceBackend: measurementWorkspace
                    }
                    Design.Label {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        color: Design.Theme.danger
                        text: dataObjectData.configurationError || ""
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
