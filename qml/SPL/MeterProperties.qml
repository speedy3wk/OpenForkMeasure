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
import QtQuick 2.9
import QtQuick.Controls 2.2
import QtQuick.Layouts 1.3
import QtQuick.Controls.Material 2.13

import "../" as Root
import "../elements"
import SourceModel 1.0
import OpenForkMeasure 1.0

Item {
    id: meterProperties
    property var dataObject
    readonly property int wideWidth: 220
    readonly property int middleWidth: 160
    readonly property int narrowWidth: 120
    readonly property int controlHeight: 44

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
                model: SourceModel {
                    unrollGroups: true
                    list: sourceList
                }
                width: wideWidth
                height: controlHeight
                currentIndex: {
                    model.indexOf(dataObject.meter.source)
                }
                textRole: "title"
                valueRole: "source"
                onCurrentIndexChanged: {
                    dataObject.meter.source = model.get(currentIndex);
                }
            }

            DropDown {
                width: middleWidth
                height: controlHeight

                model: dataObject.meter.availableTypes
                currentIndex: model.indexOf(dataObject.meter.type)

                onCurrentValueChanged: dataObject.meter.type = currentValue

                ToolTip.visible: hovered
                ToolTip.text: qsTr("RMS: time-weighted level (e.g. C + Fast = LCF). Peak: sample peak within the Fast/Slow window, not peak hold. Leq: rolling energy average over the selected duration. Leq Raster: energy average in the current clock-aligned half-hour, with forecast and budget indication.")
            }

            TitledCombo {
                id: type
                width: narrowWidth
                height: controlHeight
                model: ["dBFs", "SPL"]
                currentIndex: dataObject.meter.mode
                onCurrentIndexChanged: {
                    dataObject.meter.mode = currentIndex;
                }
                enabled: dataObject.meter.type !== "Time"  &&
                         dataObject.meter.type !== "THD+N" &&
                         dataObject.meter.type !== "Leq"   &&
                         dataObject.meter.type !== "Leq Raster" &&
                         dataObject.meter.type !== "Crest" &&
                         dataObject.meter.type !== "Gain"  &&
                         dataObject.meter.type !== "Delay"

                ToolTip.visible: hovered
                ToolTip.text: qsTr("scale")
            }

            DropDown {
                width: narrowWidth
                height: controlHeight
                model: dataObject.meter.availableCurves
                currentIndex: model.indexOf(dataObject.meter.curve)
                onCurrentValueChanged: dataObject.meter.curve = currentValue

                enabled: dataObject.meter.type !== "Time" &&
                         dataObject.meter.type !== "THD+N" &&
                         dataObject.meter.type !== "Gain" &&
                         dataObject.meter.type !== "Delay"

                ToolTip.visible: hovered
                ToolTip.text: qsTr("weighting")
            }

            DropDown {
                width: narrowWidth
                height: controlHeight

                model: dataObject.meter.availableTimes
                currentIndex: model.indexOf(dataObject.meter.time)
                onCurrentValueChanged: currentValue ? dataObject.meter.time = currentValue : {}

                enabled: dataObject.meter.type !== "Time" &&
                         dataObject.meter.type !== "THD+N" &&
                         dataObject.meter.type !== "Leq Raster" &&
                         dataObject.meter.type !== "Gain" &&
                         dataObject.meter.type !== "Delay"

                ToolTip.visible: hovered
                ToolTip.text: qsTr("integration time")
            }

            FloatSpinBox {
                id:threshold
                min: -150
                max: 150
                step: 1.0
                value: dataObject.meter.threshold
                tooltiptext: qsTr("warning threshold")
                onValueChanged: dataObject.meter.threshold = value
                width: wideWidth
                height: controlHeight
                units: "dB"
                enabled: dataObject.meter.type !== "Time" &&
                         dataObject.meter.type !== "THD+N" &&
                         dataObject.meter.type !== "Gain" &&
                         dataObject.meter.type !== "Delay"

                Connections {
                    target: dataObject.meter
                    function onThresholdChanged() {
                        threshold.value = dataObject.meter.threshold;
                    }
                }
            }
        }

        Flow {
            Layout.fillWidth: true
            Layout.preferredHeight: childrenRect.height
            spacing: 8

            DropDown {
                width: narrowWidth
                height: controlHeight
                model: [1, 2, 3]
                currentIndex: dataObject.grid.model.rows - 1
                onCurrentIndexChanged: {
                    dataObject.grid.model.rows = currentIndex + 1;
                }
                ToolTip.visible: hovered
                ToolTip.text: qsTr("meter rows")
            }

            DropDown {
                width: narrowWidth
                height: controlHeight
                model: [1, 2, 3, 4, 5, 6, 7, 8, 9, 10]
                currentIndex: dataObject.grid.model.columns - 1
                onCurrentIndexChanged: {
                    dataObject.grid.model.columns = currentIndex + 1;
                }

                ToolTip.visible: hovered
                ToolTip.text: qsTr("meter columns")
            }

            Button {
                text: qsTr("Peak hold")
                width: 110
                height: controlHeight
                checkable: true
                checked: dataObject.meter.peakHold
                onCheckedChanged: dataObject.meter.peakHold = checked
                Material.background: parent.Material.background

                ToolTip.visible: hovered
                ToolTip.text: qsTr("Hold the highest displayed value until reset; independent of the selected meter type.")
                enabled: dataObject.meter.type !== "Time"  &&
                         dataObject.meter.type !== "THD+N" &&
                         dataObject.meter.type !== "Leq Raster" &&
                         dataObject.meter.type !== "Delay"
            }

            Button {
                text: "reset"
                width: 80
                height: controlHeight
                onClicked: dataObject.meter.reset()
                Material.background: parent.Material.background

                ToolTip.visible: hovered
                ToolTip.text: qsTr("reset peak")
                enabled: dataObject.meter.type !== "Time"  &&
                         dataObject.meter.type !== "THD+N" &&
                         dataObject.meter.type !== "Leq Raster" &&
                         dataObject.meter.type !== "Delay"
            }

        }
        }
    }
}
