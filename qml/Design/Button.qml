import QtQuick
import QtQuick.Controls.Basic as Basic

Basic.Button {
    id: control

    property bool destructive: false
    final property bool compact: false

    implicitWidth: Math.max(80, implicitContentWidth + leftPadding + rightPadding)
    topInset: Theme.touchInset
    bottomInset: Theme.touchInset
    implicitHeight: Math.max(control.compact ? Theme.controlHeight : Theme.controlHeightMedium, implicitContentHeight + topPadding + bottomPadding) + 2 * Theme.touchInset
    leftPadding: 12
    rightPadding: 12
    topPadding: control.compact ? Theme.spacingSmall : Theme.spacingMedium
    bottomPadding: topPadding
    hoverEnabled: true
    activeFocusOnTab: true
    opacity: enabled ? 1 : 0.5
    Accessible.role: Accessible.Button
    Accessible.name: text

    contentItem: Text {
        text: control.text
        font: control.font
        color: control.highlighted ? Theme.accentForeground : control.destructive ? Theme.danger : Theme.foreground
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
