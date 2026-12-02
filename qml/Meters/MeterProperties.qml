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
import QtQuick.Controls.Basic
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
    // Measurement views offer sound level types only; source and scale are fixed there.
    readonly property bool measurementsContext: meter?.measurementsMode ?? false
    readonly property bool usesSource: !measurementsContext && meterType !== "Time"
    readonly property bool usesScale: !measurementsContext && (meterType === "RMS" || meterType === "Peak")
    readonly property bool usesWeighting: ["RMS", "Peak", "Crest", "Leq", "Leq Raster", "LE", "LEX,8h"].includes(meterType)
    readonly property bool usesTime: meterType !== "" && !["LE", "LEX,8h", "Time", "THD+N", "Gain", "Delay"].includes(meterType)
    readonly property bool usesThreshold: usesWeighting
    readonly property bool profileMatched: meter?.profileMatched ?? false
    readonly property bool needsReference: meterType === "Gain" || meterType === "THD+N"
    readonly property int profileChoiceCount: meter?.profileChoices.length ?? 0

    Design.ScrollView {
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
                    id: sourcePicker

                    objectName: "numericMeterSource"
                    tooltip: qsTr("show only this source")
                    visible: meterProperties.usesSource
                    width: meterProperties.wideWidth
                    height: meterProperties.controlHeight
                    enabled: sourcePicker.count > 0
                    currentValue: meterProperties.meter?.source
                    displayText: sourcePicker.currentIndex >= 0 ? sourcePicker.currentText : sourcePicker.enabled ? qsTr("Select source") : qsTr("No sources")
                    textRole: "title"
                    valueRole: "uuid"

                    model: SourceModel {
                        id: sourceModel

                        unrollGroups: true
                        list: meterProperties.meter?.list ?? null
                    }

                    onActivated: function (index: int): void {
                        meterProperties.meter.source = sourceModel.get(index);
                    }
                }

                DropDown {
                    objectName: "numericMeterType"
                    width: meterProperties.wideWidth
                    height: meterProperties.controlHeight

                    // Profile quick picks first, then every type the context offers.
                    model: meterProperties.meter?.choices ?? []
                    separatorIndex: meterProperties.profileChoiceCount > 0 ? meterProperties.profileChoiceCount : -1
                    currentIndex: meterProperties.meter?.choiceIndex ?? -1
                    displayText: meterProperties.meter?.title ?? ""
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("● values are assessed by the profile. RMS: time-weighted level (e.g. C + Fast = LCF). Peak: sample peak within the Fast/Slow window. Leq: rolling energy average or since start. Leq Raster: energy average in the current clock-aligned window, with forecast and budget indication. LE / LEX,8h: sound exposure since start.")

                    onActivated: function (index: int): void {
                        meterProperties.meter.choiceIndex = index;
                    }
                }

                TitledCombo {
                    id: type

                    width: meterProperties.narrowWidth
                    height: meterProperties.controlHeight
                    model: ["dBFs", "SPL"]
                    currentIndex: meterProperties.meter?.mode === LevelOptions.SPL ? 1 : 0
                    visible: meterProperties.usesScale
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("scale")

                    onActivated: function (index: int): void {
                        meterProperties.meter.mode = index === 1 ? LevelOptions.SPL : LevelOptions.DBFS;
                    }
                }

                DropDown {
                    width: meterProperties.narrowWidth
                    height: meterProperties.controlHeight
                    model: meterProperties.meter?.availableCurves ?? []
                    currentIndex: model.indexOf(meterProperties.meter?.curve)
                    visible: meterProperties.usesWeighting
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("weighting")

                    onActivated: function (index: int) {
                        meterProperties.meter.curve = valueAt(index);
                    }
                }

                DropDown {
                    width: meterProperties.narrowWidth
                    height: meterProperties.controlHeight
                    model: meterProperties.meter?.availableTimes ?? []
                    currentIndex: model.indexOf(meterProperties.meter?.time)
                    visible: meterProperties.usesTime
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("integration time")

                    onActivated: function (index: int) {
                        const selectedTime = valueAt(index);
                        if (selectedTime)
                            meterProperties.meter.time = selectedTime;
                    }
                }

                Design.Button {
                    objectName: "numericMeterMaximum"
                    text: qsTr("Max")
                    width: 80
                    height: meterProperties.controlHeight
                    checkable: true
                    checked: meterProperties.meter?.maximum ?? false
                    visible: meterProperties.meter?.maximumAvailable ?? false
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("Highest value since the start or the last reset, from every sample of the source.")

                    onToggled: meterProperties.meter.maximum = checked
                }

                Design.Button {
                    objectName: "numericMeterInterpolated"
                    text: qsTr("Interpolated")
                    width: 120
                    height: meterProperties.controlHeight
                    checkable: true
                    checked: meterProperties.meter?.interpolated ?? false
                    visible: meterProperties.meterType === "Peak" && (meterProperties.meter?.maximum ?? false)
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("Refines the peak between samples to estimate the true peak of the signal.")

                    onToggled: meterProperties.meter.interpolated = checked
                }

                Design.DoubleSpinBox {
                    id: threshold

                    min: -150
                    max: 150
                    step: 1.0
                    value: meterProperties.meter?.threshold ?? 0
                    tooltiptext: meterProperties.profileMatched ? qsTr("limit of the profile rule") : qsTr("warning threshold")
                    width: meterProperties.wideWidth
                    height: meterProperties.controlHeight
                    units: "dB"
                    enabled: !meterProperties.profileMatched
                    visible: meterProperties.usesThreshold

                    onValueModified: function (newValue: real) {
                        meterProperties.meter.threshold = newValue;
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
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("meter rows")

                    onActivated: function (index: int) {
                        meterProperties.dataObject.grid.model.rows = index + 1;
                    }
                }

                DropDown {
                    objectName: "numericMeterColumns"
                    width: meterProperties.narrowWidth
                    height: meterProperties.controlHeight
                    model: [1, 2, 3, 4, 5, 6, 7, 8, 9, 10]
                    currentIndex: meterProperties.dataObject.grid.model.columns - 1
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("meter columns")

                    onActivated: function (index: int) {
                        meterProperties.dataObject.grid.model.columns = index + 1;
                    }
                }

                Design.Button {
                    objectName: "numericMeterProfile"
                    text: (meterProperties.profileMatched ? "● " : "") + (meterProperties.meter?.profileName ?? "")
                    height: meterProperties.controlHeight
                    enabled: !meterProperties.profileMatched
                    visible: (meterProperties.meter?.profileName ?? "") !== "" && meterProperties.profileChoiceCount > 0
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: meterProperties.profileMatched ? qsTr("Shows %1 as assessed by the profile.").arg(meterProperties.meter?.profileLabel ?? "") : qsTr("Show the closest value the profile assesses.")

                    onClicked: meterProperties.meter.choiceIndex = meterProperties.meter.nearestProfileChoice
                }

                Design.Button {
                    text: qsTr("reset")
                    width: 80
                    height: meterProperties.controlHeight
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("Restart the maxima and the values since start of this source.")
                    visible: meterProperties.meter?.resettable ?? false

                    onClicked: meterProperties.meter.reset()
                }
            }

            Design.Label {
                Layout.fillWidth: true
                visible: meterProperties.needsReference
                wrapMode: Text.WordWrap
                font.pointSize: Design.Theme.fontSizeBody
                opacity: 0.7
                text: meterProperties.meterType === "THD+N" ? qsTr("THD+N compares the notch-filtered measurement with its reference channel: requires a reference input and the 1 kHz notch filter on the measurement; otherwise the value is unavailable or meaningless.") : qsTr("Gain is measurement level minus reference level (Z, Slow): requires a reference input, otherwise the value is unavailable.")
            }
        }
    }
}
