import QtQuick
import QtQuick.Controls.Basic as Basic

// One title in a non-native menu bar. macOS uses its native menu item instead.
Basic.MenuBarItem {
    id: control

    leftPadding: 12
    rightPadding: 12
    font.pointSize: Theme.fontSizeMenu
    activeFocusOnTab: true
    Accessible.role: Accessible.MenuItem
    Accessible.name: control.text.replace(/&/g, "")

    contentItem: Text {
        text: control.text.replace(/&&/g, "\u0001").replace(/&/g, "").replace(/\u0001/g, "&")
        font: control.font
        color: control.enabled ? Theme.foreground : Theme.secondary
        verticalAlignment: Text.AlignVCenter
    }
    background: Rectangle {
        radius: Theme.radiusSmall
        color: control.highlighted ? Theme.selection : control.hovered ? Theme.hover : "transparent"
    }
}
