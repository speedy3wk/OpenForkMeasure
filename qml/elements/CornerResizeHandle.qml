import QtQuick
import OpenForkMeasure.Design as Design

// Corner grip where a horizontal and a vertical split handle cross. It drags
// both neighbouring splits at once; the owning layout drives the actual sizes.
Item {
    id: handle

    property bool pressed: false
    property bool dragging: false
    property string horizontalSplitId: ""
    property string verticalSplitId: ""
    property real dragStartX: 0
    property real dragStartY: 0
    property real startWidth: 0
    property real startHeight: 0

    readonly property int dotSize: 5

    signal dragStarted(real sceneX, real sceneY)
    signal dragMoved(real sceneX, real sceneY)
    signal dragFinished()

    implicitWidth: 13
    implicitHeight: 13

    Rectangle {
        anchors.centerIn: parent
        width: handle.dotSize
        height: handle.dotSize
        radius: width / 2
        color: handle.pressed || handle.dragging
               ? Design.Theme.accent
               : hoverHandler.hovered
                 ? Qt.rgba(Design.Theme.accent.r, Design.Theme.accent.g, Design.Theme.accent.b, 0.72)
                 : Qt.rgba(Design.Theme.foreground.r, Design.Theme.foreground.g, Design.Theme.foreground.b, 0.18)

        Behavior on color {
            ColorAnimation { duration: Design.Theme.durationNormal }
        }
    }

    HoverHandler {
        id: hoverHandler
        cursorShape: Qt.SizeAllCursor
    }

    MouseArea {
        id: mouseArea
        anchors.fill: parent
        anchors.margins: -4
        preventStealing: true
        cursorShape: Qt.SizeAllCursor

        // The area is larger than the grip, so map through it rather than
        // treating mouse.x/y as grip coordinates.
        function scenePoint(mouse): point {
            return mouseArea.mapToItem(null, mouse.x, mouse.y);
        }

        onPressed: (mouse) => {
            handle.pressed = true;
            const point = scenePoint(mouse);
            handle.dragStarted(point.x, point.y);
        }
        onPositionChanged: (mouse) => {
            if (!handle.pressed)
                return;
            const point = scenePoint(mouse);
            handle.dragMoved(point.x, point.y);
        }
        onReleased: {
            handle.pressed = false;
            handle.dragFinished();
        }
        onCanceled: {
            handle.pressed = false;
            handle.dragFinished();
        }
    }
}
