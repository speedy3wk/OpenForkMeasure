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
            spacing: 8

            SelectableSpinBox {
                objectName: "spectrogramHistory"
                value: dataObject.historySeconds
                onValueModified: dataObject.historySeconds = value
                from: 1
                to: 60
                editable: true
                implicitWidth: 170
                Accessible.name: qsTr("Spectrogram history")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("History duration; longer windows average spectral power within time bins")
                textFromValue: function(value, locale) {
                    return qsTr("%1 s history").arg(value)
                }
                valueFromText: function(text, locale) {
                    return parseInt(text)
                }
            }

            SelectableSpinBox {
                value: dataObject.xmin
                onValueChanged: dataObject.xmin = value
                from: dataObject.xLowLimit
                to: dataObject.xHighLimit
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
                value: dataObject.xmax
                onValueChanged: dataObject.xmax = value
                from: dataObject.xLowLimit
                to: dataObject.xHighLimit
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

            Design.Button {
                implicitHeight: 44
                font.family: "Osm"
                text: "\ue809"
                implicitWidth: 60
                checkable: true
                checked: !dataObject.active
                onCheckedChanged: {
                    dataObject.active = !checked
                }
                ToolTip.visible: hovered
                ToolTip.text: qsTr("pause")
            }

            Item {
                width: 5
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

            Design.Button {
                id: timeRangeButton
                objectName: "spectrogramRangeToggle"
                implicitHeight: 44
                text: qsTr("View range")
                checkable: true
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Show controls for a selected part of the history")
            }
        }
        ResponsiveFlow {
            SelectableSpinBox {
                objectName: "spectrogramYMin"
                visible: timeRangeButton.checked
                value: Math.min(dataObject.ymin, to)
                onValueModified: dataObject.ymin = value
                from: dataObject.yLowLimit
                to: Math.min(dataObject.historySeconds, Math.max(from, Math.ceil(dataObject.ymax) - 1))
                editable: true
                implicitWidth: 170
                Accessible.name: qsTr("View range from")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Visible range starts this many seconds ago")
                textFromValue: function(value, locale) {
                    return qsTr("%1 s from").arg(value)
                }
                valueFromText: function(text, locale) {
                    return parseInt(text)
                }
            }

            SelectableSpinBox {
                objectName: "spectrogramYMax"
                visible: timeRangeButton.checked
                value: Math.max(from, Math.min(dataObject.ymax, to))
                onValueModified: dataObject.ymax = value
                from: Math.min(to, Math.max(dataObject.yLowLimit, Math.floor(dataObject.ymin) + 1))
                to: dataObject.historySeconds
                editable: true
                implicitWidth: 170
                Accessible.name: qsTr("View range to")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Visible range ends this many seconds ago")
                textFromValue: function(value, locale) {
                    return qsTr("%1 s to").arg(value)
                }
                valueFromText: function(text, locale) {
                    return parseInt(text)
                }
            }

            TitledCombo {
                title: qsTr("ppo")
                tooltip: qsTr("points per octave")
                implicitWidth: 110
                model: [1, 3, 6, 12, 24, 48]
                Component.onCompleted: {
                    currentIndex = model.indexOf(dataObject.pointsPerOctave);
                }
                currentIndex: model.indexOf(dataObject.pointsPerOctave);
                onCurrentIndexChanged: dataObject.pointsPerOctave = model[currentIndex];
            }

            SelectableSpinBox {
                objectName: "spectrogramFloor"
                value: dataObject.floor
                onValueModified: dataObject.floor = value
                from: -200
                to: dataObject.min - 1
                editable: true
                implicitWidth: 170
                Accessible.name: qsTr("Spectrogram floor")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Levels at or below this threshold are transparent")
                textFromValue: function(value, locale) {
                    return qsTr("%1 dB floor").arg(value)
                }
                valueFromText: function(text, locale) {
                    return parseInt(text)
                }
            }

            SelectableSpinBox {
                value: dataObject.min
                onValueChanged: dataObject.min = value
                from: dataObject.floor + 1
                to: dataObject.mid - 1
                editable: true
                Layout.fillWidth: true

                ToolTip.visible: hovered
                ToolTip.text: qsTr("min dB point")

                textFromValue: function(value, locale) {
                    return Number(value) + "dB"
                }

                valueFromText: function(text, locale) {
                    return parseInt(text)
                }
                Rectangle {
                    color: "#2196F3"
                    anchors.fill: parent
                    anchors.margins: 1
                    radius: 4
                    opacity: 0.15
                }
            }

            SelectableSpinBox {
                value: dataObject.mid
                onValueChanged: dataObject.mid = value
                from: dataObject.min + 1
                to: dataObject.max - 1
                editable: true
                Layout.fillWidth: true

                ToolTip.visible: hovered
                ToolTip.text: qsTr("mid dB point")

                textFromValue: function(value, locale) {
                    return Number(value) + "dB"
                }

                valueFromText: function(text, locale) {
                    return parseInt(text)
                }

                Rectangle {
                    color: "#8BC34A"
                    anchors.fill: parent
                    anchors.margins: 1
                    radius: 4
                    opacity: 0.15
                }
            }

            SelectableSpinBox {
                value: dataObject.max
                onValueChanged: dataObject.max = value
                from: dataObject.mid + 1
                to: 20
                editable: true
                Layout.fillWidth: true

                ToolTip.visible: hovered
                ToolTip.text: qsTr("max dB point")

                textFromValue: function(value, locale) {
                    return Number(value) + "dB"
                }

                valueFromText: function(text, locale) {
                    return parseInt(text)
                }

                Rectangle {
                    color: "#F44336"
                    anchors.fill: parent
                    anchors.margins: 1
                    radius: 4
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
                function selectedIndex() {
                    return model.count && dataObject.selected.length ? model.indexOf(dataObject.selected[0]) : -1;
                }
                currentIndex: selectedIndex()
                textRole: "title"
                valueRole: "source"
                onActivated: function(index) {
                    dataObject.selected = [model.get(index)];
                    currentIndex = Qt.binding(selectedIndex);
                }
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
