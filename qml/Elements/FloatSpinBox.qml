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

Item {
    id: floatspinbox
    property real min : 0.0
    property real max : 1.0
    property alias from: floatspinbox.min
    property alias to: floatspinbox.max
    property real value : 0.0
    property int decimals: 2
    property real step : 0.1
    property real valueScale : 1.0
    property string tooltiptext
    property bool editable: true
    property bool indicators: true
    property bool background: true
    implicitWidth: 120
    implicitHeight: spinbox.implicitHeight
    property real fontSize: spinbox.font.pointSize
    property int bottomPadding: spinbox.bottomPadding

    property string units: ""
    property string inputError: ""

    // Emitted only for user edits. `value` is never assigned internally, so a caller's
    // binding to its model stays intact; bound callers write newValue to the model,
    // standalone editors assign it to `value`.
    signal valueModified(real newValue)

    onValueChanged: {
        inputError = "";
        spinbox.updateValue();
    }

    onUnitsChanged: {
        // textFromValue depends on units but SpinBox only refreshes its text on value changes.
        const current = spinbox.value;
        spinbox.value = current === spinbox.to ? current - 1 : current + 1;
        spinbox.value = current;
    }

    SelectableSpinBox {
        id: spinbox
        implicitWidth: floatspinbox.implicitWidth
        anchors.fill: parent
        font.pointSize: floatspinbox.fontSize
        bottomPadding: floatspinbox.bottomPadding

        // from/to are applied after value during creation and may clamp the display.
        Component.onCompleted: function() {
            updateValue();

            if (!floatspinbox.background) {
                spinbox.background = null
            }
        }

        function updateValue(): void {
            const newValue = Math.round(floatspinbox.value * floatspinbox.valueScale * Math.pow(10, floatspinbox.decimals));
            if (spinbox.value !== newValue) {
                spinbox.value = newValue;
            }
        }

        onValueModified: {
            floatspinbox.inputError = "";
            floatspinbox.valueModified(value / (floatspinbox.valueScale * Math.pow(10, floatspinbox.decimals)));
            // Show the model's value if it rejected or clamped the edit.
            updateValue();
        }
        from:       Math.round(floatspinbox.min * floatspinbox.valueScale * Math.pow(10, floatspinbox.decimals))
        to:         Math.round(floatspinbox.max * floatspinbox.valueScale * Math.pow(10, floatspinbox.decimals))
        stepSize:   Math.round(floatspinbox.step * Math.pow(10, floatspinbox.decimals))
        Keys.onPressed: function(event) {
            if (event.modifiers & Qt.ShiftModifier) {
                stepSize = Math.round(floatspinbox.step * Math.pow(10, floatspinbox.decimals)) / 10;
            }
        }
        Keys.onReleased: {
            stepSize = Math.round(floatspinbox.step * Math.pow(10, floatspinbox.decimals));
        }
        editable:   floatspinbox.editable
        down.indicator.visible: floatspinbox.indicators
        up.indicator.visible: floatspinbox.indicators
        Design.ToolTip.visible: floatspinbox.inputError !== "" || (floatspinbox.tooltiptext ? hovered : false)
        Design.ToolTip.text: floatspinbox.inputError || floatspinbox.tooltiptext

        validator: DoubleValidator {
            bottom: Math.min(spinbox.from, spinbox.to)
            top:  Math.max(spinbox.from, spinbox.to)
        }

        textFromValue: function(value: int, locale: var): string {
            return Number(value / Math.pow(10, floatspinbox.decimals)).
                   toLocaleString(locale, 'f', floatspinbox.decimals) +
                   floatspinbox.units;
        }

        valueFromText: function(text: string, locale: var): int {
            const factor = Math.pow(10, floatspinbox.decimals);
            const input = text.replace(floatspinbox.units, "").trim();
            let parsed;
            try {
                parsed = Number.fromLocaleString(locale, input);
            } catch (e) {
                parsed = NaN;
            }
            const next = Math.round(parsed * factor);
            if (!Number.isFinite(parsed) || next < Math.min(from, to) || next > Math.max(from, to)) {
                floatspinbox.inputError = qsTr("Enter a valid number between %1 and %2.")
                    .arg(Math.min(from, to) / factor).arg(Math.max(from, to) / factor);
                return spinbox.value;
            }
            floatspinbox.inputError = "";
            return next;
        }
    }
}
