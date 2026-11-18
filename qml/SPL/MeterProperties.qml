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
    readonly property MeterPlot meter: dataObject.meter as MeterPlot
    readonly property int wideWidth: 220
    readonly property int middleWidth: 160
    readonly property int narrowWidth: 120
    readonly property int controlHeight: Design.Theme.controlHeightLarge
    readonly property string meterType: meter?.type ?? ""
    // Measurement views offer catalog metrics and selected level meters; the
    // source and scale are fixed there.
    readonly property bool measurementContext: (meter?.metricOptions.length ?? 0) > 0
    readonly property bool catalogMetric: measurementContext && (meter?.metric ?? "") !== ""
    readonly property bool usesSource: !measurementContext && meterType !== "Time"
    readonly property bool usesScale: !measurementContext && (meterType === "RMS" || meterType === "Peak")
    readonly property bool usesWeighting: !catalogMetric && ["RMS", "Peak", "Crest", "Leq", "Leq Raster"].includes(meterType)
    readonly property bool usesTime: !catalogMetric && ["RMS", "Peak", "Crest", "Leq", "Leq Raster"].includes(meterType)
    readonly property bool usesThreshold: usesWeighting
    readonly property bool usesPeakHold: !catalogMetric && ["RMS", "Peak", "Crest", "Leq", "Gain"].includes(meterType)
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
                objectName: "numericMetricChoice"
                visible: meterProperties.measurementContext
                width: meterProperties.wideWidth
                height: meterProperties.controlHeight
                model: meterProperties.meter?.metricOptions ?? []
                textRole: "choiceLabel"
                currentIndex: model.findIndex(function(entry: var): bool {
                    const metric = meterProperties.meter?.metric ?? "";
                    return metric !== "" ? entry.id === metric :
                        !!entry.meterType && entry.meterType === meterProperties.meterType;
                })
                tooltip: qsTr("Measurement value. ● marks values assessed by the profile.")
                onActivated: function(index: int): void {
                    const entry = model[index];
                    if (entry.meterType) {
                        meterProperties.meter.metric = "";
                        meterProperties.meter.type = entry.meterType;
                        meterProperties.meter.mode = LevelOptions.SPL;
                    } else {
                        meterProperties.meter.metric = entry.id;
                    }
                }
            }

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
                    meterProperties.meter ? model.indexOf(meterProperties.meter.source) : -1
                }
                textRole: "title"
                valueRole: "source"
                onActivated: function(index: int) { meterProperties.meter.source = model.get(index); }
            }

            DropDown {
                visible: !meterProperties.measurementContext
                width: meterProperties.middleWidth
                height: meterProperties.controlHeight

                model: meterProperties.meter?.availableTypes ?? []
                currentIndex: model.indexOf(meterProperties.meter?.type)

                onActivated: function(index: int) { meterProperties.meter.type = valueAt(index); }

                ToolTip.visible: hovered
                ToolTip.text: qsTr("RMS: time-weighted level (e.g. C + Fast = LCF). Peak: sample peak within the Fast/Slow window, not peak hold. Leq: rolling energy average over the selected duration. Leq Raster: energy average in the current clock-aligned window (5, 10, 15 or 30 min), with forecast and budget indication.")
            }

            TitledCombo {
                id: type
                width: meterProperties.narrowWidth
                height: meterProperties.controlHeight
                model: ["dBFs", "SPL"]
                currentIndex: meterProperties.meter?.mode === LevelOptions.SPL ? 1 : 0
                onActivated: function(index: int): void {
                    meterProperties.meter.mode = index === 1 ? LevelOptions.SPL : LevelOptions.DBFS;
                }
                visible: meterProperties.usesScale

                ToolTip.visible: hovered
                ToolTip.text: qsTr("scale")
            }

            DropDown {
                width: meterProperties.narrowWidth
                height: meterProperties.controlHeight
                model: meterProperties.meter?.availableCurves ?? []
                currentIndex: model.indexOf(meterProperties.meter?.curve)
                onActivated: function(index: int) { meterProperties.meter.curve = valueAt(index); }

                visible: meterProperties.usesWeighting

                ToolTip.visible: hovered
                ToolTip.text: qsTr("weighting")
            }

            DropDown {
                width: meterProperties.narrowWidth
                height: meterProperties.controlHeight

                model: meterProperties.meter?.availableTimes ?? []
                currentIndex: model.indexOf(meterProperties.meter?.time)
                onActivated: function(index: int) {
                    const selectedTime = valueAt(index);
                    if (selectedTime)
                        meterProperties.meter.time = selectedTime;
                }

                visible: meterProperties.usesTime

                ToolTip.visible: hovered
                ToolTip.text: qsTr("integration time")
            }

            FloatSpinBox {
                id:threshold
                min: -150
                max: 150
                step: 1.0
                value: meterProperties.meter?.threshold ?? 0
                tooltiptext: qsTr("warning threshold")
                onValueModified: function(newValue: real) { meterProperties.meter.threshold = newValue; }
                width: meterProperties.wideWidth
                height: meterProperties.controlHeight
                units: "dB"
                visible: meterProperties.usesThreshold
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
                onActivated: function(index: int) { meterProperties.dataObject.grid.model.rows = index + 1; }
                ToolTip.visible: hovered
                ToolTip.text: qsTr("meter rows")
            }

            DropDown {
                objectName: "numericMeterColumns"
                width: meterProperties.narrowWidth
                height: meterProperties.controlHeight
                model: [1, 2, 3, 4, 5, 6, 7, 8, 9, 10]
                currentIndex: meterProperties.dataObject.grid.model.columns - 1
                onActivated: function(index: int) { meterProperties.dataObject.grid.model.columns = index + 1; }

                ToolTip.visible: hovered
                ToolTip.text: qsTr("meter columns")
            }

            Design.Button {
                text: qsTr("Peak hold")
                width: 110
                height: meterProperties.controlHeight
                checkable: true
                checked: meterProperties.meter?.peakHold ?? false
                onCheckedChanged: meterProperties.meter.peakHold = checked

                ToolTip.visible: hovered
                ToolTip.text: qsTr("Hold the highest displayed value until reset; independent of the selected meter type.")
                visible: meterProperties.usesPeakHold
            }

            Design.Button {
                text: "reset"
                width: 80
                height: meterProperties.controlHeight
                onClicked: meterProperties.meter.reset()

                ToolTip.visible: hovered
                ToolTip.text: qsTr("reset peak")
                visible: meterProperties.usesPeakHold
            }
        }

        Label {
            Layout.fillWidth: true
            visible: meterProperties.needsReference
            wrapMode: Text.WordWrap
            font.pixelSize: Design.Theme.fontSizeBody
            opacity: 0.7
            text: meterProperties.meterType === "THD+N" ?
                      qsTr("THD+N compares the notch-filtered measurement with its reference channel: requires a reference input and the 1 kHz notch filter on the measurement; otherwise the value is unavailable or meaningless.") :
                      qsTr("Gain is measurement level minus reference level (Z, Slow): requires a reference input, otherwise the value is unavailable.")
        }
        }
    }
}
