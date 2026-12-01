/**
 *  OSM
 *  Copyright (C) 2021  Pavel Smokotnin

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
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import OpenForkMeasure.Design as Design
import QtQuick.Controls.Basic
import OpenForkMeasure.Elements
import OpenForkMeasure

Item {
    id: targetTraceProperties

    readonly property int elementWidth: width / (TargetTraceModel.size() * 2)

    Design.ScrollView {
        id: targetTraceScroll

        anchors.fill: parent
        clip: true
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

        ColumnLayout {
            width: targetTraceScroll.availableWidth
            spacing: 8

            ResponsiveFlow {
                Layout.alignment: Qt.AlignTop
                Layout.fillHeight: true

                Design.DoubleSpinBox {
                    value: TargetTraceModel.width
                    from: -20
                    to: 20
                    step: 0.1
                    units: "dB"
                    indicators: false
                    width: targetTraceProperties.elementWidth * 2
                    tooltiptext: qsTr("width")

                    onValueModified: function (newValue: real): void {
                        TargetTraceModel.width = newValue;
                    }
                }

                Rectangle {
                    width: targetTraceProperties.elementWidth * 2
                    height: 1
                }

                Design.DoubleSpinBox {
                    value: TargetTraceModel.offset
                    from: 40
                    to: 1400
                    step: 0.1
                    units: "dB"
                    indicators: false
                    width: targetTraceProperties.elementWidth * 2
                    tooltiptext: qsTr("SPL offset")

                    onValueModified: function (newValue: real): void {
                        TargetTraceModel.offset = newValue;
                    }
                }

                Rectangle {
                    width: 1
                    height: 1
                }

                DropDown {
                    id: modeSelect

                    model: TargetTraceModel.presets
                    currentIndex: TargetTraceModel.preset
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("Preset")
                    width: 200

                    onActivated: function (index: int) {
                        TargetTraceModel.preset = index;
                    }
                }
            }

            ResponsiveFlow {
                Layout.alignment: Qt.AlignTop

                Repeater {
                    model: TargetTraceModel.size() < 8 ? TargetTraceModel.size() : 7

                    ResponsiveFlow {
                        id: tracePoint

                        required property int index

                        width: targetTraceProperties.elementWidth * 2

                        Design.DoubleSpinBox {
                            id: frequency

                            objectName: "targetTraceFrequency-" + tracePoint.index
                            value: TargetTraceModel.frequency(tracePoint.index)
                            from: 20
                            to: 40000
                            step: 1
                            units: "Hz"
                            indicators: false
                            width: targetTraceProperties.elementWidth
                            decimals: 0
                            tooltiptext: qsTr("frequency " + (tracePoint.index + 1))

                            onValueModified: function (newValue: real) {
                                TargetTraceModel.setFrequency(tracePoint.index, newValue);
                            }

                            Rectangle {
                                anchors.fill: parent
                                anchors.margins: 1
                                radius: Design.Theme.radiusSmall
                                color: Design.Theme.secondary
                                opacity: 0.12
                            }

                            Connections {
                                function onChanged() {
                                    frequency.value = TargetTraceModel.frequency(tracePoint.index);
                                }

                                target: TargetTraceModel
                            }
                        }

                        Design.DoubleSpinBox {
                            id: gain

                            objectName: "targetTraceGain-" + tracePoint.index
                            value: TargetTraceModel.gain(tracePoint.index)
                            from: -20
                            to: 20
                            step: 0.1
                            decimals: 1
                            units: "dB"
                            indicators: false
                            width: targetTraceProperties.elementWidth
                            tooltiptext: qsTr("gain " + (tracePoint.index + 1))

                            onValueModified: function (newValue: real) {
                                TargetTraceModel.setGain(tracePoint.index, newValue);
                            }

                            Connections {
                                function onChanged() {
                                    gain.value = TargetTraceModel.gain(tracePoint.index);
                                }

                                target: TargetTraceModel
                            }
                        }
                    }
                }
            }
        }
    }
}
