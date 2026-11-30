import QtQuick
import QtQuick.Controls.Basic as Basic

// Small floating hint on the raised surface.
Basic.ToolTip {
    id: control
    padding: Theme.spacingMedium
    background: Rectangle {
        radius: Theme.radiusSmall
        color: Theme.raised
        border.color: Theme.border
    }
    contentItem: Text {
        text: control.text
        font: control.font
        color: Theme.foreground
        wrapMode: Text.Wrap
    }
}
