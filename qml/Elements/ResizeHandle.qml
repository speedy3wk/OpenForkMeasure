import QtQuick
import QtQuick.Controls.Basic
import OpenForkMeasure.Design as Design

Item {
    id: handle

    property bool vertical: false

    implicitWidth: vertical ? 7 : 1
    implicitHeight: vertical ? 1 : 7

    Rectangle {
        anchors.centerIn: parent
        width: handle.vertical ? 1 : parent.width
        height: handle.vertical ? parent.height : 1
        color: SplitHandle.pressed
               ? Design.Theme.accent
               : SplitHandle.hovered
                                 ? Color.transparent(Design.Theme.accent, 0.72)
                                 : Color.transparent(Design.Theme.foreground, 0.18)

        Behavior on color {
            ColorAnimation { duration: Design.Theme.durationNormal }
        }
    }

    HoverHandler {
        cursorShape: handle.vertical ? Qt.SplitHCursor : Qt.SplitVCursor
    }
}
