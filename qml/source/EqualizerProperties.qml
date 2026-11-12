/**
 *  OSM
 *  Copyright (C) 2024  Pavel Smokotnin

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
import QtQuick.Dialogs
import QtQuick.Layouts

import OpenForkMeasure
import OpenForkMeasure.Elements

Item {
    property var dataObject
    property var dataObjectData : dataObject.data
    readonly property int elementWidth: 200
    property string saveas: "osm"

    ScrollView {
        id: propertiesScroll
        anchors.fill: parent
        clip: true
        contentWidth: availableWidth
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

        ColumnLayout {
            spacing: 8
            width: propertiesScroll.availableWidth

            ResponsiveFlow {
                Layout.fillWidth: true

                DropDown {
                    id: modeSelect
                    model: dataObjectData.modes
                    currentIndex: dataObjectData.mode
                    displayText: (dataObjectData.mode === Measurement.LFT ? "LTW" : (modeSelect.width > 120 ? "Power:" : "") + currentText)
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Transfrom mode")
                    onCurrentIndexChanged: dataObjectData.mode = currentIndex;
                    implicitWidth: elementWidth
                }

                DropDown {
                    model: [44100, 48000, 96000, 192000]
                    currentIndex: model.indexOf(dataObjectData.sampleRate)
                    onCurrentValueChanged: dataObjectData.sampleRate = currentValue;

                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Sample rate")
                    implicitWidth: elementWidth
                }

                SelectableSpinBox {
                    value: dataObjectData.size
                    onValueChanged: dataObjectData.size = value
                    from: 1
                    to: 32
                    editable: true

                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("filter count")
                }

                ColorPicker {
                    Layout.margins: 0

                    onColorChanged: {
                        dataObjectData.color = color
                    }

                    Component.onCompleted: {
                        color = dataObjectData.color
                    }
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("series color")
                }

                NameField {
                    target: dataObject
                    implicitWidth: elementWidth - 30
                    Layout.minimumWidth: 100
                    Layout.alignment: Qt.AlignVCenter
                }

                ResponsiveFlow {
                    Layout.fillWidth: true
                }
            }

            ResponsiveFlow {
                Layout.fillWidth: true

                DropDown {
                    model: ["OpenForkMeasure"]
                    displayText: qsTr("Export to");
                    implicitWidth: elementWidth

                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("export data")

                    onActivated: function() {
                        saveas = "osm";
                        fileDialog.open();
                    }
                }

                Item {
                    Layout.fillWidth: true
                }
            }
        }
    }

    FileDialog {
        id: fileDialog
        fileMode: FileDialog.SaveFile
        title: "Please choose a file's name"
        currentFolder: StandardPaths.standardLocations(StandardPaths.HomeLocation)[0]
        defaultSuffix: saveas
        onAccepted: {
            switch (saveas) {
                case "osm":
                    dataObjectData.save(fileDialog.selectedFile);
                    break;
            }
        }
    }
}
