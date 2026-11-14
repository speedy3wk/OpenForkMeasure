pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import OpenForkMeasure.Design as Design

Design.Frame {
    id: chart
    property var intervals: []
    property bool current: false
    property real correctionADb: 0
    property real correctionCDb: 0
    property real limitDb: NaN
    property real fromSeconds: 0
    property real toSeconds: 1
    property string unavailableReason: ""
    property var markers: []
    property string markerCoverage: ""
    readonly property var series: intervals.filter(function(point: var): bool {
        return point.endSeconds > fromSeconds && point.startSeconds < toSeconds;
    })
    implicitHeight: 255
    signal markerActivated(var marker)
    function repaint(): void { canvas.requestPaint(); }
    onIntervalsChanged: repaint()
    onFromSecondsChanged: repaint()
    onToSecondsChanged: repaint()
    onLimitDbChanged: repaint()
    onCorrectionADbChanged: repaint()
    onCorrectionCDbChanged: repaint()
    onMarkersChanged: repaint()
    function markerAt(x: real, width: real): var {
        const left = 35, right = width - 12;
        if (right <= left)
            return null;
        let nearest = null, distance = 9;
        for (const marker of markers) {
            if (marker.seconds < fromSeconds || marker.seconds > toSeconds)
                continue;
            const position = left + (marker.seconds - fromSeconds) /
                Math.max(1, toSeconds - fromSeconds) * (right - left);
            const candidateDistance = Math.abs(x - position);
            if (candidateDistance < distance) {
                nearest = marker;
                distance = candidateDistance;
            }
        }
        return nearest;
    }
    Connections {
        target: Design.Theme
        function onPaletteChanged(): void { chart.repaint(); }
    }
    ColumnLayout {
        anchors.fill: parent
        Canvas {
            id: canvas
            objectName: "measurementTimeline"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Accessible.role: Accessible.Graphic
            Accessible.name: qsTr("Energy-weighted A/C interval levels; gaps are not connected")
            Accessible.description: chart.markerCoverage
            opacity: chart.current ? 1 : 0.6
            onWidthChanged: requestPaint()
            onHeightChanged: requestPaint()
            onPaint: {
                const ctx = getContext("2d");
                ctx.reset();
                const left = 35, right = width - 12, top = 12, bottom = height - 26;
                if (right <= left || bottom <= top)
                    return;
                const values = [];
                for (const point of chart.series) {
                    if (typeof point.leqADb === "number" && Number.isFinite(point.leqADb))
                        values.push(point.leqADb + chart.correctionADb);
                    if (typeof point.leqCDb === "number" && Number.isFinite(point.leqCDb))
                        values.push(point.leqCDb + chart.correctionCDb);
                }
                if (Number.isFinite(chart.limitDb))
                    values.push(chart.limitDb);
                const min = values.length ? Math.floor((Math.min.apply(null, values) - 3) / 10) * 10 : 60;
                const max = values.length ? Math.max(min + 20, Math.ceil((Math.max.apply(null, values) + 3) / 10) * 10) : 110;
                const step = max - min > 60 ? 20 : 10;
                function x(seconds: real): real { return left + (seconds - chart.fromSeconds) / Math.max(1, chart.toSeconds - chart.fromSeconds) * (right - left); }
                function y(db: real): real { return bottom - (db - min) / (max - min) * (bottom - top); }
                ctx.font = "10px sans-serif";
                ctx.fillStyle = Design.Theme.secondary;
                for (let db = Math.ceil(min / step) * step; db <= max; db += step) {
                    ctx.strokeStyle = Design.Theme.border;
                    ctx.beginPath(); ctx.moveTo(left, y(db)); ctx.lineTo(right, y(db)); ctx.stroke();
                    ctx.fillText(db.toFixed(0), 2, y(db) + 3);
                }
                const span = Math.max(1, chart.toSeconds - chart.fromSeconds);
                const timeStep = [5, 10, 15, 30, 60, 120, 300, 600, 900, 1800, 3600, 7200]
                    .find(function(candidate: real): bool { return span / candidate <= 5; }) || Math.ceil(span / 5 / 3600) * 3600;
                for (let seconds = Math.ceil(chart.fromSeconds / timeStep) * timeStep; seconds <= chart.toSeconds; seconds += timeStep) {
                    const whole = Math.round(seconds);
                    const minutes = Math.floor(whole / 60);
                    const label = (minutes >= 60 ? Math.floor(minutes / 60) + ":" + String(minutes % 60).padStart(2, "0") : minutes) +
                        ":" + String(whole % 60).padStart(2, "0");
                    const px = Math.min(right - 25, Math.max(left - 10, x(seconds) - 12));
                    ctx.fillText(label, px, height - 6);
                }
                ctx.save();
                ctx.beginPath(); ctx.rect(left, top, right - left, bottom - top); ctx.clip();
                if (Number.isFinite(chart.limitDb)) {
                    ctx.strokeStyle = Design.Theme.warning;
                    ctx.setLineDash([4, 4]);
                    ctx.beginPath(); ctx.moveTo(left, y(chart.limitDb)); ctx.lineTo(right, y(chart.limitDb)); ctx.stroke();
                    ctx.setLineDash([]);
                }
                for (const curve of ["A", "C"]) {
                    ctx.strokeStyle = curve === "A" ? Design.Theme.accent : Design.Theme.secondary;
                    ctx.lineWidth = 1.5;
                    ctx.beginPath();
                    let previous = null;
                    for (const point of chart.series) {
                        const value = point["leq" + curve + "Db"];
                        if (typeof value !== "number" || !Number.isFinite(value) || point.valid === false ||
                            Number(point.invalidSamples || 0) > 0 || Number(point.droppedFrames || 0) > 0) {
                            previous = null;
                            continue;
                        }
                        const px = x((point.startSeconds + point.endSeconds) / 2);
                        const py = y(value + (curve === "A" ? chart.correctionADb : chart.correctionCDb));
                        if (previous && point.gapBefore !== true && point.startSeconds <= previous.endSeconds + 0.001)
                            ctx.lineTo(px, py);
                        else
                            ctx.moveTo(px, py);
                        previous = point;
                    }
                    ctx.stroke();
                }
                for (const marker of chart.markers) {
                    if (marker.seconds < chart.fromSeconds || marker.seconds > chart.toSeconds)
                        continue;
                    const px = x(marker.seconds);
                    ctx.strokeStyle = marker.kind === "clipping" ? Design.Theme.danger : marker.kind === "clip" ? Design.Theme.warning : Design.Theme.accent;
                    ctx.fillStyle = ctx.strokeStyle;
                    ctx.lineWidth = 1;
                    ctx.setLineDash([2, 3]);
                    ctx.beginPath(); ctx.moveTo(px, top); ctx.lineTo(px, bottom); ctx.stroke();
                    ctx.setLineDash([]);
                    ctx.beginPath(); ctx.arc(px, top + 3, 3, 0, 2 * Math.PI); ctx.fill();
                }
                ctx.restore();
            }
            MouseArea {
                anchors.fill: parent
                onClicked: function(mouse) {
                    const marker = chart.markerAt(mouse.x, width);
                    if (marker)
                        chart.markerActivated(marker);
                }
            }
        }
        Design.Label {
            Layout.fillWidth: true
            visible: chart.series.length === 0
            text: chart.unavailableReason || qsTr("Waiting for committed intervals")
            color: Design.Theme.secondary
            wrapMode: Text.WordWrap
        }
        Design.Label {
            Layout.fillWidth: true
            color: Design.Theme.secondary
            font.pixelSize: Design.Theme.fontSizeCaption
            text: qsTr("LAeq, interval · LCeq, interval · elapsed time · gaps remain unknown")
            wrapMode: Text.WordWrap
        }
        Design.Label {
            Layout.fillWidth: true
            visible: chart.markerCoverage.length > 0
            text: chart.markerCoverage
            color: Design.Theme.secondary
            font.pixelSize: Design.Theme.fontSizeCaption
            wrapMode: Text.WordWrap
        }
    }
}
