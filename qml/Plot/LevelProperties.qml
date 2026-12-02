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
import QtQuick.Controls.Basic
import QtQuick.Layouts

import OpenForkMeasure.Elements
import OpenForkMeasure
import OpenForkMeasure.Design as Design

Item {
    id: chartProperties

    required property LevelPlot dataObject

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
                spacing: 8

                Design.DoubleSpinBox {
                    id: xminFloatBox

                    min: chartProperties.dataObject.xLowLimit
                    max: chartProperties.dataObject.xHighLimit
                    value: chartProperties.dataObject.xmin
                    tooltiptext: qsTr("x from")
                    implicitWidth: 170
                    units: chartProperties.dataObject.xLabel

                    onValueModified: function (newValue: real) {
                        chartProperties.dataObject.xmin = newValue;
                    }
                }

                Design.DoubleSpinBox {
                    id: xmaxFloatBox

                    min: chartProperties.dataObject.xLowLimit
                    max: chartProperties.dataObject.xHighLimit
                    value: chartProperties.dataObject.xmax
                    tooltiptext: qsTr("x to")
                    implicitWidth: 170
                    units: chartProperties.dataObject.xLabel

                    onValueModified: function (newValue: real) {
                        chartProperties.dataObject.xmax = newValue;
                    }
                }

                Design.DoubleSpinBox {
                    id: yminFloatBox

                    min: chartProperties.dataObject.yLowLimit
                    max: chartProperties.dataObject.yHighLimit
                    value: chartProperties.dataObject.ymin
                    tooltiptext: qsTr("y from")
                    implicitWidth: 170
                    units: chartProperties.dataObject.yLabel

                    onValueModified: function (newValue: real) {
                        chartProperties.dataObject.ymin = newValue;
                    }
                }

                Design.DoubleSpinBox {
                    id: ymaxFloatBox

                    min: chartProperties.dataObject.yLowLimit
                    max: chartProperties.dataObject.yHighLimit
                    value: chartProperties.dataObject.ymax
                    tooltiptext: qsTr("y to")
                    implicitWidth: 170
                    units: chartProperties.dataObject.yLabel

                    onValueModified: function (newValue: real) {
                        chartProperties.dataObject.ymax = newValue;
                    }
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
                DropDown {
                    implicitWidth: 100
                    model: chartProperties.dataObject.availableTypes
                    currentIndex: model.indexOf(chartProperties.dataObject.type)
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("type")

                    onActivated: function (index) {
                        chartProperties.dataObject.type = model[index];
                    }
                }

                TitledCombo {
                    id: type

                    objectName: "levelScale"
                    implicitWidth: 100
                    model: ["dBFs", "SPL"]
                    visible: chartProperties.dataObject.type === "RMS"
                    currentIndex: chartProperties.dataObject.mode === LevelOptions.SPL ? 1 : 0
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("scale")

                    onActivated: function (index: int): void {
                        chartProperties.dataObject.mode = index === 1 ? LevelOptions.SPL : LevelOptions.DBFS;
                    }
                }

                DropDown {
                    implicitWidth: 100
                    model: chartProperties.dataObject.availableCurves
                    currentIndex: model.indexOf(chartProperties.dataObject.curve)
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("weighting")

                    onActivated: function (index) {
                        chartProperties.dataObject.curve = model[index];
                    }
                }

                DropDown {
                    implicitWidth: 100
                    model: chartProperties.dataObject.availableTimes
                    currentIndex: model.indexOf(chartProperties.dataObject ? chartProperties.dataObject.time : "")
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("time")

                    onActivated: function (index) {
                        chartProperties.dataObject.time = model[index];
                    }
                }

                Design.Button {
                    compact: true
                    text: qsTr("pause")
                    checkable: true
                    checked: chartProperties.dataObject.pause
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("pause updating")

                    onCheckedChanged: chartProperties.dataObject.pause = checked
                }

                Item {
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
