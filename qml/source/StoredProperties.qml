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
import QtQuick 2.7
import QtQuick.Controls 2.2
import QtQuick.Layouts 1.13
import QtQuick.Dialogs
import QtQuick.Controls.Material 2.12

import OpenForkMeasure 1.0
import "qrc:/elements"
import "../Design" as Design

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

                    Material.background: parent.Material.background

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

                    Material.background: parent.Material.background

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

                    Material.background: parent.Material.background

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

            TextArea {
                id:ta
                Layout.fillWidth: true
                Layout.preferredHeight: Math.max(96, implicitHeight)
                Layout.topMargin: 12
                padding: 10
                topPadding: 16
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
                background: Rectangle{
                    radius: 4
                    border.color: ta.activeFocus ? ta.Material.accentColor : "transparent"
                    border.width: ta.activeFocus ? 1 : 0
                    color: storedProperties.alpha(ta.Material.foreground, 0.05)
                }
                Keys.onEscapePressed: {
                    focus = false;
                }
            }
        }
    }

    function alpha(color, opacity) {
        return Qt.rgba(color.r, color.g, color.b, opacity)
    }

    FileDialog {
        id: fileDialog
        fileMode: FileDialog.SaveFile
        title: "Please choose a file's name"
        currentFolder: applicationWindow.homeFolder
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
