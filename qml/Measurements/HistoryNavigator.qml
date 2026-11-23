import QtQuick
import QtQuick.Shapes
import OpenForkMeasure.Design as Design

// Overview of a whole verified recording above its History timeline. The block
// is the range the timeline shows: drag it to move, drag its edges to resize,
// click the track to center it there.
Item {
    id: navigator

    // Length of the whole recording in seconds.
    required property real duration
    // Archive overview rows: {startSeconds, endSeconds, leqADb, leqCDb}.
    property list<var> overview: []
    // The range the timeline shows; viewTo <= viewFrom selects the whole recording.
    property real viewFrom: 0
    property real viewTo: 0
    // Cursor of the linked timeline in seconds; NaN without one.
    property real cursorSeconds: NaN

    readonly property real shownFrom: viewTo > viewFrom ? Math.max(0, viewFrom) : 0
    readonly property real shownTo: viewTo > viewFrom ? Math.min(duration, viewTo) : duration
    readonly property real minimumSpan: Math.min(duration, Math.max(1, duration / 720))
    readonly property real handleWidth: 10
    readonly property real minimumBlockWidth: 2 * handleWidth

    signal viewRequested(real fromSeconds, real toSeconds)

    implicitHeight: 64
    activeFocusOnTab: true
    Accessible.role: Accessible.Slider
    Accessible.name: qsTr("Recording navigator")
    Accessible.description: qsTr("Shows %1 to %2 of %3").arg(timeText(shownFrom)).arg(timeText(shownTo))
        .arg(timeText(duration))

    function timeText(seconds: real): string {
        const total = Math.max(0, Math.round(seconds));
        const hours = Math.floor(total / 3600);
        const minutes = Math.floor(total % 3600 / 60);
        const secs = total % 60;
        const pad = function(value: int): string { return value < 10 ? "0" + value : String(value); };
        return hours > 0 ? hours + ":" + pad(minutes) + ":" + pad(secs) : minutes + ":" + pad(secs);
    }

    function position(seconds: real): real {
        return duration > 0 ? seconds / duration * track.width : 0;
    }

    // Moves or resizes the shown range; the result always stays inside the recording.
    function request(from: real, to: real): void {
        if (duration <= 0)
            return;
        const span = Math.min(duration, Math.max(minimumSpan, to - from));
        const start = Math.min(Math.max(0, from), duration - span);
        navigator.viewRequested(start, start + span);
    }

    function zoom(factor: real): void {
        const center = (shownFrom + shownTo) / 2;
        const span = (shownTo - shownFrom) * factor;
        navigator.request(center - span / 2, center + span / 2);
    }

    Keys.onPressed: function(event: KeyEvent): void {
        const span = shownTo - shownFrom;
        const step = span * (event.modifiers & Qt.ShiftModifier ? 0.01 : 0.1);
        event.accepted = true;
        if (event.key === Qt.Key_Left)
            request(shownFrom - step, shownTo - step);
        else if (event.key === Qt.Key_Right)
            request(shownFrom + step, shownTo + step);
        else if (event.key === Qt.Key_Home)
            request(0, span);
        else if (event.key === Qt.Key_End)
            request(duration - span, duration);
        else if (event.key === Qt.Key_Plus || event.key === Qt.Key_Equal)
            zoom(0.5);
        else if (event.key === Qt.Key_Minus)
            zoom(2);
        else
            event.accepted = false;
    }

    Rectangle {
        id: track
        anchors {
            left: parent.left
            right: parent.right
            top: parent.top
        }
        height: parent.height - labels.height - Design.Theme.spacingTiny
        radius: Design.Theme.radiusSmall
        color: Design.Theme.surface
        border.color: navigator.activeFocus ? Design.Theme.accent : Design.Theme.border
        border.width: Design.Theme.borderWidth
        clip: true

        Shape {
            anchors.fill: parent
            preferredRendererType: Shape.CurveRenderer
            ShapePath {
                strokeWidth: 0
                fillColor: Qt.alpha(Design.Theme.secondary, 0.45)
                PathPolyline {
                    path: navigator.levelOutline(track.width, track.height)
                }
            }
        }

        Rectangle {
            id: block
            objectName: "historyNavigatorBlock"
            x: navigator.position(navigator.shownFrom)
            width: Math.max(navigator.minimumBlockWidth,
                            navigator.position(navigator.shownTo) - navigator.position(navigator.shownFrom))
            height: parent.height
            color: Qt.alpha(Design.Theme.accent, 0.25)
            border.color: Design.Theme.accent
            border.width: 1
            radius: Design.Theme.radiusSmall

            // Grips mark the edges that resize the shown range.
            component Grip: Rectangle {
                width: navigator.handleWidth
                height: parent.height
                color: Qt.alpha(Design.Theme.accent, 0.55)
                radius: Design.Theme.radiusSmall
                Column {
                    anchors.centerIn: parent
                    spacing: 2
                    Repeater {
                        model: 3
                        Rectangle {
                            width: 2
                            height: 8
                            radius: 1
                            color: Design.Theme.raised
                        }
                    }
                }
            }
            Grip {
                objectName: "historyNavigatorGripLeft"
                anchors.left: parent.left
            }
            Grip {
                objectName: "historyNavigatorGripRight"
                anchors.right: parent.right
            }
        }

        Rectangle {
            visible: !isNaN(navigator.cursorSeconds)
            x: navigator.position(navigator.cursorSeconds)
            width: 1
            height: parent.height
            color: Design.Theme.foreground
        }

        MouseArea {
            id: drag
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: {
                const zone = drag.pressed ? drag.mode : drag.zoneAt(drag.mouseX);
                return zone === "left" || zone === "right" ? Qt.SizeHorCursor :
                       zone === "move" ? Qt.OpenHandCursor : Qt.ArrowCursor;
            }

            property string mode: ""
            property real pressSeconds: 0
            property real pressFrom: 0
            property real pressTo: 0

            function secondsAt(pixel: real): real {
                return track.width > 0 ? pixel / track.width * navigator.duration : 0;
            }

            function zoneAt(pixel: real): string {
                const left = block.x;
                const right = block.x + block.width;
                if (Math.abs(pixel - left) <= navigator.handleWidth)
                    return "left";
                if (Math.abs(pixel - right) <= navigator.handleWidth)
                    return "right";
                return pixel > left && pixel < right ? "move" : "";
            }

            onPressed: function(mouse: MouseEvent): void {
                navigator.forceActiveFocus();
                mode = zoneAt(mouse.x);
                pressFrom = navigator.shownFrom;
                pressTo = navigator.shownTo;
                if (mode === "") {
                    // Center the block on the click and keep dragging it from there.
                    const half = (pressTo - pressFrom) / 2;
                    navigator.request(secondsAt(mouse.x) - half, secondsAt(mouse.x) + half);
                    mode = "move";
                    pressFrom = navigator.shownFrom;
                    pressTo = navigator.shownTo;
                }
                pressSeconds = secondsAt(mouse.x);
            }
            onPositionChanged: function(mouse: MouseEvent): void {
                if (!pressed)
                    return;
                const delta = secondsAt(mouse.x) - pressSeconds;
                if (mode === "left")
                    navigator.request(Math.min(pressFrom + delta, pressTo - navigator.minimumSpan), pressTo);
                else if (mode === "right")
                    navigator.request(pressFrom, Math.max(pressTo + delta, pressFrom + navigator.minimumSpan));
                else
                    navigator.request(pressFrom + delta, pressTo + delta);
            }
            onReleased: mode = ""
        }
    }

    Item {
        id: labels
        anchors {
            left: parent.left
            right: parent.right
            bottom: parent.bottom
        }
        height: shownLabel.implicitHeight
        Design.Label {
            anchors.left: parent.left
            text: navigator.timeText(0)
            color: Design.Theme.secondary
        }
        Design.Label {
            id: shownLabel
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("%1 – %2 (%3)").arg(navigator.timeText(navigator.shownFrom))
                .arg(navigator.timeText(navigator.shownTo))
                .arg(navigator.timeText(navigator.shownTo - navigator.shownFrom))
        }
        Design.Label {
            anchors.right: parent.right
            text: navigator.timeText(navigator.duration)
            color: Design.Theme.secondary
        }
    }

    // The A-weighted interval levels as a filled outline, scaled to the recorded range.
    function levelOutline(width: real, height: real): list<point> {
        const rows = overview.filter(function(row: var): bool { return typeof row.leqADb === "number"; });
        if (!rows.length || duration <= 0 || width <= 0 || height <= 0)
            return [];
        let low = Infinity;
        let high = -Infinity;
        rows.forEach(function(row: var): void {
            low = Math.min(low, row.leqADb);
            high = Math.max(high, row.leqADb);
        });
        const range = Math.max(1, high - low);
        const top = height * 0.1;
        const points = [Qt.point(position(rows[0].startSeconds), height)];
        rows.forEach(function(row: var): void {
            const y = height - (row.leqADb - low) / range * (height - top) - 1;
            points.push(Qt.point(position(row.startSeconds), y));
            points.push(Qt.point(position(row.endSeconds), y));
        });
        points.push(Qt.point(position(rows[rows.length - 1].endSeconds), height));
        return points;
    }
}
