/**
 *  OFM
 *  Copyright (C) 2026  OpenForkMeasure
 *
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
import QtQuick.Controls.Basic as Basic

Basic.Control {
    id: control

    property real min: 0.0
    property real max: 1.0
    property alias from: control.min
    property alias to: control.max
    property real value: 0.0
    property int decimals: 2
    final property bool trimTrailingZeros: false
    property real step: 0.1
    property real valueScale: 1.0
    property string tooltiptext: ""
    property bool editable: true
    property bool indicators: true
    final property bool showBackground: true
    property real fontSize: control.font.pointSize
    final property bool compact: true
    property string units: ""
    property string inputError: ""
    property bool initialized: false

    signal valueModified(real newValue)

    activeFocusOnTab: true
    Accessible.role: Accessible.SpinBox
    Accessible.name: tooltiptext || spinbox.formattedText
    implicitWidth: Theme.controlWidth
    implicitHeight: spinbox.implicitHeight

    contentItem: Basic.DoubleSpinBox {
        id: spinbox

        // Qt can read the editor text while initializing the spin box value.
        final readonly property string formattedText: control.initialized ? spinbox.formatValue(spinbox.value, control.decimals, spinbox.locale) : spinbox.displayText
        final readonly property bool canDecrease: spinbox.enabled && spinbox.value > spinbox.from
        final readonly property bool canIncrease: spinbox.enabled && spinbox.value < spinbox.to

        function formatValue(value: real, decimals: int, locale: var): string {
            let precision = decimals;
            if (control.trimTrailingZeros) {
                while (precision > 0) {
                    const factor = Math.pow(10, precision - 1);
                    if (Math.round(value * factor) / factor !== value)
                        break;
                    --precision;
                }
            }
            const unit = control.units.trim();
            return Number(value).toLocaleString(locale, "f", precision) + (unit === "" || unit === "\u00b0" ? unit : " " + unit);
        }

        function updateValue(): void {
            const next = control.value * control.valueScale;
            if (spinbox.value !== next) {
                spinbox.value = next;
            }
        }

        implicitWidth: control.implicitWidth
        implicitHeight: Math.max(control.compact ? Theme.controlHeight : Theme.controlHeightMedium, spinbox.implicitContentHeight + 2 * Theme.spacingSmall) + 2 * Theme.touchInset
        topInset: Theme.touchInset
        bottomInset: Theme.touchInset
        leftPadding: down.indicator.visible ? down.indicator.width : 8
        rightPadding: up.indicator.visible ? up.indicator.width : 8
        font.pointSize: control.fontSize
        font.features: Theme.tabularFigures
        from: control.min * control.valueScale
        to: control.max * control.valueScale
        decimals: control.decimals
        stepSize: control.step
        editable: control.editable
        ToolTip.visible: control.inputError !== "" || (control.tooltiptext ? spinbox.hovered : false)
        ToolTip.text: control.inputError || control.tooltiptext
        textFromValue: function (value: real, decimals: int, locale: var): string {
            return spinbox.formatValue(value, decimals, locale);
        }
        valueFromText: function (text: string, locale: var): real {
            const input = text.replace(control.units.trim(), "").trim();
            let parsed;
            try {
                parsed = Number.fromLocaleString(locale, input);
            } catch (error) {
                parsed = NaN;
            }
            if (!Number.isFinite(parsed) || parsed < Math.min(spinbox.from, spinbox.to) || parsed > Math.max(spinbox.from, spinbox.to)) {
                control.inputError = qsTr("Enter a valid number between %1 and %2.").arg(Math.min(spinbox.from, spinbox.to)).arg(Math.max(spinbox.from, spinbox.to));
                return spinbox.value;
            }
            control.inputError = "";
            return parsed;
        }

        contentItem: TextInput {
            text: spinbox.formattedText
            font: spinbox.font
            color: spinbox.enabled ? Theme.foreground : Theme.secondary
            selectionColor: Theme.accent
            selectedTextColor: Theme.background
            horizontalAlignment: Qt.AlignHCenter
            verticalAlignment: Qt.AlignVCenter
            readOnly: !spinbox.editable
            validator: spinbox.validator
            inputMethodHints: spinbox.inputMethodHints
        }
        down.indicator: Rectangle {
            x: 0
            visible: control.indicators
            width: 30
            height: spinbox.height
            color: "transparent"
            enabled: spinbox.canDecrease

            Rectangle {
                anchors.fill: parent
                anchors.margins: 4
                radius: Theme.radiusSmall
                color: spinbox.down.pressed ? Theme.selection : Theme.surface
                visible: spinbox.canDecrease && (spinbox.down.pressed || spinbox.down.hovered)
            }

            Text {
                anchors.centerIn: parent
                text: "\u2212"
                font.pointSize: Theme.fontSizeLarge
                color: !spinbox.canDecrease ? Theme.secondary : spinbox.down.pressed || spinbox.down.hovered ? Theme.accent : Theme.foreground
            }
        }
        up.indicator: Rectangle {
            x: spinbox.width - width
            visible: control.indicators
            width: 30
            height: spinbox.height
            color: "transparent"
            enabled: spinbox.canIncrease

            Rectangle {
                anchors.fill: parent
                anchors.margins: 4
                radius: Theme.radiusSmall
                color: spinbox.up.pressed ? Theme.selection : Theme.surface
                visible: spinbox.canIncrease && (spinbox.up.pressed || spinbox.up.hovered)
            }

            Text {
                anchors.centerIn: parent
                text: "+"
                font.pointSize: Theme.fontSizeLarge
                color: !spinbox.canIncrease ? Theme.secondary : spinbox.up.pressed || spinbox.up.hovered ? Theme.accent : Theme.foreground
            }
        }
        background: Rectangle {
            radius: Theme.radiusMedium
            color: spinbox.enabled ? Theme.background : Theme.surface
            border.color: spinbox.activeFocus ? Theme.accent : Theme.border
            border.width: spinbox.activeFocus ? Theme.borderWidthFocus : Theme.borderWidth
        }
        validator: DoubleValidator {
            locale: spinbox.locale.name
            bottom: Math.min(spinbox.from, spinbox.to)
            top: Math.max(spinbox.from, spinbox.to)
        }

        Component.onCompleted: {
            updateValue();
            (spinbox.contentItem as TextInput).selectByMouse = true;
            if (!control.showBackground) {
                spinbox.background = null;
            }
            control.initialized = true;
        }
        onValueModified: {
            if (!control.initialized) {
                return;
            }
            control.inputError = "";
            control.valueModified(spinbox.value / control.valueScale);
            updateValue();
        }
        onFocusChanged: {
            if (spinbox.focus) {
                (spinbox.contentItem as TextInput).selectAll();
            }
        }
        Keys.onEscapePressed: spinbox.focus = false
        Keys.onReturnPressed: spinbox.focus = false
        Keys.onPressed: function (event: KeyEvent): void {
            if (event.modifiers & Qt.ShiftModifier) {
                spinbox.stepSize = control.step / 10;
            }
        }
        Keys.onReleased: spinbox.stepSize = control.step

        Connections {
            function onEditingFinished() {
                spinbox.focus = false;
            }

            target: spinbox.contentItem
        }
    }

    onValueChanged: {
        inputError = "";
        spinbox.updateValue();
    }
    onActiveFocusChanged: if (activeFocus)
        spinbox.forceActiveFocus()
}
