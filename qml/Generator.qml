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
import QtQuick.Window
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Controls.Material
import OpenForkMeasure.Elements
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Menu as Menu

Item {
    property bool remoteControlled : remoteClient.controlledGenerator && remoteClient.controlledGenerator.data
    property var currentGenerator : (remoteClient.controlledGenerator && remoteClient.controlledGenerator.data ? remoteClient.controlledGenerator.data : generatorModel)


    height: remoteControlled ? 40 : 57
    width: parent.width

    ColumnLayout {
        anchors.fill: parent
        anchors.rightMargin: 10

        RowLayout {
            spacing: 0
            Layout.preferredHeight: 40

            Design.Switch {
                Layout.alignment: Qt.AlignCenter

                checked: currentGenerator.enabled || (!remoteControlled && generatorModel.autoShot.busy)
                onClicked: {
                    if (!remoteControlled && generatorModel.autoShot.busy)
                        generatorModel.autoShot.stop();
                    else
                        currentGenerator.enabled = checked;
                }
                Accessible.name: !remoteControlled && generatorModel.autoShot.busy ?
                    qsTr("Stop automation") : qsTr("Generator")
            }

            Design.Label {
                id: label
                Layout.alignment: Qt.AlignCenter
                text:  qsTr("Generator")

                PropertiesOpener {
                   propertiesComponent: GeneratorProperties {}
                   onClicked: {
                       open();
                   }
                }
            }

            Rectangle {
                width: 15
                height: label.implicitHeight
                color: "transparent"
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignCenter
            }

            FloatSpinBox {
                id: gainSpinBox
                value: currentGenerator.gain
                onValueChanged: currentGenerator.gain = value
                Layout.alignment: Qt.AlignCenter

                decimals: 0
                from: -90
                step: 1
                to: 0
                units: "dB"
                Accessible.name: qsTr("Generator level")

                editable: true
                indicators: false
                background: false

                width: 45
                bottomPadding: 8
                fontSize: label.font.pixelSize

                Connections {
                    target: currentGenerator
                    function onGainChanged() {
                        gainSpinBox.value = currentGenerator.gain;
                    }
                }
            }

            Menu.ActionShortcut {
                actionId: "analysis.toggleGenerator"
                enabled: !applicationWindow.measurementMode
                onActivated: {
                    if (!remoteControlled && generatorModel.autoShot.busy)
                        generatorModel.autoShot.stop();
                    else
                        currentGenerator.enabled = !currentGenerator.enabled;
                }
            }
        }

        RowLayout {
            enabled: remoteControlled
            visible: remoteControlled

            Item {
                Layout.preferredWidth: 42
            }

            Rectangle {
                id: indicator
                width: 7
                height: width
                radius: width /2
                color: updateColor()
                function updateColor() {
                    if (remoteControlled && currentGenerator) {
                        switch(currentGenerator.state) {
                            case 1:
                                return Material.color(Material.Red);
                            case 2:
                                return Material.color(Material.Green);
                        }
                    }
                    //error or unknown state
                    return Material.color(Material.Red);
                }
                Connections {
                    target: remoteControlled ? currentGenerator : null
                    function onStateChanged() {
                        color = indicator.updateColor();
                    }
                }
            }

            Design.Label {
                Layout.fillWidth: true
                font.pixelSize: 10
                text:  (remoteControlled && currentGenerator ? "@" + currentGenerator.host : "")
            }
        }

    }
}
