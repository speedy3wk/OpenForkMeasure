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
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenForkMeasure
import OpenForkMeasure.Elements
import OpenForkMeasure.Design as Design

Item {
    id: control

    property var currentGenerator: (RemoteClient.controlledGenerator && RemoteClient.controlledGenerator.data ? RemoteClient.controlledGenerator.data : GeneratorModel)
    readonly property int controlHeight: 44
    readonly property AutoShotStateMachine autoShot: GeneratorModel.autoShot
    readonly property bool localGenerator: currentGenerator === GeneratorModel

    function setGeneratorFrequency(frequency: int): void {
        control.currentGenerator.frequency = frequency;
    }

    onLocalGeneratorChanged: if (!localGenerator && autoShot)
        autoShot.stop()

    Design.ScrollView {
        id: generatorScroll

        anchors.fill: parent
        clip: true
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

        ColumnLayout {
            width: generatorScroll.availableWidth
            spacing: 8

            Flow {
                objectName: "generatorSignalSettings"
                Layout.fillWidth: true
                Layout.preferredHeight: childrenRect.height
                spacing: 8
                enabled: !control.localGenerator || !control.autoShot.busy

                //generator type
                DropDown {
                    id: type

                    width: 140
                    height: control.controlHeight
                    currentIndex: control.currentGenerator.type
                    model: GeneratorModel.types
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("signal type")

                    onActivated: function (index: int) {
                        control.currentGenerator.type = index;
                    }
                }

                Design.SpinBox {
                    id: gainSpinBox

                    objectName: "generatorGain"
                    width: 165
                    height: control.controlHeight
                    value: control.currentGenerator.gain
                    from: -140
                    to: 0
                    editable: true
                    textFromValue: function (value: int, locale: var): string {
                        return Number(value) + "dB";
                    }
                    valueFromText: function (text: string, locale: var): int {
                        return parseInt(text);
                    }
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("gain")

                    onValueModified: control.currentGenerator.gain = value
                }

                //Sin frequency
                Design.SpinBox {
                    id: frequencySpinBox

                    objectName: "generatorFrequency"
                    width: 165
                    height: control.controlHeight
                    visible: type.currentText == 'Sin' || type.currentText == 'SinBurst'
                    value: control.currentGenerator.frequency
                    from: 0
                    to: 192000
                    editable: true
                    textFromValue: function (value: int, locale: var): string {
                        return Number(value) + "Hz";
                    }
                    valueFromText: function (text: string, locale: var): int {
                        return parseInt(text);
                    }
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("frequency for sin")

                    onValueModified: control.setGeneratorFrequency(frequencySpinBox.value)
                }

                //Sin Sweep from
                Design.DoubleSpinBox {
                    //id: sinSweepDuration
                    visible: type.currentText == 'SineSweep'
                    width: 165
                    height: control.controlHeight
                    value: control.currentGenerator.duration
                    from: 0.5
                    to: 60
                    units: "sec"
                    tooltiptext: qsTr("duration")

                    onValueModified: function (newValue: real) {
                        control.currentGenerator.duration = newValue;
                    }
                }

                Design.SpinBox {
                    id: sinSweepStart

                    width: 165
                    height: control.controlHeight
                    visible: type.currentText == 'SineSweep'
                    value: control.currentGenerator.startFrequency
                    from: 20
                    to: sinSweepEnd.value - 1
                    editable: true
                    textFromValue: function (value: int, locale: var): string {
                        return Number(value) + "Hz";
                    }
                    valueFromText: function (text: string, locale: var): int {
                        return parseInt(text);
                    }
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("Start frequency")

                    onValueModified: control.currentGenerator.startFrequency = value
                }

                //Sin Sweep to
                Design.SpinBox {
                    id: sinSweepEnd

                    width: 165
                    height: control.controlHeight
                    visible: type.currentText == 'SineSweep'
                    value: control.currentGenerator.endFrequency
                    from: sinSweepStart.value + 1
                    to: 20000
                    editable: true
                    textFromValue: function (value: int, locale: var): string {
                        return Number(value) + "Hz";
                    }
                    valueFromText: function (text: string, locale: var): int {
                        return parseInt(text);
                    }
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("End frequency")

                    onValueModified: control.currentGenerator.endFrequency = value
                }

                Design.Button {
                    objectName: "generatorOctaveDown"
                    width: 128
                    height: control.controlHeight
                    text: qsTr("Octave Down")
                    visible: type.currentText == 'Sin'
                    enabled: frequencySpinBox.value / 2 >= frequencySpinBox.from

                    onClicked: control.setGeneratorFrequency(frequencySpinBox.value / 2)
                }

                Design.Button {
                    objectName: "generatorOctaveUp"
                    width: 128
                    height: control.controlHeight
                    text: qsTr("Octave Up")
                    visible: type.currentText == 'Sin'
                    enabled: frequencySpinBox.value * 2 <= frequencySpinBox.to

                    onClicked: control.setGeneratorFrequency(frequencySpinBox.value * 2)
                }

                DropDown {
                    id: selectTarget

                    // QStringList::indexOf returns qsizetype, which the compiler cannot
                    // narrow into the int currentIndex; search the list explicitly.
                    function generatorIndex(): int {
                        const generator = RemoteClient.controlledGenerator;
                        const host = generator && generator.data ? generator.data.host : "Local";
                        const list = RemoteClient.generatorsList;
                        for (let i = 0; i < list.length; ++i) {
                            if (list[i] === host)
                                return i;
                        }
                        return -1;
                    }

                    enabled: !control.currentGenerator.enabled
                    model: RemoteClient.generatorsList
                    currentIndex: selectTarget.generatorIndex()
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("Controlled generator")
                    width: 240
                    height: control.controlHeight

                    onActivated: function (index: int) {
                        RemoteClient.selectGenerator(valueAt(index));
                    }
                }
            }

            Flow {
                objectName: "generatorOutputSettings"
                Layout.fillWidth: true
                Layout.preferredHeight: childrenRect.height
                spacing: 8

                DropDown {
                    id: deviceSelect

                    function bindDeviceIndex(): void {
                        deviceSelect.currentIndex = Qt.binding(function (): int {
                            return deviceModel.indexOf(GeneratorModel.deviceId);
                        });
                    }

                    function updateChannelNames(index: int): void {
                        selectChannels.list = deviceModel.channelNames(index);
                    }

                    textRole: "name"
                    valueRole: "id"
                    enabled: selectTarget.currentIndex === 0
                    width: Math.max(260, Math.min(420, control.width * 0.38))
                    height: control.controlHeight
                    currentIndex: model.indexOf(GeneratorModel.deviceId)
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("audio output device")

                    model: DeviceModel {
                        id: deviceModel

                        scope: DeviceModel.OutputOnly
                    }

                    onCurrentIndexChanged: deviceSelect.updateChannelNames(currentIndex)
                    onActivated: function (index: int) {
                        GeneratorModel.deviceId = deviceModel.deviceId(index);
                        deviceSelect.updateChannelNames(index);
                    }

                    Connections {
                        function onModelReset() {
                            deviceSelect.bindDeviceIndex();
                            deviceSelect.updateChannelNames(deviceSelect.currentIndex);
                        }

                        target: deviceModel
                    }
                }

                Design.Button {
                    text: qsTr("even inv")
                    width: 96
                    height: control.controlHeight
                    checkable: true
                    enabled: selectTarget.currentIndex === 0
                    checked: GeneratorModel.evenPolarity
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("inverse polarity at even channels")

                    onCheckedChanged: control.currentGenerator.evenPolarity = checked
                }

                GeneratorChannelSelect {
                    id: selectChannels

                    tooltip: qsTr("show only selected sources")
                    dataObject: GeneratorModel
                    enabled: selectTarget.currentIndex === 0
                    width: 240
                    height: control.controlHeight
                }
            }

            Design.Card {
                objectName: "analysisAutoShotSettings"
                visible: control.localGenerator
                verticalPadding: 8

                Design.SettingRow {
                    label: qsTr("Auto Shot")
                    value: qsTr("Guided input analysis workflows")
                }

                Design.Divider {
                }

                AutoShotPanel {
                    objectName: "autoShotPanel"
                    Layout.fillWidth: true
                    Layout.topMargin: 8
                    shot: control.autoShot
                    controlHeight: control.controlHeight
                }
            }
        }
    }
}
