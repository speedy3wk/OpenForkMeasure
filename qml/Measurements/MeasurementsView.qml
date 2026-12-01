pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Elements as Elements
import OpenForkMeasure.Charts as Charts
import OpenForkMeasure
import OpenForkMeasure as Core

Design.Pane {
    enum Page {
        Overview,
        Live,
        Setup,
        History,
        Events,
        Summary,
        Recording
    }

    id: measurementsView
    objectName: "measurementsView"
    padding: 0
    property string selectedJobId: ""
    property string selectedMeasurementId: ""
    property string selectedPointId: ""
    property int page: MeasurementsView.Overview
    // The measurement tab last shown. Leaving the measurement pages returns to Summary.
    property int measurementPage: MeasurementsView.Summary
    property bool measurementPageSet: false
    onPageChanged: {
        // A failed action's error belongs to the page where it happened. Context warnings stay until dismissed.
        MeasurementWorkspace.clearError();
        if (page === MeasurementsView.Summary || page === MeasurementsView.Live ||
            page === MeasurementsView.Events || page === MeasurementsView.History) {
            measurementPage = page;
            measurementPageSet = true;
        } else if (page === MeasurementsView.Overview || page === MeasurementsView.Setup) {
            measurementPage = MeasurementsView.Summary;
        }
    }
    property int sidebarWidth: 230
    property bool sidebarCollapsed: false
    readonly property int collapsedSidebarWidth: 16
    // sidebarWidth keeps the expanded width while collapsed.
    onSidebarCollapsedChanged: if (!sidebarCollapsed) sidebar.SplitView.preferredWidth = sidebarWidth
    FontMetrics {
        id: navigationMetrics
        font: measurementsView.font
    }
    readonly property bool compactNavigation: width < Math.max(700, navigationMetrics.height * 40)
    property string deletionId: ""
    property string deletionName: ""
    property int nowSeconds: Math.floor(Date.now() / 1000)
    readonly property string observerId: "measurements-view-" + Date.now() + "-" + Math.random()
    property var observedIds: []
    VerificationTracker { id: verificationTracker; objectName: "verificationTracker" }
    property string contextWarning: ""
    property var remoteHostContext: null
    property string remoteMeasurementId: ""
    property var selectedRemoteHost: null
    property string selectedRemoteMeasurementId: ""
    property string selectedRemoteJobId: ""
    property bool remotePreparationContext: false
    property bool remoteInitialPagePending: false
    readonly property string currentRemoteMeasurementId: remoteMeasurementId || selectedRemoteMeasurementId
    readonly property bool remoteContext: !!currentRemoteMeasurementId || remotePreparationContext
    readonly property bool hasRemoteBackend: Boolean(remoteBackend && remoteBackend.serverId)
    readonly property int remoteConnectionState: remoteBackend ?
        remoteBackend.connectionState : Core.ConnectionState.Unknown
    readonly property bool hasContextJob: contextJob !== null
    readonly property bool hasSelectedMeasurement: selectedMeasurement !== null
    readonly property bool localOverviewEmpty: !remoteContext &&
        remoteMeasurementId.length === 0 && localJobMeasurements.length === 0
    readonly property var remoteBackend: remoteMeasurementId ? remoteHostContext : remoteContext ? selectedRemoteHost :
        RemoteClient.selectedHost
    // The host this pane's content is showing. Unlike remoteBackend, which also
    // feeds the remote sidebar, this is null while the pane shows local data.
    readonly property var contextHost: remoteMeasurementId ? remoteHostContext :
        remoteContext ? selectedRemoteHost : null
    readonly property var remoteSnapshot: remoteBackend ? remoteBackend.workspaceSnapshot : ({})
    readonly property var remoteSelectedMeasurement: {
        const list = remoteSnapshot.measurements || [];
        for (let i = 0; i < list.length; ++i) {
            if (list[i].id === measurementsView.currentRemoteMeasurementId)
                return list[i];
        }
        return null;
    }
    readonly property var remoteSidebarEntries: {
        const hosts = remoteMeasurementId ? (remoteHostContext ? [remoteHostContext] : []) :
            RemoteClient.hosts;
        const entries = [];
        for (let hostIndex = 0; hostIndex < hosts.length; ++hostIndex) {
            const host = hosts[hostIndex];
            const measurements = host.workspaceSnapshot.measurements || [];
            for (let i = 0; i < measurements.length; ++i) {
                const measurement = measurements[i];
                if (!remoteMeasurementId || measurement.id === remoteMeasurementId)
                    entries.push({host: host, measurement: measurement});
            }
        }
        return entries;
    }
    readonly property var overviewRemoteEntries: {
        if (!remoteContext)
            return compactNavigation ? remoteSidebarEntries : [];
        const entries = [];
        const measurements = remoteSnapshot.measurements || [];
        for (let i = 0; i < measurements.length; ++i) {
            const measurement = measurements[i];
            if (remoteMeasurementId ? measurement.id === remoteMeasurementId :
                    measurement.jobId === selectedRemoteJobId)
                entries.push({host: remoteBackend, measurement: measurement});
        }
        return entries;
    }
    readonly property string visibleError: {
        return verificationTracker.revision < 0 ? "" : remoteMeasurementId ? "" : verificationTracker.errorFor(selectedMeasurementId) ||
            (verificationTracker.containsError(MeasurementWorkspace.lastError) ? "" : MeasurementWorkspace.lastError);
    }
    readonly property string notice: contextWarning || visibleError
    // A failed verification stays until it is retried; every other notice can be dismissed.
    readonly property bool noticeDismissible: contextWarning.length > 0 ||
        (visibleError.length > 0 && visibleError === MeasurementWorkspace.lastError)
    readonly property var selectedJob: {
        const jobs = MeasurementWorkspace.jobs;
        for (let i = 0; i < jobs.length; ++i) {
            if (jobs[i].id === selectedJobId)
                return jobs[i];
        }
        return null;
    }
    readonly property Measurement selectedMeasurement: {
        const list = localProxy.measurements;
        for (let i = 0; i < list.length; ++i) {
            if (list[i].id === selectedMeasurementId)
                return list[i];
        }
        return null;
    }
    RecordingTimes { id: recordingTimes }
    readonly property var shownMeasurement: currentRemoteMeasurementId ? remoteSelectedMeasurement : selectedMeasurement
    // The points of the shown measurement with the status the assessment gives each.
    readonly property var pointChoices: {
        const points = shownMeasurement ? shownMeasurement.points || [] : [];
        // The dashboard loses its backend while the view is torn down; nothing is assessed then.
        const assessed = dashboard.backend ? dashboard.assessment.points || [] : [];
        return points.map(function(point: var): var {
            const result = assessed.find(function(entry: var): bool { return entry.id === point.id; });
            const status = result ? String(result.status || "") : "";
            return {id: point.id, name: point.snapshot.name, statusText: measurementsView.assessmentLabel(status),
                    color: measurementsView.assessmentColor(status)};
        });
    }
    // Live without a measurement observes the selected source and records nothing.
    readonly property bool dashboardShown: page === MeasurementsView.Live ||
        page === MeasurementsView.History
    readonly property bool liveObservation: page === MeasurementsView.Live &&
        !selectedMeasurement && !currentRemoteMeasurementId
    readonly property list<Core.job> contextJobs: remoteContext ? workspaceProxy.jobs : MeasurementWorkspace.jobs
    readonly property string contextJobId: remoteContext ? selectedRemoteJobId : selectedJobId
    readonly property var contextJob: contextJobs.find(function(entry: Core.job): bool { return entry.id === contextJobId; }) || null
    readonly property var localJobMeasurements: {
        const result = [];
        const list = localProxy.measurements;
        for (let i = 0; i < list.length; ++i) {
            if (list[i].jobId === measurementsView.selectedJobId)
                result.push(list[i]);
        }
        return result;
    }
    // One preparation per window and job; other windows or remote clients may prepare in parallel.
    property string activePreparationId: ""
    property var activeRemotePreparationHost: null
    property string activeRemotePreparationId: ""
    readonly property Measurement localPreparation: {
        for (let i = 0; i < localJobMeasurements.length; ++i) {
            const m = localJobMeasurements[i];
            if (m.id === measurementsView.activePreparationId &&
                m.state === Core.MeasurementState.Preparing)
                return m;
        }
        return null;
    }
    readonly property bool localPreparing: !!localPreparation
    onSelectedMeasurementIdChanged: rememberPreparation()
    readonly property bool layoutResettable: dashboardShown && dashboard.layoutAvailable
    function requestLayoutReset(): void {
        if (measurementsView.layoutResettable)
            jobLayoutSelector.requestReset();
    }

    function rememberPreparation() {
        const list = localProxy.measurements;
        for (let i = 0; i < list.length; ++i) {
            const measurement = list[i];
            if (measurement.id === measurementsView.selectedMeasurementId &&
                measurement.state === Core.MeasurementState.Preparing) {
                activePreparationId = measurement.id;
                return;
            }
        }
    }
    readonly property bool deletable: {
        if (!selectedMeasurement)
            return false;
        if (selectedMeasurement.state !== Core.MeasurementState.RecordingRequested)
            return true;
        const data = localProxy.recordings.forMeasurement(selectedMeasurementId);
        return localProxy.workerState === Core.ConnectionState.Ready && !!data && data.fresh === true &&
            StateHelpers.recordingEnded(data.state);
    }
    signal newMeasurementsWindowRequested(string jobId, string measurementId)
    readonly property var recordingMeasurement: currentRemoteMeasurementId ? remoteSelectedMeasurement : selectedMeasurement
    readonly property bool recordingActionAvailable: dashboard.stopAvailable ||
                                                     (!!recordingMeasurement &&
                                                      recordingMeasurement.state === Core.MeasurementState.Preparing)
    readonly property string recordingActionText: dashboard.stopAvailable ? qsTr("Stop Recording…") : qsTr("Set Up Recording…")
    // Starting and stopping always go through the confirmation sheets used by the buttons.
    function triggerRecordingAction() {
        if (dashboard.stopAvailable) {
            dashboard.requestStop();
        } else if (recordingMeasurement &&
                   recordingMeasurement.state === Core.MeasurementState.Preparing) {
            page = MeasurementsView.Summary;
            preparation.setUpRecording(recordingMeasurement);
        }
    }
    signal newRemoteMeasurementsWindowRequested(var host, string measurementId)
    Loader {
        id: remoteReportLoader
        active: false
        sourceComponent: ExportSheet {
            objectName: "remoteMeasurementReportDialog"
            // A card can target a host other than this pane's context, so the
            // report gets its own proxy bound to that host.
            backend: WorkspaceProxy { localWorkspace: MeasurementWorkspace; localWorker: MeasurementWorker }
            onClosed: Qt.callLater(function() { remoteReportLoader.active = false; })
        }
    }
    Timer {
        interval: 1000
        repeat: true
        running: measurementsView.visible
        onTriggered: measurementsView.nowSeconds = Math.floor(Date.now() / 1000)
    }
    onVisibleChanged: if (visible) nowSeconds = Math.floor(Date.now() / 1000)
    function recordingFresh(recording, host: var, measurementId = "") {
        if (!recording || recording.valid === false || recording.fresh !== true || !recording.lastUpdateUtc)
            return false;
        if (host) {
            const age = host.recordingStatusAgeMs(measurementId);
            return nowSeconds > 0 && age >= 0 && age < 5000;
        }
        return nowSeconds - Math.floor(new Date(recording.lastUpdateUtc).getTime() / 1000) < 5;
    }

    function selectFirstJob() {
        const jobs = MeasurementWorkspace.jobs;
        for (let i = 0; i < jobs.length; ++i) {
            if (jobs[i].id === selectedJobId)
                return;
        }
        for (let i = 0; i < jobs.length; ++i) {
            if (jobs[i].state === Core.JobState.Draft) {
                selectedJobId = jobs[i].id;
                return;
            }
        }
        selectedJobId = jobs.length ? jobs[0].id : "";
    }
    function selectFirstPoint() {
        const measurement = currentRemoteMeasurementId ? remoteSelectedMeasurement : selectedMeasurement;
        const points = measurement ? measurement.points || [] : [];
        if (!points.some(function(point) { return point.id === measurementsView.selectedPointId; }))
            selectedPointId = points.length ? points[0].id : "";
    }
    function selectJob(id) {
        if (remoteContext) {
            selectedRemoteJobId = id;
            selectedRemoteMeasurementId = "";
            remotePreparationContext = true;
        } else {
            selectedJobId = id;
            selectedMeasurementId = "";
        }
        page = MeasurementsView.Overview;
    }
    function observeLive(): void {
        selectMeasurement("");
        page = MeasurementsView.Live;
    }
    // Opens a measurement tab and remembers it as the user's choice.
    function showPage(value: int): void {
        measurementPage = value;
        measurementPageSet = true;
        page = value;
    }
    // The tab a measurement opens on: the one the user last chose, as long as that
    // tab has content for this measurement; otherwise the tab its state starts on.
    function pageForMeasurement(measurement: Measurement): int {
        if (!measurement || measurement.state === Core.MeasurementState.Preparing)
            return MeasurementsView.Summary;
        const recorded = measurement.state === Core.MeasurementState.Recorded;
        if (!measurementPageSet)
            return recorded ? MeasurementsView.History : MeasurementsView.Live;
        if (recorded && measurementPage === MeasurementsView.Live)
            return MeasurementsView.History;
        if (!recorded && measurementPage === MeasurementsView.History)
            return MeasurementsView.Live;
        return measurementPage;
    }
    function selectMeasurement(id) {
        selectedRemoteMeasurementId = "";
        selectedRemoteHost = null;
        remotePreparationContext = false;
        selectedMeasurementId = id;
        let measurement = null;
        const list = localProxy.measurements;
        for (let i = 0; i < list.length; ++i) {
            if (list[i].id === id) {
                measurement = list[i];
                break;
            }
        }
        if (measurement) {
            selectedJobId = measurement.jobId;
            page = pageForMeasurement(measurement);
        }
    }
    function selectRemoteMeasurement(host, id) {
        if (!host || (remoteMeasurementId && (host !== remoteHostContext || id !== remoteMeasurementId)))
            return;
        selectedRemoteHost = host;
        selectedRemoteMeasurementId = id;
        remotePreparationContext = true;
        selectedMeasurementId = "";
        let measurement = null;
        const measurements = host.workspaceSnapshot.measurements || [];
        for (let i = 0; i < measurements.length; ++i) {
            if (measurements[i].id === id) {
                measurement = measurements[i];
                break;
            }
        }
        selectedRemoteJobId = measurement ? measurement.jobId : "";
        if (!measurement || measurement.state === Core.MeasurementState.Preparing) {
            activeRemotePreparationHost = host;
            activeRemotePreparationId = id;
        }
        page = pageForMeasurement(measurement);
    }
    function initializeRemotePage() {
        if (remoteMeasurementId && remoteInitialPagePending && remoteSelectedMeasurement) {
            page = pageForMeasurement(remoteSelectedMeasurement);
            remoteInitialPagePending = false;
        }
    }
    function updateSubscriptions(): void {
        const ids = [];
        if (!measurementsView.remoteMeasurementId) {
            const list = localProxy.measurements;
            for (let i = 0; i < list.length; ++i) {
                if (list[i].state === Core.MeasurementState.RecordingRequested)
                    ids.push(list[i].id);
            }
        }
        for (const id of measurementsView.observedIds)
            if (ids.indexOf(id) < 0)
                localProxy.releaseRecording(id, measurementsView.observerId);
        for (const id of ids)
            if (measurementsView.observedIds.indexOf(id) < 0)
                localProxy.observeRecording(id, measurementsView.observerId);
        measurementsView.observedIds = ids;
    }
    function verifyCompleted(): void {
        if (measurementsView.remoteMeasurementId || localProxy.workerState !== Core.ConnectionState.Ready)
            return;
        const list = localProxy.measurements;
        for (let i = 0; i < list.length; ++i) {
            const measurement = list[i];
            if (measurement.state !== Core.MeasurementState.RecordingRequested)
                continue;
            const recording = localProxy.recordings.forMeasurement(measurement.id);
            if (!recording.valid || recording.fresh !== true ||
                !StateHelpers.recordingReviewable(recording.state) || !recording.directory)
                continue;
            if (verificationTracker.attemptFor(measurement.id) === recording.directory)
                continue;
            verificationTracker.setAttempt(measurement.id, recording.directory);
            // The archive is read off the UI thread; the result arrives in onRecordingImportFinished.
            if (!MeasurementWorkspace.importRecordedMeasurementAsync(measurement.id, recording.directory)) {
                verificationTracker.setError(measurement.id, MeasurementWorkspace.lastError);
            }
        }
    }
    function finishVerification(measurementId: string, ok: bool, error: string): void {
        if (ok) {
            verificationTracker.clearError(measurementId);
            if (measurementsView.selectedMeasurementId === measurementId &&
                measurementsView.page === MeasurementsView.Live)
                measurementsView.showPage(MeasurementsView.History);
        } else {
            verificationTracker.setError(measurementId, error);
        }
    }
    function retryVerification(id) {
        verificationTracker.clearAttempt(id);
        verifyCompleted();
    }
    function beginPreparation() {
        selectedRemoteMeasurementId = "";
        selectedRemoteHost = null;
        remotePreparationContext = false;
        selectFirstJob();
        if (selectedJob && selectedJob.state !== Core.JobState.Draft) {
            let draft = null;
            const jobs = MeasurementWorkspace.jobs;
            for (let i = 0; i < jobs.length; ++i) {
                if (jobs[i].state === Core.JobState.Draft) {
                    draft = jobs[i];
                    break;
                }
            }
            selectedJobId = draft ? draft.id : "";
        }
        if (localPreparation) {
            selectMeasurement(localPreparation.id);
            return;
        }
        selectedMeasurementId = "";
        page = MeasurementsView.Setup;
        if (!selectedJob)
            preparation.createJob(true);
        else if (!selectedJob.points.length)
            preparation.addPoint(true);
        else
            preparation.prepareNew();
    }
    function beginRemotePreparation() {
        const host = remoteBackend;
        if (!host || host.connectionState !== Core.ConnectionState.Connected || !host.workspaceSnapshot.controlEnabled)
            return;
        const previousJobId = selectedRemoteHost === host ? selectedRemoteJobId : "";
        const jobs = host.workspaceSnapshot.jobs || [];
        let job = null;
        for (let i = 0; i < jobs.length; ++i) {
            if (jobs[i].id === previousJobId && jobs[i].state === Core.JobState.Draft) {
                job = jobs[i];
                break;
            }
        }
        if (!job) {
            for (let i = 0; i < jobs.length; ++i) {
                if (jobs[i].state === Core.JobState.Draft) {
                    job = jobs[i];
                    break;
                }
            }
        }
        let pending = null;
        const measurements = host.workspaceSnapshot.measurements || [];
        if (job && host === activeRemotePreparationHost) {
            for (let i = 0; i < measurements.length; ++i) {
                const measurement = measurements[i];
                if (measurement.id === measurementsView.activeRemotePreparationId &&
                    measurement.jobId === job.id && measurement.state === Core.MeasurementState.Preparing) {
                    pending = measurement;
                    break;
                }
            }
        }
        if (pending) {
            selectRemoteMeasurement(host, pending.id);
            return;
        }
        selectedRemoteHost = host;
        selectedRemoteMeasurementId = "";
        remotePreparationContext = true;
        selectedMeasurementId = "";
        selectedRemoteJobId = job ? job.id : "";
        page = MeasurementsView.Setup;
        Qt.callLater(function() {
            if (measurementsView.remoteBackend !== host || measurementsView.selectedRemoteJobId !== (job ? job.id : ""))
                return;
            if (!job)
                preparation.createJob(true);
            else if (!job.points.length)
                preparation.addPoint(true);
            else
                preparation.prepareNew();
        });
    }
    function shortState(measurement: Measurement): string {
        if (measurement.state === Core.MeasurementState.Preparing)
            return qsTr("Preparing");
        if (measurement.state === Core.MeasurementState.Recorded)
            return qsTr("Recorded");
        if (measurement.state === Core.MeasurementState.Cancelled)
            return qsTr("Cancelled");
        const recording = localProxy.recordings.forMeasurement(measurement.id);
        if (!recording.valid)
            return qsTr("Starting");
        switch (recording.state) {
        case Core.RecordingState.Recording: return qsTr("Recording");
        case Core.RecordingState.Stopped:
        case Core.RecordingState.Incomplete:
        case Core.RecordingState.Interrupted: return qsTr("Verifying");
        case Core.RecordingState.Failed: return qsTr("Failed");
        default: return qsTr("Starting");
        }
    }
    function measurementStateLabel(state: int): string {
        switch (state) {
        case Core.MeasurementState.Preparing: return qsTr("Preparing");
        case Core.MeasurementState.RecordingRequested: return qsTr("Awaiting capture confirmation");
        case Core.MeasurementState.Recorded: return qsTr("Recorded");
        case Core.MeasurementState.Cancelled: return qsTr("Cancelled");
        default: return qsTr("Unknown");
        }
    }
    function recordingStateLabel(recording: Core.recording): string {
        switch (recording.state) {
        case Core.RecordingState.Starting: return qsTr("Starting");
        case Core.RecordingState.Recording: return qsTr("Recording");
        case Core.RecordingState.Stopping: return qsTr("Stopping");
        case Core.RecordingState.Stopped: return qsTr("Stopped");
        case Core.RecordingState.Incomplete: return qsTr("Incomplete");
        case Core.RecordingState.Failed: return qsTr("Recording failed");
        case Core.RecordingState.Interrupted: return qsTr("Interrupted");
        case Core.RecordingState.PersistenceError: return qsTr("Recording archive error");
        default: return qsTr("Awaiting capture confirmation");
        }
    }
    function assessmentLabel(status: string): string {
        switch (status) {
        case "under-limit": return qsTr("Below limits");
        case "warning": return qsTr("Warning level");
        case "over-limit": return qsTr("Limit exceeded");
        case "not-assessable": return qsTr("Not assessable");
        default: return "";
        }
    }
    function assessmentColor(status: string): color {
        switch (status) {
        case "under-limit": return Design.Theme.positive;
        case "warning": return Design.Theme.warning;
        case "over-limit": return Design.Theme.danger;
        default: return Design.Theme.secondary;
        }
    }
    function stateColor(measurement: Measurement): color {
        switch (measurement.state) {
        case Core.MeasurementState.Preparing: return Design.Theme.warning;
        case Core.MeasurementState.Recorded: return Design.Theme.positive;
        case Core.MeasurementState.Cancelled: return Design.Theme.secondary;
        default: return Design.Theme.danger;
        }
    }
    onRemoteSelectedMeasurementChanged: {
        if (remoteSelectedMeasurement) {
            selectedRemoteJobId = remoteSelectedMeasurement.jobId;
            initializeRemotePage();
        }
        selectFirstPoint();
    }
    onSelectedMeasurementChanged: selectFirstPoint()
    // A selected measurement always belongs to the selected job.
    onSelectedJobIdChanged: if (selectedMeasurement && selectedMeasurement.jobId !== selectedJobId) selectedMeasurementId = ""
    onSelectedRemoteJobIdChanged: {
        if (!remoteMeasurementId && remoteSelectedMeasurement && remoteSelectedMeasurement.jobId !== selectedRemoteJobId)
            selectedRemoteMeasurementId = "";
    }
    onCurrentRemoteMeasurementIdChanged: selectFirstPoint()
    onRemoteMeasurementIdChanged: {
        updateSubscriptions();
        remoteInitialPagePending = !!remoteMeasurementId;
        if (remoteMeasurementId) {
            page = MeasurementsView.Live;
            initializeRemotePage();
        }
    }
    // Bootstrap persistent workspace state and initial selection once per window.
    Component.onCompleted: {
        if (MeasurementWorkspace.initialize() && !remoteMeasurementId)
            MeasurementWorkspace.ensureDefaultJob();
        selectFirstJob();
        rememberPreparation();
        updateSubscriptions();
        if (selectedMeasurementId)
            selectMeasurement(selectedMeasurementId);
        if (remoteMeasurementId) {
            remoteInitialPagePending = true;
            initializeRemotePage();
        }
    }
    Component.onDestruction: {
        for (const id of observedIds)
            localProxy.releaseRecording(id, observerId);
    }
    Connections {
        target: MeasurementWorkspace
        function onJobsChanged() { measurementsView.selectFirstJob(); }
    }
    Connections {
        target: localProxy
        function onMeasurementsChanged() {
            if (measurementsView.selectedMeasurementId && !measurementsView.selectedMeasurement) {
                measurementsView.selectedMeasurementId = "";
                measurementsView.page = MeasurementsView.Overview;
            }
            Qt.callLater(measurementsView.updateSubscriptions);
            if (measurementsView.page === MeasurementsView.Live &&
                measurementsView.selectedMeasurement &&
                measurementsView.selectedMeasurement.state === Core.MeasurementState.Recorded)
                measurementsView.showPage(MeasurementsView.History);
            Qt.callLater(measurementsView.verifyCompleted);
        }
    }
    Connections {
        target: MeasurementWorkspace
        function onRecordingImportFinished(measurementId: string, ok: bool, error: string): void {
            measurementsView.finishVerification(measurementId, ok, error);
        }
    }
    Connections {
        target: localProxy
        function onRecordingsChanged() { Qt.callLater(measurementsView.verifyCompleted); }
        function onWorkerStateChanged() { Qt.callLater(measurementsView.verifyCompleted); }
    }
    Connections {
        target: workspaceProxy
        function onCommandFinished(requestId: string, operation: string, state: string,
                                   error: string, result: var): void {
            if (StateHelpers.command(state) === Core.CommandState.Unknown && error)
                measurementsView.contextWarning = error;
        }
    }

    Design.SplitView {
        anchors.fill: parent
        orientation: Qt.Horizontal
        handle: Elements.ResizeHandle { vertical: true }
        Item {
            id: sidebar
            objectName: "measurementSidebar"
            visible: !measurementsView.compactNavigation
            SplitView.preferredWidth: measurementsView.sidebarWidth
            SplitView.minimumWidth: measurementsView.sidebarCollapsed ? measurementsView.collapsedSidebarWidth : 170
            SplitView.maximumWidth: measurementsView.sidebarCollapsed ? measurementsView.collapsedSidebarWidth :
                Math.min(440, Math.max(170, measurementsView.width - 360))
            onWidthChanged: if (visible && width > 0 && !measurementsView.sidebarCollapsed) measurementsView.sidebarWidth = Math.round(width)
            Design.Pane {
                anchors.fill: parent
                padding: 12
                background: Rectangle {
                    color: Design.Theme.surface
                    border.color: Design.Theme.border
                }
                ColumnLayout {
                    anchors.fill: parent
                    spacing: 2
                    visible: !measurementsView.sidebarCollapsed
                    Design.Label {
                        objectName: "measurementSidebarTitle"
                        Layout.leftMargin: 10
                        Layout.bottomMargin: 6
                        text: qsTr("Measurements")
                        font.pointSize: Design.Theme.fontSizeHeading
                        font.weight: Font.DemiBold
                    }
                    Design.SidebarRow {
                        objectName: "measurementOverview"
                        Layout.fillWidth: true
                        title: qsTr("Overview")
                        selected: measurementsView.page === MeasurementsView.Overview
                        onClicked: measurementsView.page = MeasurementsView.Overview
                    }
                    Design.SidebarRow {
                        objectName: "measurementSetup"
                        Layout.fillWidth: true
                        visible: !measurementsView.remoteMeasurementId
                        title: qsTr("Setup")
                        detail: measurementsView.contextJob ? (measurementsView.contextJob.points || []).length === 1 ? qsTr("1 point") :
                            qsTr("%1 points").arg((measurementsView.contextJob.points || []).length) : ""
                        selected: measurementsView.page === MeasurementsView.Setup
                        onClicked: measurementsView.page = MeasurementsView.Setup
                    }
                    Design.SidebarRow {
                        objectName: "measurementLiveObservation"
                        Layout.fillWidth: true
                        visible: !measurementsView.remoteMeasurementId
                        title: qsTr("Live Observation")
                        selected: measurementsView.liveObservation
                        onClicked: measurementsView.observeLive()
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.topMargin: 14
                        Layout.leftMargin: 10
                        visible: !measurementsView.remoteMeasurementId
                        Design.SectionHeader { text: qsTr("Measurements") }
                        Design.ToolButton {
                            id: newLocalMeasurement
                            objectName: "newLocalMeasurement"
                            text: "+"
                            font.pointSize: Design.Theme.fontSizeTitle
                            topPadding: 0
                            bottomPadding: 0
                            enabled: MeasurementWorkspace.ready && !measurementsView.localPreparing
                            Accessible.name: qsTr("New measurement")
                            Design.ToolTip.visible: hovered
                            Design.ToolTip.delay: 400
                            Design.ToolTip.text: measurementsView.localPreparing ?
                                qsTr("Finish or cancel the measurement in preparation first, or open a new window to prepare another in parallel.") :
                                qsTr("New measurement")
                            onClicked: measurementsView.beginPreparation()
                        }
                    }
                    ListView {
                        id: measurementList
                        Layout.fillWidth: true
                        Layout.fillHeight: count > 0
                        Layout.preferredHeight: contentHeight
                        visible: count > 0
                        model: measurementsView.remoteMeasurementId ? [] : measurementsView.localJobMeasurements
                        spacing: 1
                        clip: true
                        ScrollBar.vertical: ScrollBar {}
                        delegate: Design.SidebarRow {
                            required property var modelData
                            width: measurementList.width
                            title: modelData.displayName || modelData.name
                            detail: measurementsView.shortState(modelData)
                            dotColor: measurementsView.stateColor(modelData)
                            selected: modelData.id === measurementsView.selectedMeasurementId &&
                                measurementsView.page !== MeasurementsView.Overview &&
                                measurementsView.page !== MeasurementsView.Setup
                            onClicked: measurementsView.selectMeasurement(modelData.id)
                        }
                    }
                    Design.Label {
                        Layout.fillWidth: true
                        Layout.leftMargin: 10
                        visible: !measurementsView.remoteMeasurementId && measurementList.count === 0
                        text: qsTr("None yet")
                        color: Design.Theme.secondary
                        font.pointSize: Design.Theme.fontSizeBody
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.topMargin: 14
                        Layout.leftMargin: 10
                        visible: measurementsView.remoteSidebarEntries.length > 0 || newRemoteMeasurement.visible
                        Design.SectionHeader { text: qsTr("Remote") }
                        Design.ToolButton {
                            id: newRemoteMeasurement
                            objectName: "newRemoteMeasurement"
                            text: "+"
                            font.pointSize: Design.Theme.fontSizeTitle
                            topPadding: 0
                            bottomPadding: 0
                            visible: !measurementsView.remoteMeasurementId && measurementsView.hasRemoteBackend
                            enabled: visible && measurementsView.remoteConnectionState === Core.ConnectionState.Connected &&
                                     measurementsView.remoteSnapshot.controlEnabled === true
                            Accessible.name: qsTr("New measurement on the selected host")
                            Design.ToolTip.visible: hovered
                            Design.ToolTip.delay: 400
                            Design.ToolTip.text: Accessible.name
                            onClicked: measurementsView.beginRemotePreparation()
                        }
                    }
                    ListView {
                        id: remoteMeasurementList
                        objectName: "remoteMeasurementList"
                        visible: measurementsView.remoteSidebarEntries.length > 0
                        Layout.fillWidth: true
                        Layout.fillHeight: visible
                        Layout.preferredHeight: contentHeight
                        spacing: 1
                        clip: true
                        model: measurementsView.remoteSidebarEntries
                        ScrollBar.vertical: ScrollBar {}
                        delegate: Design.SidebarRow {
                            objectName: "remoteSidebarMeasurement"
                            required property var modelData
                            width: remoteMeasurementList.width
                            title: modelData.measurement.displayName || modelData.measurement.name
                            detail: modelData.host.peerHost
                            dotColor: modelData.host.connectionState === Core.ConnectionState.Connected ? measurementsView.stateColor(modelData.measurement) : Design.Theme.secondary
                            selected: modelData.host === measurementsView.remoteBackend &&
                                      modelData.measurement.id === measurementsView.currentRemoteMeasurementId &&
                                        measurementsView.page !== MeasurementsView.Overview
                            onClicked: measurementsView.selectRemoteMeasurement(modelData.host, modelData.measurement.id)
                        }
                    }
                    Item {
                        Layout.fillHeight: true
                        visible: !(measurementList.visible || remoteMeasurementList.visible)
                    }
                    Design.ToolButton {
                        Layout.leftMargin: 4
                        text: qsTr("About methods & limits")
                        font.pointSize: Design.Theme.fontSizeBody
                        onClicked: limits.open()
                    }
                }
            }
            Elements.CollapseToggle {
                objectName: "measurementSidebarCollapseToggle"
                edge: Qt.RightEdge
                collapsed: measurementsView.sidebarCollapsed
                collapsedText: qsTr("Show sidebar")
                expandedText: qsTr("Hide sidebar")
                onClicked: measurementsView.sidebarCollapsed = !measurementsView.sidebarCollapsed
            }
        }
        ColumnLayout {
            SplitView.fillWidth: true
            SplitView.minimumWidth: 320
            spacing: 0
            Rectangle {
                objectName: "measurementJobBar"
                Layout.fillWidth: true
                implicitHeight: jobBar.implicitHeight + 16
                visible: !measurementsView.remoteMeasurementId
                color: Design.Theme.surface
                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 1
                    color: Design.Theme.border
                }
                RowLayout {
                    id: jobBar
                    anchors.fill: parent
                    anchors.leftMargin: 16
                    anchors.rightMargin: 12
                    spacing: 10
                    Design.ToolButton {
                        text: qsTr("‹ Overview")
                        visible: measurementsView.compactNavigation &&
                            measurementsView.page !== MeasurementsView.Overview
                        onClicked: measurementsView.page = MeasurementsView.Overview
                    }
                    Design.Label {
                        text: qsTr("Job")
                        color: Design.Theme.secondary
                        visible: !measurementsView.compactNavigation
                    }
                    Design.ComboBox {
                        objectName: "measurementJobSelector"
                        Layout.preferredWidth: 260
                        Layout.maximumWidth: measurementsView.compactNavigation ? Number.POSITIVE_INFINITY : 260
                        Layout.minimumWidth: 120
                        Layout.fillWidth: true
                        model: measurementsView.contextJobs
                        textRole: "name"
                        currentIndex: measurementsView.contextJobs.findIndex(function(job: var): bool { return job.id === measurementsView.contextJobId; })
                        Accessible.name: qsTr("Select measurement job")
                        onActivated: function(index) { measurementsView.selectJob(measurementsView.contextJobs[index].id); }
                    }
                    Design.ToolButton {
                        id: jobActionsButton
                        objectName: "measurementJobActions"
                        text: "⋯"
                        font.pointSize: Design.Theme.fontSizeTitle
                        Accessible.name: qsTr("Job actions")
                        onPressed: jobMenu.openerPressed()
                        onClicked: jobMenu.toggleFromOpener()
                        Design.Menu {
                            id: jobMenu
                            parent: Overlay.overlay
                            onOpened: {
                                const x = jobActionsButton.mapToItem(Overlay.overlay, 0, 0).x;
                                const y = jobActionsButton.mapToItem(Overlay.overlay, 0, jobActionsButton.height).y;
                                jobMenu.x = Math.min(Math.max(x, 0), Overlay.overlay.width - jobMenu.implicitWidth);
                                jobMenu.y = Math.min(Math.max(y, 0), Overlay.overlay.height - jobMenu.implicitHeight);
                            }
                            Design.MenuItem {
                                objectName: "newMeasurementJob"
                                text: qsTr("New Job…")
                                enabled: preparation.measurementWorkspace.ready
                                onTriggered: {
                                    measurementsView.page = MeasurementsView.Setup;
                                    preparation.createJob(false);
                                }
                            }
                            Design.MenuItem {
                                objectName: "renameMeasurementJob"
                                text: qsTr("Rename Job…")
                                enabled: preparation.measurementWorkspace.ready && !!preparation.selectedJob
                                onTriggered: preparation.renameCurrentJob()
                            }
                            Design.MenuItem {
                                objectName: "measurementJobDetails"
                                text: qsTr("Job Details…")
                                enabled: preparation.jobEditable
                                onTriggered: preparation.editCurrentJobDetails()
                            }
                            Design.MenuSeparator {}
                            Design.MenuItem {
                                text: qsTr("Profile & Limits…")
                                enabled: preparation.jobEditable
                                onTriggered: preparation.editProfile()
                            }
                            Design.MenuItem {
                                objectName: "manageMeasurementProfiles"
                                text: qsTr("Profile Library…")
                                enabled: preparation.measurementWorkspace.ready
                                onTriggered: preparation.openProfileLibrary()
                            }
                            Design.MenuSeparator {}
                            Design.MenuItem {
                                objectName: "archiveMeasurementJob"
                                text: qsTr("Archive Job…")
                                enabled: preparation.jobEditable
                                onTriggered: preparation.archiveCurrentJob()
                            }
                            Design.MenuItem {
                                objectName: "deleteMeasurementJob"
                                text: qsTr("Delete Job…")
                                enabled: !measurementsView.remoteContext && MeasurementWorkspace.ready && !!preparation.selectedJob
                                onTriggered: preparation.deleteCurrentJob()
                            }
                        }
                    }
                    Design.Label {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        Layout.preferredWidth: implicitWidth
                        visible: !measurementsView.compactNavigation
                        text: measurementsView.contextJob ?
                            (measurementsView.contextJob.state === Core.JobState.Draft ? "" : qsTr("Archived · ")) +
                            measurementsView.contextJob.profile.name : ""
                        color: Design.Theme.secondary
                        elide: Text.ElideRight
                    }
                    Item {
                        Layout.fillWidth: true
                        visible: measurementsView.compactNavigation && jobLayoutSelector.visible
                    }
                    Design.Label {
                        text: qsTr("Layout")
                        color: Design.Theme.secondary
                        visible: jobLayoutSelector.visible && !measurementsView.compactNavigation && jobBar.width >= 720
                    }
                    Charts.LayoutSelector {
                        id: jobLayoutSelector
                        objectName: "measurementJobLayout"
                        Layout.fillWidth: true
                        Layout.preferredWidth: 260
                        Layout.maximumWidth: 260
                        Layout.minimumWidth: 140
                        visible: measurementsView.dashboardShown && dashboard.layoutAvailable
                        charts: dashboard.layoutCharts
                        namePrefix: "measurement"
                        description: dashboard.layoutDescription
                    }
                }
            }
            GridLayout {
                id: titleBar
                readonly property bool tabsInline: pageTabs.visible && width >= 700
                Layout.fillWidth: true
                Layout.leftMargin: 20
                Layout.rightMargin: 12
                Layout.topMargin: 14
                Layout.bottomMargin: 8
                columns: tabsInline ? 3 : 2
                columnSpacing: 12
                rowSpacing: 8
                RowLayout {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    Layout.minimumWidth: 0
                    Layout.row: 0
                    Layout.column: 0
                    spacing: 8
                    Design.ToolButton {
                        text: qsTr("‹ Overview")
                        visible: measurementsView.compactNavigation &&
                            measurementsView.remoteMeasurementId.length > 0 &&
                            measurementsView.page !== MeasurementsView.Overview
                        onClicked: measurementsView.page = MeasurementsView.Overview
                    }
                    Design.Label {
                        Layout.minimumWidth: 0
                        text: measurementsView.page === MeasurementsView.Overview ? qsTr("Overview") :
                              measurementsView.page === MeasurementsView.Setup ? qsTr("Setup") :
                              measurementsView.liveObservation ? qsTr("Live Observation") :
                              measurementsView.remoteSelectedMeasurement ?
                                  measurementsView.remoteSelectedMeasurement.displayName || measurementsView.remoteSelectedMeasurement.name :
                              measurementsView.selectedMeasurement ? measurementsView.selectedMeasurement.displayName || measurementsView.selectedMeasurement.name :
                              measurementsView.page === MeasurementsView.Live ? qsTr("Live") : qsTr("Measurement")
                        font.pointSize: Design.Theme.fontSizePageTitle
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }
                    Design.Label {
                        objectName: "measurementProfileName"
                        readonly property var profile:
                            measurementsView.page === MeasurementsView.Overview ||
                            measurementsView.page === MeasurementsView.Setup ? null :
                            (measurementsView.remoteSelectedMeasurement || measurementsView.selectedMeasurement)?.profile ?? null
                        Layout.maximumWidth: Math.max(0, titleBar.width / 3)
                        Layout.alignment: Qt.AlignBaseline
                        visible: profile !== null && profile.name.length > 0
                        text: profile ? profile.name : ""
                        color: Design.Theme.secondary
                        font.pointSize: Design.Theme.fontSizeLabel
                        elide: Text.ElideRight
                    }
                    Item { Layout.fillWidth: true }
                }
                Design.SegmentedControl {
                    id: pageTabs
                    objectName: "measurementPages"
                    Layout.alignment: titleBar.tabsInline ? Qt.AlignHCenter : Qt.AlignLeft
                    Layout.fillWidth: !titleBar.tabsInline
                    Layout.minimumWidth: 0
                    Layout.maximumWidth: implicitWidth
                    Layout.row: titleBar.tabsInline ? 0 : 1
                    Layout.column: titleBar.tabsInline ? 1 : 0
                    Layout.columnSpan: titleBar.tabsInline ? 1 : 2
                    visible: measurementsView.page !== MeasurementsView.Overview &&
                        measurementsView.page !== MeasurementsView.Setup &&
                        !measurementsView.liveObservation
                    objectNamePrefix: "measurementPage_"
                    model: [{value: MeasurementsView.Summary, name: "summary", text: qsTr("Summary")},
                            {value: MeasurementsView.Live, name: "live", text: qsTr("Live")},
                            {value: MeasurementsView.Events, name: "events", text: qsTr("Events")},
                            {value: MeasurementsView.History, name: "history", text: qsTr("History")}]
                    currentValue: measurementsView.page
                    onActivated: function(value: int): void { measurementsView.showPage(value); }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    Layout.alignment: Qt.AlignRight
                    Layout.row: 0
                    Layout.column: titleBar.tabsInline ? 2 : 1
                    spacing: 8
                    Item { Layout.fillWidth: true }
                    PointChoice {
                        objectName: "measurementPointChoice"
                        Layout.minimumWidth: 120
                        Layout.maximumWidth: 280
                        visible: (measurementsView.page === MeasurementsView.Live ||
                                  measurementsView.page === MeasurementsView.Events ||
                                  measurementsView.page === MeasurementsView.History) &&
                                 !measurementsView.liveObservation && measurementsView.pointChoices.length > 1
                        points: measurementsView.pointChoices
                        selectedId: measurementsView.selectedPointId
                        onChosen: function(id: string): void { measurementsView.selectedPointId = id; }
                    }
                    Design.ToolButton {
                        objectName: "stopEventAudioGlobal"
                        text: qsTr("Stop Audio")
                        visible: eventReview.playerBusy
                        onClicked: EventAudioPlayer.stop()
                    }
                    Design.ToolButton {
                        id: measurementActionsButton
                        objectName: "measurementActions"
                        text: "⋯"
                        font.pointSize: Design.Theme.fontSizeTitle
                        visible: measurementsView.hasSelectedMeasurement &&
                            measurementsView.page !== MeasurementsView.Overview &&
                            measurementsView.page !== MeasurementsView.Setup
                        Accessible.name: qsTr("Measurement actions")
                        onPressed: measurementMenu.openerPressed()
                        onClicked: measurementMenu.toggleFromOpener()
                        Design.Menu {
                            id: measurementMenu
                            parent: Overlay.overlay
                            onOpened: {
                                const x = measurementActionsButton.mapToItem(Overlay.overlay, 0, 0).x;
                                const y = measurementActionsButton.mapToItem(Overlay.overlay, 0, measurementActionsButton.height).y;
                                measurementMenu.x = Math.min(Math.max(x, 0), Overlay.overlay.width - measurementMenu.implicitWidth);
                                measurementMenu.y = Math.min(Math.max(y, 0), Overlay.overlay.height - measurementMenu.implicitHeight);
                            }
                            Design.MenuItem {
                                objectName: "renameMeasurement"
                                text: qsTr("Rename…")
                                onTriggered: {
                                    nameField.text = measurementsView.selectedMeasurement.displayName || measurementsView.selectedMeasurement.name;
                                    rename.open();
                                }
                            }
                            Design.MenuItem {
                                objectName: "newMeasurementsWindow"
                                text: qsTr("Open in New Window")
                                onTriggered: measurementsView.newMeasurementsWindowRequested(measurementsView.selectedJobId, measurementsView.selectedMeasurementId)
                            }
                            Design.MenuSeparator {}
                            Design.MenuItem {
                                objectName: "deleteMeasurement"
                                text: qsTr("Delete Measurement…")
                                enabled: measurementsView.deletable
                                onTriggered: measurementsView.confirmDeletion()
                            }
                        }
                    }
                }
            }
            // One notice for the last failed action: the context warning, else the workspace error.
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 20
                Layout.rightMargin: 20
                Layout.bottomMargin: 6
                visible: measurementsView.notice.length > 0
                Design.Label {
                    objectName: "measurementContextWarning"
                    Layout.fillWidth: true
                    text: measurementsView.notice
                    color: Design.Theme.danger
                    wrapMode: Text.WordWrap
                    Accessible.role: Accessible.AlertMessage
                }
                Design.Button {
                    objectName: "dismissMeasurementContextWarning"
                    text: qsTr("Dismiss")
                    visible: measurementsView.noticeDismissible
                    onClicked: {
                        measurementsView.contextWarning = "";
                        MeasurementWorkspace.clearError();
                    }
                }
            }
            Design.Label {
                Layout.fillWidth: true
                Layout.leftMargin: 20
                Layout.bottomMargin: 6
                visible: EventAudioPlayer.state === Core.EventAudioPlayerState.Error &&
                         measurementsView.page !== MeasurementsView.Events
                text: EventAudioPlayer.lastError
                color: Design.Theme.danger
                wrapMode: Text.WordWrap
                Accessible.role: Accessible.AlertMessage
            }
            Design.Label {
                objectName: "remoteContextStatus"
                Layout.fillWidth: true
                Layout.leftMargin: 20
                Layout.bottomMargin: 6
                visible: measurementsView.remoteContext && measurementsView.hasRemoteBackend
                text: measurementsView.remoteBackend ? qsTr("%1 · %2 · %3")
                    .arg(measurementsView.remoteBackend.peerHost)
                    .arg(measurementsView.remoteBackend.connectionState === Core.ConnectionState.Connected ?
                         (measurementsView.remoteSnapshot.controlEnabled ? qsTr("control granted") : qsTr("read-only")) :
                         measurementsView.remoteBackend.connectionStateName)
                    .arg(measurementsView.remoteSnapshot.lastUpdateUtc ?
                         qsTr("updated %1").arg(new Date(measurementsView.remoteSnapshot.lastUpdateUtc).toLocaleTimeString(Qt.locale(), Locale.ShortFormat)) :
                         qsTr("no data yet")) : ""
                color: Design.Theme.secondary
                font.pointSize: Design.Theme.fontSizeBody
                elide: Text.ElideRight
            }
            StackLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.fillHeight: true
                currentIndex: measurementsView.page === MeasurementsView.Overview ? 0 :
                    measurementsView.page === MeasurementsView.Summary ||
                    measurementsView.page === MeasurementsView.Setup ? 1 :
                    measurementsView.page === MeasurementsView.Events ? 3 : 2
                Design.ScrollView {
                    id: overview
                    clip: true
                    contentWidth: availableWidth
                    ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                    ColumnLayout {
                        width: overview.availableWidth
                        spacing: 12
                        Design.Label {
                            objectName: "measurementJobSummary"
                            Layout.fillWidth: true
                            Layout.leftMargin: 20
                            Layout.rightMargin: 20
                            visible: measurementsView.hasContextJob
                            text: measurementsView.contextJob ?
                                qsTr("%1 · %2 · %3")
                                    .arg(measurementsView.contextJob.name)
                                    .arg((measurementsView.contextJob.points || []).length === 1 ?
                                         qsTr("1 measurement point") :
                                         qsTr("%1 measurement points").arg((measurementsView.contextJob.points || []).length))
                                    .arg(measurementsView.contextJob.profile.name) : ""
                            color: Design.Theme.secondary
                            wrapMode: Text.WordWrap
                        }
                        RowLayout {
                            Layout.leftMargin: 20
                            visible: measurementsView.compactNavigation && !measurementsView.remoteMeasurementId
                            spacing: 8
                            Design.Button {
                                objectName: "newLocalMeasurementCompact"
                                text: measurementsView.localPreparing ? qsTr("Continue Preparation") : qsTr("New Measurement")
                                highlighted: true
                                enabled: MeasurementWorkspace.ready
                                onClicked: measurementsView.beginPreparation()
                            }
                            Design.Button {
                                objectName: "newRemoteMeasurementCompact"
                                text: qsTr("New on Remote Host")
                                visible: measurementsView.hasRemoteBackend
                                enabled: visible && measurementsView.remoteConnectionState === Core.ConnectionState.Connected &&
                                         measurementsView.remoteSnapshot.controlEnabled === true
                                onClicked: measurementsView.beginRemotePreparation()
                            }
                            Design.Button {
                                objectName: "liveObservationCompact"
                                text: qsTr("Live Observation")
                                onClicked: measurementsView.observeLive()
                            }
                        }
                        Repeater {
                            model: measurementsView.remoteContext ? [] : measurementsView.localJobMeasurements
                            delegate: Rectangle {
                                id: card
                                objectName: "localMeasurementCard"
                                required property var modelData
                                Layout.fillWidth: true
                                Layout.leftMargin: 20
                                Layout.rightMargin: 20
                                implicitHeight: cardContent.implicitHeight + 28
                                radius: Design.Theme.radiusLarge
                                color: cardHover.hovered ? Design.Theme.hover : Design.Theme.surface
                                border.color: running ? Design.Theme.danger : Design.Theme.border
                                border.width: running ? 2 : 1
                                Accessible.role: Accessible.Button
                                Accessible.name: (modelData.displayName || modelData.name) + ", " + measurementsView.measurementState(modelData)
                                readonly property Core.recording recording: localProxy.recordings.forMeasurement(modelData.id)
                                readonly property var assessment:
                                    modelData.state === Core.MeasurementState.Recorded ? modelData.profileAssessment || ({}) :
                                    recording && modelData.state !== Core.MeasurementState.Preparing &&
                                        modelData.state !== Core.MeasurementState.Cancelled ?
                                        localProxy.assessLiveRecording(modelData.id, measurementsView.recordingFresh(recording)) : ({})
                                // One row per point that the assessment covers: its status and the profile values.
                                readonly property var pointRows: (modelData.points || []).map(function(point: var): var {
                                    const result = (card.assessment.points || []).find(function(entry: var): bool { return entry.id === point.id; });
                                    const location = point.snapshot.chain.audienceLocation || ({});
                                    return {id: point.id, name: point.snapshot.name, assessed: !!result,
                                            color: measurementsView.assessmentColor(result ? String(result.status || "") : ""),
                                            rules: result ? result.rules || [] : [],
                                            correction: (card.modelData.profile || ({})).kind === "occupational" ? ({}) : location};
                                }).filter(function(row: var): bool { return row.assessed; })
                                readonly property bool running:
                                    modelData.state === Core.MeasurementState.RecordingRequested
                                // Running measurements show their points; finished ones fold them away until asked.
                                property bool expandedByUser: false
                                property bool collapsedByUser: false
                                readonly property bool expanded: expandedByUser || (running && !collapsedByUser)
                                readonly property string statusText: pointRows.length ?
                                    measurementsView.assessmentLabel(String(assessment.status || "")) : ""
                                readonly property string timeText:
                                    modelData.state === Core.MeasurementState.Recorded && modelData.recordingEvidence ?
                                    recordingTimes.span(modelData.recordingEvidence.startedUtc, modelData.recordingEvidence.endedUtc) :
                                    running && recording && recording.startedUtc ?
                                    recordingTimes.running(recording.startedUtc, measurementsView.nowSeconds * 1000) : ""
                                HoverHandler { id: cardHover; cursorShape: Qt.PointingHandCursor }
                                TapHandler { onTapped: measurementsView.selectMeasurement(card.modelData.id) }
                                ColumnLayout {
                                    id: cardContent
                                    x: 14
                                    y: 14
                                    width: parent.width - 28
                                    spacing: 6
                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 8
                                        Design.Disclosure {
                                            objectName: "measurementCardDisclosure"
                                            visible: card.pointRows.length > 0
                                            checked: card.expanded
                                            Accessible.name: card.expanded ? qsTr("Hide points") : qsTr("Show points")
                                            onClicked: {
                                                card.expandedByUser = !card.expanded;
                                                card.collapsedByUser = card.expanded;
                                            }
                                        }
                                        Rectangle {
                                            implicitWidth: 8
                                            implicitHeight: 8
                                            radius: Design.Theme.radiusSmall
                                            color: measurementsView.stateColor(card.modelData)
                                        }
                                        Design.Label {
                                            text: card.modelData.displayName || card.modelData.name
                                            font.pointSize: Design.Theme.fontSizeLarge
                                            font.weight: Font.DemiBold
                                            elide: Text.ElideRight
                                            Layout.maximumWidth: card.width * 0.5
                                        }
                                        Design.Label {
                                            objectName: "measurementCardStatus"
                                            visible: card.statusText.length > 0
                                            text: card.statusText
                                            color: measurementsView.assessmentColor(String(card.assessment.status || ""))
                                            elide: Text.ElideRight
                                        }
                                        Item { Layout.fillWidth: true }
                                        Design.Label {
                                            text: measurementsView.measurementState(card.modelData)
                                            color: card.running ? Design.Theme.danger : Design.Theme.secondary
                                            elide: Text.ElideRight
                                            Layout.maximumWidth: card.width * 0.4
                                        }
                                    }
                                    Design.Label {
                                        objectName: "measurementCardTimes"
                                        Layout.fillWidth: true
                                        visible: card.timeText.length > 0
                                        text: card.timeText
                                        color: Design.Theme.secondary
                                        elide: Text.ElideRight
                                    }
                                    Design.Label {
                                        objectName: "recordingVerifying"
                                        Layout.fillWidth: true
                                        visible: MeasurementWorkspace.recordingImports.indexOf(card.modelData.id) >= 0
                                        text: qsTr("Verifying the recording archive… long recordings take a while.")
                                        color: Design.Theme.secondary
                                        wrapMode: Text.WordWrap
                                    }
                                    Design.Label {
                                        Layout.fillWidth: true
                                        visible: {
                                            return verificationTracker.revision >= 0 &&
                                                verificationTracker.errorFor(card.modelData.id).length > 0;
                                        }
                                        text: {
                                            return verificationTracker.revision < 0 ? "" :
                                                verificationTracker.errorFor(card.modelData.id);
                                        }
                                        color: Design.Theme.danger
                                        wrapMode: Text.WordWrap
                                    }
                                    // The card summarises the measurement; the full readouts
                                    // live in the measurement view, which owns the source.
                                    Repeater {
                                        model: card.expanded ? card.pointRows : []
                                        delegate: RowLayout {
                                            id: pointRow
                                            required property var modelData
                                            objectName: "overviewPointRow"
                                            Layout.fillWidth: true
                                            spacing: 10
                                            Rectangle {
                                                Layout.alignment: Qt.AlignVCenter
                                                implicitWidth: 8
                                                implicitHeight: 8
                                                radius: Design.Theme.radiusSmall
                                                color: pointRow.modelData.color
                                            }
                                            Design.Label {
                                                Layout.preferredWidth: 150
                                                Layout.alignment: Qt.AlignTop
                                                text: pointRow.modelData.name
                                                font.weight: Font.DemiBold
                                                elide: Text.ElideRight
                                            }
                                            ProfileValueStrip {
                                                Layout.fillWidth: true
                                                Layout.preferredWidth: 1
                                                rules: pointRow.modelData.rules
                                                correction: pointRow.modelData.correction
                                            }
                                        }
                                    }
                                }
                            }
                        }
                                    Design.Label {
                                        Layout.fillWidth: true
                                        Layout.leftMargin: 20
                                        visible: measurementsView.remoteContext &&
                                            (measurementsView.remoteSnapshot.measurements || []).length > 0
                                        text: measurementsView.remoteBackend ? qsTr("Remote · %1:%2 · %3 · %4")
                                              .arg(measurementsView.remoteBackend.peerHost)
                                              .arg(measurementsView.remoteBackend.peerPort)
                                              .arg(measurementsView.remoteBackend.connectionStateName)
                                              .arg(measurementsView.remoteSnapshot.controlEnabled ? qsTr("control granted") : qsTr("read-only")) : ""
                                        font.weight: Font.DemiBold
                                    }
                                    Repeater {
                                        model: measurementsView.overviewRemoteEntries
                                        delegate: Design.Frame {
                                            id: remoteCard
                                            objectName: "remoteMeasurementCard"
                                            required property var modelData
                                            readonly property var host: modelData.host
                                            readonly property var measurement: modelData ? modelData.measurement : null
                                            readonly property string measurementId: measurement ? measurement.id : ""
                                            readonly property int measurementState: measurement ?
                                                measurement.state : Core.MeasurementState.Unknown
                                            readonly property string measurementName: measurement ?
                                                measurement.displayName || measurement.name : ""
                                            readonly property var snapshot: host ? host.workspaceSnapshot : ({})
                                            readonly property Core.recording recording: snapshot.recordings && measurement ?
                                                snapshot.recordings.forMeasurement(measurement.id) : ({})
                                            readonly property Core.recordingCommand command: host && measurement ?
                                                host.recordingCommands.forMeasurement(measurement.id) : ({})
                                            readonly property int commandState: command.state
                                            readonly property string commandMessage: command.message || ""
                                            readonly property bool waitingForWorker: command.busy === true
                                            property string commandFailure: ""
                                            Layout.fillWidth: true
                                            Layout.leftMargin: 20
                                            Layout.rightMargin: 20
                                            Design.ConfirmationDialog {
                                                id: remoteConfirm
                                                objectName: "remoteRecordingConfirmation"
                                                property var targetHost: null
                                                property string targetMeasurementId: ""
                                                property string targetName: ""
                                                property string targetAction: ""
                                                readonly property Core.recordingCommand targetCommand: targetHost ?
                                                    targetHost.recordingCommands.forMeasurement(targetMeasurementId) : ({})
                                                function openFor(host: var, measurement: var, action: string): void {
                                                    targetHost = host;
                                                    targetMeasurementId = measurement.id;
                                                    targetName = measurement.displayName || measurement.name || "";
                                                    targetAction = action;
                                                    open();
                                                }
                                                title: targetAction === "startRecording" ? qsTr("Start remote recording?") : qsTr("Stop remote recording?")
                                                confirmText: targetAction === "startRecording" ? qsTr("Start Recording") : qsTr("Stop Recording")
                                                destructive: targetAction === "stopRecording"
                                                message: targetCommand.state === Core.RecordingCommandState.Acknowledged ?
                                                    (targetAction === "startRecording" ?
                                                        qsTr("Start %1 on the remote host?\n\nThe previous request was not confirmed. Check the current recording status before retrying.") :
                                                        qsTr("Stop %1 on the remote host? Other recordings continue.\n\nThe previous request was not confirmed. Check the current recording status before retrying.")).arg(targetName) :
                                                    (targetAction === "startRecording" ?
                                                        qsTr("Start %1 on the remote host?") :
                                                        qsTr("Stop %1 on the remote host? Other recordings continue.")).arg(targetName)
                                                onAccepted: {
                                                    if (!remoteCard.measurement || !targetHost || targetHost !== remoteCard.host ||
                                                        targetMeasurementId !== remoteCard.measurement.id) {
                                                        remoteCard.commandFailure = qsTr("The selected remote measurement changed; no request was sent.");
                                                        return;
                                                    }
                                                    measurementsView.nowSeconds = Math.floor(Date.now() / 1000);
                                                    if (targetHost.connectionState !== Core.ConnectionState.Connected ||
                                                        targetHost.workspaceSnapshot.controlEnabled !== true ||
                                                        targetHost.workspaceSnapshot.workerState !== Core.ConnectionState.Ready ||
                                                        (remoteCard.recording.valid &&
                                                         ["measurement-start", "measurement-stop"].includes(remoteCard.recording.pendingCommand)) ||
                                                        (targetAction === "stopRecording" &&
                                                            (!measurementsView.recordingFresh(remoteCard.recording, targetHost, targetMeasurementId) ||
                                                             remoteCard.recording.state !== Core.RecordingState.Recording)) ||
                                                        (targetAction === "startRecording" &&
                                                            (remoteCard.measurement.state !== Core.MeasurementState.RecordingRequested ||
                                                             remoteCard.recording.valid && !!remoteCard.recording.state))) {
                                                        remoteCard.commandFailure = qsTr("The remote recording status changed; review it before retrying.");
                                                        return;
                                                    }
                                                    const id = targetHost.workspaceCommand(targetAction,
                                                        {measurementId: targetMeasurementId, confirmed: true});
                                                    remoteCard.commandFailure = !id && targetCommand.busy !== true
                                                        ? qsTr("Remote control is unavailable.") : "";
                                                }
                                            }
                                            ColumnLayout {
                                                width: parent.width
                                                Design.Label {
                                                    Layout.fillWidth: true
                                                    text: remoteCard.measurementName
                                                    font.pointSize: Design.Theme.fontSizeHeading
                                                    font.weight: Font.DemiBold
                                                    elide: Text.ElideRight
                                                }
                                                Design.Label {
                                                    Layout.fillWidth: true
                                                    text: remoteCard.host ? qsTr("%1:%2 · %3")
                                                        .arg(remoteCard.host.peerHost, remoteCard.host.peerPort)
                                                        .arg(remoteCard.host.connectionStateName) : ""
                                                    color: Design.Theme.secondary
                                                    wrapMode: Text.Wrap
                                                }
                                                Design.Label {
                                                    Layout.fillWidth: true
                                                    text: remoteCard.recording.valid ?
                                                        measurementsView.recordingStateLabel(remoteCard.recording) :
                                                        measurementsView.measurementStateLabel(remoteCard.measurementState)
                                                    color: Design.Theme.secondary
                                                }
                                                // The card summarises the measurement; the full
                                                // readouts live in the measurement view.
                                                Design.Label {
                                                    Layout.fillWidth: true
                                                    visible: remoteCard.recording.valid &&
                                                        remoteCard.recording.state === Core.RecordingState.Recording
                                                    text: qsTr("Recording")
                                                    color: Design.Theme.secondary
                                                }
                                                Flow {
                                                    Layout.fillWidth: true
                                                    spacing: 8
                                                    Design.Button {
                                                        objectName: "openRemoteMeasurement"
                                                        text: qsTr("Open")
                                                        width: Math.min(implicitWidth, parent.width)
                                                        onClicked: measurementsView.selectRemoteMeasurement(remoteCard.host, remoteCard.measurement.id)
                                                    }
                                                    Design.Button {
                                                        objectName: "remoteMeasurementWindow"
                                                        text: qsTr("Open in own window")
                                                        width: Math.min(implicitWidth, parent.width)
                                                        visible: !measurementsView.remoteMeasurementId
                                                        onClicked: measurementsView.newRemoteMeasurementsWindowRequested(remoteCard.host, remoteCard.measurement.id)
                                                    }
                                                    Design.Button {
                                                        objectName: "remoteReport"
                                                        text: qsTr("Export report")
                                                        width: Math.min(implicitWidth, parent.width)
                                                        enabled: remoteCard.host && remoteCard.host.connectionState === Core.ConnectionState.Connected &&
                                                                 (remoteCard.measurementState === Core.MeasurementState.Preparing ||
                                                                  remoteCard.measurementState === Core.MeasurementState.Recorded)
                                                        onClicked: {
                                                            remoteReportLoader.active = true;
                                                            const report = remoteReportLoader.item as ExportSheet;
                                                            report.backend.remoteHost = remoteCard.host;
                                                            report.openReport(remoteCard.measurementId,
                                                                remoteCard.measurementState === Core.MeasurementState.Recorded);
                                                        }
                                                    }
                                                    Design.Button {
                                                        objectName: "remoteStart"
                                                        text: qsTr("Start")
                                                        width: Math.min(implicitWidth, parent.width)
                                                        visible: remoteCard.measurementState === Core.MeasurementState.RecordingRequested &&
                                                                 (!remoteCard.recording.valid || !remoteCard.recording.state)
                                                        enabled: remoteCard.snapshot.controlEnabled === true && !!remoteCard.host &&
                                                                 remoteCard.host.connectionState === Core.ConnectionState.Connected &&
                                                                 remoteCard.snapshot.workerState === Core.ConnectionState.Ready &&
                                                                 remoteCard.measurementState === Core.MeasurementState.RecordingRequested &&
                                                                 !remoteCard.waitingForWorker &&
                                                                 (!remoteCard.recording.valid || !["measurement-start", "measurement-stop"].includes(remoteCard.recording.pendingCommand)) &&
                                                                 (!remoteCard.recording.valid || !remoteCard.recording.state)
                                                        onClicked: { remoteCard.commandFailure = ""; remoteConfirm.openFor(remoteCard.host, remoteCard.measurement, "startRecording"); }
                                                    }
                                                    Design.Button {
                                                        objectName: "remoteStop"
                                                        text: qsTr("Stop")
                                                        width: Math.min(implicitWidth, parent.width)
                                                        visible: remoteCard.measurementState === Core.MeasurementState.RecordingRequested &&
                                                                 remoteCard.recording.valid &&
                                                                 (remoteCard.recording.state === Core.RecordingState.Starting ||
                                                                  remoteCard.recording.state === Core.RecordingState.Recording ||
                                                                  remoteCard.recording.state === Core.RecordingState.PersistenceError)
                                                        enabled: remoteCard.snapshot.controlEnabled === true && !!remoteCard.host &&
                                                                 remoteCard.host.connectionState === Core.ConnectionState.Connected &&
                                                                 remoteCard.snapshot.workerState === Core.ConnectionState.Ready &&
                                                                 remoteCard.recording.valid &&
                                                                 measurementsView.recordingFresh(remoteCard.recording, remoteCard.host, remoteCard.measurementId) &&
                                                                 remoteCard.recording.state === Core.RecordingState.Recording &&
                                                                 !["measurement-start", "measurement-stop"].includes(remoteCard.recording.pendingCommand) &&
                                                                 !remoteCard.waitingForWorker
                                                        onClicked: { remoteCard.commandFailure = ""; remoteConfirm.openFor(remoteCard.host, remoteCard.measurement, "stopRecording"); }
                                                    }
                                                }
                                                Design.Label {
                                                    Layout.fillWidth: true
                                                    visible: text.length > 0
                                                    text: remoteCard.commandFailure ||
                                                        (remoteCard.command.id.length > 0 &&
                                                         remoteCard.commandState === Core.RecordingCommandState.Unknown ?
                                                            qsTr("%1 Open Live to review before retrying.")
                                                                .arg(remoteCard.commandMessage) :
                                                            remoteCard.commandMessage)
                                                    wrapMode: Text.Wrap
                                                }
                                            }
                                        }
                                    }
                        ColumnLayout {
                            objectName: "measurementEmptyState"
                            Layout.fillWidth: true
                            Layout.topMargin: 48
                            visible: measurementsView.localOverviewEmpty
                            spacing: 10
                            Design.Label {
                                Layout.alignment: Qt.AlignHCenter
                                text: qsTr("No measurements yet")
                                font.pointSize: Design.Theme.fontSizeHeading
                                font.weight: Font.DemiBold
                            }
                            Design.Label {
                                Layout.alignment: Qt.AlignHCenter
                                Layout.maximumWidth: 420
                                horizontalAlignment: Text.AlignHCenter
                                text: measurementsView.contextJob && (measurementsView.contextJob.points || []).length ?
                                    qsTr("Start a measurement for “%1”. Calibration and location correction follow in the preparation.").arg(measurementsView.contextJob.name) :
                                    qsTr("Add a measurement point and start your first measurement. Calibration and location correction follow in the preparation.")
                                color: Design.Theme.secondary
                                wrapMode: Text.WordWrap
                            }
                            Design.Button {
                                Layout.alignment: Qt.AlignHCenter
                                Layout.topMargin: 6
                                objectName: "emptyStateNewMeasurement"
                                text: qsTr("New Measurement")
                                highlighted: true
                                enabled: MeasurementWorkspace.ready
                                onClicked: measurementsView.beginPreparation()
                            }
                            Design.ToolButton {
                                objectName: "observeWithoutRecording"
                                Layout.alignment: Qt.AlignHCenter
                                text: qsTr("Observe live without recording")
                                onClicked: measurementsView.observeLive()
                            }
                        }
                        Item { implicitHeight: 20 }
                    }
                }
                SetupPane {
                    id: preparation
                    mode: measurementsView.page === MeasurementsView.Setup ? "setup" : "measurement"
                    backend: workspaceProxy
                    Binding {
                        target: preparation
                        property: "selectedJobId"
                        value: measurementsView.remoteContext ? measurementsView.selectedRemoteJobId : measurementsView.selectedJobId
                    }
                    // A Binding: the pane assigns this itself when a measurement is picked inside it,
                    // which would otherwise detach it from the sidebar selection.
                    Binding {
                        target: preparation
                        property: "selectedMeasurementId"
                        value: measurementsView.remoteContext ? measurementsView.currentRemoteMeasurementId : measurementsView.selectedMeasurementId
                    }
                    onContextWarning: function(warning: string): void { measurementsView.contextWarning = warning; }
                    onSelectedJobIdChanged: {
                        if (measurementsView.remoteContext)
                            measurementsView.selectedRemoteJobId = selectedJobId;
                        else
                            measurementsView.selectedJobId = selectedJobId;
                    }
                    onMeasurementSelected: function(id) {
                        if (measurementsView.remoteContext) {
                            measurementsView.selectRemoteMeasurement(measurementsView.remoteBackend, id);
                            measurementsView.showPage(MeasurementsView.Summary);
                        } else {
                            measurementsView.selectMeasurement(id);
                        }
                    }
                    stopAvailable: dashboard.stopAvailable
                    onStopRequested: function(id) { dashboard.requestStop(); }
                    onLiveRequested: function(id) {
                        if (measurementsView.remoteContext)
                            measurementsView.selectRemoteMeasurement(measurementsView.remoteBackend, id);
                        else
                            measurementsView.selectMeasurement(id);
                        measurementsView.showPage(MeasurementsView.Live);
                    }
                    onHistoryRequested: function(id) {
                        if (measurementsView.remoteContext)
                            measurementsView.selectRemoteMeasurement(measurementsView.remoteBackend, id);
                        else
                            measurementsView.selectMeasurement(id);
                        measurementsView.showPage(MeasurementsView.History);
                    }
                }
                Dashboard {
                    id: dashboard
                    measurement: measurementsView.currentRemoteMeasurementId ? measurementsView.remoteSelectedMeasurement : measurementsView.selectedMeasurement
                    backend: workspaceProxy
                    jobProfile: !measurementsView.remoteContext && measurementsView.selectedJob ? measurementsView.selectedJob.profile : null
                    history: measurementsView.page === MeasurementsView.History ||
                             (measurementsView.page === MeasurementsView.Events &&
                              !!measurement && measurement.state === Core.MeasurementState.Recorded)
                    layoutInHeader: !measurementsView.remoteMeasurementId
                    selectedPointId: measurementsView.selectedPointId
                    eventMarkers: eventReview.point && point.id === eventReview.point.id ? eventReview.markers : []
                    markerCoverage: eventReview.markerCoverage
                    onVerificationRequested: measurementsView.retryVerification(measurementsView.selectedMeasurementId)
                    onHistoryRequested: measurementsView.showPage(MeasurementsView.History)
                    onEventRequested: function(marker) {
                        measurementsView.showPage(MeasurementsView.Events);
                        if (marker.kind === "clip")
                            eventReview.selectClip(marker.id);
                    }
                }
                EventReview {
                    id: eventReview
                    measurement: measurementsView.currentRemoteMeasurementId ? measurementsView.remoteSelectedMeasurement : measurementsView.selectedMeasurement
                    backend: workspaceProxy
                    player: EventAudioPlayer
                    measurementPointId: measurementsView.selectedPointId
                    active: measurementsView.page === MeasurementsView.Live ||
                        measurementsView.page === MeasurementsView.Events ||
                        measurementsView.page === MeasurementsView.History
                    onEventAudioExportRequested: function(clips) {
                        if (measurementsView.selectedMeasurement && !measurementsView.remoteContext)
                            eventExport.openEvents(measurementsView.selectedMeasurement.id, clips);
                    }
                }
            }
        }
    }
    ExportSheet { id: eventExport; objectName: "eventExportSheet"; backend: workspaceProxy }
    // The panes read these proxies until they are destroyed. A plain child object would be destroyed with the
    // content item, before the panes, and leave their bindings without a backend; an item declared after
    // the panes is destroyed after them.
    Item {
        id: services
        visible: false
        // Local recordings remain observed even while this window displays a remote host.
        WorkspaceProxy {
            id: localProxy
            localWorkspace: MeasurementWorkspace
            localWorker: MeasurementWorker
        }
        // The context backend: the local workspace and worker, or the remote host
        // this pane is showing. Every child pane talks to this and nothing else.
        WorkspaceProxy {
            id: workspaceProxy
            localWorkspace: MeasurementWorkspace
            localWorker: MeasurementWorker
            remoteHost: measurementsView.contextHost
        }
    }
    function measurementState(measurement: var): string {
        const recording = localProxy.recordings.forMeasurement(measurement.id);
        if (measurement.state === Core.MeasurementState.Recorded)
            return qsTr("Archive verified");
        if (measurement.state === Core.MeasurementState.Preparing)
            return qsTr("Preparation · not recording");
        if (measurement.state === Core.MeasurementState.Cancelled)
            return qsTr("Cancelled");
        if (localProxy.workerState !== Core.ConnectionState.Ready)
            return qsTr("Recording state unknown");
        if (!recording.valid)
            return qsTr("Awaiting capture confirmation");
        switch (recording.state) {
        case Core.RecordingState.Recording: return measurementsView.recordingFresh(recording) ? qsTr("Recording") : qsTr("Recording · outdated data");
        case Core.RecordingState.Starting: return qsTr("Starting");
        case Core.RecordingState.Stopped: return qsTr("Stopped · verifying archive");
        case Core.RecordingState.Incomplete: return qsTr("Incomplete · verifying archive");
        case Core.RecordingState.Failed: return qsTr("Recording failed");
        case Core.RecordingState.Interrupted: return qsTr("Interrupted · verifying archive");
        default: return recording.state || qsTr("Awaiting capture confirmation");
        }
    }
    function confirmDeletion() {
        deletionId = selectedMeasurement.id;
        deletionName = selectedMeasurement.displayName || selectedMeasurement.name;
        deletion.open();
    }
    Design.Sheet {
        id: deletion
        objectName: "deleteMeasurementConfirmation"
        title: qsTr("Delete “%1”?").arg(measurementsView.deletionName)
        preferredWidth: 460
        Design.Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("The measurement and its raw recordings are removed permanently. Exported reports and external protocols are kept. Running recordings cannot be deleted.")
        }
        actions: [
            Design.Button {
                objectName: "cancelMeasurementDeletion"
                text: qsTr("Cancel")
                onClicked: deletion.close()
            },
            Design.Button {
                objectName: "confirmMeasurementDeletion"
                text: qsTr("Delete")
                highlighted: true
                destructive: true
                onClicked: {
                    deletion.close();
                    MeasurementWorkspace.deleteMeasurement(measurementsView.deletionId);
                }
            }
        ]
    }
    Design.Sheet {
        id: rename
        objectName: "renameMeasurementDialog"
        title: qsTr("Rename measurement")
        preferredWidth: 420
        onOpened: {
            nameField.forceActiveFocus();
            nameField.selectAll();
        }
        Design.TextField {
            id: nameField
            Layout.fillWidth: true
            maximumLength: 200
            Accessible.name: qsTr("Measurement name")
            onAccepted: renameConfirm.clicked()
        }
        actions: [
            Design.Button { text: qsTr("Cancel"); onClicked: rename.close() },
            Design.Button {
                id: renameConfirm
                text: qsTr("Rename")
                highlighted: true
                enabled: nameField.text.trim().length > 0
                onClicked: {
                    if (enabled && MeasurementWorkspace.renameMeasurement(measurementsView.selectedMeasurementId, nameField.text))
                        rename.close();
                }
            }
        ]
    }
    Design.Sheet {
        id: limits
        title: qsTr("Measurement methods & limits")
        preferredWidth: 540
        Design.Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("OpenForkMeasure documents measured levels, checks and data quality. It does not certify instruments or regulatory compliance.")
        }
        Design.Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Design.Theme.secondary
            text: qsTr("Checks are documented observations, not automatic pass/fail results. Missing data and incomplete intervals remain unknown. Profile comparisons, input quality and recording state are reported separately. Recordings store level data; event audio is optional.")
        }
        actions: [
            Design.Button { text: qsTr("Done"); highlighted: true; onClicked: limits.close() }
        ]
    }
}
