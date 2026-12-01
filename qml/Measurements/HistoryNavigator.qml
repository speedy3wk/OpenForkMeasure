pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Shapes
import OpenForkMeasure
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
    // Wall-clock time of recording second 0 in ms since the epoch; NaN without a trustworthy clock,
    // which keeps the labels in elapsed time.
    property real clockOriginMs: NaN
    // IANA time zone of the clock times; empty selects this computer's.
    property string timeZone: ""
    readonly property bool clockAvailable: isFinite(clockOriginMs)

    readonly property real shownFrom: viewTo > viewFrom ? Math.max(0, viewFrom) : 0
    readonly property real shownTo: viewTo > viewFrom ? Math.min(duration, viewTo) : duration
    readonly property real minimumSpan: Math.min(duration, Math.max(1, duration / 720))
    readonly property real handleWidth: 10
    readonly property real minimumBlockWidth: 2 * handleWidth
    // Height of the overview track; the grip below the labels resizes it.
    property real trackHeight: 40
    readonly property real minimumTrackHeight: 24
    readonly property real maximumTrackHeight: 160

    signal viewRequested(real fromSeconds, real toSeconds)
    // The mouse is over the track at this time; NaN once it leaves.
    signal cursorMoved(real seconds)
    // Emitted while the grip is dragged; trackHeightEdited once when it is released.
    signal trackHeightRequested(real height)
    signal trackHeightEdited(real height)

    implicitHeight: trackHeight + Design.Theme.spacingTiny + labels.height + resizeGrip.height
    activeFocusOnTab: true
    Accessible.role: Accessible.Slider
    Accessible.name: qsTr("Recording navigator")
    Accessible.description: qsTr("Shows %1 to %2 of %3")
        .arg(pointText(shownFrom), pointText(shownTo), timeText(duration))

    function timeText(seconds: real): string {
        const total = Math.max(0, Math.round(seconds));
        const hours = Math.floor(total / 3600);
        const minutes = Math.floor(total % 3600 / 60);
        const secs = total % 60;
        const pad = function(value: int): string { return value < 10 ? "0" + value : String(value); };
        return hours > 0 ? hours + ":" + pad(minutes) + ":" + pad(secs) : minutes + ":" + pad(secs);
    }

    // A point of the recording: its clock time, or the elapsed time without a trustworthy clock.
    function pointText(seconds: real): string {
        return clockAvailable ? ClockFormat.text(clockOriginMs, seconds, timeZone) : timeText(seconds);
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
        height: navigator.trackHeight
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
                fillColor: Color.transparent(Design.Theme.secondary, 0.45)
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
            color: Color.transparent(Design.Theme.accent, 0.25)
            border.color: Design.Theme.accent
            border.width: 1
            radius: Design.Theme.radiusSmall

            // Grips mark the edges that resize the shown range.
            component Grip: Rectangle {
                width: navigator.handleWidth
                height: parent.height
                color: Color.transparent(Design.Theme.accent, 0.55)
                radius: Design.Theme.radiusSmall
                Column {
                    anchors.centerIn: parent
                    spacing: 2
                    Repeater {
                        model: 3
                        Rectangle {
                            width: 2
                            height: 8
                            radius: Design.Theme.radiusTiny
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
            // The dashboard scrolls; a drag on the navigator must not be taken over by it.
            preventStealing: true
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
            onExited: navigator.cursorMoved(NaN)
            onPositionChanged: function(mouse: MouseEvent): void {
                navigator.cursorMoved(Math.min(navigator.duration, Math.max(0, secondsAt(mouse.x))));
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
            top: track.bottom
            topMargin: Design.Theme.spacingTiny
        }
        height: shownLabel.implicitHeight
        Design.Label {
            anchors.left: parent.left
            text: navigator.pointText(0)
            color: Design.Theme.secondary
        }
        Design.Label {
            id: shownLabel
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("%1 – %2 (%3)").arg(navigator.pointText(navigator.shownFrom))
                .arg(navigator.pointText(navigator.shownTo))
                .arg(navigator.timeText(navigator.shownTo - navigator.shownFrom))
        }
        Design.Label {
            id: durationLabel
            anchors.right: parent.right
            text: navigator.clockAvailable ?
                qsTr("%1 (%2)").arg(
                    navigator.pointText(navigator.duration), navigator.timeText(navigator.duration)) :
                navigator.timeText(navigator.duration)
            color: Design.Theme.secondary
        }
        Design.Label {
            visible: !isNaN(navigator.cursorSeconds)
            anchors.right: durationLabel.left
            anchors.rightMargin: Design.Theme.spacingSmall
            text: navigator.pointText(navigator.cursorSeconds)
            color: Design.Theme.accent
        }
    }

    Item {
        id: resizeGrip
        objectName: "historyNavigatorResizeGrip"
        anchors {
            left: parent.left
            right: parent.right
            top: labels.bottom
        }
        height: 10
        Accessible.role: Accessible.Grip
        Accessible.name: qsTr("Resize the recording navigator")

        Rectangle {
            anchors.centerIn: parent
            width: 36
            height: 3
            radius: Design.Theme.radiusTiny
            color: resizeArea.containsMouse || resizeArea.pressed ? Design.Theme.accent : Design.Theme.border
        }
        MouseArea {
            id: resizeArea
            anchors.fill: parent
            hoverEnabled: true
            preventStealing: true
            cursorShape: Qt.SizeVerCursor

            property real pressY: 0
            property real pressHeight: 0
            property bool resized: false

            onPressed: function(mouse: MouseEvent): void {
                pressY = mapToItem(navigator, mouse.x, mouse.y).y;
                pressHeight = navigator.trackHeight;
                resized = false;
            }
            onPositionChanged: function(mouse: MouseEvent): void {
                if (!pressed)
                    return;
                const delta = mapToItem(navigator, mouse.x, mouse.y).y - pressY;
                resized = true;
                navigator.trackHeightRequested(Math.min(navigator.maximumTrackHeight,
                    Math.max(navigator.minimumTrackHeight, pressHeight + delta)));
            }
            onReleased: {
                if (resized)
                    navigator.trackHeightEdited(navigator.trackHeight);
            }
        }
    }

    // Relative A-weighted level of one archive row in dB, NaN where the row has none. Like the
    // timeline it uses the interval energy, so rows with quality flags still show.
    function rowLevel(row: var): real {
        const samples = Number(row.sampleCount);
        if (row.aAvailable === true && row.aEnergy > 0 && samples > 0)
            return 10 * Math.log10(row.aEnergy / samples);
        return typeof row.leqADb === "number" ? row.leqADb : NaN;
    }

    // The overview ignores the quietest and loudest intervals: levels below the floor (the level
    // 2 % of the intervals stay below) are clamped, and levels above the knee (98 %) are
    // compressed. Loud events stay visible without flattening the rest of a long recording.
    readonly property real floorPercentile: 0.02
    readonly property real kneePercentile: 0.98
    readonly property real kneeCompressionDb: 6

    function softKnee(levels: list<real>): list<real> {
        const sorted = levels.filter(function(level: real): bool { return !isNaN(level); })
            .sort(function(a: real, b: real): real { return a - b; });
        if (!sorted.length)
            return levels;
        const at = function(fraction: real): real {
            return sorted[Math.min(sorted.length - 1, Math.floor(sorted.length * fraction))];
        };
        const floor = at(floorPercentile);
        const knee = at(kneePercentile);
        return levels.map(function(level: real): real {
            if (isNaN(level))
                return level;
            return level <= floor ? floor : level <= knee ? level :
                knee + kneeCompressionDb * Math.log(1 + (level - knee) / kneeCompressionDb);
        });
    }

    // The interval levels as a filled outline with a soft knee; gaps drop to the baseline.
    function levelOutline(width: real, height: real): list<point> {
        const levels = softKnee(overview.map(function(row: var): real { return navigator.rowLevel(row); }));
        if (duration <= 0 || width <= 0 || height <= 0)
            return [];
        let low = Infinity;
        let high = -Infinity;
        levels.forEach(function(level: real): void {
            if (!isNaN(level)) {
                low = Math.min(low, level);
                high = Math.max(high, level);
            }
        });
        if (!isFinite(low))
            return [];
        const range = Math.max(1, high - low);
        const top = height * 0.1;
        const points = [];
        let previousEnd = NaN;
        overview.forEach(function(row: var, index: int): void {
            const level = levels[index];
            if (isNaN(level))
                return;
            if (isNaN(previousEnd) || row.startSeconds > previousEnd + 1e-6) {
                if (!isNaN(previousEnd))
                    points.push(Qt.point(position(previousEnd), height));
                points.push(Qt.point(position(row.startSeconds), height));
            }
            const y = height - (level - low) / range * (height - top) - 1;
            points.push(Qt.point(position(row.startSeconds), y));
            points.push(Qt.point(position(row.endSeconds), y));
            previousEnd = row.endSeconds;
        });
        points.push(Qt.point(position(previousEnd), height));
        return points;
    }
}
