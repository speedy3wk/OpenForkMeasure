pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import OpenForkMeasure
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Charts as Charts
import OpenForkMeasure.Elements as Elements

Design.Pane {
    id: dashboard
    objectName: "measurementDashboard"
    property var session: null
    required property WorkspaceProxy backend
    property bool history: false
    property bool focusMode: false
    property int pointIndex: 0
    property string selectedPointId: ""
    property var eventMarkers: []
    property string markerCoverage: ""
    property var observation: ({})
    // The live view always shows the selected measurement source. There is no
    // separate start or stop: observing is what the source selector points at.
    readonly property var observedSource: {
        if (sourceChoice.currentIndex < 0)
            return null;
        const shared = sourceModel.getShared(sourceChoice.currentIndex);
        return shared ? shared.data : null;
    }
    readonly property bool observing: !history && !session && !backend.remote &&
        !!observedSource && typeof observedSource.liveMeasurement === "function"
    property string displayProfileId: ""
    property string observationError: ""
    property int nowSeconds: 0
    property var archiveTimeline: []
    // The timeline chart keeps its own settings, separate from the analysis charts.
    readonly property var activeProfile: (!history && displayProfile) || session?.profile || ({})
    readonly property string layoutScope: "measurement/" + (history ? "history/" : "live/") +
        String(activeProfile.id || "custom").replace(/[^A-Za-z0-9_-]/g, "_")
    // Archive and worker level snapshots do not contain spectral data.
    readonly property list<string> chartTypes: ["Timeline", "Numeric"]
    readonly property var metricOptions: backend.metricCatalog.filter(function(metric: var): bool {
        if (!dashboard.session)
            return metric.observationAvailable === true;
        if (!metric.recordingAvailable)
            return false;
        if (dashboard.occupational)
            return ["lex8hDb", "twaDb", "lcpeakInterpolatedEstimateDb", "leqADb", "laeDb"].includes(metric.id);
        return dashboard.activeProfile.kind === "audience" ? metric.audienceRule : metric.customRule;
    })
    property string timelineError: ""
    property string timelineRequestId: ""
    property string archivePointId: ""
    property string pendingRequestId: ""
    property string remoteCommandMessage: ""
    readonly property var remoteRecordingCommand: backend.remote && session ?
        (backend.recordingCommands || {})[session.id] || ({}) : ({})
    readonly property bool workerReady: backend.workerState === "ready"
    readonly property var recording: session ? backend.recordings[session.id] || null : null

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
        if (session && backend.remote) {
            if (!recording || nowSeconds <= 0)
                return 999;
            const age = backend.recordingAgeMs(session.id);
            return age < 0 ? 999 : Math.floor(age / 1000);
        }
        const stamp = session ? recording ? recording.lastUpdateUtc : "" : observation.updatedUtc;
        return stamp ? Math.max(0, nowSeconds - Math.floor(new Date(stamp).getTime() / 1000)) : 999;
    }
    readonly property bool stopVisible: !!session && session.state === "recording-requested" &&
                                        (!recording || !["stopped", "incomplete", "failed", "interrupted"].includes(recording.state))
    readonly property bool stopEnabled: workerReady && !!recording && recording.fresh === true &&
                                        (backend.remote ? backend.controlEnabled && current &&
                                         remoteRecordingCommand.busy !== true && !pendingRequestId &&
                                         !["session-start", "session-stop"].includes(recording.pendingCommand) :
                                         (recording.state === "recording" || recording.state === "starting" || recording.state === "persistence-error"))
    readonly property bool stopAvailable: stopVisible && stopEnabled
    function requestStop(): void {
        if (!stopAvailable)
            return;
        remoteCommandMessage = "";
        stop.openFor(session);
    }
    readonly property bool current: session ? !!recording && workerReady && recording.fresh === true && recording.state === "recording" && ageSeconds < 5 : observing && observation.available === true && ageSeconds < 5
    readonly property var assessment: session ? session.state === "recorded" ? session.profileAssessment : recording ? backend.remote ? recording.assessment || ({}) : backend.assessRecording(session.id, recording.points || [], current) : ({}) : ({})
    readonly property var availableProfiles: backend.profiles
    readonly property var profileChoices: [{id: "", name: session ?
        qsTr("Measurement profile: %1").arg(session.profile.name) : qsTr("No display limits")}].concat(availableProfiles)
    readonly property var displayProfile: availableProfiles.find(function(profile: var): bool { return profile.id === displayProfileId; }) || null
    readonly property var displayPreview: displayProfileId && !history ? displayProfile ?
        backend.previewProfile(displayProfile, Object.assign({}, point, {audienceLocation: location}), current) :
        {rules: [], error: qsTr("The selected display profile is unavailable. Choose another profile.")} : ({})
    readonly property var assessedPoint: (assessment.points || []).find(function(p: var): bool {
        return p.id === dashboard.point.id;
    }) || ({})
    readonly property var rules: {
        if (displayProfileId && !history)
            return displayPreview.rules || [];
        return assessedPoint.rules || [];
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

    function refreshObservation(): void {
        nowSeconds = Math.floor(Date.now() / 1000);
        if (history || session || backend.remote)
            return;
        if (!observedSource) {
            observation = {};
            observationError = "";
            refreshTimelineSource();
            return;
        }
        if (typeof observedSource.liveMeasurement !== "function") {
            observation = {};
            observationError = qsTr("Select a local Measurement source.");
            refreshTimelineSource();
            return;
        }
        observation = observedSource.liveMeasurement();
        observationError = observation.available ? "" : observation.reason || qsTr("Source unavailable");
        refreshTimelineSource();
    }
    function refreshTimelineSource(): void {
        const sampleRate = Number(dashboard.point.sampleRate || 0);
        if (sampleRate <= 0 || (!dashboard.session && dashboard.backend.remote)) {
            dashboard.backend.clearTimelineSource();
            return;
        }
        const intervals = dashboard.history ? dashboard.archiveTimeline : dashboard.point.timeline || [];
        dashboard.backend.updateTimelineSource(Object.assign({}, dashboard.point, {assessment: dashboard.assessedPoint}),
            intervals, dashboard.history,
            dashboard.appliedCorrectionADb, dashboard.appliedCorrectionCDb);
    }
    function refreshTimeline(): void {
        timelineRequestId = "";
        if (!history || !archiveAvailable || !point.id || duration <= 0) {
            archiveTimeline = [];
            timelineError = history ? qsTr("No verified recording timeline available") : "";
            return;
        }
        archivePointId = point.id;
        timelineRequestId = backend.recordingTimeline(session.id, point.id, 0, duration, 720);
    }
    onHistoryChanged: {
        refreshTimelineSource();
        timelineQuery.restart();
    }
    onSelectedPointIdChanged: selectPoint(selectedPointId)
    onPointsChanged: selectPoint(selectedPointId)
    onVisibleChanged: if (visible) refreshObservation()
    onPointChanged: {
        refreshTimelineSource();
        if (history && point.id !== archivePointId) {
            archiveTimeline = [];
            timelineRequestId = "";
            archivePointId = "";
            timelineQuery.restart();
        }
    }
    onAppliedCorrectionADbChanged: refreshTimelineSource()
    onAppliedCorrectionCDbChanged: refreshTimelineSource()
    onAssessedPointChanged: refreshTimelineSource()
    onSessionChanged: {
        displayProfileId = "";
        archiveTimeline = [];
        timelineRequestId = "";
        pointIndex = 0;
        scrollBack.value = 0;
        timelineQuery.restart();
    }
    Connections {
        target: dashboard.backend
        function onRecordingsChanged(): void { dashboard.refreshTimelineSource(); }
        function onWorkerStatusChanged(): void { dashboard.refreshTimelineSource(); }
        function onRemoteHostChanged(): void {
            dashboard.timelineRequestId = "";
            dashboard.archiveTimeline = [];
            dashboard.timelineError = "";
            dashboard.refreshTimelineSource();
            stop.close();
            reviewRemoteCommand.close();
            timelineQuery.restart();
        }
        function onRecordingTimelineFinished(requestId: string, sessionId: string, pointId: string,
                                             result: var): void {
            if (requestId !== dashboard.timelineRequestId || !dashboard.session ||
                sessionId !== dashboard.session.id || pointId !== dashboard.point.id)
                return;
            dashboard.timelineRequestId = "";
            dashboard.archiveTimeline = result.intervals || [];
            dashboard.timelineError = result.error || "";
            dashboard.refreshTimelineSource();
        }
        function onCommandFinished(requestId: string, operation: string, state: string,
                                   error: string, result: var): void {
            if (requestId !== dashboard.pendingRequestId)
                return;
            dashboard.pendingRequestId = "";
            dashboard.remoteCommandMessage = state === "pending" ?
                qsTr("Waiting for worker confirmation.") : error || state;
        }
    }
    Component.onCompleted: refreshObservation()
    Timer {
        interval: 1000
        repeat: true
        running: dashboard.visible && !dashboard.history
        onTriggered: dashboard.refreshObservation()
    }
    Timer {
        id: timelineQuery
        interval: 180
        onTriggered: dashboard.refreshTimeline()
    }
    Dialog {
        id: layoutNameDialog
        objectName: "measurementLayoutNameDialog"
        width: Math.min(420, Math.max(0, parent ? parent.width - 24 : 420))
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Save measurement layout")
        standardButtons: Dialog.Ok | Dialog.Cancel
        onAccepted: timelineChart.savePreset(layoutName.text)
        contentItem: Design.TextField {
            id: layoutName
            objectName: "measurementLayoutName"
            placeholderText: qsTr("Layout name")
        }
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
                !dashboard.session ? dashboard.backend.remote ? qsTr("Remote measurement unavailable · reconnect") :
                !dashboard.observedSource ? qsTr("No measurement source") :
                dashboard.current ? qsTr("Live · not recorded") : qsTr("Live · waiting for input") :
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
                visible: !dashboard.history && !dashboard.session && !dashboard.backend.remote
                Design.ComboBox {
                    id: sourceChoice
                    objectName: "liveObservationSource"
                    property bool initialSelectionPending: true
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    model: SourceModel {
                        id: sourceModel
                        list: Sources
                        unrollGroups: true
                        onCountChanged: Qt.callLater(sourceChoice.selectFirstMeasurement)
                    }
                    textRole: "title"
                    Accessible.name: qsTr("Source to observe")
                    // Show the first measurement source without asking for a
                    // click, so the live view is useful as soon as it opens.
                    Component.onCompleted: Qt.callLater(sourceChoice.selectFirstMeasurement)
                    function hasLiveMeasurement(index: int): bool {
                        if (index < 0)
                            return false;
                        const candidate = sourceModel.getShared(index);
                        const data = candidate ? candidate.data : null;
                        const kind = data ? data.objectName : "";
                        return kind === "Measurement" || kind === "RemoteMeasurement";
                    }
                    function selectFirstMeasurement(): void {
                        if (!initialSelectionPending)
                            return;
                        if (hasLiveMeasurement(currentIndex)) {
                            initialSelectionPending = false;
                            dashboard.refreshObservation();
                            return;
                        }
                        for (let index = 0; index < sourceModel.count; ++index) {
                            if (hasLiveMeasurement(index)) {
                                currentIndex = index;
                                initialSelectionPending = false;
                                dashboard.refreshObservation();
                                return;
                            }
                        }
                    }
                    onActivated: function(index: int): void {
                        sourceChoice.initialSelectionPending = false;
                        dashboard.refreshObservation();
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
                    onClicked: { dashboard.remoteCommandMessage = ""; reviewRemoteCommand.openFor(dashboard.session); }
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
                    }
                }
                Slider {
                    id: scrollBack
                    objectName: "historyPosition"
                    Layout.fillWidth: true
                    visible: dashboard.history && to > 0
                    from: 0
                    to: Math.max(0, dashboard.timelineEnd - windowChoice.currentValue * 60)
                    Accessible.name: qsTr("Scroll back in recording")
                }
            }
            RowLayout {
                Layout.fillWidth: true
                visible: dashboard.showMeasurements && !dashboard.focusMode
                Design.ComboBox {
                    id: layoutPreset
                    objectName: "measurementLayoutPreset"
                    Layout.fillWidth: true
                    textRole: "name"
                    model: [{id: "", name: qsTr("Current layout")}].concat(timelineChart.presets)
                    currentIndex: Math.max(0, model.findIndex(function(entry: var): bool {
                        return entry.id === timelineChart.currentPresetId;
                    }))
                    onActivated: function(index: int): void {
                        const preset = model[index].id;
                        if (preset)
                            timelineChart.applyPreset(preset);
                        else
                            timelineChart.clearPresetSelection();
                    }
                    Accessible.name: qsTr("Measurement layout")
                }
                Design.ToolButton {
                    id: layoutActions
                    objectName: "measurementLayoutActions"
                    text: "\u2026"
                    Accessible.name: qsTr("Measurement layout actions")
                    onClicked: layoutMenu.open()
                    Design.Menu {
                        id: layoutMenu
                        y: layoutActions.height
                        Design.MenuItem {
                            text: qsTr("Save layout as…")
                            onTriggered: layoutNameDialog.open()
                        }
                        Design.MenuItem {
                            text: qsTr("Update selected layout")
                            enabled: !!timelineChart.currentPresetId
                            onTriggered: timelineChart.updatePreset(timelineChart.currentPresetId)
                        }
                    }
                }
            }
            Charts.ChartLayout {
                id: timelineChart
                objectName: "measurementTimeline"
                Accessible.role: Accessible.Graphic
                Accessible.name: qsTr("Level history with interval levels")
                Layout.fillWidth: true
                visible: dashboard.showMeasurements
                Layout.preferredHeight: Math.max(340, scroll.availableHeight - rangeControls.implicitHeight - 110)
                propertiesBar: measurementProperties
                settingsPrefix: dashboard.layoutScope
                initialTypes: ["Numeric", "Timeline"]
                chartTypes: dashboard.chartTypes
                sourceList: dashboard.backend.timelineSourceList
                fixedSourceId: String(dashboard.backend.timelineSourceId).replace(/[{}]/g, "")
                metricOptions: dashboard.metricOptions
                rules: dashboard.rules
                rangeStart: dashboard.rangeStart
                rangeEnd: dashboard.rangeEnd
                correctionADb: dashboard.appliedCorrectionADb
                correctionCDb: dashboard.appliedCorrectionCDb
                limitDb: {
                    const rule = dashboard.rules.find(function(r: var): bool {
                        return !r.occupational && r.unit === "dB(A)" && r.metric !== "clock30mA" &&
                            (!dashboard.displayProfileId || dashboard.history || r.status !== "not-assessable");
                    });
                    return rule ? Number(rule.limitDb) : NaN;
                }
                unavailableReason: dashboard.history ? dashboard.timelineError : dashboard.observationError
                eventMarkers: dashboard.eventMarkers
                onEventRequested: function(marker: var): void { dashboard.eventRequested(marker); }
                Connections {
                    target: dashboard
                    function onArchiveTimelineChanged(): void {
                        dashboard.refreshTimelineSource();
                    }
                }
            }
            Elements.PropertiesBar {
                id: measurementProperties
                objectName: "measurementChartProperties"
                Layout.fillWidth: true
                Layout.preferredHeight: currentObject ? 220 : 0
                visible: currentObject !== null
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
                    visible: !dashboard.backend.remote && !!dashboard.session && dashboard.backend.workerState !== "ready"
                    onClicked: dashboard.backend.connectWorker()
                }
                Design.Button {
                    id: retryVerification
                    objectName: "importRecordedSession"
                    text: qsTr("Retry Verification")
                    highlighted: true
                    visible: !!dashboard.session && dashboard.session.state === "recording-requested" && !!dashboard.recording && (dashboard.recording.state === "stopped" || dashboard.recording.state === "incomplete")
                    enabled: !dashboard.backend.remote || (dashboard.backend.controlEnabled && !dashboard.pendingRequestId)
                    onClicked: {
                        if (!dashboard.backend.remote) {
                            dashboard.verificationRequested();
                        } else {
                            dashboard.backend.importRecordedSession(dashboard.session.id, "");
                            dashboard.pendingRequestId = dashboard.backend.lastRequestId;
                            dashboard.remoteCommandMessage = qsTr("Sending request…");
                        }
                    }
                }
                Design.Button {
                    id: exportReport
                    objectName: "liveRecordingReport"
                    text: qsTr("Export Report…")
                    highlighted: true
                    visible: !!dashboard.session && dashboard.session.state === "recorded"
                    onClicked: report.openFor(dashboard.session.id, true)
                }
            }
        }
    }
    Design.ConfirmationDialog {
        id: stop
        objectName: "dashboardStopConfirmation"
        property string targetSessionId: ""
        property string targetName: ""
        property bool targetRemote: false
        property QtObject targetHost: null
        readonly property var targetCommand: targetRemote ?
            (dashboard.backend.recordingCommands || {})[targetSessionId] || ({}) : ({})
        function openFor(session: var): void {
            stop.targetSessionId = session.id;
            stop.targetName = session.displayName || session.name || "";
            stop.targetRemote = dashboard.backend.remote;
            stop.targetHost = dashboard.backend.remoteHost;
            stop.open();
        }
        title: qsTr("Stop this recording?")
        confirmText: qsTr("Stop Recording")
        destructive: true
        message: qsTr("Stop %1 and save its remaining level data? Other recordings continue.").arg(targetName) +
            (targetCommand.state === "acknowledged" ?
                "\n\n" + qsTr("The previous request was not confirmed. Check the current recording status before retrying.") : "")
        onAccepted: {
            if (!dashboard.session || dashboard.session.id !== targetSessionId ||
                dashboard.backend.remote !== targetRemote || dashboard.backend.remoteHost !== targetHost) {
                dashboard.remoteCommandMessage = qsTr("The selected measurement changed; no request was sent.");
                return;
            }
            dashboard.nowSeconds = Math.floor(Date.now() / 1000);
            const remoteAge = targetRemote ? dashboard.backend.recordingAgeMs(targetSessionId) : -1;
            if (targetRemote && (!dashboard.current || remoteAge < 0 || remoteAge >= 5000 ||
                                 !dashboard.backend.controlEnabled ||
                                 targetCommand.busy === true ||
                                 ["session-start", "session-stop"].includes(dashboard.recording.pendingCommand))) {
                dashboard.remoteCommandMessage = qsTr("The remote recording status changed; review it before retrying.");
                return;
            }
            dashboard.backend.stopRecording(targetSessionId);
            dashboard.pendingRequestId = dashboard.backend.lastRequestId;
            dashboard.remoteCommandMessage = "";
        }
    }
    Design.ConfirmationDialog {
        id: reviewRemoteCommand
        objectName: "remoteRetryConfirmation"
        property string targetSessionId: ""
        function openFor(session) {
            targetSessionId = session.id;
            open();
        }
        title: qsTr("Review remote recording status")
        confirmText: qsTr("Allow retry")
        message: qsTr("The previous request may have reached the host. Check the recording status, including on the host if needed, before allowing another request. This does not start or stop recording.")
        onAccepted: {
            if (!dashboard.backend.remote || !dashboard.session ||
                dashboard.session.id !== targetSessionId ||
                !dashboard.backend.acknowledgeUnknownRecordingCommand(targetSessionId))
                dashboard.remoteCommandMessage = qsTr("An updated remote worker status is required before retrying.");
            else
                dashboard.remoteCommandMessage = "";
        }
    }
    PreparationReport { id: report; backend: dashboard.backend }
}
