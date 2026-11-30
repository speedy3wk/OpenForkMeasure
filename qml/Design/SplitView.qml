import QtQuick
import QtQuick.Controls.Basic as Basic

// Split panes with a thin themed handle; SplitView sizes the handle along its
// own orientation, so both implicit sizes are the same.
Basic.SplitView {
    id: splitView
    handle: Rectangle {
        implicitWidth: Theme.splitHandleWidth
        implicitHeight: Theme.splitHandleWidth
        color: Theme.background
        Rectangle {
            anchors.centerIn: parent
            width: parent.width
            height: parent.height
            color: Theme.border
        }
    }
}
