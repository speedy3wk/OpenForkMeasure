import QtQuick
import QtQuick.Controls.Basic as Basic

Basic.TextField {
    id: control
    implicitHeight: Math.max(34, contentHeight + topPadding + bottomPadding)
    padding: 8
    color: Theme.foreground
    placeholderTextColor: Theme.secondary
    selectionColor: Theme.accent
    selectedTextColor: Theme.background
    Accessible.name: placeholderText
    background: Rectangle {
        radius: 5
        color: control.enabled ? Theme.background : Theme.surface
        border.color: control.activeFocus ? Theme.accent : Theme.border
        border.width: control.activeFocus ? 2 : 1
    }
}
