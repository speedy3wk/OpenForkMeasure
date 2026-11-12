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
            width: propertiesScroll.availableWidth
            spacing: 8

            ResponsiveFlow {
                id: axis
                spacing: 8

                SelectableSpinBox {
                    value: chartProperties.dataObject.xmin
                    onValueChanged: chartProperties.dataObject.xmin = value
                    from: chartProperties.dataObject.xLowLimit
                    to: chartProperties.dataObject.xHighLimit
                    editable: true
                    implicitWidth: 170
                    Layout.fillWidth: true

                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("x from")

                    textFromValue: function(value, locale) {
                        return Number(value) + "Hz"
                    }

                    valueFromText: function(text, locale) {
                        return parseInt(text)
                    }
                }

                SelectableSpinBox {
                    value: chartProperties.dataObject.xmax
                    onValueChanged: chartProperties.dataObject.xmax = value
                    from: chartProperties.dataObject.xLowLimit
                    to: chartProperties.dataObject.xHighLimit
                    editable: true
                    implicitWidth: 170
                    Layout.fillWidth: true

                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("x to")

                    textFromValue: function(value, locale) {
                        return Number(value) + "Hz"
                    }

                    valueFromText: function(text, locale) {
                        return parseInt(text)
                    }
                }

                SelectableSpinBox {
                    id: ymin
                    value: chartProperties.dataObject.ymin
                    onValueChanged: chartProperties.dataObject.ymin = value
                    from: chartProperties.dataObject.yLowLimit
                    to: chartProperties.dataObject.yHighLimit
                    editable: true
                    implicitWidth: 170
                    Layout.fillWidth: true

                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("y from")

                    textFromValue: function(value, locale) {
                        return Number(value) + "dB"
                    }

                    valueFromText: function(text, locale) {
                        return parseInt(text)
                    }
                }

                SelectableSpinBox {
                    id: ymax
                    value: chartProperties.dataObject.ymax
                    onValueChanged: chartProperties.dataObject.ymax = value
                    from: chartProperties.dataObject.yLowLimit
                    to: chartProperties.dataObject.yHighLimit
                    editable: true
                    implicitWidth: 170
                    Layout.fillWidth: true

                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("y to")

                    textFromValue: function(value, locale) {
                        return Number(value) + "dB"
                    }

                    valueFromText: function(text, locale) {
                        return parseInt(text)
                    }

                }

                function onYLimitsChanged() {
                    ymax.from  = chartProperties.dataObject.yLowLimit;
                    ymax.to    = chartProperties.dataObject.yHighLimit;
                    ymax.value = chartProperties.dataObject.ymax;
                    ymin.from  = chartProperties.dataObject.yLowLimit;
                    ymin.to    = chartProperties.dataObject.yHighLimit;
                    ymin.value = chartProperties.dataObject.ymin;
                }

                Connections {
                    target: chartProperties.dataObject
                    function onYmaxChanged() {
                        axis.onYLimitsChanged();
                    }
                    function onYminChanged() {
                        axis.onYLimitsChanged();
                    }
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

                TitledCombo {
                    id: mode
                    property bool checkModePPO : false
                    implicitWidth: 170
                    title: qsTr("mode")
                    tooltip: qsTr("render data as")
                    model: ["line", "bars", "lines"]
                    currentIndex: chartProperties.dataObject.mode;
                    onCurrentIndexChanged: {
                        chartProperties.dataObject.mode = currentIndex;
                        if (checkModePPO) {
                            if (model[currentIndex] === "bars" && chartProperties.dataObject.pointsPerOctave === 0) {
                                chartProperties.dataObject.pointsPerOctave = 12;
                            } else if (model[currentIndex] === "line") {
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

                    onCurrentIndexChanged: {
                        chartProperties.dataObject.pointsPerOctave = model[currentIndex] === "off" ? 0 : model[currentIndex];
                        if (model[currentIndex] === "off" && chartProperties.dataObject.mode === 1 /*bars*/) {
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
                    onCurrentIndexChanged: {
                        chartProperties.dataObject.scale = currentIndex;
                    }
                }

                Design.CheckBox {
                    id: peaks
                    text: qsTr("hold peaks")
                    Layout.fillWidth: true
                    checked: chartProperties.dataObject.showPeaks
                    onCheckStateChanged: chartProperties.dataObject.showPeaks = checked
                    visible: mode.model[mode.currentIndex] !== "line"

                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("show peaks")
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
                        chartProperties.dataObject.parent.grabToImage(function(result) {
                            result.saveToFile(chartProperties.dataObject.parent.urlForGrab(fileDialog.selectedFile));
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
