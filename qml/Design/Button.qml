import QtQuick
import QtQuick.Controls.Basic as Basic

Basic.Button {
    id: control

    property bool destructive: false

    implicitWidth: Math.max(80, implicitContentWidth + leftPadding + rightPadding)
    topInset: Theme.touchInset
    bottomInset: Theme.touchInset
    implicitHeight: Math.max(Theme.controlHeight, implicitContentHeight + topPadding + bottomPadding) + 2 * Theme.touchInset
    leftPadding: 12
    rightPadding: 12
    topPadding: 8
    bottomPadding: 8
    hoverEnabled: true
    activeFocusOnTab: true
    opacity: enabled ? 1 : 0.5
    Accessible.role: Accessible.Button
    Accessible.name: text

    contentItem: Text {
        text: control.text
        font: control.font
        color: control.highlighted ? Theme.onAccent : control.destructive ? Theme.danger : Theme.foreground
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    background: Rectangle {
        radius: Theme.radius
        color: control.highlighted ? (control.destructive ? Theme.danger : Theme.accent) : control.checked ? Theme.selection : control.down || control.hovered ? Theme.hover : Theme.background
        border.color: control.activeFocus || control.checked ? Theme.accent : Theme.border
        border.width: control.activeFocus ? Theme.borderWidthFocus : Theme.borderWidth
    }
}
