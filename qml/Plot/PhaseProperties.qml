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

    required property PhasePlot dataObject

    Design.ScrollView {
        id: propertiesScroll

        anchors.fill: parent
        clip: true
        contentWidth: availableWidth
        contentHeight: propertiesColumn.implicitHeight
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

        ColumnLayout {
            id: propertiesColumn

            width: propertiesScroll.availableWidth
            spacing: 8

            ResponsiveFlow {
                spacing: 8

                Design.SpinBox {
                    value: chartProperties.dataObject.xmin
                    from: chartProperties.dataObject.xLowLimit
                    to: chartProperties.dataObject.xHighLimit
                    editable: true
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("x from")
                    textFromValue: function (value: int, locale: var): string {
                        return Number(value) + " Hz";
                    }
                    valueFromText: function (text: string, locale: var): int {
                        return parseInt(text);
                    }

                    onValueModified: chartProperties.dataObject.xmin = value
                }

                Design.SpinBox {
                    value: chartProperties.dataObject.xmax
                    from: chartProperties.dataObject.xLowLimit
                    to: chartProperties.dataObject.xHighLimit
                    editable: true
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("x to")
                    textFromValue: function (value: int, locale: var): string {
                        return Number(value) + " Hz";
                    }
                    valueFromText: function (text: string, locale: var): int {
                        return parseInt(text);
                    }

                    onValueModified: chartProperties.dataObject.xmax = value
                }

                Design.SpinBox {
                    id: rotate

                    objectName: "phaseRotate"
                    value: chartProperties.dataObject.rotate
                    from: -360
                    to: 360
                    wrap: true
                    editable: true
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("rotate")
                    textFromValue: function (value: int, locale: var): string {
                        if (positivePeriod.currentIndex && value < 0) {
                            value += 360;
                        }
                        return Number(value) + "º";
                    }
                    valueFromText: function (text: string, locale: var): int {
                        return parseInt(text);
                    }

                    onValueModified: {
                        if (Math.abs(value) > 180) {
                            value -= Math.abs(value) / value * 360;
                        }
                        chartProperties.dataObject.rotate = value;
                    }

                    Connections {
                        function onPositivePeriodChanged() {
                            const value = chartProperties.dataObject.rotate;
                            rotate.value = value + 0.1;
                            rotate.value = Qt.binding(function (): real {
                                return chartProperties.dataObject.rotate;
                            });
                        }

                        target: chartProperties.dataObject
                    }
                }

                Design.SpinBox {
                    value: chartProperties.dataObject.range
                    from: 1
                    to: 360
                    editable: true
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("range")
                    textFromValue: function (value: int, locale: var): string {
                        return Number(value) + "º";
                    }
                    valueFromText: function (text: string, locale: var): int {
                        return parseInt(text);
                    }

                    onValueModified: chartProperties.dataObject.range = value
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
                TitledCombo {
                    title: qsTr("ppo")
                    tooltip: qsTr("points per octave")
                    model: [1, 3, 6, 12, 24, 48]
                    currentIndex: {
                        var ppo = chartProperties.dataObject.pointsPerOctave;
                        model.indexOf(ppo);
                    }

                    onActivated: function (index: int) {
                        chartProperties.dataObject.pointsPerOctave = model[index];
                    }
                }

                Design.ComboBox {
                    id: positivePeriod

                    compact: true
                    model: ["±180º", "0..360º"]
                    currentIndex: chartProperties.dataObject.positivePeriod

                    onActivated: function (index: int) {
                        chartProperties.dataObject.positivePeriod = index === 1;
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
                    width: 160
                    implicitWidth: 160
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

                ResponsiveFlow {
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
