import QtQuick

Button {
    implicitWidth: implicitContentWidth + leftPadding + rightPadding
    background: Rectangle {
        radius: Theme.radius
        color: parent.checked ? Theme.selection : parent.down || parent.hovered ? Theme.raised : "transparent"
        border.color: parent.activeFocus ? Theme.accent : "transparent"
    }
}
