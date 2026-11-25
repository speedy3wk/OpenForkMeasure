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
    property var measurement: null
    required property WorkspaceProxy backend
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
    readonly property bool observing: !history && !measurement && !backend.remote &&
        !!observedSource && typeof observedSource.liveObservation === "function"
    // The recording live tab reads peaks and live Leq meters from the recorded
    // local source, which receives the same samples as the recording.
    readonly property string recordingSourceId: dashboard.measurement && !dashboard.history && !dashboard.backend.remote ?
        String(dashboard.point.sourceId || (dashboard.preparedPoint ? dashboard.preparedPoint.snapshot.sourceId : "") || "") : ""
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
    readonly property bool usesReference: !history && (displayProfileId.length > 0 || (!measurement && !!jobProfile?.id))
    readonly property var referenceProfile: !usesReference ? null : displayProfileId ? displayProfile : jobProfile
    // Set when the surrounding page shows the layout selector in its header.
    property bool layoutInHeader: false
    readonly property alias layoutCharts: timelineChart
    readonly property bool layoutAvailable: dashboard.showMeasurements
    readonly property string layoutDescription: dashboard.history ?
        qsTr("Saved for History with this profile: charts and their settings.") :
        qsTr("Saved for Live views with this profile: charts and their settings.")
    property string observationError: ""
    // A restarted worker leaves its error text in the manifest for good; once the recording is verified and
    // imported as recorded, that text is stale and must not show as an error.
    readonly property string workerRecordingError: {
        if (!recording)
            return "";
        if (recording.state === "interrupted" && measurement && measurement.state === "recorded")
            return "";
        return recording.lastError || recording.error || "";
    }
    property int nowSeconds: 0
    property var archiveTimeline: []
    // The timeline chart keeps its own settings, separate from the analysis charts.
    readonly property var activeProfile: (usesReference && referenceProfile) || measurement?.profile || ({})
    // Live Observation and Recording Live share one layout per profile.
    readonly property string layoutScope: "measurement/" + (history ? "history/" : "live/") +
        String(activeProfile.id || "none").replace(/[^A-Za-z0-9_-]/g, "_")
    // Archive and worker level snapshots have no spectral data; local live views
    // also offer the spectral charts of the observed or recorded source.
    readonly property string liveSourceId: {
        const source = dashboard.observing ? dashboard.observedSource as InputSource : dashboard.recordingSource;
        return source ? String(source.uuid).replace(/[{}]/g, "") : "";
    }
    readonly property list<string> chartTypes: history || backend.remote ? ["Timeline", "Numeric"] :
        ["Timeline", "Numeric", "Spectrum", "Spectrogram"]
    // Rules for the numeric tiles, named after the profile for the properties bar.
    readonly property var tileRules: dashboard.rules.map(function(rule: var): var {
        return Object.assign({}, rule, {profileName: dashboard.activeProfile.name || ""});
    })
    // Compact profile values next to the status: rule value / limit and the
    // display settings that change what the values mean.
    readonly property var profileStripItems: {
        const items = dashboard.rules.map(function(rule: var): var {
            const value = rule.currentDb !== undefined && rule.currentDb !== null ? rule.currentDb : rule.observedDb;
            const shown = value === undefined || value === null || !isFinite(Number(value)) ? "—" : Number(value).toFixed(1);
            const limit = Number(rule.limitDb);
            // The strip shows the current sliding value; the rule label names the assessed maximum.
            const rolling = (rule.metric === "rollingLeqADb" || rule.metric === "rollingLeqCDb") && Number(rule.windowMinutes) > 0;
            const label = rolling ? qsTr("L%1eq,%2 min").arg(rule.metric === "rollingLeqCDb" ? "C" : "A").arg(rule.windowMinutes) :
                (rule.label || rule.metric);
            let text = qsTr("%1 %2 / %3 %4").arg(label).arg(shown)
                .arg(isFinite(limit) ? limit.toFixed(limit % 1 === 0 ? 0 : 1) : "—").arg(rule.unit || "dB");
            const details = rule.reason ? [rule.reason] : [];
            if (rule.window !== undefined) {
                // Clock windows: the running value carries the light; the deciding
                // completed window or certain lower bound is shown beside it.
                const assessed = Number(rule.observedDb);
                if (rule.assessedWindow === "complete" && isFinite(assessed) && rule.observedDb !== rule.currentDb)
                    text += qsTr(" · max %1").arg(assessed.toFixed(1));
                else if (rule.assessedWindow === "observed-energy" && isFinite(assessed))
                    text += qsTr(" · ≥ %1").arg(assessed.toFixed(1));
                const observedMinutes = Number(rule.window.currentObservedSeconds) / 60;
                if (rule.provisional && isFinite(observedMinutes))
                    details.push(qsTr("%1 of 30 min observed.").arg(observedMinutes.toFixed(1)));
                const lowerBound = Number(rule.lowerBoundDb);
                if (rule.lowerBoundDb !== null && rule.lowerBoundDb !== undefined && isFinite(lowerBound))
                    details.push(qsTr("Window certainly ≥ %1 %2.").arg(lowerBound.toFixed(1)).arg(rule.unit || "dB"));
                const budget = Number(rule.remainingBudgetDb);
                if (rule.remainingBudgetDb !== null && rule.remainingBudgetDb !== undefined && isFinite(budget))
                    details.push(qsTr("Remaining budget: %1 %2 average until the window ends.")
                        .arg(budget.toFixed(1)).arg(rule.unit || "dB"));
            }
            return {
                status: rule.status === "over-limit" ? "error" : rule.status === "warning" ? "busy" :
                        rule.status === "under-limit" ? "ready" : "idle",
                text: text,
                detail: details.join(" ")
            };
        });
        const correction = dashboard.appliedLocationCorrection;
        if (correction && correction.enabled === true && correction.method === "transfer")
            items.push({status: "idle", detail: qsTr("Location correction applied to every weighting curve."),
                        text: qsTr("Location correction from %1 to %2")
                            .arg(correction.measurementLocation || "").arg(correction.referenceLocation || "")});
        return items;
    }
    readonly property var factoryLayouts: measurementLayouts.presets(activeProfile, history, backend)
    property string timelineError: ""
    property string timelineRequestId: ""
    property string archivePointId: ""
    property string pendingRequestId: ""
    property string remoteCommandMessage: ""
    property var timelineCache: ({})
    property var timelineCacheOrder: []
    readonly property int timelineCacheLimit: 10
    property bool loadingTimeline: false
    readonly property var remoteRecordingCommand: backend.remote && measurement ?
        (backend.recordingCommands || {})[measurement.id] || ({}) : ({})
    readonly property bool workerReady: backend.workerState === "ready"
    readonly property var recording: measurement ? backend.recordings[measurement.id] || null : null

    readonly property bool archiveAvailable: !!measurement && measurement.state === "recorded"
    readonly property bool showMeasurements: history ? archiveAvailable : measurement ?
        measurement.state !== "recorded" && measurement.state !== "cancelled" : observing
    readonly property var points: history ? archiveAvailable ? measurement.recordingEvidence.points || [] : [] :
        recording ? recording.points || [] : []
    readonly property var point: measurement ? points[pointIndex] || {} : observation
    readonly property var preparedPoint: measurement && points[pointIndex] ? measurement.points.find(function(p: var): bool { return p.id === points[pointIndex].id; }) || null : null
    readonly property var location: preparedPoint ? preparedPoint.snapshot.chain.audienceLocation || {} :
        observation.audienceLocation || ({})
    readonly property int ageSeconds: {
        if (measurement && backend.remote) {
            if (!recording || nowSeconds <= 0)
                return 999;
            const age = backend.recordingAgeMs(measurement.id);
            return age < 0 ? 999 : Math.floor(age / 1000);
        }
        const stamp = measurement ? recording ? recording.lastUpdateUtc : "" : observation.updatedUtc;
        return stamp ? Math.max(0, nowSeconds - Math.floor(new Date(stamp).getTime() / 1000)) : 999;
    }
    readonly property bool stopVisible: !!measurement && measurement.state === "recording-requested" &&
                                        (!recording || !["stopped", "incomplete", "failed", "interrupted"].includes(recording.state))
    readonly property bool stopEnabled: workerReady && !!recording && recording.fresh === true &&
                                        (backend.remote ? backend.controlEnabled && current &&
                                         remoteRecordingCommand.busy !== true && !pendingRequestId &&
                                         !["measurement-start", "measurement-stop"].includes(recording.pendingCommand) :
                                         (recording.state === "recording" || recording.state === "starting" || recording.state === "persistence-error"))
    readonly property bool stopAvailable: stopVisible && stopEnabled
    function requestStop(): void {
        if (!stopAvailable)
            return;
        remoteCommandMessage = "";
        stop.openFor(measurement);
    }
    readonly property bool current: measurement ? !!recording && workerReady && recording.fresh === true && recording.state === "recording" && ageSeconds < 5 : observing && observation.available === true && ageSeconds < 5
    readonly property var assessment: measurement ? measurement.state === "recorded" ? measurement.profileAssessment : recording ? backend.remote ? recording.assessment || ({}) : backend.assessLiveRecording(measurement.id, current) : ({}) : ({})
    readonly property var availableProfiles: backend.profiles
    readonly property var profileChoices: [{id: "", name: measurement ?
        qsTr("Measurement profile: %1").arg(measurement.profile.name) : jobProfile?.id ?
        qsTr("Job profile: %1").arg(jobProfile.name) : qsTr("No display limits")}].concat(availableProfiles)
    readonly property var displayProfile: availableProfiles.find(function(profile: var): bool { return profile.id === displayProfileId; }) || null
    readonly property var displayPreview: usesReference ? referenceProfile ?
        backend.previewProfile(referenceProfile, Object.assign({}, point, {audienceLocation: location}), current) :
        {rules: [], error: qsTr("The selected display profile is unavailable. Choose another profile.")} : ({})
    readonly property var assessedPoint: (assessment.points || []).find(function(p: var): bool {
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
    readonly property var appliedLocationCorrection: occupational ? ({}) : location
    readonly property real duration: history ? Number(point.durationSeconds || 0) :
                                     Number(point.committedFrames || 0) / Math.max(1, Number(point.sampleRate || 1))
    readonly property real timelineEnd: {
        if (history)
            return duration;
        // Live recordings read the end in C++, so their timeline never passes through QML.
        const end = measurement ? recording ? backend.recordingTimelineEnd(measurement.id, String(point.id)) : 0 :
            (observation.timeline || []).length ? observation.timeline[observation.timeline.length - 1].endSeconds : 0;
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
    onCursorSecondsChanged: backend.setTimelineCursor(history ? cursorSeconds : NaN)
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
    readonly property real rangeMinutes: windowChoice.currentValue > 0 ? windowChoice.currentValue :
        Math.max(1, Math.ceil(timelineEnd / 60))
    readonly property real rangeStart: history ? 0 : Math.max(0, rangeEnd - rangeMinutes * 60)
    signal verificationRequested
    signal historyRequested
    signal pointSelected(string measurementPointId)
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
        case "interrupted": return qsTr("Recording interrupted · verifying archive");
        case "persistence-error": return qsTr("Recording archive error · stop and review required");
        default: return qsTr("Waiting for capture confirmation");
        }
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
    function refreshTimelineSource(): void {
        // Level meters of the live view read the observed source directly.
        const shared = dashboard.observing && sourceChoice.currentIndex >= 0 ?
            sourceModel.getShared(sourceChoice.currentIndex) : null;
        const recorded = !shared && dashboard.recordingSource ? sourceModel.getShared(dashboard.recordingSourceIndex) : null;
        if (shared)
            dashboard.backend.setObservedTimelineSource(shared);
        else if (recorded)
            dashboard.backend.setObservedTimelineSource(recorded, true);
        else
            dashboard.backend.clearObservedTimelineSource();
        const sampleRate = Number(dashboard.point.sampleRate || 0);
        if (sampleRate <= 0 || (!dashboard.measurement && dashboard.backend.remote)) {
            dashboard.backend.clearTimelineSource();
            return;
        }
        if (!dashboard.history && dashboard.measurement && !dashboard.backend.remote) {
            dashboard.backend.updateRecordingTimelineSource(dashboard.measurement.id, String(dashboard.point.id),
                dashboard.assessedPoint, dashboard.appliedLocationCorrection);
            return;
        }
        const intervals = dashboard.history ? dashboard.archiveTimeline : dashboard.point.timeline || [];
        dashboard.backend.updateTimelineSource(Object.assign({}, dashboard.point, {assessment: dashboard.assessedPoint}),
            intervals, dashboard.history, dashboard.appliedLocationCorrection);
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
        const cacheKey = measurement.id + ":" + point.id;
        const cached = dashboard.timelineCache[cacheKey];
        if (cached) {
            dashboard.archivePointId = point.id;
            dashboard.archiveTimeline = cached;
            dashboard.timelineRequestId = "";
            dashboard.loadingTimeline = false;
            dashboard.refreshTimelineSource();
            return;
        }
        archivePointId = point.id;
        dashboard.loadingTimeline = true;
        timelineRequestId = backend.recordingTimeline(measurement.id, point.id, 0, duration, 720);
    }
    onHistoryChanged: {
        refreshTimelineSource();
        timelineQuery.restart();
        refreshObservation();
    }
    onSelectedPointIdChanged: selectPoint(selectedPointId)
    onPointsChanged: selectPoint(selectedPointId)
    onVisibleChanged: if (visible) refreshObservation()
    onPointChanged: {
        refreshTimelineSource();
        if (history && point.id !== archivePointId) {
            viewFrom = 0;
            viewTo = 0;
            archiveTimeline = [];
            timelineRequestId = "";
            archivePointId = "";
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
        timelineQuery.restart();
        refreshObservation();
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
        function onRecordingTimelineFinished(requestId: string, measurementId: string, measurementPointId: string,
                                             result: var): void {
            if (requestId !== dashboard.timelineRequestId || !dashboard.measurement ||
                measurementId !== dashboard.measurement.id || measurementPointId !== dashboard.point.id)
                return;
            dashboard.timelineRequestId = "";
            dashboard.loadingTimeline = false;
            const intervals = result.intervals || [];
            dashboard.archiveTimeline = intervals;
            dashboard.timelineError = result.error || "";
            // Cache the result (LRU, limited to timelineCacheLimit entries)
            const cacheKey = measurementId + ":" + measurementPointId;
            if (!dashboard.timelineCache[cacheKey]) {
                while (dashboard.timelineCacheOrder.length >= dashboard.timelineCacheLimit) {
                    const oldest = dashboard.timelineCacheOrder.shift();
                    delete dashboard.timelineCache[oldest];
                }
                dashboard.timelineCacheOrder.push(cacheKey);
                dashboard.timelineCache[cacheKey] = intervals;
            }
            dashboard.refreshTimelineSource();
        }
        function onCommandFinished(requestId: string, operation: string, state: string,
                                   error: string, result: var): void {
            if (requestId !== dashboard.pendingRequestId)
                return;
            dashboard.pendingRequestId = "";
            dashboard.remoteCommandMessage = state === "pending" ?
                qsTr("Waiting for worker confirmation.") :
                (state === "completed" ? "" : error || state);
        }
    }
    Component.onCompleted: refreshObservation()
    Component.onDestruction: dashboard.backend.clearObservedTimelineSource()
    MeasurementLayouts { id: measurementLayouts }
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
    // The properties bar spans the full pane width like the job header; the
    // content keeps its inset.
    readonly property int contentInset: 16
    padding: 0
    topPadding: contentInset
    RowLayout {
        id: statusRow
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: dashboard.contentInset
        anchors.rightMargin: dashboard.contentInset
        spacing: 8
        Rectangle {
            Layout.alignment: Qt.AlignVCenter
            implicitWidth: 8
            implicitHeight: 8
            radius: Design.Theme.radiusSmall
            color: dashboard.history ? Design.Theme.positive :
                   !dashboard.current ? Design.Theme.secondary :
                   dashboard.measurement ? Design.Theme.danger : Design.Theme.positive
        }
        Design.Label {
            objectName: "measurementRecordingStatus"
            Layout.alignment: Qt.AlignVCenter
            Layout.maximumWidth: Math.max(120, statusRow.width * 0.45)
            elide: Text.ElideRight
            font.weight: Font.DemiBold
            text: dashboard.history ? dashboard.archiveAvailable ? qsTr("Recorded measurement") : qsTr("No completed recording") :
                !dashboard.measurement ? dashboard.backend.remote ? qsTr("Remote measurement unavailable · reconnect") :
                !dashboard.observedSource ? qsTr("No input source") :
                dashboard.current ? qsTr("Live · not recorded") : qsTr("Live · waiting for input") :
                dashboard.measurement.state === "recorded" ? qsTr("Recording finished") : dashboard.measurement.state === "preparing" ? qsTr("Prepared · not recording") : dashboard.recordingStateText()
            color: dashboard.current || dashboard.history ? Design.Theme.foreground : Design.Theme.secondary
            Accessible.role: Accessible.StaticText
        }
        // The profile's values at a glance; the numeric charts show the details.
        Flow {
            id: profileStrip
            objectName: "profileValueStrip"
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            // A Flow's implicit width follows its wrapping; a fixed preference
            // keeps the row from feeding that back into the allocated width.
            Layout.preferredWidth: 1
            Layout.alignment: Qt.AlignVCenter
            spacing: 14
            visible: dashboard.showMeasurements && dashboard.profileStripItems.length > 0
            Repeater {
                model: dashboard.profileStripItems
                Design.StatusIndicator {
                    required property var modelData
                    status: modelData.status
                    text: modelData.text
                    detail: modelData.detail
                }
            }
        }
                Rectangle {
                    Layout.alignment: Qt.AlignVCenter
                    implicitHeight: 20
                    implicitWidth: 20
                    visible: dashboard.loadingTimeline
                    color: "transparent"
                    Item {
                        anchors.centerIn: parent
                        width: 16
                        height: 16
                        NumberAnimation on rotation {
                            from: 0
                            to: 360
                            loops: Animation.Infinite
                            duration: 1000
                            running: dashboard.loadingTimeline
                        }
                        Rectangle {
                            anchors.centerIn: parent
                            width: 2
                            height: 8
                            radius: 1
                            color: Design.Theme.accent
                            rotation: 0
                        }
                        Rectangle {
                            anchors.centerIn: parent
                            width: 2
                            height: 8
                            radius: 1
                            color: Design.Theme.accent
                            rotation: 180
                        }
                    }
                }
        Item {
            Layout.fillWidth: true
            visible: !profileStrip.visible
        }
        Design.Label {
            objectName: "recordingElapsed"
            visible: dashboard.showMeasurements && !!dashboard.measurement
            font.pixelSize: Design.Theme.fontSizeLarge
            font.weight: Font.DemiBold
            font.features: Design.Theme.tabularFigures
            text: {
                const seconds = Math.floor(dashboard.duration);
                return String(Math.floor(seconds / 3600)).padStart(2, "0") + ":" + String(Math.floor(seconds / 60) % 60).padStart(2, "0") + ":" + String(seconds % 60).padStart(2, "0");
            }
        }
        Design.Button {
            objectName: "stopMeasurementRecording"
            text: qsTr("Stop Recording")
            destructive: true
            font.pixelSize: Math.min(dashboard.font.pixelSize > 0 ? dashboard.font.pixelSize : 14, 18)
            enabled: dashboard.stopEnabled
            visible: dashboard.stopVisible
            onClicked: dashboard.requestStop()
        }
        Design.ComboBox {
            id: sourceChoice
            objectName: "liveObservationSource"
            property bool initialSelectionPending: true
            visible: !dashboard.history && !dashboard.measurement && !dashboard.backend.remote
            Layout.alignment: Qt.AlignVCenter | Qt.AlignRight
            Layout.preferredWidth: Math.max(200, Math.min(320, statusRow.width * 0.3))
            model: SourceModel {
                id: sourceModel
                list: Sources
                unrollGroups: true
                onCountChanged: Qt.callLater(sourceChoice.selectFirstMeasurement)
            }
            textRole: "title"
            Accessible.name: qsTr("Source to observe")
            // Show the first input source without asking for a
            // click, so the live view is useful as soon as it opens.
            Component.onCompleted: Qt.callLater(sourceChoice.selectFirstMeasurement)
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
            onActivated: function(index: int): void {
                sourceChoice.initialSelectionPending = false;
                dashboard.refreshObservation();
            }
        }
    }
    // Chart and numeric properties dock at the bottom, as in the analysis.
    SplitView {
        id: dashboardSplit
        anchors.top: statusRow.bottom
        anchors.topMargin: 12
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        orientation: Qt.Vertical
        handle: Elements.ResizeHandle {}
        ScrollView {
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
                                text: dashboard.history ? dashboard.archiveAvailable ?
                                    qsTr("Whole-recording levels and recorded maxima. Browse the timeline below.") :
                                    qsTr("Select a completed measurement. History becomes available after its recording has been stopped and verified.") :
                                    dashboard.measurement && dashboard.measurement.state === "recorded" ?
                                    qsTr("This measurement has finished. Its archived levels are in History.") :
                                    qsTr("Shows the current input and recent level changes. Observing does not record.")
                                color: Design.Theme.secondary
                            }
                            Design.Label {
                                Layout.fillWidth: true
                                visible: dashboard.history && dashboard.archiveAvailable
                                text: dashboard.measurement && dashboard.measurement.points.some(function(p: var): bool { return p.postCheckStatus === "missing"; }) ?
                                    qsTr("No post-check yet. Run it in Summary tab before exporting the report.") :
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
                            const prepared = dashboard.measurement ? dashboard.measurement.points.find(function(p) { return p.id === point.id; }) : null;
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
                        visible: !dashboard.history && !dashboard.archiveAvailable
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
                    visible: dashboard.usesReference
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
                        onClicked: { dashboard.remoteCommandMessage = ""; reviewRemoteCommand.openFor(dashboard.measurement); }
                    }
                }
                Design.Label {
                    objectName: "recordingError"
                    Layout.fillWidth: true
                    visible: text.length > 0
                    text: dashboard.observationError || dashboard.workerRecordingError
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
                            visible: !dashboard.history
                            implicitContentWidthPolicy: ComboBox.WidestText
                            implicitWidth: Math.max(140, implicitContentWidth + leftPadding + rightPadding +
                                (contentItem ? contentItem.leftPadding + contentItem.rightPadding : 0))
                            model: [{text: qsTr("5 min"), value: 5}, {text: qsTr("30 min"), value: 30},
                                {text: qsTr("Everything"), value: 0}]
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
                        viewFrom: dashboard.viewFrom
                        viewTo: dashboard.viewTo
                        trackHeight: dashboard.navigatorTrackHeight
                        cursorSeconds: dashboard.cursorSeconds
                        onCursorMoved: function(seconds: real): void { dashboard.navigatorCursor = seconds; }
                        onTrackHeightRequested: function(height: real): void {
                            dashboard.navigatorHeightDraft = height;
                        }
                        onTrackHeightEdited: function(height: real): void {
                            timelineChart.setLayoutOption("historyNavigatorHeight", height);
                            dashboard.navigatorHeightDraft = NaN;
                        }
                        onViewRequested: function(fromSeconds: real, toSeconds: real): void {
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
                    sourceList: dashboard.backend.timelineSourceList
                    fixedSourceId: String(dashboard.backend.timelineSourceId).replace(/[{}]/g, "")
                    liveSourceId: dashboard.liveSourceId
                    measurementsMode: true
                    history: dashboard.history
                    rules: dashboard.tileRules
                    rangeStart: dashboard.rangeStart
                    rangeEnd: dashboard.rangeEnd
                    cursorSeconds: dashboard.history ? dashboard.cursorSeconds : NaN
                    onCursorHovered: function(seconds: real): void { dashboard.chartCursor = seconds; }
                    viewStart: dashboard.history ? dashboard.shownFrom : NaN
                    viewEnd: dashboard.history ? dashboard.shownTo : NaN
                    onViewportEdited: function(fromSeconds: real, toSeconds: real): void {
                        dashboard.viewFrom = Math.max(0, fromSeconds);
                        dashboard.viewTo = Math.min(dashboard.timelineEnd, toSeconds);
                    }
                    locationCorrection: dashboard.appliedLocationCorrection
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
                Design.Label {
                    Layout.fillWidth: true
                    font.pixelSize: Design.Theme.fontSizeBody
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
                        const correction = applied && applied.enabled === true && applied.method === "transfer" ?
                            qsTr("Location correction %1 → %2").arg(applied.measurementLocation || "")
                                .arg(applied.referenceLocation || "") :
                            qsTr("No location correction");
                        return [correction,
                            prepared.preCheckStatus === "missing" ? qsTr("Pre-check missing") : qsTr("Pre-check documented"),
                            prepared.postCheckStatus === "missing" ? qsTr("Post-check missing") : qsTr("Post-check documented")].join(" · ");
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
                        visible: !dashboard.backend.remote && !!dashboard.measurement && dashboard.backend.workerState !== "ready"
                        onClicked: dashboard.backend.connectWorker()
                    }
                    Design.Button {
                        id: retryVerification
                        objectName: "importRecordedMeasurement"
                        text: qsTr("Retry Verification")
                        highlighted: true
                        visible: !!dashboard.measurement && dashboard.measurement.state === "recording-requested" && !!dashboard.recording && (dashboard.recording.state === "stopped" || dashboard.recording.state === "incomplete" || dashboard.recording.state === "interrupted")
                        enabled: !dashboard.backend.remote || (dashboard.backend.controlEnabled && !dashboard.pendingRequestId)
                        onClicked: {
                            if (!dashboard.backend.remote) {
                                dashboard.verificationRequested();
                            } else {
                                dashboard.backend.importRecordedMeasurement(dashboard.measurement.id, "");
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
                        visible: !!dashboard.measurement && dashboard.measurement.state === "recorded"
                        onClicked: report.openReport(dashboard.measurement.id, true)
                    }
                }
            }
        }
        Elements.PropertiesBar {
            id: measurementProperties
            objectName: "measurementChartProperties"
            placeholderText: qsTr("Click a chart or tile to change its properties")
            visible: dashboard.showMeasurements
            property bool persistenceReady: false
            Component.onCompleted: {
                collapsed = String(ApplicationSettings.value("layout/measurements/propertiesCollapsed", false)) === "true";
                persistenceReady = true;
            }
            onCollapsedChanged: {
                if (persistenceReady)
                    ApplicationSettings.setValue("layout/measurements/propertiesCollapsed", collapsed);
            }
            // Small windows keep most of the height for the charts.
            SplitView.minimumHeight: collapsed ? collapsedHeight : Math.min(140, dashboardSplit.height * 0.25)
            SplitView.preferredHeight: Math.min(180, dashboardSplit.height * 0.3)
            SplitView.maximumHeight: collapsed ? collapsedHeight : Math.max(180, dashboardSplit.height * 0.55)
        }
    }
    Design.ConfirmationDialog {
        id: stop
        objectName: "dashboardStopConfirmation"
        property string targetMeasurementId: ""
        property string targetName: ""
        property bool targetRemote: false
        property QtObject targetHost: null
        readonly property var targetCommand: targetRemote ?
            (dashboard.backend.recordingCommands || {})[targetMeasurementId] || ({}) : ({})
        function openFor(measurement: var): void {
            stop.targetMeasurementId = measurement.id;
            stop.targetName = measurement.displayName || measurement.name || "";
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
            if (!dashboard.measurement || dashboard.measurement.id !== targetMeasurementId ||
                dashboard.backend.remote !== targetRemote || dashboard.backend.remoteHost !== targetHost) {
                dashboard.remoteCommandMessage = qsTr("The selected measurement changed; no request was sent.");
                return;
            }
            dashboard.nowSeconds = Math.floor(Date.now() / 1000);
            const remoteAge = targetRemote ? dashboard.backend.recordingAgeMs(targetMeasurementId) : -1;
            if (targetRemote && (!dashboard.current || remoteAge < 0 || remoteAge >= 5000 ||
                                 !dashboard.backend.controlEnabled ||
                                 targetCommand.busy === true ||
                                 ["measurement-start", "measurement-stop"].includes(dashboard.recording.pendingCommand))) {
                dashboard.remoteCommandMessage = qsTr("The remote recording status changed; review it before retrying.");
                return;
            }
            dashboard.backend.stopRecording(targetMeasurementId);
            dashboard.pendingRequestId = dashboard.backend.lastRequestId;
            dashboard.remoteCommandMessage = "";
        }
    }
    Design.ConfirmationDialog {
        id: reviewRemoteCommand
        objectName: "remoteRetryConfirmation"
        property string targetMeasurementId: ""
        function openFor(measurement) {
            targetMeasurementId = measurement.id;
            open();
        }
        title: qsTr("Review remote recording status")
        confirmText: qsTr("Allow retry")
        message: qsTr("The previous request may have reached the host. Check the recording status, including on the host if needed, before allowing another request. This does not start or stop recording.")
        onAccepted: {
            if (!dashboard.backend.remote || !dashboard.measurement ||
                dashboard.measurement.id !== targetMeasurementId ||
                !dashboard.backend.acknowledgeUnknownRecordingCommand(targetMeasurementId))
                dashboard.remoteCommandMessage = qsTr("An updated remote worker status is required before retrying.");
            else
                dashboard.remoteCommandMessage = "";
        }
    }
    ExportSheet { id: report; backend: dashboard.backend }
}
