import QtQuick
import QtQuick.Controls.Basic as Basic

// Modal dialog on the themed surface. Content and standard buttons stay as in
// Basic; standard buttons use Design.Button.
Basic.Dialog {
    id: control
    modal: true
    padding: Theme.spacingXLarge
    topInset: Theme.touchInset
    bottomInset: Theme.touchInset
    background: Rectangle {
        radius: Theme.radiusXLarge
        color: Theme.raised
        border.color: Theme.border
    }
}
