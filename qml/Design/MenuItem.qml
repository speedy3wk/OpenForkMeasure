import QtQuick
import QtQuick.Controls.Basic as Basic

// Menu row matching the chart selector popup: selection highlight, small radius.
Basic.MenuItem {
    id: control

    topInset: Theme.touchInset
    bottomInset: Theme.touchInset
    implicitHeight: Math.max(Theme.controlHeightMedium, implicitContentHeight + topPadding + bottomPadding) + 2 * Theme.touchInset
    leftPadding: control.checkable ? 28 : 12
    rightPadding: 12
    topPadding: 10
    bottomPadding: 10
    font.pointSize: Theme.fontSizeMenu
    activeFocusOnTab: true
    Accessible.role: Accessible.MenuItem
    Accessible.name: text

    contentItem: Text {
        text: control.text
        font: control.font
        color: control.enabled ? Theme.foreground : Theme.secondary
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
    }
    indicator: Text {
        x: 10
        y: control.topPadding + (control.availableHeight - height) / 2
        width: 12
        text: "\u2713"
        font.pointSize: Theme.fontSizeCaption
        color: Theme.accent
        visible: control.checked
    }
    background: Rectangle {
        radius: Theme.radiusSmall
        color: control.highlighted ? Theme.selection : control.hovered ? Theme.surface : "transparent"
    }
}
