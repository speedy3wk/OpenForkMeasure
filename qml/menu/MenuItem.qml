import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import OpenForkMeasureModule

// Native menus (macOS) render the shortcut from the action; this content item shows it elsewhere.
Controls.MenuItem {
    id: control

    readonly property string shortcutText: action && action.shortcut && typeof action.shortcut === "string" ?
                                               ShortcutRegistry.displayText(action.shortcut) : ""

    contentItem: RowLayout {
        spacing: 24
        Controls.Label {
            Layout.fillWidth: true
            text: control.text.replace(/&&/g, "\u0001").replace(/&/g, "").replace(/\u0001/g, "&")
            font: control.font
            elide: Text.ElideRight
            color: control.enabled ? control.Material.foreground : control.Material.hintTextColor
        }
        Controls.Label {
            visible: text.length > 0
            text: control.shortcutText
            font: control.font
            color: control.Material.hintTextColor
        }
    }
}
