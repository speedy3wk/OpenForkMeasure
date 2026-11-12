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
import OpenForkMeasure.Design as Design

import OpenForkMeasure.Elements
import OpenForkMeasure

Item {
    id: meterProperties
    property var dataObject
    readonly property int wideWidth: 220
    readonly property int middleWidth: 160
    readonly property int narrowWidth: 120
    readonly property int controlHeight: 44
    readonly property string meterType: dataObject.meter.type
    readonly property bool usesSource: meterType !== "Time"
    readonly property bool usesScale: meterType === "RMS" || meterType === "Peak"
    readonly property bool usesWeighting: ["RMS", "Peak", "Crest", "Leq", "Leq Raster"].includes(meterType)
    readonly property bool usesTime: ["RMS", "Peak", "Crest", "Leq"].includes(meterType)
    readonly property bool usesThreshold: usesWeighting
    readonly property bool usesPeakHold: ["RMS", "Peak", "Crest", "Leq", "Gain"].includes(meterType)
    readonly property bool needsReference: meterType === "Gain" || meterType === "THD+N"

    ScrollView {
        id: meterScroll
        anchors.fill: parent
        clip: true
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

        ColumnLayout {
            width: meterScroll.availableWidth
            spacing: 8

        Flow {
            Layout.fillWidth: true
            Layout.preferredHeight: childrenRect.height
            spacing: 8

            TitledCombo {
                tooltip: qsTr("show only this source")
                visible: meterProperties.usesSource
                model: SourceModel {
                    unrollGroups: true
                    list: Sources
                }
                width: meterProperties.wideWidth
                height: meterProperties.controlHeight
                currentIndex: {
                    model.indexOf(meterProperties.dataObject.meter.source)
                }
                textRole: "title"
                valueRole: "source"
                onCurrentIndexChanged: {
                    meterProperties.dataObject.meter.source = model.get(currentIndex);
                }
            }

            DropDown {
                width: meterProperties.middleWidth
                height: meterProperties.controlHeight

                model: meterProperties.dataObject.meter.availableTypes
                currentIndex: model.indexOf(meterProperties.dataObject.meter.type)

                onCurrentValueChanged: meterProperties.dataObject.meter.type = currentValue

                ToolTip.visible: hovered
                ToolTip.text: qsTr("RMS: time-weighted level (e.g. C + Fast = LCF). Peak: sample peak within the Fast/Slow window, not peak hold. Leq: rolling energy average over the selected duration. Leq Raster: energy average in the current clock-aligned half-hour, with forecast and budget indication.")
            }

            TitledCombo {
                id: type
                width: meterProperties.narrowWidth
                height: meterProperties.controlHeight
                model: ["dBFs", "SPL"]
                currentIndex: meterProperties.dataObject.meter.mode
                onCurrentIndexChanged: {
                    meterProperties.dataObject.meter.mode = currentIndex;
                }
                visible: meterProperties.usesScale

                ToolTip.visible: hovered
                ToolTip.text: qsTr("scale")
            }

            DropDown {
                width: meterProperties.narrowWidth
                height: meterProperties.controlHeight
                model: meterProperties.dataObject.meter.availableCurves
                currentIndex: model.indexOf(meterProperties.dataObject.meter.curve)
                onCurrentValueChanged: meterProperties.dataObject.meter.curve = currentValue

                visible: meterProperties.usesWeighting

                ToolTip.visible: hovered
                ToolTip.text: qsTr("weighting")
            }

            DropDown {
                width: meterProperties.narrowWidth
                height: meterProperties.controlHeight

                model: meterProperties.dataObject.meter.availableTimes
                currentIndex: model.indexOf(meterProperties.dataObject.meter.time)
                onCurrentValueChanged: currentValue ? meterProperties.dataObject.meter.time = currentValue : {}

                visible: meterProperties.usesTime

                ToolTip.visible: hovered
                ToolTip.text: qsTr("integration time")
            }

            FloatSpinBox {
                id:threshold
                min: -150
                max: 150
                step: 1.0
                value: meterProperties.dataObject.meter.threshold
                tooltiptext: qsTr("warning threshold")
                onValueChanged: meterProperties.dataObject.meter.threshold = value
                width: meterProperties.wideWidth
                height: meterProperties.controlHeight
                units: "dB"
                visible: meterProperties.usesThreshold

                Connections {
                    target: meterProperties.dataObject.meter
                    function onThresholdChanged() {
                        threshold.value = meterProperties.dataObject.meter.threshold;
                    }
                }
            }
        }

        Flow {
            Layout.fillWidth: true
            Layout.preferredHeight: childrenRect.height
            spacing: 8

            DropDown {
                objectName: "numericMeterRows"
                width: meterProperties.narrowWidth
                height: meterProperties.controlHeight
                model: [1, 2, 3]
                currentIndex: meterProperties.dataObject.grid.model.rows - 1
                onCurrentIndexChanged: {
                    meterProperties.dataObject.grid.model.rows = currentIndex + 1;
                }
                ToolTip.visible: hovered
                ToolTip.text: qsTr("meter rows")
            }

            DropDown {
                objectName: "numericMeterColumns"
                width: meterProperties.narrowWidth
                height: meterProperties.controlHeight
                model: [1, 2, 3, 4, 5, 6, 7, 8, 9, 10]
                currentIndex: meterProperties.dataObject.grid.model.columns - 1
                onCurrentIndexChanged: {
                    meterProperties.dataObject.grid.model.columns = currentIndex + 1;
                }

                ToolTip.visible: hovered
                ToolTip.text: qsTr("meter columns")
            }

            Design.Button {
                text: qsTr("Peak hold")
                width: 110
                height: meterProperties.controlHeight
                checkable: true
                checked: meterProperties.dataObject.meter.peakHold
                onCheckedChanged: meterProperties.dataObject.meter.peakHold = checked

                ToolTip.visible: hovered
                ToolTip.text: qsTr("Hold the highest displayed value until reset; independent of the selected meter type.")
                visible: meterProperties.usesPeakHold
            }

            Design.Button {
                text: "reset"
                width: 80
                height: meterProperties.controlHeight
                onClicked: meterProperties.dataObject.meter.reset()

                ToolTip.visible: hovered
                ToolTip.text: qsTr("reset peak")
                visible: meterProperties.usesPeakHold
            }
        }

        Label {
            Layout.fillWidth: true
            visible: meterProperties.needsReference
            wrapMode: Text.WordWrap
            font.pixelSize: 12
            opacity: 0.7
            text: meterProperties.meterType === "THD+N" ?
                      qsTr("THD+N compares the notch-filtered measurement with its reference channel: requires a reference input and the 1 kHz notch filter on the measurement; otherwise the value is unavailable or meaningless.") :
                      qsTr("Gain is measurement level minus reference level (Z, Slow): requires a reference input, otherwise the value is unavailable.")
        }
        }
    }
}
