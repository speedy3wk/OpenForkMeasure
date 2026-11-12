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
                min: dataObject.xLowLimit
                max: dataObject.xHighLimit
                value: dataObject.xmin
                tooltiptext: qsTr("x from")
                onValueChanged: dataObject.xmin = value
                implicitWidth: 170
                Layout.fillWidth: true
                units: dataObject.xLabel
            }

            FloatSpinBox {
                id: xmaxFloatBox
                min: dataObject.xLowLimit
                max: dataObject.xHighLimit
                value: dataObject.xmax
                tooltiptext: qsTr("x to")
                onValueChanged: dataObject.xmax = value
                implicitWidth: 170
                Layout.fillWidth: true
                units: dataObject.xLabel
            }

            FloatSpinBox {
                id: yminFloatBox
                min: dataObject.yLowLimit
                max: dataObject.yHighLimit
                value: dataObject.ymin
                tooltiptext: qsTr("y from")
                onValueChanged: dataObject.ymin = value
                implicitWidth: 170
                Layout.fillWidth: true
                units: dataObject.yLabel
            }

            FloatSpinBox {
                id: ymaxFloatBox
                min: dataObject.yLowLimit
                max: dataObject.yHighLimit
                value: dataObject.ymax
                tooltiptext: qsTr("y to")
                onValueChanged: dataObject.ymax = value
                implicitWidth: 170
                Layout.fillWidth: true
                units: dataObject.yLabel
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
                target: dataObject
                function onXminChanged() {
                    xminFloatBox.value = dataObject.xmin;
                }
                function onXmaxChanged() {
                    xmaxFloatBox.value = dataObject.xmax;
                }
                function onYminChanged() {
                    yminFloatBox.min = dataObject.yLowLimit;
                    yminFloatBox.max = dataObject.yHighLimit;
                    ymaxFloatBox.min = dataObject.yLowLimit;
                    ymaxFloatBox.max = dataObject.yHighLimit;
                    yminFloatBox.value = dataObject.ymin;
                }
                function onYmaxChanged() {
                    yminFloatBox.min = dataObject.yLowLimit;
                    yminFloatBox.max = dataObject.yHighLimit;
                    ymaxFloatBox.min = dataObject.yLowLimit;
                    ymaxFloatBox.max = dataObject.yHighLimit;
                    ymaxFloatBox.value = dataObject.ymax;
                }
            }
        }
        ResponsiveFlow {

            DropDown {
                implicitWidth: 100

                model: dataObject.availableTypes
                currentIndex: model.indexOf(dataObject.type)

                onActivated: function(index) { dataObject.type = model[index]; }

                ToolTip.visible: hovered
                ToolTip.text: qsTr("type")
            }

            TitledCombo {
                id: type
                implicitWidth: 100
                model: ["dBFs", "SPL"]
                enabled: dataObject.type === "RMS"
                currentIndex: dataObject.mode
                onActivated: function(index) { dataObject.mode = index; }

                ToolTip.visible: hovered
                ToolTip.text: qsTr("scale")
            }

            DropDown {
                implicitWidth: 100
                model: dataObject.availableCurves
                currentIndex: model.indexOf(dataObject.curve)
                onActivated: function(index) { dataObject.curve = model[index]; }

                ToolTip.visible: hovered
                ToolTip.text: qsTr("weighting")
            }

            DropDown {
                implicitWidth: 100

                model: dataObject.availableTimes
                currentIndex: model.indexOf(dataObject ? dataObject.time : "")
                onActivated: function(index) { dataObject.time = model[index]; }

                ToolTip.visible: hovered
                ToolTip.text: qsTr("time")
            }

            Design.Button {
                implicitHeight: 44
                text: "pause"
                checkable: true
                checked: dataObject.pause
                onCheckedChanged: dataObject.pause = checked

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
                    dataObject.parent.grabToImage(function(result) {
                        result.saveToFile(dataObject.parent.urlForGrab(fileDialog.selectedFile));
                    });
                }
            }
        }
      }
    }
}
