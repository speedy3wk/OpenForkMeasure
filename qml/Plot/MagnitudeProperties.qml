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
import QtCore
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

import OpenForkMeasure.Elements
import OpenForkMeasure
import OpenForkMeasure.Design as Design

Item {
    id: chartProperties
    property var dataObject

    ScrollView {
        id: propertiesScroll
        anchors.fill: parent
        clip: true
        contentWidth: availableWidth
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

        ColumnLayout {
            spacing: 8
            width: propertiesScroll.availableWidth

            ResponsiveFlow {
                spacing: 8

                FloatSpinBox {
                    id: xminFloatBox
                    min: chartProperties.dataObject.xLowLimit
                    max: chartProperties.dataObject.xHighLimit
                    value: chartProperties.dataObject.xmin
                    tooltiptext: qsTr("x from")
                    onValueChanged: chartProperties.dataObject.xmin = value
                    implicitWidth: 170
                    Layout.fillWidth: true
                    units: chartProperties.dataObject.xLabel
                }

                FloatSpinBox {
                    id: xmaxFloatBox
                    min: chartProperties.dataObject.xLowLimit
                    max: chartProperties.dataObject.xHighLimit
                    value: chartProperties.dataObject.xmax
                    tooltiptext: qsTr("x to")
                    onValueChanged: chartProperties.dataObject.xmax = value
                    implicitWidth: 170
                    Layout.fillWidth: true
                    units: chartProperties.dataObject.xLabel
                }

                FloatSpinBox {
                    id: yminFloatBox
                    min: chartProperties.dataObject.yLowLimit
                    max: chartProperties.dataObject.yHighLimit
                    value: chartProperties.dataObject.ymin
                    tooltiptext: qsTr("y from")
                    onValueChanged: chartProperties.dataObject.ymin = value
                    implicitWidth: 170
                    Layout.fillWidth: true
                    units: chartProperties.dataObject.yLabel
                    step: 1
                }

                FloatSpinBox {
                    id: ymaxFloatBox
                    min: chartProperties.dataObject.yLowLimit
                    max: chartProperties.dataObject.yHighLimit
                    value: chartProperties.dataObject.ymax
                    tooltiptext: qsTr("y to")
                    onValueChanged: chartProperties.dataObject.ymax = value
                    implicitWidth: 170
                    Layout.fillWidth: true
                    units: chartProperties.dataObject.yLabel
                    step: 1
                }

                Connections {
                    target: chartProperties.dataObject
                    function onXminChanged() {
                        xminFloatBox.value = chartProperties.dataObject.xmin;
                    }
                    function onXmaxChanged() {
                        xmaxFloatBox.value = chartProperties.dataObject.xmax;
                    }
                    function onYminChanged() {
                        yminFloatBox.min = chartProperties.dataObject.yLowLimit;
                        yminFloatBox.max = chartProperties.dataObject.yHighLimit;
                        ymaxFloatBox.min = chartProperties.dataObject.yLowLimit;
                        ymaxFloatBox.max = chartProperties.dataObject.yHighLimit;
                        yminFloatBox.value = chartProperties.dataObject.ymin;
                    }
                    function onYmaxChanged() {
                        yminFloatBox.min = chartProperties.dataObject.yLowLimit;
                        yminFloatBox.max = chartProperties.dataObject.yHighLimit;
                        ymaxFloatBox.min = chartProperties.dataObject.yLowLimit;
                        ymaxFloatBox.max = chartProperties.dataObject.yHighLimit;
                        ymaxFloatBox.value = chartProperties.dataObject.ymax;
                    }
                    function onModeChanged() {
                        yminFloatBox.value += 0.1;
                        yminFloatBox.value -= 0.1;
                        ymaxFloatBox.value += 0.1;
                        ymaxFloatBox.value -= 0.1;
                    }
                }

                Design.CheckBox {
                    id: inverse
                    text: qsTr("invert")
                    checked: chartProperties.dataObject.invert
                    onCheckStateChanged: chartProperties.dataObject.invert = checked
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("invert Y axis")
                }

                Design.Button {
                    implicitHeight: 44
                    font.family: "Osm"
                    text: "\ue804"
                    implicitWidth: 60
                    onClicked: fileDialog.open();
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("save chart as an image")
                }
            }
            ResponsiveFlow {
                spacing: 8

                TitledCombo {
                    id: mode
                    tooltip: qsTr("Y axis mode")
                    model: ["dB", "Linear", "Impedance"]

                    currentIndex: chartProperties.dataObject.mode
                    onCurrentIndexChanged: {
                        chartProperties.dataObject.mode = currentIndex;
                    }
                    implicitWidth: 140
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
                    onCurrentIndexChanged: {
                        var ppo = model[currentIndex];
                        chartProperties.dataObject.pointsPerOctave = ppo;
                    }
                }

                Design.CheckBox {
                    id: coherence
                    text: qsTr("use coherence")
                    checked: chartProperties.dataObject.coherence
                    onCheckStateChanged: chartProperties.dataObject.coherence = checked

                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("use coherence as alpha channel")
                }

                FloatSpinBox {
                    width: 200
                    implicitWidth: 200
                    min: 0.0
                    max: 1.0
                    step: 0.05
                    value: chartProperties.dataObject.coherenceThreshold
                    tooltiptext: qsTr("coherence threshold")
                    onValueChanged: chartProperties.dataObject.coherenceThreshold = value
                    visible: coherence.checked
                }

                FloatSpinBox {
                    min: 0.0
                    max: 1000.0
                    step: 1.0
                    value: chartProperties.dataObject.sensor
                    tooltiptext: qsTr("Senosr resistance")
                    onValueChanged: chartProperties.dataObject.sensor = value
                    implicitWidth: 200
                    visible: mode.currentText == "Impedance"
                    units: "Ohm"
                }

                Item {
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
                        chartProperties.dataObject.parent.grabToImage(function(result) {
                            result.saveToFile(chartProperties.dataObject.parent.urlForGrab(fileDialog.selectedFile));
                        });
                    }
                }
            }
        }
    }
}
