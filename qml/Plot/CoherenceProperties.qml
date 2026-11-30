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
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Dialogs

import OpenForkMeasure.Elements
import OpenForkMeasure
import OpenForkMeasure.Design as Design

Item {
    id: chartProperties
    required property CoherencePlot dataObject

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

            FloatSpinBox {
                id: yminFloatBox
                min: chartProperties.dataObject.yLowLimit
                max: chartProperties.dataObject.yHighLimit
                value: chartProperties.dataObject.ymin
                tooltiptext: qsTr("y from")
                onValueModified: function(newValue: real) { chartProperties.dataObject.ymin = newValue; }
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
                onValueModified: function(newValue: real) { chartProperties.dataObject.ymax = newValue; }
                implicitWidth: 170
                Layout.fillWidth: true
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
            spacing: 8

            TitledCombo {
                title: qsTr("ppo")
                tooltip: qsTr("points per octave")
                Layout.fillWidth: true
                model: [1, 3, 6, 12, 24, 48]
                currentIndex: {
                    var ppo = chartProperties.dataObject.pointsPerOctave;
                    model.indexOf(ppo);
                }
                onActivated: function(index: int) {
                    chartProperties.dataObject.pointsPerOctave = model[index];
                }
            }

            Rectangle {
                width: 5
            }

            DropDown {
                id: type
                Layout.fillWidth: true
                model: ["normal", "squared", "SNR"]
                currentIndex: chartProperties.dataObject.type
                Design.ToolTip.visible: hovered
                Design.ToolTip.text: qsTr("value type")
                onActivated: function(index: int) { chartProperties.dataObject.type = index; }
            }

            Design.CheckBox {
                text: qsTr("threshold")
                checked: chartProperties.dataObject.showThreshold
                onCheckStateChanged: chartProperties.dataObject.showThreshold = checked

                Design.ToolTip.visible: hovered
                Design.ToolTip.text: qsTr("show coherence threshold line")
            }

            ColorPicker {
                id: colorPicker

                Layout.margins: 5
                color: chartProperties.dataObject.thresholdColor

                onColorEdited: function(selectedColor: color) { chartProperties.dataObject.thresholdColor = selectedColor; }
            }

            FloatSpinBox {
                id:threshold
                width: 200
                implicitWidth: 200
                fontSize: Design.Theme.fontSizeBodyLarge
                min: 0.0
                max: chartProperties.dataObject.ymax
                step: 0.05
                value: chartProperties.dataObject.threshold
                tooltiptext: qsTr("coherence threshold")
                onValueModified: function(newValue: real) { chartProperties.dataObject.threshold = newValue; }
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
}
