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
    required property SpectrogramPlot dataObject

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
                objectName: "spectrogramHistory"
                value: chartProperties.dataObject.historySeconds
                onValueModified: chartProperties.dataObject.historySeconds = value
                from: 1
                to: 60
                editable: true
                implicitWidth: 170
                Accessible.name: qsTr("Spectrogram history")
                Design.ToolTip.visible: hovered
                Design.ToolTip.text: qsTr("History duration; longer windows average spectral power within time bins")
                textFromValue: function(value: int, locale: var): string {
                    return qsTr("%1 s history").arg(value)
                }
                valueFromText: function(text: string, locale: var): int {
                    return parseInt(text)
                }
            }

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

            Design.Button {
                implicitHeight: 44
                font.family: Design.Theme.iconFontFamily
                text: "\ue809"
                implicitWidth: 60
                checkable: true
                checked: !chartProperties.dataObject.active
                onCheckedChanged: {
                    chartProperties.dataObject.active = !checked
                }
                Design.ToolTip.visible: hovered
                Design.ToolTip.text: qsTr("pause")
            }

            Item {
                width: 5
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

            Design.Button {
                id: timeRangeButton
                objectName: "spectrogramRangeToggle"
                implicitHeight: 44
                text: qsTr("View range")
                checkable: true
                Design.ToolTip.visible: hovered
                Design.ToolTip.text: qsTr("Show controls for a selected part of the history")
            }
        }
        ResponsiveFlow {
            SelectableSpinBox {
                objectName: "spectrogramYMin"
                visible: timeRangeButton.checked
                value: Math.min(chartProperties.dataObject.ymin, to)
                onValueModified: chartProperties.dataObject.ymin = value
                from: chartProperties.dataObject.yLowLimit
                to: Math.min(chartProperties.dataObject.historySeconds, Math.max(from, Math.ceil(chartProperties.dataObject.ymax) - 1))
                editable: true
                implicitWidth: 170
                Accessible.name: qsTr("View range from")
                Design.ToolTip.visible: hovered
                Design.ToolTip.text: qsTr("Visible range starts this many seconds ago")
                textFromValue: function(value: int, locale: var): string {
                    return qsTr("%1 s from").arg(value)
                }
                valueFromText: function(text: string, locale: var): int {
                    return parseInt(text)
                }
            }

            SelectableSpinBox {
                objectName: "spectrogramYMax"
                visible: timeRangeButton.checked
                value: Math.max(from, Math.min(chartProperties.dataObject.ymax, to))
                onValueModified: chartProperties.dataObject.ymax = value
                from: Math.min(to, Math.max(chartProperties.dataObject.yLowLimit, Math.floor(chartProperties.dataObject.ymin) + 1))
                to: chartProperties.dataObject.historySeconds
                editable: true
                implicitWidth: 170
                Accessible.name: qsTr("View range to")
                Design.ToolTip.visible: hovered
                Design.ToolTip.text: qsTr("Visible range ends this many seconds ago")
                textFromValue: function(value: int, locale: var): string {
                    return qsTr("%1 s to").arg(value)
                }
                valueFromText: function(text: string, locale: var): int {
                    return parseInt(text)
                }
            }

            TitledCombo {
                title: qsTr("ppo")
                tooltip: qsTr("points per octave")
                implicitWidth: 110
                model: [1, 3, 6, 12, 24, 48]
                currentIndex: model.indexOf(chartProperties.dataObject.pointsPerOctave);
                onActivated: function(index: int) { chartProperties.dataObject.pointsPerOctave = model[index]; }
            }

            SelectableSpinBox {
                objectName: "spectrogramFloor"
                value: chartProperties.dataObject.floor
                onValueModified: chartProperties.dataObject.floor = value
                from: -200
                to: chartProperties.dataObject.min - 1
                editable: true
                implicitWidth: 170
                Accessible.name: qsTr("Spectrogram floor")
                Design.ToolTip.visible: hovered
                Design.ToolTip.text: qsTr("Levels at or below this threshold are transparent")
                textFromValue: function(value: int, locale: var): string {
                    return qsTr("%1 dB floor").arg(value)
                }
                valueFromText: function(text: string, locale: var): int {
                    return parseInt(text)
                }
            }

            SelectableSpinBox {
                value: chartProperties.dataObject.min
                onValueModified: chartProperties.dataObject.min = value
                from: chartProperties.dataObject.floor + 1
                to: chartProperties.dataObject.mid - 1
                editable: true
                Layout.fillWidth: true

                Design.ToolTip.visible: hovered
                Design.ToolTip.text: qsTr("min dB point")

                textFromValue: function(value: int, locale: var): string {
                    return Number(value) + "dB"
                }

                valueFromText: function(text: string, locale: var): int {
                    return parseInt(text)
                }
                Rectangle {
                    color: Design.Theme.chartSeries1
                    anchors.fill: parent
                    anchors.margins: 1
                    radius: Design.Theme.radiusSmall
                    opacity: 0.15
                }
            }

            SelectableSpinBox {
                value: chartProperties.dataObject.mid
                onValueModified: chartProperties.dataObject.mid = value
                from: chartProperties.dataObject.min + 1
                to: chartProperties.dataObject.max - 1
                editable: true
                Layout.fillWidth: true

                Design.ToolTip.visible: hovered
                Design.ToolTip.text: qsTr("mid dB point")

                textFromValue: function(value: int, locale: var): string {
                    return Number(value) + "dB"
                }

                valueFromText: function(text: string, locale: var): int {
                    return parseInt(text)
                }

                Rectangle {
                    color: Design.Theme.chartSeries2
                    anchors.fill: parent
                    anchors.margins: 1
                    radius: Design.Theme.radiusSmall
                    opacity: 0.15
                }
            }

            SelectableSpinBox {
                value: chartProperties.dataObject.max
                onValueModified: chartProperties.dataObject.max = value
                from: chartProperties.dataObject.mid + 1
                to: 20
                editable: true
                Layout.fillWidth: true

                Design.ToolTip.visible: hovered
                Design.ToolTip.text: qsTr("max dB point")

                textFromValue: function(value: int, locale: var): string {
                    return Number(value) + "dB"
                }

                valueFromText: function(text: string, locale: var): int {
                    return parseInt(text)
                }

                Rectangle {
                    color: Design.Theme.chartSeries3
                    anchors.fill: parent
                    anchors.margins: 1
                    radius: Design.Theme.radiusSmall
                    opacity: 0.15
                }
            }

            ResponsiveFlow {
                Layout.fillWidth: true
            }

            TitledCombo {
                objectName: "spectrogramSource"
                tooltip: qsTr("show only this source")
                model: SourceModel {
                    unrollGroups: true
                    list: Sources
                }
                implicitWidth: 160
                function selectedIndex(): int {
                    return model.count && chartProperties.dataObject.selected.length ? model.indexOf(chartProperties.dataObject.selected[0]) : -1;
                }
                currentIndex: selectedIndex()
                textRole: "title"
                valueRole: "source"
                onActivated: function(index) {
                    chartProperties.dataObject.selected = [model.get(index)];
                    currentIndex = Qt.binding(selectedIndex);
                }
            }

            FileDialog {
                id: fileDialog
                objectName: "spectrogramExportDialog"
                fileMode: FileDialog.SaveFile
                title: "Please choose a file's name"
                currentFolder: StandardPaths.standardLocations(StandardPaths.HomeLocation)[0]
                defaultSuffix: "png"
                onAccepted: {
                    const chart = chartProperties.dataObject.parent as VariableChart;
                    chart.grabToImage(function(result: var): void {
                        result.saveToFile(chart.urlForGrab(fileDialog.selectedFile));
                    });
                }
            }
        }
      }
    }
}
