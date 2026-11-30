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
import QtQuick.Controls.Basic as Basic
import QtQuick.Layouts
import QtQuick.Dialogs

import OpenForkMeasure
import OpenForkMeasure.Elements
import OpenForkMeasure.Design as Design

Item {
    id: storedProperties
    property var dataObject
    readonly property Stored dataObjectData: dataObject.data
    property string saveas: "ofm"
    readonly property int controlHeight: 44

    Design.ScrollView {
        id: propertiesScroll
        anchors.fill: parent
        clip: true
        Basic.ScrollBar.horizontal.policy: Basic.ScrollBar.AlwaysOff

        ColumnLayout {
            width: propertiesScroll.availableWidth
            spacing: 10

            Flow {
                Layout.fillWidth: true
                Layout.preferredHeight: childrenRect.height
                spacing: 8

                FloatSpinBox {
                    id: gainSpinBox
                    width: 160
                    height: storedProperties.controlHeight
                    value: storedProperties.dataObjectData.gain
                    from: -30
                    to: 30
                    units: "dB"
                    onValueModified: function(newValue: real) { storedProperties.dataObjectData.gain = newValue; }
                    tooltiptext: qsTr("adjust gain")
                }

                FloatSpinBox {
                    id: delaySpinBox
                    width: 160
                    height: storedProperties.controlHeight
                    value: storedProperties.dataObjectData.delay
                    from: -100
                    to: 100
                    units: "ms"
                    onValueModified: function(newValue: real) { storedProperties.dataObjectData.delay = newValue; }
                    tooltiptext: qsTr("adjust delay")
                }

                ColorPicker {
                    id: colorPicker

                    width: 32
                    height: 32
                    color: storedProperties.dataObjectData.color

                    onColorEdited: function(selectedColor: color) { storedProperties.dataObjectData.color = selectedColor; }
                }

                NameField {
                    width: 180
                    height: storedProperties.controlHeight
                    target: storedProperties.dataObject
                }
            }

            Flow {
                Layout.fillWidth: true
                Layout.preferredHeight: childrenRect.height
                spacing: 8

                Design.Button {
                    text: "flip"
                    width: 72
                    height: storedProperties.controlHeight
                    checkable: true
                    checked: storedProperties.dataObjectData.inverse
                    onCheckedChanged: storedProperties.dataObjectData.inverse = checked


                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("inverse magnitude data")
                }

                Design.Button {
                    text: "Ø"
                    width: 56
                    height: storedProperties.controlHeight
                    checkable: true
                    checked: storedProperties.dataObjectData.polarity
                    onCheckedChanged: storedProperties.dataObjectData.polarity = checked


                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("inverse polarity")
                }

                Design.Button {
                    text: "100%"
                    width: 88
                    height: storedProperties.controlHeight
                    checkable: true
                    checked: storedProperties.dataObjectData.ignoreCoherence
                    onCheckedChanged: storedProperties.dataObjectData.ignoreCoherence = checked


                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("ignore coherence")
                }

                DropDown {
                    displayText: qsTr("Save data as");

                    width: 170
                    height: storedProperties.controlHeight
                    model: [{text: "OpenForkMeasure", format: "ofm"}, {text: "cal", format: "cal"},
                            {text: "txt", format: "txt"}, {text: "csv", format: "csv"},
                            {text: "frd", format: "frd"}, {text: "wav", format: "wav"}]
                    textRole: "text"
                    valueRole: "format"

                    onActivated: function() {
                        storedProperties.saveas = currentValue;
                        fileDialog.open();
                    }

                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("export data")

                    enabled: storedProperties.dataObjectData.objectName === "Stored"
                    visible: storedProperties.dataObjectData.objectName === "Stored"
                }
            }

            Design.TextArea {
                id:ta
                Layout.fillWidth: true
                Layout.preferredHeight: Math.max(96, implicitHeight)
                Layout.topMargin: 12
                padding: 10
                topInset: 0
                bottomInset: 0
                leftInset: 0
                rightInset: 0
                placeholderText: qsTr("notes")
                text: storedProperties.dataObjectData.notes;
                onTextChanged: storedProperties.dataObjectData.notes = text;
                font.italic: true
                wrapMode: TextEdit.WrapAnywhere
                selectByMouse: true
                color: Design.Theme.foreground
                placeholderTextColor: Design.Theme.secondary
                background: Rectangle {
                    radius: Design.Theme.radiusMedium
                    color: Design.Theme.background
                    border.color: ta.activeFocus ? Design.Theme.accent : Design.Theme.border
                    border.width: ta.activeFocus ? 2 : 1
                }
                Keys.onEscapePressed: {
                    focus = false;
                }
            }
        }
    }

    FileDialog {
        id: fileDialog
        fileMode: FileDialog.SaveFile
        title: "Please choose a file's name"
        currentFolder: StandardPaths.standardLocations(StandardPaths.HomeLocation)[0]
        defaultSuffix: storedProperties.saveas
        onAccepted: {
            switch (storedProperties.saveas) {
                case "ofm":
                    storedProperties.dataObjectData.save(fileDialog.selectedFile);
                    break;
                case "cal":
                    storedProperties.dataObjectData.saveCal(fileDialog.selectedFile);
                    break;
                case "txt":
                    storedProperties.dataObjectData.saveTXT(fileDialog.selectedFile);
                    break;
                case "csv":
                    storedProperties.dataObjectData.saveCSV(fileDialog.selectedFile);
                    break;
                case "frd":
                    storedProperties.dataObjectData.saveFRD(fileDialog.selectedFile);
                    break;
                case "wav":
                    storedProperties.dataObjectData.saveWAV(fileDialog.selectedFile);
                    break;
            }
        }
    }
}

/*##^##
Designer {
    D{i:0;autoSize:true;height:480;width:640}
}
##^##*/
