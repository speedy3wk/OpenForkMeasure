/**
 *  OSM
 *  Copyright (C) 2019  Pavel Smokotnin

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
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenForkMeasure.Elements

Item {
    id: calculator
    property var temp: 20
    property double speed: speedOfSound()
    property var frequency: 1000
    property double wave
    enum Unit { Metric, Imperial }
    property int unit: Calculator.Unit.Metric
    property var dataObject

    function speedOfSound(): real {
        return 20.05 * Math.sqrt(273.15 + temp);
    }

    function waveLength(): real {
        return wave = (unit === Calculator.Unit.Imperial ? 3.281 : 1) * speed / frequency;
    }

    onTempChanged: speed = speedOfSound()
    onWaveChanged: frequency = (unit === Calculator.Unit.Imperial ? 3.281 : 1) * speed / wave
    onFrequencyChanged: waveLength()
    onSpeedChanged: waveLength()
    onUnitChanged: waveLength()

    Design.ScrollView {
        id: calculatorScroll
        anchors.fill: parent
        clip: true
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

        ColumnLayout {
            width: calculatorScroll.availableWidth
            spacing: 0

            ResponsiveFlow {
                spacing: 0

                SelectableSpinBox {
                    id: frequencySB
                    editable: true
                    from: 1
                    to: 200000
                    value: calculator.frequency
                    onValueModified: calculator.frequency = value
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("frequency")

                    textFromValue: function(value: int, locale: var): string {
                        return Number(value) + " Hz";
                    }

                    valueFromText: function(text: string, locale: var): int {
                        return parseInt(text);
                    }
                }

                SelectableSpinBox {
                    id: time
                    property int decimals: 1000
                    editable: true
                    stepSize: 10
                    from: 1000 * decimals / frequencySB.to
                    to: 1000 * decimals / frequencySB.from
                    value: 1000 * decimals / calculator.frequency
                    onValueModified: {
                        calculator.frequency = Math.round(10000 * decimals / value) / 10;
                    }
                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("period")

                    textFromValue: function(value: int, locale: var): string {
                        return Number(value / decimals).toLocaleString(locale, 'f', 3) + " ms";
                    }

                    valueFromText: function(text: string, locale: var): int {
                        return parseFloat(text.replace(',', '.')) * decimals;
                    }
                }

                SelectableSpinBox {
                    value: calculator.temp
                    onValueChanged: {
                        if (value != calculator.temp) {
                            calculator.temp = value;
                        }
                    }
                    from: -30
                    to: 50
                    editable: true
                    implicitWidth: 170

                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: Number(value * 9 / 5 + 32).toLocaleString(locale, 'f', 0) + "ºF"

                    textFromValue: function(value: int, locale: var): string {
                        return Number(value) + "ºC";
                    }

                    valueFromText: function(text: string, locale: var): int {
                        return parseInt(text);
                    }
                }

                SelectableSpinBox {
                    implicitWidth: 170
                    value: calculator.speed * 10
                    from: 0
                    to: 5000
                    editable: false
                    down.indicator.visible: false
                    up.indicator.visible: false
                    down.indicator.enabled: false
                    up.indicator.enabled: false

                    textFromValue: function(value: int, locale: var): string {
                        return Number(calculator.speed).toLocaleString(locale, 'f', 1) + " m/s";
                    }

                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("speed of sound")
                }
            }
            ResponsiveFlow {
                spacing: 0

                SelectableSpinBox {
                    property int decimals: 1000
                    editable: true
                    stepSize: 10
                    from: 1
                    to: 100000 * decimals
                    value: calculator.wave * decimals
                    onValueModified: calculator.wave = value / decimals

                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("wave length")

                    textFromValue: function(value: int, locale: var): string {
                        return Number(value / decimals).toLocaleString(locale, 'f', 3) + (calculator.unit === Calculator.Unit.Imperial ? " ft" : " m");
                    }

                    valueFromText: function(text: string, locale: var): int {
                        return parseFloat(text.replace(',', '.')) * decimals;
                    }
                }

                SelectableSpinBox {
                    property int decimals: 1000
                    editable: true
                    stepSize: 1
                    from: 1
                    to: 100000 * decimals
                    value: calculator.wave * decimals / 2
                    onValueModified: calculator.wave = value * 2 / decimals

                    Design.ToolTip.visible: hovered
                    Design.ToolTip.text: qsTr("wave length / 2")

                    textFromValue: function(value: int, locale: var): string {
                        return Number(value / decimals).toLocaleString(locale, 'f', 3) + (calculator.unit === Calculator.Unit.Imperial ? " ft" : " m");
                    }

                    valueFromText: function(text: string, locale: var): int {
                        return parseFloat(text.replace(',', '.')) * decimals;
                    }
                }

                DropDown {
                    implicitWidth: 170
                    model: ["meter", "foot"]
                    currentIndex: calculator.unit
                    onActivated: calculator.unit = currentIndex
                }
            }
        }
    }
    // Import caller-provided analysis state once; subsequent edits belong to this calculator.
    Component.onCompleted: {
        if (dataObject && dataObject.frequency) {
            frequency = dataObject.frequency;
        } else if (dataObject && dataObject.time) {
            frequency = 1000 / dataObject.time;
        }
    }
}
