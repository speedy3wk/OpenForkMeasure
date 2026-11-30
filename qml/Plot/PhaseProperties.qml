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
    required property PhasePlot dataObject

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
                    id: rotate
                    objectName: "phaseRotate"
                    value: chartProperties.dataObject.rotate
                    onValueModified: {
                        if (Math.abs(value) > 180) {
                            value -= Math.abs(value) / value * 360;
                        }
                        chartProperties.dataObject.rotate = value;
                    }

                    from: -360
                    to: 360
                    wrap: true
                    editable: true
                    Layout.fillWidth: true

                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("rotate")

                    textFromValue: function(value: int, locale: var): string {
                        if (positivePeriod.currentIndex && value < 0) {
                            value += 360;
                        }
                        return Number(value) + "º"
                    }

                    valueFromText: function(text: string, locale: var): int {
                        return parseInt(text)
                    }

                    Connections {
                        target: chartProperties.dataObject
                        function onPositivePeriodChanged() {
                            const value = chartProperties.dataObject.rotate;
                            rotate.value = value + 0.1;
                            rotate.value = Qt.binding(function(): real {
                                return chartProperties.dataObject.rotate;
                            });
                        }
                    }
                }

                SelectableSpinBox {
                    value: chartProperties.dataObject.range
                    onValueModified: chartProperties.dataObject.range = value;
                    from: 1
                    to: 360
                    editable: true
                    Layout.fillWidth: true

                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("range")

                    textFromValue: function(value: int, locale: var): string {
                        return Number(value) + "º"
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
                    title: qsTr("ppo")
                    tooltip: qsTr("points per octave")
                    model: [1, 3, 6, 12, 24, 48]
                    Layout.fillWidth: true
                    currentIndex: {
                        var ppo = chartProperties.dataObject.pointsPerOctave;
                        model.indexOf(ppo);
                    }
                    onActivated: function(index: int) { chartProperties.dataObject.pointsPerOctave = model[index]; }
                }

                Design.ComboBox {
                    id: positivePeriod
                    model: ["±180º", "0..360º"]
                    Layout.fillWidth: true
                    onActivated: function(index: int) { chartProperties.dataObject.positivePeriod = index === 1; }
                    currentIndex: chartProperties.dataObject.positivePeriod
                }

                Design.CheckBox {
                    id: coherence
                    text: qsTr("use coherence")
                    checked: chartProperties.dataObject.coherence
                    onCheckStateChanged: chartProperties.dataObject.coherence = checked
                    Layout.fillWidth: true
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
