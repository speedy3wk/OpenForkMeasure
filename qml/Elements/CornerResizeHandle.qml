import QtQuick

// Invisible grip where a horizontal and a vertical split handle cross. It drags
// both neighbouring splits at once; the owning layout drives the actual sizes.
// Only the cursor marks it, so the crossing stays visually clean.
Item {
    id: handle

    property bool pressed: false
    property string horizontalSplitId: ""
    property string verticalSplitId: ""

    signal dragStarted(real sceneX, real sceneY)
    signal dragMoved(real sceneX, real sceneY)
    signal dragFinished

    implicitWidth: 13
    implicitHeight: 13

    HoverHandler {
        id: hoverHandler

        cursorShape: Qt.SizeAllCursor
    }

    MouseArea {
        id: mouseArea

        // The area is larger than the grip, so map through it rather than
        // treating mouse.x/y as grip coordinates.
        function scenePoint(mouse: MouseEvent): point {
            return mouseArea.mapToItem(null, mouse.x, mouse.y);
        }

        anchors.fill: parent
        anchors.margins: -4
        preventStealing: true
        cursorShape: Qt.SizeAllCursor

        onPressed: mouse => {
            handle.pressed = true;
            const point = scenePoint(mouse);
            handle.dragStarted(point.x, point.y);
        }
        onPositionChanged: mouse => {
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
