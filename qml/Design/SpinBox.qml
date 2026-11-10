import QtQuick
import QtQuick.Controls.Basic as Basic

Basic.SpinBox {
    id: control
    implicitWidth: 112
    implicitHeight: 34
    leftPadding: 30
    rightPadding: 30
    font.features: { "tnum": 1 }
    contentItem: TextInput {
        text: control.displayText
        font: control.font
        color: control.enabled ? Theme.foreground : Theme.secondary
        selectionColor: Theme.accent
        selectedTextColor: Theme.background
        horizontalAlignment: Qt.AlignHCenter
        verticalAlignment: Qt.AlignVCenter
        readOnly: !control.editable
        validator: control.validator
        inputMethodHints: control.inputMethodHints
    }
    down.indicator: Text {
        x: 0
        width: 30
        height: control.height
        text: "\u2212"
        font.pixelSize: 16
        color: control.down.pressed ? Theme.accent : enabled ? Theme.foreground : Theme.secondary
        enabled: control.enabled && control.value > control.from
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
    up.indicator: Text {
        x: control.width - width
        width: 30
        height: control.height
        text: "+"
        font.pixelSize: 16
        color: control.up.pressed ? Theme.accent : enabled ? Theme.foreground : Theme.secondary
        enabled: control.enabled && control.value < control.to
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
    background: Rectangle {
        radius: 5
        color: control.enabled ? Theme.background : Theme.surface
        border.color: control.activeFocus ? Theme.accent : Theme.border
        border.width: control.activeFocus ? 2 : 1
    }
}
