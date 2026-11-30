import QtQuick
import QtQuick.Controls.Basic as Basic

// Sliding side menu on the raised surface.
Basic.Drawer {
    id: control
    background: Rectangle {
        color: Theme.raised
        Rectangle {
            anchors.right: parent.right
            width: 1
            height: parent.height
            color: Theme.border
        }
    }
}
