import QtQuick
import QtQuick.Controls.Basic as Basic

Basic.TextField {
    id: control

    final property bool compact: false

    topInset: Theme.touchInset
    bottomInset: Theme.touchInset
    implicitHeight: Math.max(compact ? Theme.controlHeight : Theme.controlHeightMedium, contentHeight + topPadding + bottomPadding) + 2 * Theme.touchInset
    padding: Theme.spacingMedium
    topPadding: compact ? Theme.spacingSmall : padding
    bottomPadding: compact ? Theme.spacingSmall : padding
    color: Theme.foreground
    placeholderTextColor: Theme.secondary
    selectionColor: Theme.accent
    selectedTextColor: Theme.background
    activeFocusOnTab: true
    Accessible.role: Accessible.EditableText
    Accessible.name: placeholderText

    background: Rectangle {
        radius: Theme.radiusMedium
        color: control.enabled ? Theme.background : Theme.surface
        border.color: control.activeFocus ? Theme.accent : Theme.border
        border.width: control.activeFocus ? Theme.borderWidthFocus : Theme.borderWidth
    }
}
