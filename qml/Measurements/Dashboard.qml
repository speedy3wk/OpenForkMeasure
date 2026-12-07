pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenForkMeasure
import OpenForkMeasure as Core
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Charts as Charts
import OpenForkMeasure.Checks as Checks
import OpenForkMeasure.Elements as Elements

Design.Pane {
    id: dashboard

    property Measurement measurement: null
    required property Host backend
    property bool history: false
    property int pointIndex: 0
    property string selectedPointId: ""
    property var eventMarkers: []
    property string markerCoverage: ""
    property var observation: ({})
    // The live view always shows the selected input source. There is no
    // separate start or stop: observing is what the source selector points at.
    readonly property var observedSource: {
        if (sourceChoice.currentIndex < 0)
            return null;
        const shared = sourceModel.getShared(sourceChoice.currentIndex);
        return shared ? shared.data : null;
    }
    readonly property bool observing: !history && !measurement && !backend.remote && !!observedSource && typeof observedSource.liveObservation === "function"
    readonly property bool observationArea: !history && !measurement && !backend.remote
    readonly property bool hasMeasurement: Boolean(measurement && measurement.id)
    readonly property int measurementState: measurement ? measurement.state : Core.MeasurementState.Unknown
    readonly property Core.recordingImportStatus recordingImport: measurement ? backend.recordingImports.forMeasurement(measurement.id) : ({})
    readonly property bool localWorkerUnavailable: backend.remote === false && backend.workerState !== Core.ConnectionState.Ready
    // The recording live tab reads peaks and live Leq meters from the recorded
    // local source, which receives the same samples as the recording.
    readonly property string recordingSourceId: dashboard.measurement && !dashboard.history && !dashboard.backend.remote ? String(dashboard.point.sourceId || (dashboard.preparedPoint ? dashboard.preparedPoint.snapshot.sourceId : "") || "") : ""
    readonly property int recordingSourceIndex: {
        const wanted = dashboard.recordingSourceId.replace(/[{}]/g, "");
        if (!wanted)
            return -1;
        for (let index = 0; index < sourceModel.count; ++index) {
            if (String(sourceModel.get(index)).replace(/[{}]/g, "") === wanted)
                return index;
        }
        return -1;
    }
    readonly property InputSource recordingSource: {
        const shared = dashboard.recordingSourceIndex >= 0 ? sourceModel.getShared(dashboard.recordingSourceIndex) : null;
        const data = shared ? shared.data as InputSource : null;
        return data && data.active ? data : null;
    }
    property string displayProfileId: ""
    // Observation has no measurement; the job's profile is the default reference there.
    property var jobProfile: null
    // Display references exist only in Live Observation; a measurement always shows its own profile.
    readonly property bool usesReference: !history && !measurement && (displayProfileId.length > 0 || !!jobProfile?.id)
    readonly property var referenceProfile: !usesReference ? null : displayProfileId ? displayProfile : jobProfile
    // Set when the surrounding page shows the layout selector in its header.
    property bool layoutInHeader: false
    readonly property alias layoutCharts: timelineChart
    readonly property bool layoutAvailable: dashboard.showMeasurements
    readonly property string layoutDescription: dashboard.history ? qsTr("Saved for History with this profile: charts and their settings.") : qsTr("Saved for Live views with this profile: charts and their settings.")
    property string observationError: ""
    property int nowSeconds: 0
    property var archiveTimeline: []
    // The timeline chart keeps its own settings, separate from the analysis charts.
    readonly property var activeProfile: (usesReference && referenceProfile) || measurement?.profile || ({})
    // Live Observation and Recording Live share one layout per profile.
    readonly property string layoutScope: "measurement/" + (history ? "history/" : "live/") + String(activeProfile.id || "none").replace(/[^A-Za-z0-9_-]/g, "_")
    // Archive and worker level snapshots have no spectral data; local live views
    // also offer the spectral charts of the observed or recorded source.
    readonly property InputSource liveSource: dashboard.observing ? dashboard.observedSource as InputSource : dashboard.recordingSource
    readonly property list<string> chartTypes: history || backend.remote ? ["Timeline", "Numeric"] : ["Timeline", "Numeric", "Spectrum", "Spectrogram"]
    // Rules for the numeric tiles, named after the profile for the properties bar.
    readonly property var factoryLayouts: measurementLayouts.presets(activeProfile, history, backend)
    property string timelineError: ""
    property string timelineRequestId: ""
    property string archivePointId: ""
    property string pendingRequestId: ""
    property string remoteCommandMessage: ""
    property string assessmentRequestId: ""
    property Host timelineHost: null
    readonly property string timelineContextId: "dashboard-" + Date.now() + "-" + Math.random()
    readonly property SourceList timelineSourceList: backend.timelineSourceListFor(timelineContextId)
    readonly property Core.sourceShared timelineSource: backend.timelineSourceFor(timelineContextId)
    property var liveAssessment: ({})
    property bool loadingTimeline: false
    readonly property Core.recordingCommand remoteRecordingCommand: backend.remote && measurement ? backend.recordingCommands.forMeasurement(measurement.id) : ({})
    readonly property bool workerReady: backend.workerState === Core.ConnectionState.Ready
    readonly property Core.recording recording: measurement && backend ? backend.recordings.forMeasurement(measurement.id) : ({})
    readonly property bool archiveAvailable: measurementState === Core.MeasurementState.Recorded
    readonly property bool showMeasurements: history ? archiveAvailable : hasMeasurement ? measurementState !== Core.MeasurementState.Recorded && measurementState !== Core.MeasurementState.Cancelled : observing
    readonly property list<Core.recordingPoint> points: history ? archiveAvailable ? measurement.recordingEvidence.points : [] : recording.valid ? recording.points : []
    readonly property Core.recordingPoint point: measurement ? points[pointIndex] ?? ({}) : backend.observationPoint(observation)
    readonly property var preparedPoint: {
        if (!measurement || !points[pointIndex])
            return null;
        const targetId = points[pointIndex].id;
        for (let i = 0; i < measurement.points.length; ++i) {
            if (measurement.points[i].id === targetId)
                return measurement.points[i];
        }
        return null;
    }
    readonly property Core.locationCorrection location: preparedPoint ? preparedPoint.snapshot.chain.audienceLocation : backend.observationLocation(observation.audienceLocation ?? ({}))
    readonly property int ageSeconds: {
        if (measurement && backend.remote) {
            if (!recording.valid || nowSeconds <= 0)
                return 999;
            const age = backend.recordingAgeMs(measurement.id);
            return age < 0 ? 999 : Math.floor(age / 1000);
        }
        const stamp = measurement ? recording.valid ? recording.lastUpdateUtc : "" : observation.updatedUtc;
        return stamp ? Math.max(0, nowSeconds - Math.floor(new Date(stamp).getTime() / 1000)) : 999;
    }
    readonly property bool stopVisible: hasMeasurement && measurementState === Core.MeasurementState.RecordingRequested && (!recording.valid || !StateHelpers.recordingEnded(recording.state))
    readonly property bool stopEnabled: workerReady && recording.valid && recording.fresh === true && (backend.remote ? backend.controlEnabled && current && remoteRecordingCommand.busy !== true && !backend.isPending(pendingRequestId) && !["measurement-start", "measurement-stop"].includes(recording.pendingCommand) : (recording.state === Core.RecordingState.Recording || recording.state === Core.RecordingState.Starting || recording.state === Core.RecordingState.PersistenceError))
    readonly property bool stopAvailable: stopVisible && stopEnabled
    readonly property bool current: measurement ? recording.valid && workerReady && recording.fresh === true && recording.state === Core.RecordingState.Recording && ageSeconds < 5 : observing && observation.available === true && ageSeconds < 5
    readonly property var assessment: measurement ? measurementState === Core.MeasurementState.Recorded ? measurement.profileAssessment : recording.valid ? backend.remote ? recording.assessment || ({}) : liveAssessment : ({}) : ({})
    readonly property bool showingLiveRecording: recording.valid && !current && !history && recording.lastUpdateUtc.length > 0
    readonly property bool liveTimeRangeAvailable: !history
    readonly property list<profile> availableProfiles: backend.profiles
    readonly property list<profile> profileChoices: {
        const list = [
            {
                id: "",
                name: jobProfile?.id ? qsTr("%1").arg(jobProfile.name) : qsTr("No display limits")
            }
        ];
        for (let i = 0; i < availableProfiles.length; ++i)
            list.push(availableProfiles[i]);
        return list;
    }
    readonly property var displayProfile: {
        for (let i = 0; i < availableProfiles.length; ++i) {
            if (availableProfiles[i].id === displayProfileId)
                return availableProfiles[i];
        }
        return null;
    }
    readonly property var displayPreview: usesReference ? referenceProfile?.id ? backend.previewProfileAtLocation(referenceProfile, observation, location, current) : {
        rules: [],
        error: qsTr("The selected display profile is unavailable. Choose another profile.")
    } : ({})
    readonly property var assessedPoint: (assessment.points || []).find(function (p: var): bool {
        return p.id === dashboard.point.id;
    }) || ({})
    readonly property var rules: {
        if (usesReference)
            return displayPreview.rules || [];
        return assessedPoint.rules || [];
    }
    readonly property bool occupational: (usesReference ? referenceProfile : measurement ? measurement.profile : null)?.kind === "occupational"
    // The measured transfer corrects every weighting curve; occupational
    // profiles assess microphone-position contributions and stay uncorrected.
    readonly property Core.locationCorrection appliedLocationCorrection: occupational ? ({}) : location
    readonly property real duration: history ? Number(point.durationSeconds || 0) : Number(point.committedFrames || 0) / Math.max(1, Number(point.sampleRate || 1))
    readonly property real timelineEnd: {
        if (history)
            return duration;
        // Live recordings read the end in C++, so their timeline never passes through QML.
        const end = measurement ? recording.valid ? backend.recordingTimelineEnd(measurement.id, String(point.id)) : 0 : (observation.timeline || []).length ? observation.timeline[observation.timeline.length - 1].endSeconds : 0;
        return end > 0 ? end : 1;
    }
    // The History navigator picks the shown range; viewTo <= viewFrom selects the whole recording.
    property real viewFrom: 0
    property real viewTo: 0
    // The navigator height is saved with the layout; the draft follows the grip while it is dragged.
    property real navigatorHeightDraft: NaN
    // Linked cursor in seconds: the timeline's mouse wins over the navigator's; NaN without one.
    property real chartCursor: NaN
    property real navigatorCursor: NaN
    readonly property real cursorSeconds: isNaN(chartCursor) ? navigatorCursor : chartCursor
    readonly property real navigatorTrackHeight: {
        if (!isNaN(navigatorHeightDraft))
            return navigatorHeightDraft;
        const saved = Number(timelineChart.layoutOptions.historyNavigatorHeight);
        return saved > 0 ? saved : 40;
    }
    readonly property real shownFrom: viewTo > viewFrom ? Math.max(0, viewFrom) : 0
    readonly property real shownTo: viewTo > viewFrom ? Math.min(timelineEnd, viewTo) : timelineEnd
    // The timeline's home range; History resets to the whole recording.
    readonly property real rangeEnd: Math.max(1, timelineEnd)
    // 0 selects the whole recording; the choice model stays static so the selection survives growth.
    readonly property real rangeMinutes: windowChoice.currentValue > 0 ? windowChoice.currentValue : Math.max(1, Math.ceil(timelineEnd / 60))
    readonly property real rangeStart: history ? 0 : Math.max(0, rangeEnd - rangeMinutes * 60)
    // The properties bar spans the full pane width like the job header; the
    // content keeps its inset.
    readonly property int contentInset: 16

    signal historyRequested
    signal eventRequested(var marker)

    function requestStop(): void {
        if (!stopAvailable)
            return;
        remoteCommandMessage = "";
        stop.openFor(measurement);
    }

    function selectPoint(id: string): void {
        const index = points.findIndex(function (p: var): bool {
            return p.id === id;
        });
        if (index >= 0 && pointIndex !== index)
            pointIndex = index;
    }

    function refreshObservation(): void {
        nowSeconds = Math.floor(Date.now() / 1000);
        if (history || measurement || backend.remote) {
            // The observation belongs to the live input only; a recording or archive must not keep its last message.
            if (observationError.length > 0)
                observationError = "";
            return;
        }
        if (!observedSource) {
            observation = {};
            observationError = "";
            refreshTimelineSource();
            return;
        }
        if (typeof observedSource.liveObservation !== "function") {
            observation = {};
            observationError = qsTr("Select a local input source.");
            refreshTimelineSource();
            return;
        }
        observation = observedSource.liveObservation();
        observationError = observation.available ? "" : observation.reason || qsTr("Source unavailable");
        refreshTimelineSource();
    }

    function refreshAssessment(): void {
        if (backend.remote || !measurement || !recording.valid || backend.isPending(assessmentRequestId))
            return;
        assessmentRequestId = backend.call("assessRecording", {
            measurementId: measurement.id,
            live: current
        });
    }

    function refreshTimelineSource(): void {
        // The dashboard loses its backend while the view is torn down.
        if (!dashboard.backend)
            return;
        // Level meters of the live view read the observed source directly.
        const shared = dashboard.observing && sourceChoice.currentIndex >= 0 ? sourceModel.getShared(sourceChoice.currentIndex) : null;
        const recorded = !shared && dashboard.recordingSource ? sourceModel.getShared(dashboard.recordingSourceIndex) : null;
        if (shared)
            dashboard.backend.setObservedTimelineSource(shared, false, dashboard.timelineContextId);
        else if (recorded)
            dashboard.backend.setObservedTimelineSource(recorded, true, dashboard.timelineContextId);
        else
            dashboard.backend.clearObservedTimelineSource(dashboard.timelineContextId);
        const sampleRate = Number(dashboard.point.sampleRate || 0);
        if (sampleRate <= 0 || (!dashboard.measurement && dashboard.backend.remote)) {
            dashboard.backend.clearTimelineSource(dashboard.timelineContextId);
            return;
        }
        if (!dashboard.history && dashboard.measurement && !dashboard.backend.remote) {
            dashboard.backend.updateRecordingTimelineSource(dashboard.measurement.id, dashboard.point.id, dashboard.appliedLocationCorrection, dashboard.timelineContextId);
            return;
        }
        const intervals = dashboard.history ? dashboard.archiveTimeline : dashboard.point.timeline || [];
        dashboard.backend.updateTimelineSource(dashboard.point, intervals, dashboard.history, dashboard.appliedLocationCorrection, dashboard.timelineContextId);
    }

    function timelineLoadPending(): bool {
        return history && archiveAvailable && Boolean(point.id) && duration > 0 && !(archivePointId === point.id && archiveTimeline.length > 0);
    }

    function refreshTimeline(): void {
        timelineRequestId = "";
        if (!history || !archiveAvailable || !point.id || duration <= 0) {
            loadingTimeline = false;
            archiveTimeline = [];
            timelineError = history ? qsTr("No verified recording timeline available") : "";
            return;
        }
        // History data is frozen: only (re)load when the point changes or nothing is loaded yet.
        if (history && archivePointId === point.id && archiveTimeline.length > 0)
            return;
        archivePointId = point.id;
        dashboard.loadingTimeline = true;
        timelineRequestId = backend.recordingTimeline(measurement.id, point.id, 0, duration, 720);
    }

    objectName: "measurementDashboard"
    padding: 0
    topPadding: contentInset

    onCursorSecondsChanged: backend.setTimelineCursor(history ? cursorSeconds : NaN, timelineContextId)
    onBackendChanged: {
        if (dashboard.timelineHost === dashboard.backend)
            return;
        dashboard.timelineHost?.releaseTimelineContext(dashboard.timelineContextId);
        dashboard.timelineHost = dashboard.backend;
        dashboard.timelineRequestId = "";
        dashboard.assessmentRequestId = "";
        dashboard.pendingRequestId = "";
        dashboard.archiveTimeline = [];
        dashboard.archivePointId = "";
        dashboard.timelineError = "";
        dashboard.liveAssessment = {};
        dashboard.loadingTimeline = false;
        dashboard.remoteCommandMessage = "";
        stop?.close();
        reviewRemoteCommand?.close();
        if (sourceChoice)
            dashboard.refreshTimelineSource();
        timelineQuery?.restart();
    }
    onHistoryChanged: {
        refreshTimelineSource();
        loadingTimeline = timelineLoadPending();
        timelineQuery.restart();
        refreshObservation();
    }
    onSelectedPointIdChanged: selectPoint(selectedPointId)
    onPointsChanged: selectPoint(selectedPointId)
    onVisibleChanged: if (visible)
        refreshObservation()
    onPointChanged: {
        refreshTimelineSource();
        if (history && point.id !== archivePointId) {
            viewFrom = 0;
            viewTo = 0;
            archiveTimeline = [];
            timelineRequestId = "";
            archivePointId = "";
            loadingTimeline = timelineLoadPending();
            timelineQuery.restart();
        }
    }
    onAppliedLocationCorrectionChanged: refreshTimelineSource()
    onAssessedPointChanged: refreshTimelineSource()
    onRecordingSourceChanged: refreshTimelineSource()
    onMeasurementChanged: {
        displayProfileId = "";
        archiveTimeline = [];
        timelineRequestId = "";
        pointIndex = 0;
        viewFrom = 0;
        viewTo = 0;
        chartCursor = NaN;
        navigatorCursor = NaN;
        liveAssessment = {};
        assessmentRequestId = "";
        loadingTimeline = timelineLoadPending();
        timelineQuery.restart();
        refreshObservation();
        refreshAssessment();
    }
    // Start observation after the dashboard's source model has constructed its delegates.
    Component.onCompleted: refreshObservation()
    Component.onDestruction: {
        dashboard.timelineHost?.releaseTimelineContext(dashboard.timelineContextId);
    }

    Checks.CalibrationState {
        id: preparedCalibration

        calibrationState: String((dashboard.preparedPoint || ({})).calibrationState || "")
        preCheckStatus: String((dashboard.preparedPoint || ({})).preCheckStatus || "")
        calibrationChanges: String((dashboard.preparedPoint || ({})).calibrationChanges || "")
        calibrationUtc: String((dashboard.preparedPoint || ({})).calibrationUtc || "")
        quickAlignment: (dashboard.preparedPoint || ({})).quickAlignment === true
    }

    Connections {
        function onRecordingsChanged(): void {
            dashboard.refreshTimelineSource();
            dashboard.refreshAssessment();
        }

        function onWorkerStatusChanged(): void {
            dashboard.refreshTimelineSource();
        }

        function onRecordingTimelineFinished(requestId: string, measurementId: string, measurementPointId: string, result: var): void {
            if (requestId !== dashboard.timelineRequestId || !dashboard.measurement || measurementId !== dashboard.measurement.id || measurementPointId !== dashboard.point.id)
                return;
            dashboard.timelineRequestId = "";
            dashboard.loadingTimeline = false;
            const intervals = result.intervals || [];
            dashboard.archiveTimeline = intervals;
            dashboard.timelineError = result.error || "";
            dashboard.refreshTimelineSource();
        }

        function onCommandFinished(requestId: string, operation: string, state: string, error: string, result: var): void {
            if (requestId === dashboard.assessmentRequestId) {
                dashboard.assessmentRequestId = "";
                if (StateHelpers.command(state) === Core.CommandState.Completed)
                    dashboard.liveAssessment = result || {};
                return;
            }
            if (requestId !== dashboard.pendingRequestId)
                return;
            dashboard.pendingRequestId = "";
            dashboard.remoteCommandMessage = StateHelpers.command(state) === Core.CommandState.Pending ? qsTr("Waiting for worker confirmation.") : (StateHelpers.command(state) === Core.CommandState.Completed ? "" : error || state);
        }

        target: dashboard.backend
    }

    MeasurementLayouts {
        id: measurementLayouts
    }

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

    GridLayout {
        id: statusRow

        readonly property bool compactStatus: width > 0 && statusLabel.implicitWidth + (profileStrip.visible ? Math.max(120, profileStrip.minimumContentWidth) : 0) + (dashboard.loadingTimeline ? 28 : 0) + (elapsedLabel.visible ? elapsedLabel.implicitWidth + 8 : 0) + (stopButton.visible ? stopButton.implicitWidth + 8 : 0) + (dashboard.observationArea ? 380 : 0) + 32 > width

        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: dashboard.contentInset
        anchors.rightMargin: dashboard.contentInset
        columns: compactStatus ? 1 : 2
        columnSpacing: 8
        rowSpacing: 6

        RowLayout {
            Layout.row: 0
            Layout.column: 0
            Layout.fillWidth: true
            spacing: 8

            Rectangle {
                Layout.alignment: Qt.AlignVCenter
                implicitWidth: 8
                implicitHeight: 8
                radius: Design.Theme.radiusSmall
                color: dashboard.history ? Design.Theme.positive : !dashboard.current ? Design.Theme.secondary : dashboard.measurement ? Design.Theme.danger : Design.Theme.positive
            }

            Design.Label {
                id: statusLabel

                objectName: "measurementRecordingStatus"
                Layout.alignment: Qt.AlignVCenter
                Layout.maximumWidth: Math.max(120, statusRow.width * (statusRow.compactStatus ? 0.9 : 0.45))
                elide: Text.ElideRight
                font.weight: Font.DemiBold
                text: dashboard.history ? dashboard.archiveAvailable ? qsTr("Recorded measurement") : qsTr("No completed recording") : !dashboard.measurement ? dashboard.backend.remote ? qsTr("Remote measurement unavailable · reconnect") : !dashboard.observedSource ? qsTr("No input source") : dashboard.current ? qsTr("Live · not recorded") : qsTr("Live · waiting for input") : dashboard.measurementState === Core.MeasurementState.Recorded ? qsTr("Recording finished") : dashboard.measurementState === Core.MeasurementState.Preparing ? qsTr("Prepared · not recording") : (!dashboard.recording.valid || !dashboard.workerReady ? qsTr("Recording state unknown · reconnect") : dashboard.recording.stateText(dashboard.current))
                color: dashboard.current || dashboard.history ? Design.Theme.foreground : Design.Theme.secondary
                Accessible.role: Accessible.StaticText
            }

            // The profile's values at a glance; the numeric charts show the details.
            ProfileValueStrip {
                id: profileStrip

                objectName: "profileValueStrip"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                // A Flow's implicit width follows its wrapping; a fixed preference
                // keeps the row from feeding that back into the allocated width.
                Layout.preferredWidth: 1
                Layout.alignment: Qt.AlignVCenter
                visible: dashboard.showMeasurements && items.length > 0
                rules: dashboard.rules
                correction: dashboard.appliedLocationCorrection
            }

            Design.BusyIndicator {
                objectName: "timelineLoadingIndicator"
                Layout.alignment: Qt.AlignVCenter
                visible: dashboard.loadingTimeline
                diameter: 20
                running: dashboard.loadingTimeline
            }

            Item {
                Layout.fillWidth: true
                visible: !profileStrip.visible
            }
        }

        RowLayout {
            Layout.row: statusRow.compactStatus ? 1 : 0
            Layout.column: statusRow.compactStatus ? 0 : 1
            Layout.fillWidth: statusRow.compactStatus
            Layout.alignment: Qt.AlignVCenter | Qt.AlignRight
            spacing: 8

            Item {
                Layout.fillWidth: true
                visible: statusRow.compactStatus
            }

            // Live Observation picks the limits it shows in its title row; a
            // measurement always shows its own profile.
            Design.ComboBox {
                id: profileChoice

                objectName: "liveDisplayProfile"
                visible: dashboard.observationArea
                Layout.alignment: Qt.AlignVCenter | Qt.AlignRight
                Layout.preferredWidth: Math.max(160, Math.min(280, statusRow.width * 0.25))
                model: dashboard.profileChoices
                textRole: "name"
                currentIndex: dashboard.profileChoices.findIndex(function (entry: profile): bool {
                    return entry.id === dashboard.displayProfileId;
                })
                Accessible.name: qsTr("Limits shown")

                onActivated: function (index: int): void {
                    dashboard.displayProfileId = dashboard.profileChoices[index].id;
                }
            }

            Design.Label {
                id: elapsedLabel

                objectName: "recordingElapsed"
                visible: dashboard.showMeasurements && dashboard.hasMeasurement
                font.pointSize: Design.Theme.fontSizeLarge
                font.weight: Font.DemiBold
                font.features: Design.Theme.tabularFigures
                text: {
                    const seconds = Math.floor(dashboard.duration);
                    return String(Math.floor(seconds / 3600)).padStart(2, "0") + ":" + String(Math.floor(seconds / 60) % 60).padStart(2, "0") + ":" + String(seconds % 60).padStart(2, "0");
                }
            }

            Design.Button {
                id: stopButton

                objectName: "stopMeasurementRecording"
                Layout.maximumWidth: statusRow.width
                text: qsTr("Stop Recording")
                destructive: true
                font.pointSize: Math.min(dashboard.font.pointSize > 0 ? dashboard.font.pointSize : Design.Theme.fontSizeBodyLarge, Design.Theme.fontSizeHeading)
                enabled: dashboard.stopEnabled
                visible: dashboard.stopVisible

                onClicked: dashboard.requestStop()
            }

            Design.ComboBox {
                id: sourceChoice

                property bool initialSelectionPending: true

                function hasLiveObservation(index: int): bool {
                    if (index < 0)
                        return false;
                    const candidate = sourceModel.getShared(index);
                    const data = candidate ? candidate.data : null;
                    const kind = data ? data.objectName : "";
                    return kind === "Input" || kind === "RemoteInput";
                }

                function selectFirstMeasurement(): void {
                    if (!initialSelectionPending)
                        return;
                    if (hasLiveObservation(currentIndex)) {
                        initialSelectionPending = false;
                        dashboard.refreshObservation();
                        return;
                    }
                    for (let index = 0; index < sourceModel.count; ++index) {
                        if (hasLiveObservation(index)) {
                            currentIndex = index;
                            initialSelectionPending = false;
                            dashboard.refreshObservation();
                            return;
                        }
                    }
                }

                objectName: "liveObservationSource"
                visible: dashboard.observationArea
                Layout.alignment: Qt.AlignVCenter | Qt.AlignRight
                Layout.preferredWidth: Math.max(200, Math.min(320, statusRow.width * 0.3))
                textRole: "title"
                Accessible.name: qsTr("Source to observe")

                model: SourceModel {
                    id: sourceModel

                    list: Sources
                    unrollGroups: true

                    onCountChanged: Qt.callLater(sourceChoice.selectFirstMeasurement)
                }

                // Show the first input source without asking for a
                // click, so the live view is useful as soon as it opens.
                Component.onCompleted: Qt.callLater(sourceChoice.selectFirstMeasurement)
                onActivated: function (index: int): void {
                    sourceChoice.initialSelectionPending = false;
                    dashboard.refreshObservation();
                }
            }
        }
    }

    // Chart and numeric properties dock at the bottom, as in the analysis.
    Design.SplitView {
        id: dashboardSplit

        anchors.top: statusRow.bottom
        anchors.topMargin: 12
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        orientation: Qt.Vertical

        handle: Elements.ResizeHandle {
        }

        Design.ScrollView {
            id: scroll

            objectName: "dashboardScroll"
            SplitView.fillHeight: true
            SplitView.minimumHeight: 200
            // The content height follows availableHeight; a split that falls back
            // to the implicit height must not feed it back into the view height.
            implicitHeight: SplitView.minimumHeight
            leftPadding: dashboard.contentInset
            rightPadding: dashboard.contentInset
            bottomPadding: dashboard.contentInset
            clip: true
            contentWidth: availableWidth
            contentHeight: body.height
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

            ColumnLayout {
                id: body

                width: scroll.availableWidth
                // Short content leaves the spare height to the chart layout.
                height: Math.max(implicitHeight, scroll.availableHeight)
                spacing: 12

                Design.Card {
                    visible: dashboard.history || !dashboard.measurement || dashboard.archiveAvailable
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
                                text: dashboard.history ? dashboard.archiveAvailable ? qsTr("Whole-recording levels and recorded maxima.") : qsTr("Select a completed measurement. History becomes available after its recording has been stopped and verified.") : dashboard.measurement && dashboard.measurementState === Core.MeasurementState.Recorded ? qsTr("This measurement has finished. Its archived levels are in History.") : qsTr("Shows the selected input and profile.")
                                color: Design.Theme.secondary
                            }

                            Design.Label {
                                Layout.fillWidth: true
                                visible: dashboard.history && dashboard.archiveAvailable
                                text: {
                                    if (!dashboard.measurement)
                                        return qsTr("Post-check documented.");
                                    const pts = dashboard.measurement.points;
                                    for (let i = 0; i < pts.length; ++i) {
                                        if (pts[i].postCheckStatus === "missing")
                                            return qsTr("No post-check yet. Run it in Summary.");
                                    }
                                    return qsTr("Post-check documented.");
                                }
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

                Design.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    visible: (dashboard.displayPreview.error || "").length > 0
                    text: dashboard.displayPreview.error || ""
                    color: Design.Theme.danger
                }

                Design.Label {
                    Layout.fillWidth: true
                    visible: dashboard.showingLiveRecording
                    text: dashboard.recording.valid ? qsTr("Last update %1").arg(new Date(dashboard.recording.lastUpdateUtc).toLocaleString(Qt.locale(), Locale.ShortFormat)) : ""
                    color: Design.Theme.secondary
                    wrapMode: Text.WordWrap
                }

                Design.Label {
                    Layout.fillWidth: true
                    visible: dashboard.remoteRecordingCommand.message.length > 0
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
                    visible: dashboard.backend.remote && dashboard.remoteRecordingCommand.id.length > 0 && dashboard.remoteRecordingCommand.state === Core.RecordingCommandState.Unknown

                    Design.Label {
                        Layout.fillWidth: true
                        text: dashboard.remoteRecordingCommand.reviewable === true ? qsTr("A remote request was not confirmed.") : qsTr("Waiting for an updated remote status before retrying.")
                        wrapMode: Text.Wrap
                        color: Design.Theme.secondary
                    }

                    Design.Button {
                        objectName: "reviewUnconfirmedRemoteCommand"
                        text: qsTr("Review…")
                        enabled: dashboard.workerReady && dashboard.remoteRecordingCommand.reviewable === true

                        onClicked: {
                            dashboard.remoteCommandMessage = "";
                            reviewRemoteCommand.openFor(dashboard.measurement);
                        }
                    }
                }

                Design.Label {
                    objectName: "recordingError"
                    Layout.fillWidth: true
                    visible: dashboard.observationError.length > 0 || dashboard.recording.valid && (dashboard.recording.lastError.length > 0 || dashboard.recording.error.length > 0)
                    text: dashboard.observationError || (dashboard.recording.valid ? dashboard.recording.lastError || dashboard.recording.error || "" : "")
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
                            visible: dashboard.liveTimeRangeAvailable
                            implicitContentWidthPolicy: ComboBox.WidestText
                            implicitWidth: Math.max(140, implicitContentWidth + leftPadding + rightPadding + ((contentItem as Text)?.leftPadding ?? 0) + ((contentItem as Text)?.rightPadding ?? 0))
                            model: [
                                {
                                    text: qsTr("5 min"),
                                    value: 5
                                },
                                {
                                    text: qsTr("30 min"),
                                    value: 30
                                },
                                {
                                    text: qsTr("Everything"),
                                    value: 0
                                }
                            ]
                            textRole: "text"
                            valueRole: "value"
                            currentIndex: 1
                            Accessible.name: qsTr("Live time range")
                        }
                    }

                    HistoryNavigator {
                        id: historyNavigator

                        objectName: "historyNavigator"
                        Layout.fillWidth: true
                        visible: dashboard.history && dashboard.duration > 0
                        duration: dashboard.duration
                        overview: dashboard.archiveTimeline
                        clockOriginMs: ClockFormat.origin(dashboard.archiveTimeline)
                        timeZone: String(dashboard.point.measurementTimeZone || "")
                        viewFrom: dashboard.viewFrom
                        viewTo: dashboard.viewTo
                        trackHeight: dashboard.navigatorTrackHeight
                        cursorSeconds: dashboard.cursorSeconds

                        onCursorMoved: function (seconds: real): void {
                            dashboard.navigatorCursor = seconds;
                        }
                        onTrackHeightRequested: function (height: real): void {
                            dashboard.navigatorHeightDraft = height;
                        }
                        onTrackHeightEdited: function (height: real): void {
                            timelineChart.setLayoutOption("historyNavigatorHeight", height);
                            dashboard.navigatorHeightDraft = NaN;
                        }
                        onViewRequested: function (fromSeconds: real, toSeconds: real): void {
                            dashboard.viewFrom = fromSeconds;
                            dashboard.viewTo = toSeconds;
                        }
                    }
                }

                // The job header shows the selector; remote views have no header.
                Charts.LayoutSelector {
                    Layout.fillWidth: true
                    visible: !dashboard.layoutInHeader && dashboard.layoutAvailable
                    charts: timelineChart
                    namePrefix: "measurementInline"
                    description: dashboard.layoutDescription
                }

                Charts.ChartLayout {
                    id: timelineChart

                    objectName: "measurementTimeline"
                    Accessible.role: Accessible.Graphic
                    Accessible.name: qsTr("Level history with interval levels")
                    Layout.fillWidth: true
                    visible: dashboard.showMeasurements
                    Layout.fillHeight: true
                    Layout.preferredHeight: 420
                    propertiesBar: measurementProperties
                    settingsPrefix: dashboard.layoutScope
                    rulesScope: dashboard.layoutScope
                    factoryPresets: dashboard.factoryLayouts
                    initialTypes: ["Numeric", "Timeline"]
                    chartTypes: dashboard.chartTypes
                    sourceList: dashboard.timelineSourceList
                    fixedSource: dashboard.timelineSource
                    liveSource: dashboard.liveSource
                    history: dashboard.history
                    rules: dashboard.rules
                    profileName: dashboard.activeProfile.name || ""
                    rangeStart: dashboard.rangeStart
                    rangeEnd: dashboard.rangeEnd
                    cursorSeconds: dashboard.history ? dashboard.cursorSeconds : NaN
                    viewStart: dashboard.history ? dashboard.shownFrom : NaN
                    viewEnd: dashboard.history ? dashboard.shownTo : NaN
                    locationCorrection: dashboard.appliedLocationCorrection
                    unavailableReason: dashboard.history ? dashboard.timelineError : dashboard.observationError
                    eventMarkers: dashboard.eventMarkers

                    onCursorHovered: function (seconds: real): void {
                        dashboard.chartCursor = seconds;
                    }
                    onViewportEdited: function (fromSeconds: real, toSeconds: real): void {
                        dashboard.viewFrom = Math.max(0, fromSeconds);
                        dashboard.viewTo = Math.min(dashboard.timelineEnd, toSeconds);
                    }
                    onEventRequested: function (marker: var): void {
                        dashboard.eventRequested(marker);
                    }

                    Connections {
                        function onArchiveTimelineChanged(): void {
                            dashboard.refreshTimelineSource();
                        }

                        target: dashboard
                    }
                }

                Design.Label {
                    Layout.fillWidth: true
                    font.pointSize: Design.Theme.fontSizeBody
                    color: Design.Theme.secondary
                    visible: dashboard.showMeasurements
                    wrapMode: Text.WordWrap
                    text: {
                        if (!dashboard.measurement)
                            return qsTr("Display only · nothing is archived in this view.");
                        const prepared = dashboard.preparedPoint;
                        if (!prepared)
                            return "";
                        const applied = dashboard.appliedLocationCorrection;
                        const correction = applied && applied.enabled === true && applied.method === "transfer" ? qsTr("Location correction %1 → %2").arg(applied.measurementLocation || "").arg(applied.referenceLocation || "") : qsTr("No location correction");
                        return [correction, preparedCalibration.calibrationState.length > 0 ? preparedCalibration.label : prepared.preCheckStatus === "missing" ? qsTr("Pre-check missing") : qsTr("Pre-check documented"), prepared.postCheckStatus === "missing" ? qsTr("Post-check missing") : qsTr("Post-check documented")].join(" · ");
                    }
                }

                // Without a chart the body would spread its spare height between the items.
                Item {
                    Layout.fillHeight: true
                    visible: !timelineChart.visible
                }

                Design.ActionBar {
                    Layout.alignment: Qt.AlignRight
                    Layout.topMargin: 4
                    availableWidth: body.width
                    visible: reconnectInput.visible || retryVerification.visible || exportReport.visible

                    Design.Button {
                        id: reconnectInput

                        text: qsTr("Reconnect Input")
                        visible: dashboard.localWorkerUnavailable && dashboard.hasMeasurement

                        onClicked: dashboard.backend.connectWorker()
                    }

                    Design.Button {
                        id: retryVerification

                        objectName: "importRecordedMeasurement"
                        text: dashboard.recordingImport.state === Core.RecordingImportState.Failed ? qsTr("Retry Verification") : qsTr("Review Recording")
                        highlighted: true
                        visible: dashboard.hasMeasurement && dashboard.measurementState === Core.MeasurementState.RecordingRequested && dashboard.recording.valid && dashboard.recording.fresh && StateHelpers.recordingReviewable(dashboard.recording.state) && dashboard.recordingImport.state !== Core.RecordingImportState.Verifying
                        enabled: (!dashboard.backend.remote || dashboard.backend.controlEnabled) && !dashboard.backend.isPending(dashboard.pendingRequestId)

                        onClicked: {
                            dashboard.pendingRequestId = dashboard.backend.call("importRecordedMeasurement", {
                                measurementId: dashboard.measurement.id
                            });
                        }
                    }

                    Design.Button {
                        id: exportReport

                        objectName: "liveRecordingReport"
                        text: qsTr("Export Report…")
                        highlighted: true
                        visible: dashboard.hasMeasurement && dashboard.measurementState === Core.MeasurementState.Recorded

                        onClicked: report.openReport(dashboard.measurement.id, true)
                    }
                }
            }
        }

        Elements.PropertiesBar {
            id: measurementProperties

            property bool persistenceReady: false

            objectName: "measurementChartProperties"
            placeholderText: qsTr("Click a chart or tile to change its properties")
            visible: dashboard.showMeasurements
            collapsed: String(ApplicationSettings.value("layout/measurements/propertiesCollapsed", false)) === "true"
            // Small windows keep most of the height for the charts.
            SplitView.minimumHeight: collapsed ? collapsedHeight : Math.min(140, dashboardSplit.height * 0.25)
            SplitView.preferredHeight: Math.min(180, dashboardSplit.height * 0.3)
            SplitView.maximumHeight: collapsed ? collapsedHeight : Math.max(180, dashboardSplit.height * 0.55)

            // This guard is set only after the binding has applied, so the initial
            // state is not written back as if the user had toggled the panel.
            Component.onCompleted: {
                persistenceReady = true;
            }
            onCollapsedChanged: {
                if (persistenceReady)
                    ApplicationSettings.setValue("layout/measurements/propertiesCollapsed", collapsed);
            }
        }
    }

    Design.ConfirmationDialog {
        id: stop

        property string targetMeasurementId: ""
        property string targetName: ""
        property bool targetRemote: false
        property QtObject targetHost: null
        readonly property Core.recordingCommand targetCommand: targetRemote ? dashboard.backend.recordingCommands.forMeasurement(targetMeasurementId) : ({})

        function openFor(measurement: Measurement): void {
            stop.targetMeasurementId = measurement.id;
            stop.targetName = measurement.displayName || measurement.name || "";
            stop.targetRemote = dashboard.backend.remote;
            stop.targetHost = dashboard.backend.remoteHost;
            stop.open();
        }

        objectName: "dashboardStopConfirmation"
        title: qsTr("Stop this recording?")
        confirmText: qsTr("Stop Recording")
        destructive: true
        message: targetCommand.state === Core.RecordingCommandState.Acknowledged ? qsTr("Stop %1 and save its remaining level data? Other recordings continue.\n\nThe previous request was not confirmed. Check the current recording status before retrying.").arg(targetName) : qsTr("Stop %1 and save its remaining level data? Other recordings continue.").arg(targetName)

        onAccepted: {
            if (!dashboard.measurement || dashboard.measurement.id !== targetMeasurementId || dashboard.backend.remote !== targetRemote || dashboard.backend.remoteHost !== targetHost) {
                dashboard.remoteCommandMessage = qsTr("The selected measurement changed; no request was sent.");
                return;
            }
            dashboard.nowSeconds = Math.floor(Date.now() / 1000);
            const remoteAge = targetRemote ? dashboard.backend.recordingAgeMs(targetMeasurementId) : -1;
            if (targetRemote && (!dashboard.current || remoteAge < 0 || remoteAge >= 5000 || !dashboard.backend.controlEnabled || targetCommand.busy === true || ["measurement-start", "measurement-stop"].includes(dashboard.recording.pendingCommand))) {
                dashboard.remoteCommandMessage = qsTr("The remote recording status changed; review it before retrying.");
                return;
            }
            dashboard.pendingRequestId = dashboard.backend.call("stopRecording", {
                measurementId: targetMeasurementId,
                confirmed: true
            });
            dashboard.remoteCommandMessage = "";
        }
    }

    Design.ConfirmationDialog {
        id: reviewRemoteCommand

        property string targetMeasurementId: ""

        function openFor(measurement: Measurement): void {
            targetMeasurementId = measurement.id;
            open();
        }

        objectName: "remoteRetryConfirmation"
        title: qsTr("Review remote recording status")
        confirmText: qsTr("Allow retry")
        message: qsTr("The previous request may have reached the host. Check the recording status, including on the host if needed, before allowing another request. This does not start or stop recording.")

        onAccepted: {
            if (!dashboard.backend.remote || !dashboard.measurement || dashboard.measurement.id !== targetMeasurementId || !dashboard.backend.acknowledgeUnknownRecordingCommand(targetMeasurementId))
                dashboard.remoteCommandMessage = qsTr("An updated remote worker status is required before retrying.");
            else
                dashboard.remoteCommandMessage = "";
        }
    }

    ExportSheet {
        id: report

        backend: dashboard.backend
    }
}
