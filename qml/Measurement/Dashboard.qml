pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import OpenForkMeasure
import OpenForkMeasure.Design as Design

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
    readonly property bool workerReady: remoteHost ? remoteHost.connectionState === "connected" && remoteSnapshot.workerState === "ready" : MeasurementWorker.connectionState === "ready"
    readonly property var recording: session ? remoteHost ? (remoteSnapshot.recordings || {})[session.id] || null : MeasurementWorker.recordings[session.id] || null : null
    readonly property bool archiveAvailable: !!session && session.state === "recorded"
    readonly property bool showMeasurements: history ? archiveAvailable : session ?
        session.state !== "recorded" && session.state !== "cancelled" : observing
    readonly property var points: history ? archiveAvailable ? session.recordingEvidence.points || [] : [] :
        recording ? recording.points || [] : []
    readonly property var point: session ? points[pointIndex] || {} : observation
    readonly property var preparedPoint: session && points[pointIndex] ? session.points.find(function(p: var): bool { return p.id === points[pointIndex].id; }) || null : null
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
    readonly property bool stopVisible: !!session && session.state === "recording-requested" &&
                                        (!recording || !["stopped", "incomplete", "failed", "interrupted"].includes(recording.state))
    readonly property bool stopEnabled: workerReady && !!recording && recording.fresh === true &&
                                        (remoteHost ? remoteSnapshot.controlEnabled && current &&
                                         remoteRecordingCommand.busy !== true && !remoteCommandId &&
                                         !["session-start", "session-stop"].includes(recording.pendingCommand) :
                                         (recording.state === "recording" || recording.state === "starting" || recording.state === "persistence-error"))
    readonly property bool stopAvailable: stopVisible && stopEnabled
    function requestStop(): void {
        if (!stopAvailable)
            return;
        remoteCommandMessage = "";
        stop.openFor(session, remoteHost);
    }
    readonly property bool current: session ? !!recording && workerReady && recording.fresh === true && recording.state === "recording" && ageSeconds < 5 : observing && observation.available === true && ageSeconds < 5
    readonly property var assessment: session ? session.state === "recorded" ? session.profileAssessment : recording ? remoteHost ? recording.assessment || ({}) : MeasurementWorkspace.assessRecording(session.id, recording.points || [], current) : ({}) : ({})
    readonly property var availableProfiles: remoteHost ? remoteSnapshot.profiles || [] : MeasurementWorkspace.profiles
    readonly property var profileChoices: [{id: "", name: session ?
        qsTr("Measurement profile: %1").arg(session.profile.name) : qsTr("No display limits")}].concat(availableProfiles)
    readonly property var displayProfile: availableProfiles.find(function(profile: var): bool { return profile.id === displayProfileId; }) || null
    readonly property var displayPreview: displayProfileId && !history ? displayProfile ?
        MeasurementWorkspace.previewProfile(displayProfile, Object.assign({}, point, {audienceLocation: location}), current) :
        {rules: [], error: qsTr("The selected display profile is unavailable. Choose another profile.")} : ({})
    readonly property var rules: {
        if (displayProfileId && !history)
            return displayPreview.rules || [];
        const result = (assessment.points || []).find(function(p: var): bool { return p.id === point.id; });
        return result ? result.rules || [] : [];
    }
    readonly property bool occupational: (displayProfileId && !history ? displayProfile : session ? session.profile : null)?.kind === "occupational"
    readonly property real appliedCorrectionADb: !occupational && location.enabled !== false && (location.enabled === true || rules.some(function(rule: var): bool { return rule.correction === "A"; })) ?
        Number(location.correctionADb || 0) : 0
    readonly property real appliedCorrectionCDb: !occupational && location.enabled !== false && (location.enabled === true || rules.some(function(rule: var): bool { return rule.correction === "C"; })) ?
        Number(location.correctionCDb || 0) : 0
    readonly property real duration: history ? Number(point.durationSeconds || 0) :
                                     Number(point.committedFrames || 0) / Math.max(1, Number(point.sampleRate || 1))
    readonly property var intervals: history ? archiveTimeline : point.timeline || []
    readonly property real timelineEnd: history ? duration : intervals.length ? intervals[intervals.length - 1].endSeconds : 1
    readonly property real rangeEnd: history ? Math.max(1, timelineEnd - scrollBack.value) : Math.max(1, timelineEnd)
    readonly property real rangeStart: Math.max(0, rangeEnd - windowChoice.currentValue * 60)
    signal verificationRequested
    signal historyRequested
    signal pointSelected(string pointId)
    signal eventRequested(var marker)

    function selectPoint(id: string): void {
        const index = points.findIndex(function(p: var): bool { return p.id === id; });
        if (index >= 0 && pointIndex !== index)
            pointIndex = index;
    }

    function recordingStateText(): string {
        if (!recording || !workerReady)
            return qsTr("Recording state unknown · reconnect");
        switch (recording.state) {
        case "starting": return qsTr("Starting recording");
        case "recording": return current ? qsTr("Recording") : qsTr("Recording · values outdated");
        case "stopped": return qsTr("Recording stopped · verifying archive");
        case "incomplete": return qsTr("Recording incomplete · verifying archive");
        case "failed": return qsTr("Recording failed");
        case "interrupted": return qsTr("Recording interrupted");
        case "persistence-error": return qsTr("Recording archive error · stop and review required");
        default: return qsTr("Waiting for capture confirmation");
        }
    }

    function stopObservation(): void {
        observing = false;
        observedSource = null;
        observation = {};
        observationError = "";
    }
    function startObservation(): void {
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
    function refreshObservation(): void {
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
    function refreshTimeline(): void {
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
        const result = MeasurementWorkspace.recordingTimeline(session.id, point.id, rangeStart, rangeEnd, 360);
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
        function onRecordingTimelineFinished(id: string, result: var): void {
            if (id !== dashboard.timelineRequestId)
                return;
            dashboard.timelineRequestId = "";
            dashboard.archiveTimeline = result.intervals || [];
            dashboard.timelineError = result.error || "";
        }
        function onWorkspaceCommandFinished(id: string, response: var): void {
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
        spacing: 8
        Rectangle {
            Layout.alignment: Qt.AlignVCenter
            implicitWidth: 8
            implicitHeight: 8
            radius: Design.Theme.radiusSmall
            color: dashboard.history ? Design.Theme.positive :
                   !dashboard.current ? Design.Theme.secondary :
                   dashboard.session ? Design.Theme.danger : Design.Theme.positive
        }
        Design.Label {
            objectName: "sessionRecordingStatus"
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            font.weight: Font.DemiBold
            wrapMode: Text.WordWrap
            text: dashboard.history ? dashboard.archiveAvailable ? qsTr("Recorded measurement") : qsTr("No completed recording") :
                !dashboard.session ? dashboard.remoteHost ? qsTr("Remote measurement unavailable · reconnect") :
                !dashboard.observing ? qsTr("Not observing") : dashboard.current ? qsTr("Observing · not recorded") : qsTr("Observing · waiting for input") :
                dashboard.session.state === "recorded" ? qsTr("Recording finished") : dashboard.session.state === "preparing" ? qsTr("Prepared · not recording") : dashboard.recordingStateText()
            color: dashboard.current || dashboard.history ? Design.Theme.foreground : Design.Theme.secondary
            Accessible.role: Accessible.StaticText
        }
        Design.Label {
            objectName: "recordingElapsed"
            visible: dashboard.showMeasurements && !!dashboard.session
            font.pixelSize: Design.Theme.fontSizeLarge
            font.weight: Font.DemiBold
            font.features: Design.Theme.tabularFigures
            text: {
                const seconds = Math.floor(dashboard.duration);
                return String(Math.floor(seconds / 3600)).padStart(2, "0") + ":" + String(Math.floor(seconds / 60) % 60).padStart(2, "0") + ":" + String(seconds % 60).padStart(2, "0");
            }
        }
        Design.Button {
            objectName: "stopSessionRecording"
            text: qsTr("Stop Recording")
            destructive: true
            font.pixelSize: Math.min(dashboard.font.pixelSize > 0 ? dashboard.font.pixelSize : 14, 18)
            enabled: dashboard.stopEnabled
            visible: dashboard.stopVisible
            onClicked: dashboard.requestStop()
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
            id: body
            width: scroll.availableWidth
            spacing: 12
            Design.Card {
                visible: dashboard.history || !dashboard.session || dashboard.archiveAvailable
                verticalPadding: 12
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 4
                        Design.Label {
                            objectName: "measurementViewPurpose"
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            text: dashboard.history ? dashboard.archiveAvailable ?
                                qsTr("Whole-recording levels and recorded maxima. Browse the timeline below.") :
                                qsTr("Select a completed measurement. History becomes available after its recording has been stopped and verified.") :
                                dashboard.session && dashboard.session.state === "recorded" ?
                                qsTr("This measurement has finished. Its archived levels are in History.") :
                                qsTr("Shows the current input and recent level changes. Observing does not record.")
                            color: Design.Theme.secondary
                        }
                        Design.Label {
                            Layout.fillWidth: true
                            visible: dashboard.history && dashboard.archiveAvailable
                            text: dashboard.session && dashboard.session.points.some(function(p: var): bool { return p.postCheckStatus === "missing"; }) ?
                                qsTr("Next: document the post-check in Preparation, then export the report.") :
                                qsTr("Post-check documented. The report is ready to export.")
                            wrapMode: Text.WordWrap
                        }
                    }
                    Design.Button {
                        objectName: "openMeasurementHistory"
                        Layout.alignment: Qt.AlignVCenter
                        text: qsTr("Open History")
                        highlighted: true
                        visible: !dashboard.history && dashboard.archiveAvailable
                        onClicked: dashboard.historyRequested()
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                visible: !dashboard.history && !dashboard.session && !dashboard.remoteHost
                Design.ComboBox {
                    id: sourceChoice
                    objectName: "liveObservationSource"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    model: SourceModel {
                        id: sourceModel
                        list: Sources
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
                    highlighted: !dashboard.observing
                    enabled: dashboard.observing || sourceChoice.currentIndex >= 0
                    onClicked: {
                        if (dashboard.observing)
                            dashboard.stopObservation();
                        else
                            dashboard.startObservation();
                    }
                }
            }
            Flow {
                id: viewOptions
                Layout.fillWidth: true
                spacing: 8
                visible: pointChoice.visible || profileChoice.visible
                Design.ComboBox {
                    id: pointChoice
                    width: Math.min(220, viewOptions.width)
                    visible: dashboard.points.length > 1
                    model: dashboard.points.map(function(point) {
                        const prepared = dashboard.session ? dashboard.session.points.find(function(p) { return p.id === point.id; }) : null;
                        return prepared ? prepared.snapshot.name : qsTr("Measurement point");
                    })
                    currentIndex: dashboard.pointIndex
                    Accessible.name: qsTr("Measurement point")
                    onActivated: function(index) {
                        dashboard.pointIndex = index;
                        if (dashboard.point.id)
                            dashboard.pointSelected(dashboard.point.id);
                    }
                }
                Design.ComboBox {
                    id: profileChoice
                    objectName: "liveDisplayProfile"
                    width: Math.min(320, viewOptions.width)
                    visible: !dashboard.history && !dashboard.archiveAvailable && !dashboard.focusMode
                    model: dashboard.profileChoices
                    textRole: "name"
                    currentIndex: dashboard.profileChoices.findIndex(function(profile) { return profile.id === dashboard.displayProfileId; })
                    Accessible.name: qsTr("Limits shown")
                    onActivated: function(index) { dashboard.displayProfileId = dashboard.profileChoices[index].id; }
                }
            }
            Design.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                visible: !dashboard.history && dashboard.displayProfileId.length > 0
                text: qsTr("Shown for reference only. The recording and its assessment keep the measurement profile.")
                color: Design.Theme.secondary
                font.pixelSize: Design.Theme.fontSizeBody
            }
            Design.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                visible: !!dashboard.displayPreview.error
                text: dashboard.displayPreview.error || ""
                color: Design.Theme.danger
            }
            Design.Label {
                Layout.fillWidth: true
                visible: !!dashboard.recording && !dashboard.current && !dashboard.history && !!dashboard.recording.lastUpdateUtc
                text: dashboard.recording ? qsTr("Last update %1").arg(Qt.formatDateTime(new Date(dashboard.recording.lastUpdateUtc), Qt.DefaultLocaleShortDate)) : ""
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
            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                visible: dashboard.remoteRecordingCommand.state === "unknown"
                Design.Label {
                    Layout.fillWidth: true
                    text: dashboard.remoteRecordingCommand.reviewable === true ?
                        qsTr("A remote request was not confirmed.") :
                        qsTr("Waiting for an updated remote status before retrying.")
                    wrapMode: Text.Wrap
                    color: Design.Theme.secondary
                }
                Design.Button {
                    objectName: "reviewUnconfirmedRemoteCommand"
                    text: qsTr("Review…")
                    enabled: dashboard.workerReady && dashboard.remoteRecordingCommand.reviewable === true
                    onClicked: { dashboard.remoteCommandMessage = ""; reviewRemoteCommand.openFor(dashboard.remoteHost, dashboard.session); }
                }
            }
            Design.Label {
                objectName: "recordingError"
                Layout.fillWidth: true
                visible: dashboard.observationError.length > 0 || !!dashboard.recording && !!(dashboard.recording.lastError || dashboard.recording.error)
                text: dashboard.observationError || (dashboard.recording ? dashboard.recording.lastError || dashboard.recording.error || "" : "")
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
            ColumnLayout {
                id: rangeControls
                Layout.fillWidth: true
                Layout.topMargin: 4
                visible: dashboard.showMeasurements
                spacing: 6
                Design.SectionHeader {
                    text: dashboard.history ? qsTr("Recorded levels") : qsTr("Level history")
                    Design.ComboBox {
                        id: windowChoice
                        objectName: "historyTimeRange"
                        implicitContentWidthPolicy: ComboBox.WidestText
                        implicitWidth: Math.max(140, implicitContentWidth + leftPadding + rightPadding +
                            (contentItem ? contentItem.leftPadding + contentItem.rightPadding : 0))
                        model: [{text: qsTr("5 min"), value: 5}, {text: qsTr("30 min"), value: 30},
                            {text: dashboard.history ? qsTr("Whole recording") : qsTr("Everything"),
                             value: Math.max(1, Math.ceil(dashboard.timelineEnd / 60))}]
                        textRole: "text"
                        valueRole: "value"
                        currentIndex: 1
                        Accessible.name: dashboard.history ? qsTr("History time range") : qsTr("Live time range")
                        onActivated: timelineQuery.restart()
                    }
                }
                Slider {
                    id: scrollBack
                    Layout.fillWidth: true
                    visible: dashboard.history && to > 0
                    from: 0
                    to: Math.max(0, dashboard.timelineEnd - windowChoice.currentValue * 60)
                    Accessible.name: qsTr("Scroll back in recording")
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
                        return !r.occupational && r.unit === "dB(A)" && (!dashboard.displayProfileId || dashboard.history || r.status !== "not-assessable");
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
                font.pixelSize: Design.Theme.fontSizeBody
                color: Design.Theme.secondary
                visible: dashboard.showMeasurements
                wrapMode: Text.WordWrap
                text: {
                    if (!dashboard.session)
                        return qsTr("Display only · nothing is archived in this view.");
                    const prepared = dashboard.preparedPoint;
                    if (!prepared)
                        return "";
                    const signedDb = function(value) { return (value > 0 ? "+" : "") + Number(value).toFixed(1); };
                    const correction = dashboard.appliedCorrectionADb === 0 && dashboard.appliedCorrectionCDb === 0 ?
                        qsTr("No location correction") :
                        qsTr("Location correction A %1 dB · C %2 dB").arg(signedDb(dashboard.appliedCorrectionADb)).arg(signedDb(dashboard.appliedCorrectionCDb));
                    return [correction,
                        prepared.preCheckStatus === "missing" ? qsTr("Pre-check missing") : qsTr("Pre-check documented"),
                        prepared.postCheckStatus === "missing" ? qsTr("Post-check missing") : qsTr("Post-check documented")].join(" · ");
                }
            }
            Design.ActionBar {
                Layout.alignment: Qt.AlignRight
                Layout.topMargin: 4
                availableWidth: body.width
                visible: reconnectInput.visible || retryVerification.visible || exportReport.visible
                Design.Button {
                    id: reconnectInput
                    text: qsTr("Reconnect Input")
                    visible: !dashboard.remoteHost && !!dashboard.session && MeasurementWorker.connectionState !== "ready"
                    onClicked: MeasurementWorker.connectToWorker(true)
                }
                Design.Button {
                    id: retryVerification
                    objectName: "importRecordedSession"
                    text: qsTr("Retry Verification")
                    highlighted: true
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
                    id: exportReport
                    objectName: "liveRecordingReport"
                    text: qsTr("Export Report…")
                    highlighted: true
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
        confirmText: qsTr("Stop Recording")
        destructive: true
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
                MeasurementWorker.stopRecording(targetSessionId);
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
