import QtQuick
import QtQuick.Controls.Basic as Controls
import QtQuick.Layouts
import OpenForkMeasure
import OpenForkMeasure.Design as Design

// Native menus (macOS) render the shortcut from the action; this content item shows it elsewhere.
Controls.MenuItem {
    id: control

    readonly property string shortcutText: action && action.shortcut && typeof action.shortcut === "string" ? ShortcutRegistry.displayText(action.shortcut) : ""

    contentItem: RowLayout {
        spacing: 24

        Controls.Label {
            Layout.fillWidth: true
            text: control.text.replace(/&&/g, "\u0001").replace(/&/g, "").replace(/\u0001/g, "&")
            font: control.font
            elide: Text.ElideRight
            color: control.enabled ? Design.Theme.foreground : Design.Theme.secondary
        }

        Controls.Label {
            visible: text.length > 0
            text: control.shortcutText
            font: control.font
            color: Design.Theme.secondary
        }
    }

    Binding {
        target: control
        property: "palette.highlight"
        value: Design.Theme.selection
        when: Qt.platform.os !== "osx"
    }

    Binding {
        target: control
        property: "palette.highlightedText"
        value: Design.Theme.foreground
        when: Qt.platform.os !== "osx"
    }
}
