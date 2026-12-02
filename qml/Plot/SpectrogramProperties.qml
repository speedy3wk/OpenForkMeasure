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
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

import OpenForkMeasure.Elements
import OpenForkMeasure
import OpenForkMeasure.Design as Design

Item {
    id: chartProperties

    required property SpectrogramPlot dataObject
    required property SourceList sources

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

                TitledCombo {
                    id: sourcePicker

                    objectName: "spectrogramSource"
                    tooltip: qsTr("show only this source")
                    implicitWidth: 160
                    enabled: sourcePicker.count > 0
                    currentValue: chartProperties.dataObject.selected[0]
                    displayText: sourcePicker.currentIndex >= 0 ? sourcePicker.currentText : sourcePicker.enabled ? qsTr("Select source") : qsTr("No sources")
                    textRole: "title"
                    valueRole: "uuid"

                    model: SourceModel {
                        id: sourceModel

                        unrollGroups: true
                        list: chartProperties.sources
                    }

                    onActivated: function (index: int): void {
                        chartProperties.dataObject.selected = [sourceModel.get(index)];
                    }
                }

                Design.SpinBox {
                    objectName: "spectrogramHistory"
                    value: chartProperties.dataObject.historySeconds
                    from: 1
                    to: 60
                    editable: true
                    implicitWidth: 170
                    Accessible.name: qsTr("Spectrogram history")
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("History duration; longer windows average spectral power within time bins")
                    textFromValue: function (value: int, locale: var): string {
                        return qsTr("%1 s history").arg(value);
                    }
                    valueFromText: function (text: string, locale: var): int {
                        return parseInt(text);
                    }

                    onValueModified: chartProperties.dataObject.historySeconds = value
                }

                Design.SpinBox {
                    value: chartProperties.dataObject.xmin
                    from: chartProperties.dataObject.xLowLimit
                    to: chartProperties.dataObject.xHighLimit
                    editable: true
                    implicitWidth: 170
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("x from")
                    textFromValue: function (value: int, locale: var): string {
                        return Number(value) + " Hz";
                    }
                    valueFromText: function (text: string, locale: var): int {
                        return parseInt(text);
                    }

                    onValueModified: chartProperties.dataObject.xmin = value
                }

                Design.SpinBox {
                    value: chartProperties.dataObject.xmax
                    from: chartProperties.dataObject.xLowLimit
                    to: chartProperties.dataObject.xHighLimit
                    editable: true
                    implicitWidth: 170
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("x to")
                    textFromValue: function (value: int, locale: var): string {
                        return Number(value) + " Hz";
                    }
                    valueFromText: function (text: string, locale: var): int {
                        return parseInt(text);
                    }

                    onValueModified: chartProperties.dataObject.xmax = value
                }

                Design.Button {
                    compact: true
                    font.family: Design.Theme.iconFontFamily
                    text: "\ue809"
                    Accessible.name: qsTr("Pause spectrogram")
                    implicitWidth: 60
                    checkable: true
                    checked: !chartProperties.dataObject.active
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("pause")

                    onCheckedChanged: {
                        chartProperties.dataObject.active = !checked;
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

                Design.Button {
                    id: timeRangeButton

                    objectName: "spectrogramRangeToggle"
                    compact: true
                    text: qsTr("View range")
                    checkable: true
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("Show controls for a selected part of the history")
                }

                SourceExportDialog {
                    id: fileDialog

                    objectName: "spectrogramExportDialog"
                    captureTarget: chartProperties.dataObject.parent as VariableChart
                }
            }

            ResponsiveFlow {
                visible: timeRangeButton.checked

                Design.SpinBox {
                    objectName: "spectrogramYMin"
                    value: Math.min(chartProperties.dataObject.ymin, to)
                    from: chartProperties.dataObject.yLowLimit
                    to: Math.min(chartProperties.dataObject.historySeconds, Math.max(from, Math.ceil(chartProperties.dataObject.ymax) - 1))
                    editable: true
                    implicitWidth: 170
                    Accessible.name: qsTr("View range from")
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("Visible range starts this many seconds ago")
                    textFromValue: function (value: int, locale: var): string {
                        return qsTr("%1 s from").arg(value);
                    }
                    valueFromText: function (text: string, locale: var): int {
                        return parseInt(text);
                    }

                    onValueModified: chartProperties.dataObject.ymin = value
                }

                Design.SpinBox {
                    objectName: "spectrogramYMax"
                    value: Math.max(from, Math.min(chartProperties.dataObject.ymax, to))
                    from: Math.min(to, Math.max(chartProperties.dataObject.yLowLimit, Math.floor(chartProperties.dataObject.ymin) + 1))
                    to: chartProperties.dataObject.historySeconds
                    editable: true
                    implicitWidth: 170
                    Accessible.name: qsTr("View range to")
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("Visible range ends this many seconds ago")
                    textFromValue: function (value: int, locale: var): string {
                        return qsTr("%1 s to").arg(value);
                    }
                    valueFromText: function (text: string, locale: var): int {
                        return parseInt(text);
                    }

                    onValueModified: chartProperties.dataObject.ymax = value
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: Design.Theme.spacingSmall

                Design.Divider {
                }

                Design.SectionHeader {
                    text: qsTr("Display")
                }

                ResponsiveFlow {
                    TitledCombo {
                        title: qsTr("ppo")
                        tooltip: qsTr("points per octave")
                        implicitWidth: 110
                        model: [1, 3, 6, 12, 24, 48]
                        currentIndex: model.indexOf(chartProperties.dataObject.pointsPerOctave)

                        onActivated: function (index: int) {
                            chartProperties.dataObject.pointsPerOctave = model[index];
                        }
                    }

                    Design.SpinBox {
                        objectName: "spectrogramFloor"
                        value: chartProperties.dataObject.floor
                        from: -200
                        to: chartProperties.dataObject.min - 1
                        editable: true
                        implicitWidth: 170
                        Accessible.name: qsTr("Spectrogram floor")
                        Design.ToolTip.visible: hovered
                        Design.ToolTip.text: qsTr("Levels at or below this threshold are transparent")
                        textFromValue: function (value: int, locale: var): string {
                            return qsTr("%1 dB floor").arg(value);
                        }
                        valueFromText: function (text: string, locale: var): int {
                            return parseInt(text);
                        }

                        onValueModified: chartProperties.dataObject.floor = value
                    }

                    Design.SpinBox {
                        value: chartProperties.dataObject.min
                        from: chartProperties.dataObject.floor + 1
                        to: chartProperties.dataObject.mid - 1
                        editable: true
                        implicitWidth: 170
                        Design.ToolTip.visible: hovered
                        Design.ToolTip.text: qsTr("min dB point")
                        textFromValue: function (value: int, locale: var): string {
                            return Number(value) + " dB";
                        }
                        valueFromText: function (text: string, locale: var): int {
                            return parseInt(text);
                        }

                        onValueModified: chartProperties.dataObject.min = value

                        Rectangle {
                            color: Design.Theme.chartSeries1
                            anchors.fill: parent
                            anchors.margins: 1
                            radius: Design.Theme.radiusSmall
                            opacity: 0.15
                        }
                    }

                    Design.SpinBox {
                        value: chartProperties.dataObject.mid
                        from: chartProperties.dataObject.min + 1
                        to: chartProperties.dataObject.max - 1
                        editable: true
                        implicitWidth: 170
                        Design.ToolTip.visible: hovered
                        Design.ToolTip.text: qsTr("mid dB point")
                        textFromValue: function (value: int, locale: var): string {
                            return Number(value) + " dB";
                        }
                        valueFromText: function (text: string, locale: var): int {
                            return parseInt(text);
                        }

                        onValueModified: chartProperties.dataObject.mid = value

                        Rectangle {
                            color: Design.Theme.chartSeries2
                            anchors.fill: parent
                            anchors.margins: 1
                            radius: Design.Theme.radiusSmall
                            opacity: 0.15
                        }
                    }

                    Design.SpinBox {
                        objectName: "spectrogramColorMax"
                        value: chartProperties.dataObject.max
                        from: chartProperties.dataObject.mid + 1
                        to: 20
                        editable: true
                        implicitWidth: 170
                        Design.ToolTip.visible: hovered
                        Design.ToolTip.text: qsTr("max dB point")
                        textFromValue: function (value: int, locale: var): string {
                            return Number(value) + " dB";
                        }
                        valueFromText: function (text: string, locale: var): int {
                            return parseInt(text);
                        }

                        onValueModified: chartProperties.dataObject.max = value

                        Rectangle {
                            color: Design.Theme.chartSeries3
                            anchors.fill: parent
                            anchors.margins: 1
                            radius: Design.Theme.radiusSmall
                            opacity: 0.15
                        }
                    }
                }
            }
        }
    }
}
