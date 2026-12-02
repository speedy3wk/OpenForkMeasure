/**
 *  OSM
 *  Copyright (C) 2019  Pavel Smokotnin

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

import OpenForkMeasure.Elements
import OpenForkMeasure
import OpenForkMeasure.Design as Design

Item {
    id: chartProperties

    required property MagnitudePlot dataObject

    Design.ScrollView {
        id: propertiesScroll

        anchors.fill: parent
        clip: true
        contentWidth: availableWidth
        contentHeight: propertiesColumn.implicitHeight
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

        ColumnLayout {
            id: propertiesColumn

            spacing: 8
            width: propertiesScroll.availableWidth

            ResponsiveFlow {
                spacing: 8

                Design.DoubleSpinBox {
                    id: xminFloatBox

                    min: chartProperties.dataObject.xLowLimit
                    max: chartProperties.dataObject.xHighLimit
                    value: chartProperties.dataObject.xmin
                    tooltiptext: qsTr("x from")
                    trimTrailingZeros: true
                    implicitWidth: 170
                    units: chartProperties.dataObject.xLabel

                    onValueModified: function (newValue: real) {
                        chartProperties.dataObject.xmin = newValue;
                    }
                }

                Design.DoubleSpinBox {
                    id: xmaxFloatBox

                    min: chartProperties.dataObject.xLowLimit
                    max: chartProperties.dataObject.xHighLimit
                    value: chartProperties.dataObject.xmax
                    tooltiptext: qsTr("x to")
                    trimTrailingZeros: true
                    implicitWidth: 170
                    units: chartProperties.dataObject.xLabel

                    onValueModified: function (newValue: real) {
                        chartProperties.dataObject.xmax = newValue;
                    }
                }

                Design.DoubleSpinBox {
                    id: yminFloatBox

                    min: chartProperties.dataObject.yLowLimit
                    max: chartProperties.dataObject.yHighLimit
                    value: chartProperties.dataObject.ymin
                    tooltiptext: qsTr("y from")
                    implicitWidth: 170
                    units: chartProperties.dataObject.yLabel
                    step: 1

                    onValueModified: function (newValue: real) {
                        chartProperties.dataObject.ymin = newValue;
                    }
                }

                Design.DoubleSpinBox {
                    id: ymaxFloatBox

                    min: chartProperties.dataObject.yLowLimit
                    max: chartProperties.dataObject.yHighLimit
                    value: chartProperties.dataObject.ymax
                    tooltiptext: qsTr("y to")
                    implicitWidth: 170
                    units: chartProperties.dataObject.yLabel
                    step: 1

                    onValueModified: function (newValue: real) {
                        chartProperties.dataObject.ymax = newValue;
                    }
                }

                Design.CheckBox {
                    id: inverse

                    text: qsTr("invert")
                    checked: chartProperties.dataObject.invert
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("invert Y axis")

                    onCheckStateChanged: chartProperties.dataObject.invert = checked
                }

                Design.Button {
                    compact: true
                    font.family: Design.Theme.iconFontFamily
                    text: "\ue804"
                    implicitWidth: 60
                    Accessible.name: qsTr("Save chart as an image")
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("save chart as an image")

                    onClicked: fileDialog.open()
                }
            }

            Design.Divider {
            }

            Design.SectionHeader {
                text: qsTr("Display")
            }

            ResponsiveFlow {
                spacing: 8

                TitledCombo {
                    id: mode

                    tooltip: qsTr("Y axis mode")
                    model: ["dB", "Linear", "Impedance"]
                    currentIndex: chartProperties.dataObject.mode
                    implicitWidth: 140

                    onActivated: function (index: int) {
                        chartProperties.dataObject.mode = index;
                    }
                }

                Item {
                    implicitWidth: 5
                }

                TitledCombo {
                    title: qsTr("ppo")
                    tooltip: qsTr("points per octave")
                    implicitWidth: 140
                    model: [1, 3, 6, 12, 24, 48]
                    currentIndex: {
                        var ppo = chartProperties.dataObject.pointsPerOctave;
                        model.indexOf(ppo);
                    }

                    onActivated: function (index: int) {
                        chartProperties.dataObject.pointsPerOctave = model[index];
                    }
                }

                Design.CheckBox {
                    id: coherence

                    text: qsTr("use coherence")
                    checked: chartProperties.dataObject.coherence
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("use coherence as alpha channel")

                    onCheckStateChanged: chartProperties.dataObject.coherence = checked
                }

                Design.DoubleSpinBox {
                    width: 200
                    implicitWidth: 200
                    min: 0.0
                    max: 1.0
                    step: 0.05
                    value: chartProperties.dataObject.coherenceThreshold
                    tooltiptext: qsTr("coherence threshold")
                    visible: coherence.checked

                    onValueModified: function (newValue: real) {
                        chartProperties.dataObject.coherenceThreshold = newValue;
                    }
                }

                Design.DoubleSpinBox {
                    min: 0.0
                    max: 1000.0
                    step: 1.0
                    value: chartProperties.dataObject.sensor
                    tooltiptext: qsTr("Senosr resistance")
                    implicitWidth: 200
                    visible: mode.currentText == "Impedance"
                    units: "Ohm"

                    onValueModified: function (newValue: real) {
                        chartProperties.dataObject.sensor = newValue;
                    }
                }

                Item {
                    width: 1
                    height: 1
                }

                Select {
                    dataObject: chartProperties.dataObject
                }

                SourceExportDialog {
                    id: fileDialog

                    captureTarget: chartProperties.dataObject.parent as VariableChart
                }
            }
        }
    }
}
