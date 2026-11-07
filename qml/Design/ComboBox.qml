import QtQuick
import QtQuick.Controls.Basic as Basic

Basic.ComboBox {
    id: control
    implicitWidth: Math.max(140, implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(34, implicitContentHeight + topPadding + bottomPadding)
    palette.text: Theme.foreground
    palette.buttonText: Theme.foreground
    palette.window: Theme.background
    palette.base: Theme.background
    palette.highlight: Theme.accent
    palette.highlightedText: Theme.background
    background: Rectangle {
        radius: 5
        color: Theme.background
        border.color: control.activeFocus ? Theme.accent : Theme.border
        border.width: control.activeFocus ? 2 : 1
    }
}
