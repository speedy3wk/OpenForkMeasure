import QtQuick 2.15
import QtQuick.Controls 2.15
import QtQuick.Controls.Material 2.15

Item {
    id: handle

    property bool vertical: false

    function alpha(color, opacity) {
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
            ColorAnimation { duration: 120 }
        }
    }

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.NoButton
        hoverEnabled: true
        cursorShape: handle.vertical ? Qt.SizeHorCursor : Qt.SizeVerCursor
    }
}
