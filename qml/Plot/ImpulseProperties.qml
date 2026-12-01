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
    required property ImpulsePlot dataObject

    Design.ScrollView {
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
                onValueModified: function(newValue: real): void {
                    chartProperties.dataObject.xmin = newValue;
                }
                implicitWidth: 170
                units: "ms"
            }

            FloatSpinBox {
                id: xmaxFloatBox
                min: chartProperties.dataObject.xLowLimit
                max: chartProperties.dataObject.xHighLimit
                value: chartProperties.dataObject.xmax
                tooltiptext: qsTr("x to")
                onValueModified: function(newValue: real): void {
                    chartProperties.dataObject.xmax = newValue;
                }
                implicitWidth: 170
                units: "ms"
            }

            FloatSpinBox {
                id: yminFloatBox
                min: chartProperties.dataObject.yLowLimit
                max: chartProperties.dataObject.yHighLimit
                value: chartProperties.dataObject.ymin
                tooltiptext: qsTr("y from")
                onValueModified: function(newValue: real): void {
                    chartProperties.dataObject.ymin = newValue;
                }
                implicitWidth: 170
                units: chartProperties.dataObject.yLabel
            }

            FloatSpinBox {
                id: ymaxFloatBox
                min: chartProperties.dataObject.yLowLimit
                max: chartProperties.dataObject.yHighLimit
                value: chartProperties.dataObject.ymax
                tooltiptext: qsTr("y to")
                onValueModified: function(newValue: real): void {
                    chartProperties.dataObject.ymax = newValue;
                }
                implicitWidth: 170
                units: chartProperties.dataObject.yLabel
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
            spacing: 5

            TitledCombo {
                tooltip: qsTr("Y axis mode")
                model: ["Linear", "Log"]

                currentIndex: chartProperties.dataObject.mode
                onActivated: function(index: int) { chartProperties.dataObject.mode = index; }
            }

            Design.Button {
                implicitHeight: 44
                text: "normalize"
                checkable: true
                checked: chartProperties.dataObject.normalized
                onCheckedChanged: chartProperties.dataObject.normalized = checked


                Design.ToolTip.visible: hovered
                Design.ToolTip.text: qsTr("normalize data")
            }

            Item {
                width: 1
                height: 1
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
}
