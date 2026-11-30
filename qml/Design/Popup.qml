import QtQuick
import QtQuick.Controls.Basic as Basic

// Floating panel on the raised surface. Base of Design.Sheet.
Basic.Popup {
    id: control
    padding: Theme.spacingLarge
    background: Rectangle {
        radius: Theme.radiusLarge
        color: Theme.raised
        border.color: Theme.border
    }
}
