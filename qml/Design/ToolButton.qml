import QtQuick

Button {
    id: control

    implicitWidth: implicitContentWidth + leftPadding + rightPadding

    background: Rectangle {
        radius: Theme.radius
        color: control.checked ? Theme.selection : control.down || control.hovered ? Theme.hover : "transparent"
        border.color: control.activeFocus ? Theme.accent : "transparent"
    }
}
