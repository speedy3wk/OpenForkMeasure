import QtQuick
import QtQuick.Controls.Basic as Basic

Basic.CheckBox {
    activeFocusOnTab: true
    topPadding: Theme.touchInset
    bottomPadding: Theme.touchInset
    palette.windowText: Theme.foreground
    palette.text: Theme.foreground
    palette.button: Theme.background
    palette.base: Theme.background
    palette.light: Theme.selection
    palette.mid: Theme.border
    palette.highlight: Theme.accent
    Accessible.role: Accessible.CheckBox
    Accessible.name: text
}
