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

import OpenForkMeasure.Elements
import OpenForkMeasure
import OpenForkMeasure.Design as Design

Item {
    id: chartProperties
    required property RTAPlot dataObject

    Design.ScrollView {
        id: propertiesScroll
        anchors.fill: parent
        clip: true
        contentWidth: availableWidth
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

        ColumnLayout {
            width: propertiesScroll.availableWidth
            spacing: 8

            ResponsiveFlow {
                id: axis
                spacing: 8

                SelectableSpinBox {
                    value: chartProperties.dataObject.xmin
                    onValueModified: chartProperties.dataObject.xmin = value
                    from: chartProperties.dataObject.xLowLimit
                    to: chartProperties.dataObject.xHighLimit
                    editable: true
                    implicitWidth: 170
                    Layout.fillWidth: true

                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("x from")

                    textFromValue: function(value: int, locale: var): string {
                        return Number(value) + "Hz"
                    }

                    valueFromText: function(text: string, locale: var): int {
                        return parseInt(text)
                    }
                }

                SelectableSpinBox {
                    value: chartProperties.dataObject.xmax
                    onValueModified: chartProperties.dataObject.xmax = value
                    from: chartProperties.dataObject.xLowLimit
                    to: chartProperties.dataObject.xHighLimit
                    editable: true
                    implicitWidth: 170
                    Layout.fillWidth: true

                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("x to")

                    textFromValue: function(value: int, locale: var): string {
                        return Number(value) + "Hz"
                    }

                    valueFromText: function(text: string, locale: var): int {
                        return parseInt(text)
                    }
                }

                SelectableSpinBox {
                    id: ymin
                    value: chartProperties.dataObject.ymin
                    onValueModified: chartProperties.dataObject.ymin = value
                    from: chartProperties.dataObject.yLowLimit
                    to: chartProperties.dataObject.yHighLimit
                    editable: true
                    implicitWidth: 170
                    Layout.fillWidth: true

                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("y from")

                    textFromValue: function(value: int, locale: var): string {
                        return Number(value) + "dB"
                    }

                    valueFromText: function(text: string, locale: var): int {
                        return parseInt(text)
                    }
                }

                SelectableSpinBox {
                    id: ymax
                    value: chartProperties.dataObject.ymax
                    onValueModified: chartProperties.dataObject.ymax = value
                    from: chartProperties.dataObject.yLowLimit
                    to: chartProperties.dataObject.yHighLimit
                    editable: true
                    implicitWidth: 170
                    Layout.fillWidth: true

                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("y to")

                    textFromValue: function(value: int, locale: var): string {
                        return Number(value) + "dB"
                    }

                    valueFromText: function(text: string, locale: var): int {
                        return parseInt(text)
                    }

                }

                Design.Button {
                    implicitHeight: 44
                    font.family: Design.Theme.iconFontFamily
                    text: "\ue804"
                    implicitWidth: 60
                    onClicked: fileDialog.open();
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("save chart as an image")
                }
            }
            ResponsiveFlow {

                TitledCombo {
                    id: mode
                    property bool checkModePPO : false
                    implicitWidth: 170
                    title: qsTr("mode")
                    tooltip: qsTr("render data as")
                    model: ["line", "bars", "lines"]
                    currentIndex: chartProperties.dataObject.mode;
                    onActivated: function(index: int) {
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
                        model.indexOf(chartProperties.dataObject.pointsPerOctave ? chartProperties.dataObject.pointsPerOctave : "off")
                    }

                    onActivated: function(index: int) {
                        const pointsPerOctave = model[index];
                        chartProperties.dataObject.pointsPerOctave = pointsPerOctave === "off" ? 0 : pointsPerOctave;
                        if (pointsPerOctave === "off" && chartProperties.dataObject.mode === 1 /*bars*/) {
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
                    currentIndex: chartProperties.dataObject.scale;
                    onActivated: function(index: int) { chartProperties.dataObject.scale = index; }
                }

                Design.CheckBox {
                    id: peaks
                    text: qsTr("hold peaks")
                    Layout.fillWidth: true
                    checked: chartProperties.dataObject.showPeaks
                    onCheckStateChanged: chartProperties.dataObject.showPeaks = checked
                    visible: mode.model[mode.currentIndex] !== "line"

                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("show peaks")
                }

                ResponsiveFlow {
                    Layout.fillWidth: true
                }

                Select {
                    tooltip: qsTr("show only selected sources")
                    sources: Sources
                    dataObject: chartProperties.dataObject
                    implicitWidth: 200
                }

                FileDialog {
                    id: fileDialog
                    fileMode: FileDialog.SaveFile
                    title: "Please choose a file's name"
                    currentFolder: StandardPaths.standardLocations(StandardPaths.HomeLocation)[0]
                    defaultSuffix: "png"
                    onAccepted: {
                        chartProperties.dataObject.parent.grabToImage(function(result: var): void {
                            result.saveToFile((chartProperties.dataObject.parent as VariableChart).urlForGrab(fileDialog.selectedFile));
                        });
                    }
                }
            }
        }
    }

    Component.onCompleted: {
        mode.checkModePPO = true;
    }
}
