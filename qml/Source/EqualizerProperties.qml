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
import OpenForkMeasure.Design as Design
import QtCore
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts

import OpenForkMeasure
import OpenForkMeasure.Elements

Item {
    id: equalizerProperties
    property var dataObject
    readonly property Equalizer dataObjectData: dataObject.data
    readonly property int elementWidth: 200
    property string saveas: "ofm"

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
                Layout.fillWidth: true

                DropDown {
                    id: modeSelect
                    model: equalizerProperties.dataObjectData.modes
                    currentIndex: equalizerProperties.dataObjectData.mode
                    displayText: (equalizerProperties.dataObjectData.mode === InputOptions.LFT ? "LTW" : (modeSelect.width > 120 ? "Power:" : "") + currentText)
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("Transfrom mode")
                    onActivated: function(index: int) { equalizerProperties.dataObjectData.mode = index; }
                    implicitWidth: equalizerProperties.elementWidth
                }

                DropDown {
                    model: [44100, 48000, 96000, 192000]
                    currentIndex: model.indexOf(equalizerProperties.dataObjectData.sampleRate)
                    onActivated: function(index: int) { equalizerProperties.dataObjectData.sampleRate = valueAt(index); }

                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("Sample rate")
                    implicitWidth: equalizerProperties.elementWidth
                }

                SelectableSpinBox {
                    value: equalizerProperties.dataObjectData.size
                    onValueModified: equalizerProperties.dataObjectData.size = value
                    from: 1
                    to: 32
                    editable: true

                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("filter count")
                }

                ColorPicker {
                    Layout.margins: 0
                    color: equalizerProperties.dataObjectData.color

                    onColorEdited: function(selectedColor: color) { equalizerProperties.dataObjectData.color = selectedColor; }
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("series color")
                }

                NameField {
                    target: equalizerProperties.dataObject
                    implicitWidth: equalizerProperties.elementWidth - 30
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
                    implicitWidth: equalizerProperties.elementWidth

                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("export data")

                    onActivated: function() {
                        equalizerProperties.saveas = "ofm";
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
        defaultSuffix: equalizerProperties.saveas
        onAccepted: {
            switch (equalizerProperties.saveas) {
                case "ofm":
                    equalizerProperties.dataObjectData.save(fileDialog.selectedFile);
                    break;
            }
        }
    }
}
