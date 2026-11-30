import QtQuick
import QtQuick.Controls.Basic as Basic

// Menu bar of the main window; macOS still uses the native menu bar.
Basic.MenuBar {
    id: control
    background: Rectangle {
        implicitHeight: Theme.controlHeightRow
        color: Theme.surface
        Rectangle {
            anchors.bottom: parent.bottom
            width: parent.width
            height: 1
            color: Theme.border
        }
    }
}
