import QtQuick
import QtQuick.Controls.Basic as Basic

// Determinate progress bar in the accent color.
Basic.ProgressBar {
    id: control
    implicitHeight: 6
    background: Rectangle {
        implicitHeight: control.implicitHeight
        radius: Theme.radiusTiny
        color: Theme.surface
    }
    contentItem: Item {
        implicitHeight: control.implicitHeight
        Rectangle {
            width: control.visualPosition * parent.width
            height: parent.height
            radius: Theme.radiusTiny
            color: Theme.accent
        }
    }
}
