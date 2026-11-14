import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import OpenForkMeasure.Design as Design

Item {
    id: handle

    property bool vertical: false

    function alpha(color: color, opacity: real): color {
        return Qt.rgba(color.r, color.g, color.b, opacity)
    }

    implicitWidth: vertical ? 7 : 1
    implicitHeight: vertical ? 1 : 7

    Rectangle {
        anchors.centerIn: parent
        width: handle.vertical ? 1 : parent.width
        height: handle.vertical ? parent.height : 1
        color: SplitHandle.pressed
               ? Material.accentColor
               : SplitHandle.hovered
                                 ? handle.alpha(Material.accentColor, 0.72)
                                 : handle.alpha(Material.foreground, 0.18)

        Behavior on color {
            ColorAnimation { duration: Design.Theme.durationNormal }
        }
    }

    HoverHandler {
        cursorShape: handle.vertical ? Qt.SplitHCursor : Qt.SplitVCursor
    }
}
