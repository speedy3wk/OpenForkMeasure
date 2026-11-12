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
import QtQuick.Controls.Basic as Basic
import QtQuick.Layouts
import QtQuick.Dialogs

import OpenForkMeasure
import OpenForkMeasure.Elements
import OpenForkMeasure.Design as Design

Item {
    id: storedProperties
    property var dataObject
    property var dataObjectData : dataObject.data
    property string saveas: "osm"
    readonly property int controlHeight: 44

    ScrollView {
        id: propertiesScroll
        anchors.fill: parent
        clip: true
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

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
                    height: controlHeight
                    value: dataObjectData.gain
                    from: -30
                    to: 30
                    units: "dB"
                    onValueChanged: dataObjectData.gain = value
                    tooltiptext: qsTr("adjust gain")
                }

                FloatSpinBox {
                    id: delaySpinBox
                    width: 160
                    height: controlHeight
                    value: dataObjectData.delay
                    from: -100
                    to: 100
                    units: "ms"
                    onValueChanged: dataObjectData.delay = value
                    tooltiptext: qsTr("adjust delay")
                }

                ColorPicker {
                    id: colorPicker

                    width: 32
                    height: 32

                    onColorChanged: {
                        dataObjectData.color = color
                    }
                    Component.onCompleted: {
                        colorPicker.color = dataObjectData.color
                    }
                }

                NameField {
                    width: 180
                    height: controlHeight
                    target: dataObject
                }
            }

            Flow {
                Layout.fillWidth: true
                Layout.preferredHeight: childrenRect.height
                spacing: 8

                Design.Button {
                    text: "flip"
                    width: 72
                    height: controlHeight
                    checkable: true
                    checked: dataObjectData.inverse
                    onCheckedChanged: dataObjectData.inverse = checked


                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("inverse magnitude data")
                }

                Design.Button {
                    text: "Ø"
                    width: 56
                    height: controlHeight
                    checkable: true
                    checked: dataObjectData.polarity
                    onCheckedChanged: dataObjectData.polarity = checked


                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("inverse polarity")
                }

                Design.Button {
                    text: "100%"
                    width: 88
                    height: controlHeight
                    checkable: true
                    checked: dataObjectData.ignoreCoherence
                    onCheckedChanged: dataObjectData.ignoreCoherence = checked


                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("ignore coherence")
                }

                DropDown {
                    displayText: qsTr("Save data as");

                    width: 170
                    height: controlHeight
                    model: [{text: "OpenForkMeasure", format: "osm"}, {text: "cal", format: "cal"},
                            {text: "txt", format: "txt"}, {text: "csv", format: "csv"},
                            {text: "frd", format: "frd"}, {text: "wav", format: "wav"}]
                    textRole: "text"
                    valueRole: "format"

                    onActivated: function() {
                        saveas = currentValue;
                        fileDialog.open();
                    }

                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("export data")

                    enabled: dataObjectData.objectName === "Stored"
                    visible: dataObjectData.objectName === "Stored"
                }
            }

            Basic.TextArea {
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
                text: dataObjectData.notes;
                onTextChanged: dataObjectData.notes = text;
                font.italic: true
                wrapMode: TextEdit.WrapAnywhere
                selectByMouse: true
                color: Design.Theme.foreground
                placeholderTextColor: Design.Theme.secondary
                background: Rectangle {
                    radius: 5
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
        defaultSuffix: saveas
        onAccepted: {
            switch (saveas) {
                case "osm":
                    dataObjectData.save(fileDialog.selectedFile);
                    break;
                case "cal":
                    dataObjectData.saveCal(fileDialog.selectedFile);
                    break;
                case "txt":
                    dataObjectData.saveTXT(fileDialog.selectedFile);
                    break;
                case "csv":
                    dataObjectData.saveCSV(fileDialog.selectedFile);
                    break;
                case "frd":
                    dataObjectData.saveFRD(fileDialog.selectedFile);
                    break;
                case "wav":
                    dataObjectData.saveWAV(fileDialog.selectedFile);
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
