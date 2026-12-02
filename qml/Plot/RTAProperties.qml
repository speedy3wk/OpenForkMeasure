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
import QtQuick.Controls.Basic
import QtQuick.Layouts

import OpenForkMeasure.Elements
import OpenForkMeasure
import OpenForkMeasure.Design as Design

Item {
    id: chartProperties

    required property RTAPlot dataObject

    // Enable mode-driven PPO normalization only after the initial currentIndex was applied.
    Component.onCompleted: {
        mode.checkModePPO = true;
    }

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
                id: axis

                spacing: 8

                Design.SpinBox {
                    value: chartProperties.dataObject.xmin
                    from: chartProperties.dataObject.xLowLimit
                    to: chartProperties.dataObject.xHighLimit
                    editable: true
                    implicitWidth: 170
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
                    implicitWidth: 170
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
                    id: ymin

                    value: chartProperties.dataObject.ymin
                    from: chartProperties.dataObject.yLowLimit
                    to: chartProperties.dataObject.yHighLimit
                    editable: true
                    implicitWidth: 170
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("y from")
                    textFromValue: function (value: int, locale: var): string {
                        return Number(value) + " dB";
                    }
                    valueFromText: function (text: string, locale: var): int {
                        return parseInt(text);
                    }

                    onValueModified: chartProperties.dataObject.ymin = value
                }

                Design.SpinBox {
                    id: ymax

                    value: chartProperties.dataObject.ymax
                    from: chartProperties.dataObject.yLowLimit
                    to: chartProperties.dataObject.yHighLimit
                    editable: true
                    implicitWidth: 170
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("y to")
                    textFromValue: function (value: int, locale: var): string {
                        return Number(value) + " dB";
                    }
                    valueFromText: function (text: string, locale: var): int {
                        return parseInt(text);
                    }

                    onValueModified: chartProperties.dataObject.ymax = value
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
                    id: mode

                    property bool checkModePPO: false

                    implicitWidth: 170
                    title: qsTr("mode")
                    tooltip: qsTr("render data as")
                    model: ["line", "bars", "lines"]
                    currentIndex: chartProperties.dataObject.mode

                    onActivated: function (index: int) {
                        chartProperties.dataObject.mode = index;
                        if (checkModePPO) {
                            if (model[index] === "bars" && chartProperties.dataObject.pointsPerOctave === 0) {
                                chartProperties.dataObject.pointsPerOctave = 12;
                            } else if (model[index] === "line") {
                                chartProperties.dataObject.pointsPerOctave = 0;
                            }
                        }
                    }
                }

                TitledCombo {
                    title: qsTr("ppo")
                    tooltip: qsTr("points per octave")
                    visible: mode.model[mode.currentIndex] !== "lines"
                    model: [1, 3, 6, 12, 24, 48, "off"]
                    currentIndex: {
                        model.indexOf(chartProperties.dataObject.pointsPerOctave ? chartProperties.dataObject.pointsPerOctave : "off");
                    }

                    onActivated: function (index: int) {
                        const pointsPerOctave = model[index];
                        chartProperties.dataObject.pointsPerOctave = pointsPerOctave === "off" ? 0 : pointsPerOctave;
                        if (pointsPerOctave === "off" && chartProperties.dataObject.mode === 1) /*bars*/ {
                            chartProperties.dataObject.mode = 0;
                        }
                    }
                }

                TitledCombo {
                    id: scale

                    implicitWidth: 170
                    title: qsTr("")
                    tooltip: qsTr("Show values in")
                    model: ["dBfs", "SPL", "phons"]
                    currentIndex: chartProperties.dataObject.scale

                    onActivated: function (index: int) {
                        chartProperties.dataObject.scale = index;
                    }
                }

                Design.CheckBox {
                    id: peaks

                    text: qsTr("hold peaks")
                    checked: chartProperties.dataObject.showPeaks
                    visible: mode.model[mode.currentIndex] !== "line"
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("show peaks")

                    onCheckStateChanged: chartProperties.dataObject.showPeaks = checked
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
