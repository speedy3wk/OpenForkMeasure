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
            }
        }
        ResponsiveFlow {

            DropDown {
                implicitWidth: 100

                model: chartProperties.dataObject.availableTypes
                currentIndex: model.indexOf(chartProperties.dataObject.type)

                onActivated: function(index) { chartProperties.dataObject.type = model[index]; }

                ToolTip.visible: hovered
                ToolTip.text: qsTr("type")
            }

            TitledCombo {
                id: type
                implicitWidth: 100
                model: ["dBFs", "SPL"]
                enabled: chartProperties.dataObject.type === "RMS"
                currentIndex: chartProperties.dataObject.mode
                onActivated: function(index) { chartProperties.dataObject.mode = index; }

                ToolTip.visible: hovered
                ToolTip.text: qsTr("scale")
            }

            DropDown {
                implicitWidth: 100
                model: chartProperties.dataObject.availableCurves
                currentIndex: model.indexOf(chartProperties.dataObject.curve)
                onActivated: function(index) { chartProperties.dataObject.curve = model[index]; }

                ToolTip.visible: hovered
                ToolTip.text: qsTr("weighting")
            }

            DropDown {
                implicitWidth: 100

                model: chartProperties.dataObject.availableTimes
                currentIndex: model.indexOf(chartProperties.dataObject ? chartProperties.dataObject.time : "")
                onActivated: function(index) { chartProperties.dataObject.time = model[index]; }

                ToolTip.visible: hovered
                ToolTip.text: qsTr("time")
            }

            Design.Button {
                implicitHeight: 44
                text: "pause"
                checkable: true
                checked: chartProperties.dataObject.pause
                onCheckedChanged: chartProperties.dataObject.pause = checked

                ToolTip.visible: hovered
                ToolTip.text: qsTr("pause updating")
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
