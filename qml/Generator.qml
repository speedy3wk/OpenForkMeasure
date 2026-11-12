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
import QtQuick.Layouts
import QtQuick.Controls.Material
import OpenForkMeasure.Elements
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Menu as Menu
import OpenForkMeasure

Item {
    id: generator
    required property PropertiesBar propertiesBar
    required property bool analysisActive
    property bool remoteControlled : RemoteClient.controlledGenerator && RemoteClient.controlledGenerator.data
    property var currentGenerator : (RemoteClient.controlledGenerator && RemoteClient.controlledGenerator.data ? RemoteClient.controlledGenerator.data : GeneratorModel)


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

                checked: generator.currentGenerator.enabled || (!generator.remoteControlled && GeneratorModel.autoShot.busy)
                onClicked: {
                    if (!generator.remoteControlled && GeneratorModel.autoShot.busy)
                        GeneratorModel.autoShot.stop();
                    else
                        generator.currentGenerator.enabled = checked;
                }
                Accessible.name: !generator.remoteControlled && GeneratorModel.autoShot.busy ?
                    qsTr("Stop automation") : qsTr("Generator")
            }

            Design.Label {
                id: label
                Layout.alignment: Qt.AlignCenter
                text:  qsTr("Generator")

                PropertiesOpener {
                   propertiesBar: generator.propertiesBar
                   propertiesComponent: GeneratorProperties {}
                   onClicked: {
                       open();
                   }
                }
            }

            Rectangle {
                Layout.preferredWidth: 15
                Layout.preferredHeight: label.implicitHeight
                color: "transparent"
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignCenter
            }

            FloatSpinBox {
                id: gainSpinBox
                value: generator.currentGenerator.gain
                onValueChanged: generator.currentGenerator.gain = value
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

                Layout.preferredWidth: 45
                bottomPadding: 8
                fontSize: label.font.pixelSize

                Connections {
                    target: generator.currentGenerator
                    function onGainChanged() {
                        gainSpinBox.value = generator.currentGenerator.gain;
                    }
                }
            }

            Menu.ActionShortcut {
                actionId: "analysis.toggleGenerator"
                enabled: generator.analysisActive
                onActivated: {
                    if (!generator.remoteControlled && GeneratorModel.autoShot.busy)
                        GeneratorModel.autoShot.stop();
                    else
                        generator.currentGenerator.enabled = !generator.currentGenerator.enabled;
                }
            }
        }

        RowLayout {
            enabled: generator.remoteControlled
            visible: generator.remoteControlled

            Item {
                Layout.preferredWidth: 42
            }

            Rectangle {
                id: indicator
                Layout.preferredWidth: 7
                Layout.preferredHeight: 7
                radius: width /2
                color: updateColor()
                function updateColor() {
                    if (generator.remoteControlled && generator.currentGenerator) {
                        switch(generator.currentGenerator.state) {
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
                    target: generator.remoteControlled ? generator.currentGenerator : null
                    function onStateChanged() {
                        indicator.color = indicator.updateColor();
                    }
                }
            }

            Design.Label {
                Layout.fillWidth: true
                font.pixelSize: 10
                text:  (generator.remoteControlled && generator.currentGenerator ? "@" + generator.currentGenerator.host : "")
            }
        }

    }
}
