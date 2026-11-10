import QtQuick
import QtQuick.Controls as Controls

Controls.MenuItem {
    id: control

    property var shortcut

    Shortcut {
        enabled: control.enabled
        context: Qt.ApplicationShortcut
        sequences: control.shortcut ? [control.shortcut] : []
        onActivated: control.triggered()
    }
}