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
import OpenForkMeasure.Elements
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Generator as GeneratorUI
import OpenForkMeasure.Menu as Menu
import OpenForkMeasure

Item {
    id: generator
    required property PropertiesBar propertiesBar
    required property bool analysisActive
    property bool remoteControlled : RemoteClient.controlledGenerator && RemoteClient.controlledGenerator.data
    // Holds either GeneratorModel or a remote GeneratorRemote. The two share no
    // QML base type and disagree on signal signatures, so this stays untyped.
    property var currentGenerator : (RemoteClient.controlledGenerator && RemoteClient.controlledGenerator.data ? RemoteClient.controlledGenerator.data : GeneratorModel)


    readonly property real singleRowWidth: generatorSwitch.implicitWidth + label.implicitWidth +
                                           gainSpinBox.Layout.preferredWidth + 2 * generatorRow.columnSpacing
    readonly property bool compact: width < singleRowWidth

    Layout.fillWidth: true
    implicitHeight: content.implicitHeight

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

    ColumnLayout {
        id: content
        anchors.fill: parent
        spacing: 0

        // The level field wraps below the switch when the sidebar is too narrow for one row.
        GridLayout {
            id: generatorRow
            objectName: "generatorRow"
            columns: generator.compact ? 2 : 3
            columnSpacing: 6
            rowSpacing: 0
            Layout.fillWidth: true

            Design.Switch {
                id: generatorSwitch
                Layout.alignment: Qt.AlignVCenter
                Layout.preferredHeight: 44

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
                Layout.alignment: Qt.AlignVCenter
                Layout.fillWidth: true
                elide: Text.ElideRight
                text:  qsTr("Generator")

                PropertiesOpener {
                   propertiesBar: generator.propertiesBar
                   expandBar: true
                   propertiesComponent: GeneratorUI.GeneratorProperties {}
                   onClicked: {
                       open();
                   }
                }
            }

            SelectableSpinBox {
                id: gainSpinBox
                objectName: "sidebarGeneratorGain"
                Layout.alignment: Qt.AlignVCenter | Qt.AlignRight
                Layout.columnSpan: generator.compact ? 2 : 1
                Layout.bottomMargin: generator.compact ? 6 : 0
                Layout.preferredWidth: 100
                Layout.preferredHeight: 34
                value: generator.currentGenerator.gain
                from: -140
                to: 0
                editable: true
                onValueModified: generator.currentGenerator.gain = gainSpinBox.value
                textFromValue: function(value: int, locale: var): string {
                    return Number(value) + "dB";
                }
                valueFromText: function(text: string, locale: var): int {
                    return parseInt(text);
                }
                Accessible.name: qsTr("Generator level")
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
                function updateColor(): color {
                    if (generator.remoteControlled && generator.currentGenerator) {
                        switch(generator.currentGenerator.state) {
                            case 1:
                                return Design.Theme.meterOver;
                            case 2:
                                return Design.Theme.meterOk;
                        }
                    }
                    //error or unknown state
                    return Design.Theme.meterOver;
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
                font.pixelSize: Design.Theme.fontSizeTiny
                text:  (generator.remoteControlled && generator.currentGenerator ? "@" + generator.currentGenerator.host : "")
            }
        }

    }
}
