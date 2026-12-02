import QtQuick
import QtQuick.Controls.Basic as Basic

Basic.Switch {
    activeFocusOnTab: true
    topPadding: Theme.touchInset
    bottomPadding: Theme.touchInset
    palette.windowText: Theme.foreground
    palette.text: Theme.foreground
    palette.button: Theme.raised
    palette.mid: Theme.border
    palette.highlight: Theme.accent
    Accessible.role: Accessible.CheckBox
    Accessible.name: text
}
