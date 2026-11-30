import QtQuick
import QtQuick.Controls.Basic as Basic

// Multi-line text field on the shared input styling.
Basic.TextArea {
    id: control
    padding: Theme.spacingMedium
    color: Theme.foreground
    placeholderTextColor: Theme.secondary
    selectionColor: Theme.accent
    selectedTextColor: Theme.background
    background: Rectangle {
        radius: Theme.radiusMedium
        color: control.enabled ? Theme.background : Theme.surface
        border.color: control.activeFocus ? Theme.accent : Theme.border
    }
}
