pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import SourceModel 1.0
import "../Design" as Design

Design.Pane {
    id: dashboard
    objectName: "measurementDashboard"
    property var session: null
    property var remoteHost: null
    property bool history: false
    property bool focusMode: false
    property int pointIndex: 0
    property var observation: ({})
    property var observedSource: null
    property string observationError: ""
    property int nowSeconds: 0
    property var archiveTimeline: []
    property string timelineError: ""
    property string timelineRequestId: ""
    property string remoteCommandId: ""
    property string remoteCommandAction: ""
    property bool remoteStopping: false
    property string remoteCommandMessage: ""
    readonly property var remoteSnapshot: remoteHost ? remoteHost.workspaceSnapshot : ({})
    readonly property bool workerReady: remoteHost ? remoteHost.connectionState === "connected" && remoteSnapshot.workerState === "ready" : measurementWorker.connectionState === "ready"
    readonly property var recording: session ? remoteHost ? (remoteSnapshot.recordings || {})[session.id] || null : measurementWorker.recordings[session.id] || null : null
    readonly property var points: session && session.state === "recorded" ? session.recordingEvidence.points || [] : recording ? recording.points || [] : []
    readonly property var point: session ? points[pointIndex] || {} : observation
    readonly property var preparedPoint: session && points[pointIndex] ? session.points.find(function(p) { return p.id === points[pointIndex].id; }) || null : null
    readonly property var location: preparedPoint ? preparedPoint.snapshot.chain.audienceLocation || {} : ({})
    readonly property int ageSeconds: {
        const stamp = session ? recording ? recording.lastUpdateUtc : "" : observation.updatedUtc;
        return stamp ? Math.max(0, nowSeconds - Math.floor(new Date(stamp).getTime() / 1000)) : 999;
    }
    readonly property bool current: session ? !!recording && workerReady && recording.fresh === true && recording.state === "recording" && ageSeconds < 5 : observation.available === true && ageSeconds < 5
    readonly property var assessment: session ? session.state === "recorded" ? session.profileAssessment : recording ? remoteHost ? recording.assessment || ({}) : measurementWorkspace.assessRecording(session.id, recording.points || [], current) : ({}) : ({})
    readonly property var rules: {
        const result = (assessment.points || []).find(function(p) { return p.id === point.id; });
        return result ? result.rules || [] : [];
    }
    readonly property real duration: history ? Number(point.durationSeconds || 0) :
                                     Number(point.committedFrames || 0) / Math.max(1, Number(point.sampleRate || 1))
    readonly property var intervals: history ? archiveTimeline : point.timeline || []
    readonly property real timelineEnd: history ? duration : intervals.length ? intervals[intervals.length - 1].endSeconds : 1
    readonly property real rangeEnd: history ? Math.max(1, timelineEnd - scrollBack.value) : Math.max(1, timelineEnd)
    readonly property real rangeStart: Math.max(0, rangeEnd - windowChoice.currentValue * 60)
    signal preparationRequested
    signal verificationRequested

    function refreshObservation() {
        nowSeconds = Math.floor(Date.now() / 1000);
        if (!session && observedSource) {
            if (typeof observedSource.liveMeasurement !== "function") {
                observation = {};
                observationError = qsTr("Select a local Measurement source.");
                return;
            }
            observation = observedSource.liveMeasurement();
            observationError = observation.available ? "" : observation.reason || qsTr("Source unavailable");
        }
    }
    function refreshTimeline() {
        timelineRequestId = "";
        if (!history || !session || !point.id || duration <= 0) {
            archiveTimeline = [];
            timelineError = qsTr("No verified recording timeline available");
            return;
        }
        if (remoteHost) {
            timelineRequestId = remoteHost.recordingTimeline(session.id, point.id, rangeStart, rangeEnd);
            if (!timelineRequestId) {
                archiveTimeline = [];
                timelineError = qsTr("Remote timeline is unavailable.");
            }
            return;
        }
        const result = measurementWorkspace.recordingTimeline(session.id, point.id, rangeStart, rangeEnd, 360);
        archiveTimeline = result.intervals || [];
        timelineError = result.error || "";
    }
    onHistoryChanged: timelineQuery.restart()
    onRangeStartChanged: timelineQuery.restart()
    onRangeEndChanged: timelineQuery.restart()
    onPointChanged: if (history) timelineQuery.restart()
    onSessionChanged: {
        pointIndex = 0;
        scrollBack.value = 0;
        timelineQuery.restart();
    }
    function updateRemoteStop() {
        if (remoteStopping && recording && recording.fresh && recording.state !== "recording" &&
                recording.state !== "starting") {
            remoteStopping = false;
            remoteCommandMessage = qsTr("Worker status: %1").arg(recording.state || qsTr("unknown"));
        }
    }
    onRecordingChanged: updateRemoteStop()
    Connections {
        target: dashboard.remoteHost
        function onRecordingTimelineFinished(id, result) {
            if (id !== dashboard.timelineRequestId)
                return;
            dashboard.timelineRequestId = "";
            dashboard.archiveTimeline = result.intervals || [];
            dashboard.timelineError = result.error || "";
        }
        function onWorkspaceCommandFinished(id, response) {
            if (id !== dashboard.remoteCommandId)
                return;
            dashboard.remoteCommandId = "";
            dashboard.remoteStopping = dashboard.remoteCommandAction === "stopRecording" &&
                                       (response.state === "pending" || response.state === "unknown");
            dashboard.remoteCommandMessage = response.state === "pending" ?
                qsTr("Waiting for worker confirmation.") : response.error || response.state;
            dashboard.updateRemoteStop();
        }
    }
    Component.onCompleted: refreshObservation()
    Timer {
        interval: 1000
        repeat: true
        running: dashboard.visible
        onTriggered: dashboard.refreshObservation()
    }
    Timer {
        id: timelineQuery
        interval: 180
        onTriggered: dashboard.refreshTimeline()
    }
    padding: 16
    RowLayout {
        id: statusRow
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        Design.Label {
            objectName: "sessionRecordingStatus"
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            font.bold: true
            wrapMode: Text.WordWrap
            text: !dashboard.session ? dashboard.remoteHost ? qsTr("Remote session unavailable · reconnect") : qsTr("Live only · not recorded") : dashboard.session.state === "recorded" ? qsTr("Archive verified") : dashboard.session.state === "preparing" ? qsTr("Prepared · not recording") : !dashboard.recording || !dashboard.workerReady ? qsTr("Recording state unknown · reconnect") : dashboard.recording.state === "recording" ? dashboard.current ? qsTr("Recording") : qsTr("Recording · values outdated") : dashboard.recording.state || qsTr("Awaiting capture confirmation")
            color: dashboard.current || dashboard.history ? Design.Theme.foreground : Design.Theme.secondary
            Accessible.role: Accessible.StaticText
        }
        Design.Label {
            objectName: "recordingElapsed"
            visible: !!dashboard.session
            font.pixelSize: 13
            text: {
                const seconds = Math.floor(dashboard.duration);
                return String(Math.floor(seconds / 3600)).padStart(2, "0") + ":" + String(Math.floor(seconds / 60) % 60).padStart(2, "0") + ":" + String(seconds % 60).padStart(2, "0");
            }
            color: Design.Theme.secondary
        }
        Design.Button {
            objectName: "stopSessionRecording"
            text: qsTr("Stop recording")
            font.pixelSize: Math.min(dashboard.font.pixelSize > 0 ? dashboard.font.pixelSize : 14, 18)
            enabled: dashboard.workerReady && !!dashboard.recording && dashboard.recording.fresh === true &&
                     (dashboard.remoteHost ? dashboard.remoteSnapshot.controlEnabled && dashboard.recording.state === "recording" && !dashboard.remoteStopping && !dashboard.remoteCommandId :
                      (dashboard.recording.state === "recording" || dashboard.recording.state === "starting" || dashboard.recording.state === "persistence-error"))
            visible: !!dashboard.session && dashboard.session.state === "recording-requested"
            onClicked: stop.open()
        }
    }
    ScrollView {
        id: scroll
        objectName: "dashboardScroll"
        anchors.top: statusRow.bottom
        anchors.topMargin: 12
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        clip: true
        contentWidth: availableWidth
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        ColumnLayout {
            width: scroll.availableWidth
            spacing: 12
            Design.Label {
                Layout.fillWidth: true
                visible: !!dashboard.session && dashboard.session.state === "recorded"
                text: dashboard.session && dashboard.session.points.some(function(p) { return p.postCheckStatus === "missing"; }) ? qsTr("Next: document the post-check, then export the report. Missing checks remain visible in the report.") : qsTr("Post-check documented. Export the report when ready.")
                color: Design.Theme.secondary
                wrapMode: Text.WordWrap
            }
            RowLayout {
                Layout.fillWidth: true
                visible: !dashboard.session && !dashboard.remoteHost
                Design.ComboBox {
                    id: sourceChoice
                    Layout.fillWidth: true
                    model: SourceModel {
                        id: sourceModel
                        list: sourceList
                        unrollGroups: true
                    }
                    textRole: "title"
                    Accessible.name: qsTr("Source to observe")
                    onActivated: function(index) {
                        const shared = sourceModel.getShared(index);
                        dashboard.observedSource = shared ? shared.data : null;
                        dashboard.refreshObservation();
                    }
                }
                Design.Button {
                    text: qsTr("Observe")
                    enabled: sourceChoice.currentIndex >= 0
                    onClicked: {
                        const shared = sourceModel.getShared(sourceChoice.currentIndex);
                        dashboard.observedSource = shared ? shared.data : null;
                        dashboard.refreshObservation();
                    }
                }
            }
            Design.ComboBox {
                Layout.fillWidth: true
                visible: dashboard.points.length > 1
                model: dashboard.session ? dashboard.session.points.map(function(p) { return p.snapshot.name; }) : []
                currentIndex: dashboard.pointIndex
                Accessible.name: qsTr("Measurement point")
                onActivated: function(index) { dashboard.pointIndex = index; }
            }
            Design.Label {
                Layout.fillWidth: true
                visible: !!dashboard.recording && !dashboard.current && !dashboard.history && !!dashboard.recording.lastUpdateUtc
                text: dashboard.recording ? qsTr("Last update: %1").arg(Qt.formatDateTime(new Date(dashboard.recording.lastUpdateUtc), Qt.DefaultLocaleShortDate)) : ""
                color: Design.Theme.secondary
                wrapMode: Text.WordWrap
            }
            Design.Label {
                Layout.fillWidth: true
                visible: dashboard.remoteCommandMessage.length > 0
                text: dashboard.remoteCommandMessage
                wrapMode: Text.Wrap
            }
            Design.Label {
                Layout.fillWidth: true
                visible: dashboard.observationError.length > 0 || !!dashboard.recording && !!dashboard.recording.lastError
                text: dashboard.observationError || (dashboard.recording ? dashboard.recording.lastError || "" : "")
                wrapMode: Text.WordWrap
                color: Design.Theme.danger
                Accessible.role: Accessible.AlertMessage
            }
            LiveLevels {
                id: levels
                Layout.fillWidth: true
                point: dashboard.point
                pointName: dashboard.preparedPoint ? dashboard.preparedPoint.snapshot.name : dashboard.observation.sourceName || ""
                current: dashboard.current || dashboard.history
                profileRules: dashboard.rules
                focusMode: dashboard.focusMode
            }
            RowLayout {
                id: rangeControls
                Layout.fillWidth: true
                Design.ComboBox {
                    id: windowChoice
                    model: [{text: qsTr("5 min"), value: 5}, {text: qsTr("30 min"), value: 30}, {text: qsTr("Full archive"), value: Math.max(1, Math.ceil(dashboard.duration / 60))}]
                    textRole: "text"
                    valueRole: "value"
                    currentIndex: 1
                    Accessible.name: qsTr("History time range")
                    onActivated: timelineQuery.restart()
                }
                Slider {
                    id: scrollBack
                    Layout.fillWidth: true
                    visible: dashboard.history
                    from: 0
                    to: Math.max(0, dashboard.timelineEnd - windowChoice.currentValue * 60)
                    Accessible.name: qsTr("Scroll back in archive")
                }
                Design.Label {
                    color: Design.Theme.secondary
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    text: dashboard.history ? qsTr("Verified archive") : dashboard.session ? qsTr("Committed level intervals") : qsTr("Display history only")
                    font.pixelSize: 11
                }
            }
            Timeline {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(245, Math.max(170, scroll.availableHeight - levels.implicitHeight - rangeControls.implicitHeight - 48))
                intervals: dashboard.intervals
                fromSeconds: dashboard.rangeStart
                toSeconds: dashboard.rangeEnd
                current: dashboard.current || dashboard.history
                correctionADb: dashboard.rules.length ? Number(dashboard.location.correctionADb || 0) : 0
                correctionCDb: dashboard.rules.length ? Number(dashboard.location.correctionCDb || 0) : 0
                limitDb: {
                    const rule = dashboard.rules.find(function(r) { return r.unit === "dB(A)"; });
                    return rule ? Number(rule.limitDb) : NaN;
                }
                unavailableReason: dashboard.timelineError
            }
            Design.Label {
                Layout.fillWidth: true
                font.pixelSize: 11
                color: Design.Theme.secondary
                text: !dashboard.session ? qsTr("Observing the existing source · no archive or additional input. Data quality is not archived in this view.") : dashboard.preparedPoint ? qsTr("A correction %1 / C correction %2 dB · pre-check %3 · post-check %4").arg(dashboard.location.correctionADb || 0).arg(dashboard.location.correctionCDb || 0).arg(dashboard.preparedPoint.preCheckStatus === "missing" ? qsTr("missing") : qsTr("documented")).arg(dashboard.preparedPoint.postCheckStatus === "missing" ? qsTr("missing") : qsTr("documented")) : ""
                wrapMode: Text.WordWrap
            }
            Flow {
                Layout.fillWidth: true
                spacing: 8
                Design.Button {
                    text: qsTr("Reconnect input")
                    visible: !dashboard.remoteHost && !!dashboard.session && measurementWorker.connectionState !== "ready"
                    onClicked: measurementWorker.connectToWorker(true)
                }
                Design.Button {
                    text: qsTr("Preparation & checks")
                    visible: !!dashboard.session
                    onClicked: dashboard.preparationRequested()
                }
                Design.Button {
                    objectName: "importRecordedSession"
                    text: qsTr("Retry archive verification")
                    visible: !!dashboard.session && dashboard.session.state === "recording-requested" && !!dashboard.recording && (dashboard.recording.state === "stopped" || dashboard.recording.state === "incomplete")
                    enabled: !dashboard.remoteHost || (dashboard.remoteSnapshot.controlEnabled === true && !dashboard.remoteCommandId)
                    onClicked: {
                        if (!dashboard.remoteHost) {
                            dashboard.verificationRequested();
                        } else {
                            dashboard.remoteCommandAction = "importRecordedSession";
                            dashboard.remoteCommandId = dashboard.remoteHost.workspaceCommand("importRecordedSession",
                                {sessionId: dashboard.session.id});
                            dashboard.remoteCommandMessage = dashboard.remoteCommandId ? qsTr("Sending request…") :
                                qsTr("Remote control is unavailable.");
                        }
                    }
                }
                Design.Button {
                    objectName: "liveRecordingReport"
                    text: qsTr("Export report")
                    visible: !!dashboard.session && dashboard.session.state === "recorded"
                    onClicked: report.openFor(dashboard.session.id, true, dashboard.remoteHost)
                }
            }
        }
    }
    Dialog {
        id: stop
        objectName: "dashboardStopConfirmation"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Stop this recording?")
        standardButtons: Dialog.Ok | Dialog.Cancel
        width: Math.min(parent.width - 48, 460)
        height: Math.min(parent.height - 48, 260)
        Design.Label {
            width: parent.width
            text: dashboard.session ? qsTr("Stop %1 and save its remaining level data? Other recordings continue.").arg(dashboard.session.displayName || dashboard.session.name) : ""
            wrapMode: Text.WordWrap
        }
        onAccepted: {
            if (!dashboard.remoteHost) {
                measurementWorker.stopRecording(dashboard.session.id);
            } else {
                dashboard.remoteCommandAction = "stopRecording";
                dashboard.remoteCommandId = dashboard.remoteHost.workspaceCommand("stopRecording",
                    {sessionId: dashboard.session.id, confirmed: true});
                dashboard.remoteCommandMessage = dashboard.remoteCommandId ? qsTr("Sending request…") :
                    qsTr("Remote control is unavailable.");
            }
        }
    }
    PreparationReport { id: report }
}
