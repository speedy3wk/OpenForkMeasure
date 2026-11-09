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
    property string selectedPointId: ""
    property var eventMarkers: []
    property string markerCoverage: ""
    property var observation: ({})
    property var observedSource: null
    property bool observing: false
    property string displayProfileId: ""
    property string observationError: ""
    property int nowSeconds: 0
    property var archiveTimeline: []
    property string timelineError: ""
    property string timelineRequestId: ""
    property string remoteCommandId: ""
    property string remoteCommandMessage: ""
    readonly property var remoteSnapshot: remoteHost ? remoteHost.workspaceSnapshot : ({})
    readonly property var remoteRecordingCommand: remoteHost && session ?
        (remoteHost.recordingCommands || {})[session.id] || ({}) : ({})
    readonly property bool workerReady: remoteHost ? remoteHost.connectionState === "connected" && remoteSnapshot.workerState === "ready" : measurementWorker.connectionState === "ready"
    readonly property var recording: session ? remoteHost ? (remoteSnapshot.recordings || {})[session.id] || null : measurementWorker.recordings[session.id] || null : null
    readonly property bool archiveAvailable: !!session && session.state === "recorded"
    readonly property bool showMeasurements: history ? archiveAvailable : session ?
        session.state !== "recorded" && session.state !== "cancelled" : observing
    readonly property var points: history ? archiveAvailable ? session.recordingEvidence.points || [] : [] :
        recording ? recording.points || [] : []
    readonly property var point: session ? points[pointIndex] || {} : observation
    readonly property var preparedPoint: session && points[pointIndex] ? session.points.find(function(p) { return p.id === points[pointIndex].id; }) || null : null
    readonly property var location: preparedPoint ? preparedPoint.snapshot.chain.audienceLocation || {} :
        observation.audienceLocation || ({})
    readonly property int ageSeconds: {
        if (session && remoteHost) {
            if (!recording || nowSeconds <= 0)
                return 999;
            const age = remoteHost.recordingStatusAgeMs(session.id);
            return age < 0 ? 999 : Math.floor(age / 1000);
        }
        const stamp = session ? recording ? recording.lastUpdateUtc : "" : observation.updatedUtc;
        return stamp ? Math.max(0, nowSeconds - Math.floor(new Date(stamp).getTime() / 1000)) : 999;
    }
    readonly property bool current: session ? !!recording && workerReady && recording.fresh === true && recording.state === "recording" && ageSeconds < 5 : observing && observation.available === true && ageSeconds < 5
    readonly property var assessment: session ? session.state === "recorded" ? session.profileAssessment : recording ? remoteHost ? recording.assessment || ({}) : measurementWorkspace.assessRecording(session.id, recording.points || [], current) : ({}) : ({})
    readonly property var availableProfiles: remoteHost ? remoteSnapshot.profiles || [] : measurementWorkspace.profiles
    readonly property var profileChoices: [{id: "", name: session ?
        qsTr("Measurement profile: %1").arg(session.profile.name) : qsTr("No display limits")}].concat(availableProfiles)
    readonly property var displayProfile: availableProfiles.find(function(profile) { return profile.id === displayProfileId; }) || null
    readonly property var displayPreview: displayProfileId && !history ? displayProfile ?
        measurementWorkspace.previewProfile(displayProfile, Object.assign({}, point, {audienceLocation: location}), current) :
        {rules: [], error: qsTr("The selected display profile is unavailable. Choose another profile.")} : ({})
    readonly property var rules: {
        if (displayProfileId && !history)
            return displayPreview.rules || [];
        const result = (assessment.points || []).find(function(p) { return p.id === point.id; });
        return result ? result.rules || [] : [];
    }
    readonly property real appliedCorrectionADb: location.enabled !== false && (location.enabled === true || rules.some(function(rule) { return rule.correction === "A"; })) ?
        Number(location.correctionADb || 0) : 0
    readonly property real appliedCorrectionCDb: location.enabled !== false && (location.enabled === true || rules.some(function(rule) { return rule.correction === "C"; })) ?
        Number(location.correctionCDb || 0) : 0
    readonly property real duration: history ? Number(point.durationSeconds || 0) :
                                     Number(point.committedFrames || 0) / Math.max(1, Number(point.sampleRate || 1))
    readonly property var intervals: history ? archiveTimeline : point.timeline || []
    readonly property real timelineEnd: history ? duration : intervals.length ? intervals[intervals.length - 1].endSeconds : 1
    readonly property real rangeEnd: history ? Math.max(1, timelineEnd - scrollBack.value) : Math.max(1, timelineEnd)
    readonly property real rangeStart: Math.max(0, rangeEnd - windowChoice.currentValue * 60)
    signal preparationRequested
    signal verificationRequested
    signal historyRequested
    signal pointSelected(string pointId)
    signal eventRequested(var marker)

    function selectPoint(id) {
        const index = points.findIndex(function(p) { return p.id === id; });
        if (index >= 0 && pointIndex !== index)
            pointIndex = index;
    }

    function stopObservation() {
        observing = false;
        observedSource = null;
        observation = {};
        observationError = "";
    }
    function startObservation() {
        const shared = sourceModel.getShared(sourceChoice.currentIndex);
        observedSource = shared ? shared.data : null;
        if (!observedSource || typeof observedSource.liveMeasurement !== "function") {
            stopObservation();
            observationError = qsTr("Select a local Measurement source.");
            return;
        }
        observing = true;
        refreshObservation();
    }
    function refreshObservation() {
        nowSeconds = Math.floor(Date.now() / 1000);
        if (!history && !session && observing) {
            if (!observedSource) {
                stopObservation();
                observationError = qsTr("The observed source is unavailable.");
                return;
            }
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
        if (!history || !archiveAvailable || !point.id || duration <= 0) {
            archiveTimeline = [];
            timelineError = history ? qsTr("No verified recording timeline available") : "";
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
    onHistoryChanged: { if (history) stopObservation(); timelineQuery.restart(); }
    onSelectedPointIdChanged: selectPoint(selectedPointId)
    onPointsChanged: selectPoint(selectedPointId)
    onVisibleChanged: {
        if (visible)
            refreshObservation();
        else
            stopObservation();
    }
    onRangeStartChanged: timelineQuery.restart()
    onRangeEndChanged: timelineQuery.restart()
    onPointChanged: if (history) {
        archiveTimeline = [];
        timelineRequestId = "";
        timelineQuery.restart();
    }
    onSessionChanged: {
        stopObservation();
        displayProfileId = "";
        archiveTimeline = [];
        timelineRequestId = "";
        pointIndex = 0;
        scrollBack.value = 0;
        timelineQuery.restart();
    }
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
            dashboard.remoteCommandMessage = response.state === "pending" ?
                qsTr("Waiting for worker confirmation.") : response.error || response.state;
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
            text: dashboard.history ? dashboard.archiveAvailable ? qsTr("History · verified archive") : qsTr("History · no verified recording selected") :
                !dashboard.session ? dashboard.remoteHost ? qsTr("Remote session unavailable · reconnect") :
                !dashboard.observing ? qsTr("Live · observation stopped") : dashboard.current ? qsTr("Observing · not recorded") : qsTr("Observing · waiting for current input") :
                dashboard.session.state === "recorded" ? qsTr("Recording finished · review in History") : dashboard.session.state === "preparing" ? qsTr("Prepared · not recording") : !dashboard.recording || !dashboard.workerReady ? qsTr("Recording state unknown · reconnect") : dashboard.recording.state === "recording" ? dashboard.current ? qsTr("Recording") : qsTr("Recording · values outdated") : dashboard.recording.state || qsTr("Awaiting capture confirmation")
            color: dashboard.current || dashboard.history ? Design.Theme.foreground : Design.Theme.secondary
            Accessible.role: Accessible.StaticText
        }
        Design.Label {
            objectName: "recordingElapsed"
            visible: dashboard.showMeasurements && !!dashboard.session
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
                     (dashboard.remoteHost ? dashboard.remoteSnapshot.controlEnabled && dashboard.current &&
                      dashboard.remoteRecordingCommand.busy !== true && !dashboard.remoteCommandId &&
                      !["session-start", "session-stop"].includes(dashboard.recording.pendingCommand) :
                      (dashboard.recording.state === "recording" || dashboard.recording.state === "starting" || dashboard.recording.state === "persistence-error"))
            visible: !!dashboard.session && dashboard.session.state === "recording-requested"
            onClicked: { dashboard.remoteCommandMessage = ""; stop.openFor(dashboard.session, dashboard.remoteHost); }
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
                objectName: "measurementViewPurpose"
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                visible: dashboard.history || !dashboard.session || dashboard.archiveAvailable
                text: dashboard.history ? dashboard.archiveAvailable ?
                    qsTr("Whole-recording levels and recorded maxima. Browse the verified timeline below.") :
                    qsTr("Select a completed measurement. History becomes available after its recording has been stopped and verified.") :
                    dashboard.session && dashboard.session.state === "recorded" ?
                    qsTr("This measurement has finished. Open History to review its archived levels.") :
                    qsTr("Current input and recent level changes. Observation does not start or stop a recording.")
                color: Design.Theme.secondary
            }
            Design.Button {
                objectName: "openMeasurementHistory"
                text: qsTr("Open History")
                visible: !dashboard.history && dashboard.archiveAvailable
                onClicked: dashboard.historyRequested()
            }
            Design.Label {
                Layout.fillWidth: true
                visible: dashboard.history && dashboard.archiveAvailable
                text: dashboard.session && dashboard.session.points.some(function(p) { return p.postCheckStatus === "missing"; }) ? qsTr("Next: document the post-check, then export the report. Missing checks remain visible in the report.") : qsTr("Post-check documented. Export the report when ready.")
                color: Design.Theme.secondary
                wrapMode: Text.WordWrap
            }
            RowLayout {
                Layout.fillWidth: true
                visible: !dashboard.history && !dashboard.session && !dashboard.remoteHost
                Design.ComboBox {
                    id: sourceChoice
                    objectName: "liveObservationSource"
                    Layout.fillWidth: true
                    model: SourceModel {
                        id: sourceModel
                        list: sourceList
                        unrollGroups: true
                    }
                    textRole: "title"
                    Accessible.name: qsTr("Source to observe")
                    onActivated: function(index) {
                        if (dashboard.observing)
                            dashboard.startObservation();
                    }
                }
                Design.Button {
                    objectName: "toggleLiveObservation"
                    text: dashboard.observing ? qsTr("Stop observing") : qsTr("Observe")
                    checkable: true
                    checked: dashboard.observing
                    highlighted: dashboard.observing
                    enabled: dashboard.observing || sourceChoice.currentIndex >= 0
                    onClicked: {
                        if (dashboard.observing)
                            dashboard.stopObservation();
                        else
                            dashboard.startObservation();
                    }
                }
            }
            Design.ComboBox {
                objectName: "liveDisplayProfile"
                Layout.fillWidth: true
                visible: !dashboard.history && !dashboard.archiveAvailable && !dashboard.focusMode
                model: dashboard.profileChoices
                textRole: "name"
                currentIndex: dashboard.profileChoices.findIndex(function(profile) { return profile.id === dashboard.displayProfileId; })
                Accessible.name: qsTr("Live display profile")
                onActivated: function(index) { dashboard.displayProfileId = dashboard.profileChoices[index].id; }
            }
            Design.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                visible: !dashboard.history && dashboard.displayProfileId.length > 0
                text: qsTr("Display references only. The job, recording profile and archived assessment are unchanged.")
                color: Design.Theme.secondary
            }
            Design.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                visible: !!dashboard.displayPreview.error
                text: dashboard.displayPreview.error || ""
                color: Design.Theme.danger
            }
            Design.ComboBox {
                Layout.fillWidth: true
                visible: dashboard.points.length > 1
                model: dashboard.points.map(function(point) {
                    const prepared = dashboard.session ? dashboard.session.points.find(function(p) { return p.id === point.id; }) : null;
                    return prepared ? prepared.snapshot.name : point.id;
                })
                currentIndex: dashboard.pointIndex
                Accessible.name: qsTr("Measurement point")
                onActivated: function(index) {
                    dashboard.pointIndex = index;
                    if (dashboard.point.id)
                        dashboard.pointSelected(dashboard.point.id);
                }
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
                visible: !!dashboard.remoteRecordingCommand.message
                text: dashboard.remoteRecordingCommand.message || ""
                wrapMode: Text.Wrap
            }
            Design.Label {
                Layout.fillWidth: true
                visible: dashboard.remoteCommandMessage.length > 0
                text: dashboard.remoteCommandMessage
                wrapMode: Text.Wrap
            }
            Design.Button {
                objectName: "reviewUnconfirmedRemoteCommand"
                text: qsTr("Review unconfirmed request")
                visible: dashboard.remoteRecordingCommand.state === "unknown"
                enabled: dashboard.workerReady && dashboard.remoteRecordingCommand.reviewable === true
                onClicked: { dashboard.remoteCommandMessage = ""; reviewRemoteCommand.openFor(dashboard.remoteHost, dashboard.session); }
            }
            Design.Label {
                Layout.fillWidth: true
                visible: dashboard.remoteRecordingCommand.state === "unknown" &&
                         dashboard.remoteRecordingCommand.reviewable !== true
                text: qsTr("Waiting for an updated remote worker status before retrying.")
                wrapMode: Text.Wrap
                color: Design.Theme.secondary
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
                visible: dashboard.showMeasurements
                point: dashboard.point
                pointName: dashboard.preparedPoint ? dashboard.preparedPoint.snapshot.name : dashboard.observation.sourceName || ""
                current: dashboard.current || dashboard.history
                profileRules: dashboard.rules
                focusMode: dashboard.focusMode
                history: dashboard.history
                displayProfile: !dashboard.history && dashboard.displayProfileId.length > 0
                correctionADb: dashboard.appliedCorrectionADb
                correctionCDb: dashboard.appliedCorrectionCDb
            }
            RowLayout {
                id: rangeControls
                Layout.fillWidth: true
                visible: dashboard.showMeasurements
                Design.ComboBox {
                    id: windowChoice
                    model: [{text: qsTr("5 min"), value: 5}, {text: qsTr("30 min"), value: 30},
                        {text: dashboard.history ? qsTr("Full archive") : qsTr("Available live history"),
                         value: Math.max(1, Math.ceil(dashboard.timelineEnd / 60))}]
                    textRole: "text"
                    valueRole: "value"
                    currentIndex: 1
                    Accessible.name: dashboard.history ? qsTr("History time range") : qsTr("Live time range")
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
                visible: dashboard.showMeasurements
                Layout.preferredHeight: Math.min(245, Math.max(170, scroll.availableHeight - levels.implicitHeight - rangeControls.implicitHeight - 48))
                intervals: dashboard.intervals
                fromSeconds: dashboard.rangeStart
                toSeconds: dashboard.rangeEnd
                current: dashboard.current || dashboard.history
                correctionADb: dashboard.appliedCorrectionADb
                correctionCDb: dashboard.appliedCorrectionCDb
                limitDb: {
                    const rule = dashboard.rules.find(function(r) {
                        return r.unit === "dB(A)" && (!dashboard.displayProfileId || dashboard.history || r.status !== "not-assessable");
                    });
                    return rule ? Number(rule.limitDb) : NaN;
                }
                unavailableReason: dashboard.timelineError
                markers: dashboard.eventMarkers
                markerCoverage: dashboard.markerCoverage
                onMarkerActivated: function(marker) { dashboard.eventRequested(marker); }
            }
            Design.Label {
                Layout.fillWidth: true
                font.pixelSize: 11
                color: Design.Theme.secondary
                visible: dashboard.showMeasurements
                text: !dashboard.session ? qsTr("Observing the existing source · no archive or additional input. Data quality is not archived in this view.") : dashboard.preparedPoint ? qsTr("A correction %1 / C correction %2 dB · pre-check %3 · post-check %4").arg(dashboard.appliedCorrectionADb).arg(dashboard.appliedCorrectionCDb).arg(dashboard.preparedPoint.preCheckStatus === "missing" ? qsTr("missing") : qsTr("documented")).arg(dashboard.preparedPoint.postCheckStatus === "missing" ? qsTr("missing") : qsTr("documented")) : ""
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
    ConfirmationDialog {
        id: stop
        objectName: "dashboardStopConfirmation"
        property string targetSessionId: ""
        property string targetName: ""
        property var targetHost: null
        property bool targetRemote: false
        readonly property var targetCommand: targetHost ?
            (targetHost.recordingCommands || {})[targetSessionId] || ({}) : ({})
        function openFor(session, host) {
            targetSessionId = session.id;
            targetName = session.displayName || session.name || "";
            targetHost = host;
            targetRemote = !!host;
            open();
        }
        title: qsTr("Stop this recording?")
        confirmText: qsTr("Stop recording")
        message: qsTr("Stop %1 and save its remaining level data? Other recordings continue.").arg(targetName) +
            (targetCommand.state === "acknowledged" ?
                "\n\n" + qsTr("The previous request was not confirmed. Check the current recording status before retrying.") : "")
        onAccepted: {
            if (!dashboard.session || dashboard.session.id !== targetSessionId ||
                !!dashboard.remoteHost !== targetRemote || (targetRemote && dashboard.remoteHost !== targetHost)) {
                dashboard.remoteCommandMessage = qsTr("The selected measurement changed; no request was sent.");
                return;
            }
            dashboard.nowSeconds = Math.floor(Date.now() / 1000);
            const remoteAge = targetRemote ? targetHost.recordingStatusAgeMs(targetSessionId) : -1;
            if (targetRemote && (!dashboard.current || remoteAge < 0 || remoteAge >= 5000 ||
                                 dashboard.remoteSnapshot.controlEnabled !== true ||
                                 targetCommand.busy === true ||
                                 ["session-start", "session-stop"].includes(dashboard.recording.pendingCommand))) {
                dashboard.remoteCommandMessage = qsTr("The remote recording status changed; review it before retrying.");
                return;
            }
            if (!targetRemote) {
                measurementWorker.stopRecording(targetSessionId);
            } else {
                const id = targetHost.workspaceCommand("stopRecording",
                    {sessionId: targetSessionId, confirmed: true});
                dashboard.remoteCommandMessage = !id && targetCommand.busy !== true ?
                    qsTr("Remote control is unavailable.") : "";
            }
        }
    }
    ConfirmationDialog {
        id: reviewRemoteCommand
        objectName: "remoteRetryConfirmation"
        property var targetHost: null
        property string targetSessionId: ""
        function openFor(host, session) {
            targetHost = host;
            targetSessionId = session.id;
            open();
        }
        title: qsTr("Review remote recording status")
        confirmText: qsTr("Allow retry")
        message: qsTr("The previous request may have reached the host. Check the recording status, including on the host if needed, before allowing another request. This does not start or stop recording.")
        onAccepted: {
            if (!targetHost || dashboard.remoteHost !== targetHost || !dashboard.session ||
                dashboard.session.id !== targetSessionId ||
                !targetHost.acknowledgeUnknownRecordingCommand(targetSessionId))
                dashboard.remoteCommandMessage = qsTr("An updated remote worker status is required before retrying.");
            else
                dashboard.remoteCommandMessage = "";
        }
    }
    PreparationReport { id: report }
}
