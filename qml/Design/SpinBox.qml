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
    down.indicator: Rectangle {
        x: 0
        width: 30
        height: control.height
        color: "transparent"
        enabled: control.enabled && control.value > control.from
        Rectangle {
            anchors.fill: parent
            anchors.margins: 4
            radius: 4
            color: control.down.pressed ? Theme.selection : Theme.surface
            visible: parent.enabled && (control.down.pressed || control.down.hovered)
        }
        Text {
            anchors.centerIn: parent
            text: "\u2212"
            font.pixelSize: 16
            color: !parent.enabled ? Theme.secondary
                 : control.down.pressed || control.down.hovered ? Theme.accent : Theme.foreground
        }
    }
    up.indicator: Rectangle {
        x: control.width - width
        width: 30
        height: control.height
        color: "transparent"
        enabled: control.enabled && control.value < control.to
        Rectangle {
            anchors.fill: parent
            anchors.margins: 4
            radius: 4
            color: control.up.pressed ? Theme.selection : Theme.surface
            visible: parent.enabled && (control.up.pressed || control.up.hovered)
        }
        Text {
            anchors.centerIn: parent
            text: "+"
            font.pixelSize: 16
            color: !parent.enabled ? Theme.secondary
                 : control.up.pressed || control.up.hovered ? Theme.accent : Theme.foreground
        }
    }
    background: Rectangle {
        radius: 5
        color: control.enabled ? Theme.background : Theme.surface
        border.color: control.activeFocus ? Theme.accent : Theme.border
        border.width: control.activeFocus ? 2 : 1
    }
}
