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
    required property GroupDelayPlot dataObject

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
                    objectName: "delayYMin"
                    step: 1.0
                    decimals: 0
                    valueScale: chartProperties.dataObject.yScale
                    value: chartProperties.dataObject.ymin
                    onValueModified: function(newValue: real) { chartProperties.dataObject.ymin = newValue; }
                    from: chartProperties.dataObject.yLowLimit
                    to: chartProperties.dataObject.yHighLimit
                    editable: true
                    implicitWidth: 170
                    Layout.fillWidth: true
                    tooltiptext: qsTr("y from")
                    units: chartProperties.dataObject.yLabel
                }

                FloatSpinBox {
                    id: ymaxFloatBox
                    objectName: "delayYMax"
                    step: 1.0
                    decimals: 0
                    valueScale: chartProperties.dataObject.yScale
                    value: chartProperties.dataObject.ymax
                    onValueModified: function(newValue: real) { chartProperties.dataObject.ymax = newValue; }
                    min: chartProperties.dataObject.yLowLimit
                    max: chartProperties.dataObject.yHighLimit
                    implicitWidth: 170
                    Layout.fillWidth: true
                    tooltiptext: qsTr("y to")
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
                    onActivated: function(index: int) { chartProperties.dataObject.pointsPerOctave = model[index]; }
                }

                Design.CheckBox {
                    id: coherence
                    text: qsTr("use coherence")
                    Layout.fillWidth: true
                    checked: chartProperties.dataObject.coherence
                    onCheckStateChanged: chartProperties.dataObject.coherence = checked

                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("use coherence as alpha channel")
                }

                FloatSpinBox {
                    width: 160
                    implicitWidth: 160
                    min: 0.0
                    max: 1.0
                    step: 0.05
                    value: chartProperties.dataObject.coherenceThreshold
                    tooltiptext: qsTr("coherence threshold")
                    onValueModified: function(newValue: real) { chartProperties.dataObject.coherenceThreshold = newValue; }
                    visible: coherence.checked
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
