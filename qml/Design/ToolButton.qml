import QtQuick

Button {
    id: control

    compact: true
    implicitWidth: implicitContentWidth + leftPadding + rightPadding
    activeFocusOnTab: true
    Accessible.role: Accessible.Button
    Accessible.name: text

    background: Rectangle {
        radius: Theme.radius
        color: control.checked ? Theme.selection : control.down || control.hovered ? Theme.hover : "transparent"
        border.color: control.activeFocus ? Theme.accent : "transparent"
        border.width: control.activeFocus ? Theme.borderWidthFocus : 0
    }
}
