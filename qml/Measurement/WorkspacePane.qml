pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Elements as Elements
import OpenForkMeasure.Charts as Charts
import OpenForkMeasure

Design.Pane {
    id: workspace
    objectName: "measurementWorkspacePane"
    padding: 0
    property string selectedJobId: ""
    property string selectedMeasurementId: ""
    property string selectedPointId: ""
    property string page: "overview"
    // The measurement tab last shown; empty until a measurement page is opened,
    // so a measurement first opens on the tab its state starts on. Leaving the
    // measurement pages returns to Summary.
    property string measurementPage: ""
    onPageChanged: {
        if (page === "preparation" || page === "live" || page === "events" || page === "history")
            measurementPage = page;
        else if (page === "overview" || page === "setup")
            measurementPage = "preparation";
    }
    property int sidebarWidth: 230
    property bool sidebarCollapsed: false
    readonly property int collapsedSidebarWidth: 16
    // sidebarWidth keeps the expanded width while collapsed.
    onSidebarCollapsedChanged: if (!sidebarCollapsed) sidebar.SplitView.preferredWidth = sidebarWidth
    FontMetrics {
        id: navigationMetrics
        font: workspace.font
    }
    readonly property bool compactNavigation: width < Math.max(700, navigationMetrics.height * 40)
    property string deletionId: ""
    property string deletionName: ""
    property int nowSeconds: Math.floor(Date.now() / 1000)
    readonly property string observerId: "workspace-" + Date.now() + "-" + Math.random()
    property var observedIds: []
    property var verificationAttempts: ({})
    property var verificationErrors: ({})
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
    readonly property var remoteBackend: remoteMeasurementId ? remoteHostContext : remoteContext ? selectedRemoteHost :
        RemoteClient.selectedHost
    // The host this pane's content is showing. Unlike remoteBackend, which also
    // feeds the remote sidebar, this is null while the pane shows local data.
    readonly property var contextHost: remoteMeasurementId ? remoteHostContext :
        remoteContext ? selectedRemoteHost : null
    readonly property var remoteSnapshot: remoteBackend ? remoteBackend.workspaceSnapshot : ({})
    readonly property var remoteSelectedMeasurement: (remoteSnapshot.measurements || []).find(function(measurement: var): bool {
        return measurement.id === workspace.currentRemoteMeasurementId;
    }) || null
    readonly property var remoteSidebarEntries: {
        const hosts = remoteMeasurementId ? (remoteHostContext ? [remoteHostContext] : []) :
            RemoteClient.hosts;
        const entries = [];
        for (const host of hosts) {
            for (const measurement of host.workspaceSnapshot.measurements || []) {
                if (!remoteMeasurementId || measurement.id === remoteMeasurementId)
                    entries.push({host: host, measurement: measurement});
            }
        }
        return entries;
    }
    readonly property var overviewRemoteEntries: {
        if (!remoteContext)
            return compactNavigation ? remoteSidebarEntries : [];
        return (remoteSnapshot.measurements || []).filter(function(measurement: var): bool {
            return remoteMeasurementId ? measurement.id === remoteMeasurementId : measurement.jobId === selectedRemoteJobId;
        }).map(function(measurement: var): var { return {host: remoteBackend, measurement: measurement}; });
    }
    readonly property string visibleError: remoteMeasurementId ? "" : verificationErrors[selectedMeasurementId] || (
        Object.keys(verificationErrors).some(function(id: string): bool { return verificationErrors[id] === MeasurementWorkspace.lastError; }) ? "" : MeasurementWorkspace.lastError)
    readonly property var selectedJob: MeasurementWorkspace.jobs.find(function(job: var): bool { return job.id === selectedJobId; }) || null
    readonly property var selectedMeasurement: MeasurementWorkspace.measurements.find(function(measurement) { return measurement.id === selectedMeasurementId; }) || null
    // Live without a measurement observes the selected source and records nothing.
    readonly property bool dashboardShown: page === "live" || page === "history"
    readonly property bool liveObservation: page === "live" && !selectedMeasurement && !currentRemoteMeasurementId
    readonly property var contextJobs: remoteContext ? workspaceProxy.jobs : MeasurementWorkspace.jobs
    readonly property string contextJobId: remoteContext ? selectedRemoteJobId : selectedJobId
    readonly property var contextJob: contextJobs.find(function(job) { return job.id === contextJobId; }) || null
    readonly property var localJobMeasurements: MeasurementWorkspace.measurements.filter(function(measurement) {
        return measurement.jobId === workspace.selectedJobId;
    })
    // One preparation per window and job; other windows or remote clients may prepare in parallel.
    property string activePreparationId: ""
    property var activeRemotePreparationHost: null
    property string activeRemotePreparationId: ""
    readonly property var localPreparation: localJobMeasurements.find(function(measurement) {
        return measurement.id === workspace.activePreparationId && measurement.state === "preparing";
    }) || null
    readonly property bool localPreparing: !!localPreparation
    onSelectedMeasurementIdChanged: rememberPreparation()
    readonly property bool layoutResettable: dashboardShown && dashboard.layoutAvailable
    function requestLayoutReset(): void {
        if (workspace.layoutResettable)
            jobLayoutSelector.requestReset();
    }

    function rememberPreparation() {
        const measurement = MeasurementWorkspace.measurements.find(function(s) { return s.id === workspace.selectedMeasurementId; });
        if (measurement && measurement.state === "preparing")
            activePreparationId = measurement.id;
    }
    readonly property bool deletable: {
        if (!selectedMeasurement)
            return false;
        if (selectedMeasurement.state !== "recording-requested")
            return true;
        const data = localProxy.recordings[selectedMeasurementId] || null;
        return localProxy.workerState === "ready" && !!data && data.fresh === true &&
            (data.state === "stopped" || data.state === "incomplete" || data.state === "failed" ||
             data.state === "interrupted");
    }
    signal newWindowRequested(string jobId, string measurementId)
    readonly property var recordingMeasurement: currentRemoteMeasurementId ? remoteSelectedMeasurement : selectedMeasurement
    readonly property bool recordingActionAvailable: dashboard.stopAvailable ||
                                                     (!!recordingMeasurement && recordingMeasurement.state === "preparing")
    readonly property string recordingActionText: dashboard.stopAvailable ? qsTr("Stop Recording…") : qsTr("Set Up Recording…")
    // Starting and stopping always go through the confirmation sheets used by the buttons.
    function triggerRecordingAction() {
        if (dashboard.stopAvailable) {
            dashboard.requestStop();
        } else if (recordingMeasurement && recordingMeasurement.state === "preparing") {
            page = "preparation";
            preparation.setUpRecording(recordingMeasurement);
        }
    }
    signal newRemoteWindowRequested(var host, string measurementId)
    Loader {
        id: remoteReportLoader
        active: false
        sourceComponent: MeasurementReport {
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
        running: workspace.visible
        onTriggered: workspace.nowSeconds = Math.floor(Date.now() / 1000)
    }
    onVisibleChanged: if (visible) nowSeconds = Math.floor(Date.now() / 1000)
    function recordingFresh(recording, host: var, measurementId = "") {
        if (!recording || recording.fresh !== true || !recording.lastUpdateUtc)
            return false;
        if (host) {
            const age = host.recordingStatusAgeMs(measurementId);
            return nowSeconds > 0 && age >= 0 && age < 5000;
        }
        return nowSeconds - Math.floor(new Date(recording.lastUpdateUtc).getTime() / 1000) < 5;
    }

    function selectFirstJob() {
        if (!MeasurementWorkspace.jobs.some(function(job) { return job.id === selectedJobId; })) {
            const first = MeasurementWorkspace.jobs.find(function(job) { return job.state === "draft"; });
            selectedJobId = first ? first.id : MeasurementWorkspace.jobs.length ? MeasurementWorkspace.jobs[0].id : "";
        }
    }
    function selectFirstPoint() {
        const measurement = currentRemoteMeasurementId ? remoteSelectedMeasurement : selectedMeasurement;
        const points = measurement ? measurement.points || [] : [];
        if (!points.some(function(point) { return point.id === workspace.selectedPointId; }))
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
        page = "overview";
    }
    function observeLive(): void {
        selectMeasurement("");
        page = "live";
    }
    // Opens a measurement tab and remembers it as the user's choice.
    function showPage(value) {
        measurementPage = value;
        page = value;
    }
    // The tab a measurement opens on: the one the user last chose, as long as that
    // tab has content for this measurement; otherwise the tab its state starts on.
    function pageForMeasurement(measurement) {
        if (!measurement || measurement.state === "preparing")
            return "preparation";
        const recorded = measurement.state === "recorded";
        if (!measurementPage)
            return recorded ? "history" : "live";
        if (recorded && measurementPage === "live")
            return "history";
        if (!recorded && measurementPage === "history")
            return "live";
        return measurementPage;
    }
    function selectMeasurement(id) {
        selectedRemoteMeasurementId = "";
        selectedRemoteHost = null;
        remotePreparationContext = false;
        selectedMeasurementId = id;
        const measurement = MeasurementWorkspace.measurements.find(function(s) { return s.id === id; });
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
        const measurement = (host.workspaceSnapshot.measurements || []).find(function(s) { return s.id === id; });
        selectedRemoteJobId = measurement ? measurement.jobId : "";
        if (!measurement || measurement.state === "preparing") {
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
        const ids = workspace.remoteMeasurementId ? [] : MeasurementWorkspace.measurements.filter(function(s: var): bool {
            return s.state === "recording-requested";
        }).map(function(s: var): string { return s.id; });
        for (const id of workspace.observedIds)
            if (ids.indexOf(id) < 0)
                localProxy.releaseRecording(id, workspace.observerId);
        for (const id of ids)
            if (workspace.observedIds.indexOf(id) < 0)
                localProxy.observeRecording(id, workspace.observerId);
        workspace.observedIds = ids;
    }
    function verifyCompleted(): void {
        if (workspace.remoteMeasurementId || localProxy.workerState !== "ready")
            return;
        for (const measurement of MeasurementWorkspace.measurements) {
            if (measurement.state !== "recording-requested")
                continue;
            const recording = localProxy.recordings[measurement.id] || null;
            if (!recording || recording.fresh !== true || (recording.state !== "stopped" && recording.state !== "incomplete") || !recording.directory)
                continue;
            if (workspace.verificationAttempts[measurement.id] === recording.directory)
                continue;
            const attempts = Object.assign({}, workspace.verificationAttempts);
            attempts[measurement.id] = recording.directory;
            workspace.verificationAttempts = attempts;
            const imported = MeasurementWorkspace.importRecordedMeasurement(measurement.id, recording.directory);
            const errors = Object.assign({}, workspace.verificationErrors);
            if (imported) {
                delete errors[measurement.id];
                if (workspace.selectedMeasurementId === measurement.id && workspace.page === "live")
                    workspace.showPage("history");
            } else {
                errors[measurement.id] = MeasurementWorkspace.lastError;
            }
            workspace.verificationErrors = errors;
        }
    }
    function retryVerification(id) {
        const attempts = Object.assign({}, verificationAttempts);
        delete attempts[id];
        verificationAttempts = attempts;
        verifyCompleted();
    }
    function beginPreparation() {
        selectedRemoteMeasurementId = "";
        selectedRemoteHost = null;
        remotePreparationContext = false;
        selectFirstJob();
        if (selectedJob && selectedJob.state !== "draft") {
            const draft = MeasurementWorkspace.jobs.find(function(job) { return job.state === "draft"; });
            selectedJobId = draft ? draft.id : "";
        }
        if (localPreparation) {
            selectMeasurement(localPreparation.id);
            return;
        }
        selectedMeasurementId = "";
        page = "setup";
        if (!selectedJob)
            preparation.createJob(true);
        else if (!selectedJob.points.length)
            preparation.addPoint(true);
        else
            preparation.prepareNew();
    }
    function beginRemotePreparation() {
        const host = remoteBackend;
        if (!host || host.connectionState !== "connected" || !host.workspaceSnapshot.controlEnabled)
            return;
        const previousJobId = selectedRemoteHost === host ? selectedRemoteJobId : "";
        const jobs = host.workspaceSnapshot.jobs || [];
        const job = jobs.find(function(entry) { return entry.id === previousJobId && entry.state === "draft"; }) ||
            jobs.find(function(entry) { return entry.state === "draft"; }) || null;
        const pending = job && host === activeRemotePreparationHost ? (host.workspaceSnapshot.measurements || []).find(function(measurement) {
            return measurement.id === workspace.activeRemotePreparationId && measurement.jobId === job.id &&
                measurement.state === "preparing";
        }) : null;
        if (pending) {
            selectRemoteMeasurement(host, pending.id);
            return;
        }
        selectedRemoteHost = host;
        selectedRemoteMeasurementId = "";
        remotePreparationContext = true;
        selectedMeasurementId = "";
        selectedRemoteJobId = job ? job.id : "";
        page = "setup";
        Qt.callLater(function() {
            if (workspace.remoteBackend !== host || workspace.selectedRemoteJobId !== (job ? job.id : ""))
                return;
            if (!job)
                preparation.createJob(true);
            else if (!job.points.length)
                preparation.addPoint(true);
            else
                preparation.prepareNew();
        });
    }
    function shortState(measurement: var): string {
        if (measurement.state === "preparing")
            return qsTr("Preparing");
        if (measurement.state === "recorded")
            return qsTr("Recorded");
        if (measurement.state === "cancelled")
            return qsTr("Cancelled");
        const recording = localProxy.recordings[measurement.id] || null;
        if (!recording)
            return qsTr("Starting");
        switch (recording.state) {
        case "recording": return qsTr("Recording");
        case "stopped":
        case "incomplete": return qsTr("Verifying");
        case "failed": return qsTr("Failed");
        case "interrupted": return qsTr("Interrupted");
        default: return qsTr("Starting");
        }
    }
    function stateColor(measurement) {
        switch (measurement.state) {
        case "preparing": return Design.Theme.warning;
        case "recorded": return Design.Theme.positive;
        case "cancelled": return Design.Theme.secondary;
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
            page = "live";
            initializeRemotePage();
        }
    }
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
        function onJobsChanged() { workspace.selectFirstJob(); }
        function onMeasurementsChanged() {
            if (workspace.selectedMeasurementId && !workspace.selectedMeasurement) {
                workspace.selectedMeasurementId = "";
                workspace.page = "overview";
            }
            Qt.callLater(workspace.updateSubscriptions);
            if (workspace.page === "live" && workspace.selectedMeasurement && workspace.selectedMeasurement.state === "recorded")
                workspace.showPage("history");
            Qt.callLater(workspace.verifyCompleted);
        }
    }
    Connections {
        target: localProxy
        function onRecordingsChanged() { Qt.callLater(workspace.verifyCompleted); }
        function onWorkerStateChanged() { Qt.callLater(workspace.verifyCompleted); }
    }
    Connections {
        target: workspaceProxy
        function onCommandFinished(requestId: string, operation: string, state: string,
                                   error: string, result: var): void {
            if (state === "unknown" && error)
                workspace.contextWarning = error;
        }
    }

    SplitView {
        anchors.fill: parent
        orientation: Qt.Horizontal
        handle: Elements.ResizeHandle { vertical: true }
        Item {
            id: sidebar
            objectName: "measurementSidebar"
            visible: !workspace.compactNavigation
            SplitView.preferredWidth: workspace.sidebarWidth
            SplitView.minimumWidth: workspace.sidebarCollapsed ? workspace.collapsedSidebarWidth : 170
            SplitView.maximumWidth: workspace.sidebarCollapsed ? workspace.collapsedSidebarWidth :
                Math.min(440, Math.max(170, workspace.width - 360))
            onWidthChanged: if (visible && width > 0 && !workspace.sidebarCollapsed) workspace.sidebarWidth = Math.round(width)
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
                    visible: !workspace.sidebarCollapsed
                    Design.Label {
                        objectName: "measurementSidebarTitle"
                        Layout.leftMargin: 10
                        Layout.bottomMargin: 6
                        text: qsTr("Measurements")
                        font.pixelSize: Design.Theme.fontSizeHeading
                        font.weight: Font.DemiBold
                    }
                    Design.SidebarRow {
                        objectName: "measurementOverview"
                        Layout.fillWidth: true
                        title: qsTr("Overview")
                        selected: workspace.page === "overview"
                        onClicked: workspace.page = "overview"
                    }
                    Design.SidebarRow {
                        objectName: "measurementSetup"
                        Layout.fillWidth: true
                        visible: !workspace.remoteMeasurementId
                        title: qsTr("Setup")
                        detail: workspace.contextJob ? (workspace.contextJob.points || []).length === 1 ? qsTr("1 point") :
                            qsTr("%1 points").arg((workspace.contextJob.points || []).length) : ""
                        selected: workspace.page === "setup"
                        onClicked: workspace.page = "setup"
                    }
                    Design.SidebarRow {
                        objectName: "measurementLiveObservation"
                        Layout.fillWidth: true
                        visible: !workspace.remoteMeasurementId
                        title: qsTr("Live Observation")
                        selected: workspace.liveObservation
                        onClicked: workspace.observeLive()
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.topMargin: 14
                        Layout.leftMargin: 10
                        visible: !workspace.remoteMeasurementId
                        Design.SectionHeader { text: qsTr("Measurements") }
                        Design.ToolButton {
                            id: newLocalMeasurement
                            objectName: "newLocalMeasurement"
                            text: "+"
                            font.pixelSize: Design.Theme.fontSizeTitle
                            topPadding: 0
                            bottomPadding: 0
                            enabled: MeasurementWorkspace.ready && !workspace.localPreparing
                            Accessible.name: qsTr("New measurement")
                            ToolTip.visible: hovered
                            ToolTip.delay: 400
                            ToolTip.text: workspace.localPreparing ?
                                qsTr("Finish or cancel the measurement in preparation first, or open a new window to prepare another in parallel.") :
                                qsTr("New measurement")
                            onClicked: workspace.beginPreparation()
                        }
                    }
                    ListView {
                        id: measurementList
                        Layout.fillWidth: true
                        Layout.fillHeight: count > 0
                        Layout.preferredHeight: contentHeight
                        visible: count > 0
                        model: workspace.remoteMeasurementId ? [] : workspace.localJobMeasurements
                        spacing: 1
                        clip: true
                        ScrollBar.vertical: ScrollBar {}
                        delegate: Design.SidebarRow {
                            required property var modelData
                            width: measurementList.width
                            title: modelData.displayName || modelData.name
                            detail: workspace.shortState(modelData)
                            dotColor: workspace.stateColor(modelData)
                            selected: modelData.id === workspace.selectedMeasurementId && workspace.page !== "overview" &&
                                      workspace.page !== "setup"
                            onClicked: workspace.selectMeasurement(modelData.id)
                        }
                    }
                    Design.Label {
                        Layout.fillWidth: true
                        Layout.leftMargin: 10
                        visible: !workspace.remoteMeasurementId && measurementList.count === 0
                        text: qsTr("None yet")
                        color: Design.Theme.secondary
                        font.pixelSize: Design.Theme.fontSizeBody
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.topMargin: 14
                        Layout.leftMargin: 10
                        visible: workspace.remoteSidebarEntries.length > 0 || newRemoteMeasurement.visible
                        Design.SectionHeader { text: qsTr("Remote") }
                        Design.ToolButton {
                            id: newRemoteMeasurement
                            objectName: "newRemoteMeasurement"
                            text: "+"
                            font.pixelSize: Design.Theme.fontSizeTitle
                            topPadding: 0
                            bottomPadding: 0
                            visible: !workspace.remoteMeasurementId && !!workspace.remoteBackend
                            enabled: visible && !!workspace.remoteBackend && workspace.remoteBackend.connectionState === "connected" &&
                                     workspace.remoteSnapshot.controlEnabled === true
                            Accessible.name: qsTr("New measurement on the selected host")
                            ToolTip.visible: hovered
                            ToolTip.delay: 400
                            ToolTip.text: Accessible.name
                            onClicked: workspace.beginRemotePreparation()
                        }
                    }
                    ListView {
                        id: remoteMeasurementList
                        objectName: "remoteMeasurementList"
                        visible: workspace.remoteSidebarEntries.length > 0
                        Layout.fillWidth: true
                        Layout.fillHeight: visible
                        Layout.preferredHeight: contentHeight
                        spacing: 1
                        clip: true
                        model: workspace.remoteSidebarEntries
                        ScrollBar.vertical: ScrollBar {}
                        delegate: Design.SidebarRow {
                            objectName: "remoteSidebarMeasurement"
                            required property var modelData
                            width: remoteMeasurementList.width
                            title: modelData.measurement.displayName || modelData.measurement.name
                            detail: modelData.host.peerHost
                            dotColor: modelData.host.connectionState === "connected" ? workspace.stateColor(modelData.measurement) : Design.Theme.secondary
                            selected: modelData.host === workspace.remoteBackend &&
                                      modelData.measurement.id === workspace.currentRemoteMeasurementId && workspace.page !== "overview"
                            onClicked: workspace.selectRemoteMeasurement(modelData.host, modelData.measurement.id)
                        }
                    }
                    Item {
                        Layout.fillHeight: true
                        visible: !measurementList.visible && !remoteMeasurementList.visible
                    }
                    Design.ToolButton {
                        Layout.leftMargin: 4
                        text: qsTr("About methods & limits")
                        font.pixelSize: Design.Theme.fontSizeBody
                        onClicked: limits.open()
                    }
                }
            }
            Elements.CollapseToggle {
                objectName: "measurementSidebarCollapseToggle"
                edge: Qt.RightEdge
                collapsed: workspace.sidebarCollapsed
                collapsedText: qsTr("Show sidebar")
                expandedText: qsTr("Hide sidebar")
                onClicked: workspace.sidebarCollapsed = !workspace.sidebarCollapsed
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
                visible: !workspace.remoteMeasurementId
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
                        visible: workspace.compactNavigation && workspace.page !== "overview"
                        onClicked: workspace.page = "overview"
                    }
                    Design.Label {
                        text: qsTr("Job")
                        color: Design.Theme.secondary
                        visible: !workspace.compactNavigation
                    }
                    Design.ComboBox {
                        objectName: "measurementJobSelector"
                        Layout.preferredWidth: 260
                        Layout.maximumWidth: workspace.compactNavigation ? Number.POSITIVE_INFINITY : 260
                        Layout.minimumWidth: 120
                        Layout.fillWidth: true
                        model: workspace.contextJobs
                        textRole: "name"
                        currentIndex: workspace.contextJobs.findIndex(function(job: var): bool { return job.id === workspace.contextJobId; })
                        Accessible.name: qsTr("Select measurement job")
                        onActivated: function(index) { workspace.selectJob(workspace.contextJobs[index].id); }
                    }
                    Design.ToolButton {
                        id: jobActionsButton
                        objectName: "measurementJobActions"
                        text: "⋯"
                        font.pixelSize: Design.Theme.fontSizeTitle
                        Accessible.name: qsTr("Job actions")
                        onClicked: jobMenu.open()
                        Design.Menu {
                            id: jobMenu
                            y: jobActionsButton.height
                            Design.MenuItem {
                                objectName: "newMeasurementJob"
                                text: qsTr("New Job…")
                                enabled: preparation.measurementWorkspace.ready
                                onTriggered: {
                                    workspace.page = "setup";
                                    preparation.createJob(false);
                                }
                            }
                            Design.MenuItem {
                                objectName: "renameMeasurementJob"
                                text: qsTr("Rename Job…")
                                enabled: preparation.measurementWorkspace.ready && !!preparation.selectedJob
                                onTriggered: preparation.renameCurrentJob()
                            }
                            Design.MenuSeparator {}
                            Design.MenuItem {
                                text: qsTr("Procedure & Limits…")
                                enabled: preparation.jobEditable
                                onTriggered: preparation.editProcedure()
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
                                enabled: !workspace.remoteContext && MeasurementWorkspace.ready && !!preparation.selectedJob
                                onTriggered: preparation.deleteCurrentJob()
                            }
                        }
                    }
                    Design.Label {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        Layout.preferredWidth: implicitWidth
                        visible: !workspace.compactNavigation
                        text: workspace.contextJob ? (workspace.contextJob.state === "draft" ? "" : qsTr("Archived · ")) +
                            workspace.contextJob.profile.name : ""
                        color: Design.Theme.secondary
                        elide: Text.ElideRight
                    }
                    Item {
                        Layout.fillWidth: true
                        visible: workspace.compactNavigation && jobLayoutSelector.visible
                    }
                    Design.Label {
                        text: qsTr("Layout")
                        color: Design.Theme.secondary
                        visible: jobLayoutSelector.visible && !workspace.compactNavigation && jobBar.width >= 720
                    }
                    Charts.LayoutSelector {
                        id: jobLayoutSelector
                        objectName: "measurementJobLayout"
                        Layout.fillWidth: true
                        Layout.preferredWidth: 260
                        Layout.maximumWidth: 260
                        Layout.minimumWidth: 140
                        visible: workspace.dashboardShown && dashboard.layoutAvailable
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
                        visible: workspace.compactNavigation && workspace.remoteMeasurementId.length > 0 && workspace.page !== "overview"
                        onClicked: workspace.page = "overview"
                    }
                    Design.Label {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: workspace.page === "overview" ? qsTr("Overview") : workspace.page === "setup" ? qsTr("Setup") :
                              workspace.liveObservation ? qsTr("Live Observation") :
                              workspace.remoteSelectedMeasurement ?
                                  workspace.remoteSelectedMeasurement.displayName || workspace.remoteSelectedMeasurement.name :
                              workspace.selectedMeasurement ? workspace.selectedMeasurement.displayName || workspace.selectedMeasurement.name :
                              workspace.page === "live" ? qsTr("Live") : qsTr("Measurement")
                        font.pixelSize: Design.Theme.fontSizePageTitle
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }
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
                    visible: workspace.page !== "overview" && workspace.page !== "setup" && !workspace.liveObservation
                    objectNamePrefix: "measurementPage_"
                    model: [{value: "preparation", text: qsTr("Summary")}, {value: "live", text: qsTr("Live")},
                            {value: "events", text: qsTr("Events")}, {value: "history", text: qsTr("History")}]
                    currentValue: workspace.page
                    onActivated: function(value) { workspace.showPage(value); }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    Layout.alignment: Qt.AlignRight
                    Layout.row: 0
                    Layout.column: titleBar.tabsInline ? 2 : 1
                    spacing: 8
                    Item { Layout.fillWidth: true }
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
                        font.pixelSize: Design.Theme.fontSizeTitle
                        visible: !!workspace.selectedMeasurement && workspace.page !== "overview" && workspace.page !== "setup"
                        Accessible.name: qsTr("Measurement actions")
                        onClicked: measurementMenu.open()
                        Design.Menu {
                            id: measurementMenu
                            y: measurementActionsButton.height
                            Design.MenuItem {
                                objectName: "renameMeasurement"
                                text: qsTr("Rename…")
                                onTriggered: {
                                    nameField.text = workspace.selectedMeasurement.displayName || workspace.selectedMeasurement.name;
                                    rename.open();
                                }
                            }
                            Design.MenuItem {
                                objectName: "measurementWindow"
                                text: qsTr("Open in New Window")
                                onTriggered: workspace.newWindowRequested(workspace.selectedJobId, workspace.selectedMeasurementId)
                            }
                            Design.MenuSeparator {}
                            Design.MenuItem {
                                objectName: "deleteMeasurement"
                                text: qsTr("Delete Measurement…")
                                enabled: workspace.deletable
                                onTriggered: workspace.confirmDeletion()
                            }
                        }
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 20
                Layout.rightMargin: 20
                Layout.bottomMargin: 6
                visible: workspace.contextWarning.length > 0
                Design.Label {
                    objectName: "measurementContextWarning"
                    Layout.fillWidth: true
                    text: workspace.contextWarning
                    color: Design.Theme.danger
                    wrapMode: Text.WordWrap
                    Accessible.role: Accessible.AlertMessage
                }
                Design.Button {
                    objectName: "dismissMeasurementContextWarning"
                    text: qsTr("Dismiss")
                    onClicked: workspace.contextWarning = ""
                }
            }
            Design.Label {
                Layout.fillWidth: true
                Layout.leftMargin: 20
                Layout.rightMargin: 20
                Layout.bottomMargin: 6
                visible: workspace.visibleError.length > 0
                text: workspace.visibleError
                color: Design.Theme.danger
                wrapMode: Text.WordWrap
                Accessible.role: Accessible.AlertMessage
            }
            Design.Label {
                Layout.fillWidth: true
                Layout.leftMargin: 20
                Layout.bottomMargin: 6
                visible: EventAudioPlayer.state === "error" &&
                         workspace.page !== "events"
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
                visible: workspace.remoteContext && !!workspace.remoteBackend
                text: workspace.remoteBackend ? qsTr("%1 · %2 · %3")
                    .arg(workspace.remoteBackend.peerHost)
                    .arg(workspace.remoteBackend.connectionState === "connected" ?
                         (workspace.remoteSnapshot.controlEnabled ? qsTr("control granted") : qsTr("read-only")) :
                         workspace.remoteBackend.connectionState)
                    .arg(workspace.remoteSnapshot.lastUpdateUtc ?
                         qsTr("updated %1").arg(new Date(workspace.remoteSnapshot.lastUpdateUtc).toLocaleTimeString(Qt.locale(), Locale.ShortFormat)) :
                         qsTr("no data yet")) : ""
                color: Design.Theme.secondary
                font.pixelSize: Design.Theme.fontSizeBody
                elide: Text.ElideRight
            }
            StackLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.fillHeight: true
                currentIndex: workspace.page === "overview" ? 0 : workspace.page === "preparation" || workspace.page === "setup" ? 1 :
                              workspace.page === "events" ? 3 : 2
                ScrollView {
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
                            visible: !!workspace.contextJob
                            text: workspace.contextJob ?
                                qsTr("%1 · %2 · %3")
                                    .arg(workspace.contextJob.name)
                                    .arg((workspace.contextJob.points || []).length === 1 ?
                                         qsTr("1 measurement point") :
                                         qsTr("%1 measurement points").arg((workspace.contextJob.points || []).length))
                                    .arg(workspace.contextJob.profile.name) : ""
                            color: Design.Theme.secondary
                            wrapMode: Text.WordWrap
                        }
                        RowLayout {
                            Layout.leftMargin: 20
                            visible: workspace.compactNavigation && !workspace.remoteMeasurementId
                            spacing: 8
                            Design.Button {
                                objectName: "newLocalMeasurementCompact"
                                text: workspace.localPreparing ? qsTr("Continue Preparation") : qsTr("New Measurement")
                                highlighted: true
                                enabled: MeasurementWorkspace.ready
                                onClicked: workspace.beginPreparation()
                            }
                            Design.Button {
                                objectName: "newRemoteMeasurementCompact"
                                text: qsTr("New on Remote Host")
                                visible: !!workspace.remoteBackend
                                enabled: visible && !!workspace.remoteBackend && workspace.remoteBackend.connectionState === "connected" &&
                                         workspace.remoteSnapshot.controlEnabled === true
                                onClicked: workspace.beginRemotePreparation()
                            }
                            Design.Button {
                                objectName: "liveObservationCompact"
                                text: qsTr("Live Observation")
                                onClicked: workspace.observeLive()
                            }
                        }
                        Repeater {
                            model: workspace.remoteContext ? [] : workspace.localJobMeasurements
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
                                border.color: Design.Theme.border
                                Accessible.role: Accessible.Button
                                Accessible.name: (modelData.displayName || modelData.name) + ", " + workspace.measurementState(modelData)
                                HoverHandler { id: cardHover; cursorShape: Qt.PointingHandCursor }
                                TapHandler { onTapped: workspace.selectMeasurement(card.modelData.id) }
                                ColumnLayout {
                                    id: cardContent
                                    x: 14
                                    y: 14
                                    width: parent.width - 28
                                    spacing: 6
                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 8
                                        Rectangle {
                                            implicitWidth: 8
                                            implicitHeight: 8
                                            radius: Design.Theme.radiusSmall
                                            color: workspace.stateColor(card.modelData)
                                        }
                                        Design.Label {
                                            Layout.fillWidth: true
                                            text: card.modelData.displayName || card.modelData.name
                                            font.pixelSize: Design.Theme.fontSizeLarge
                                            font.weight: Font.DemiBold
                                            elide: Text.ElideRight
                                        }
                                        Design.Label {
                                            text: workspace.measurementState(card.modelData)
                                            color: Design.Theme.secondary
                                            elide: Text.ElideRight
                                            Layout.maximumWidth: card.width * 0.5
                                        }
                                        Design.Label {
                                            text: "›"
                                            font.pixelSize: Design.Theme.fontSizeHeading
                                            color: Design.Theme.secondary
                                        }
                                    }
                                    Design.Label {
                                        Layout.fillWidth: true
                                        visible: !!workspace.verificationErrors[card.modelData.id]
                                        text: workspace.verificationErrors[card.modelData.id] || ""
                                        color: Design.Theme.danger
                                        wrapMode: Text.WordWrap
                                    }
                                    // The card summarises the measurement; the full readouts
                                    // live in the measurement view, which owns the source.
                                    Design.Label {
                                        Layout.fillWidth: true
                                        visible: card.modelData.state === "recorded"
                                        text: card.modelData.state === "recorded" ?
                                            (card.modelData.profileAssessment || {}).status || "" : ""
                                        color: Design.Theme.secondary
                                        wrapMode: Text.WordWrap
                                    }
                                }
                            }
                        }
                                    Design.Label {
                                        Layout.fillWidth: true
                                        Layout.leftMargin: 20
                                        visible: workspace.remoteContext && !!workspace.remoteSnapshot.measurements && workspace.remoteSnapshot.measurements.length > 0
                                        text: workspace.remoteBackend ? qsTr("Remote · %1:%2 · %3 · %4")
                                              .arg(workspace.remoteBackend.peerHost).arg(workspace.remoteBackend.peerPort).arg(workspace.remoteBackend.connectionState)
                                              .arg(workspace.remoteSnapshot.controlEnabled ? qsTr("control granted") : qsTr("read-only")) : ""
                                        font.weight: Font.DemiBold
                                    }
                                    Repeater {
                                        model: workspace.overviewRemoteEntries
                                        delegate: Design.Frame {
                                            id: remoteCard
                                            objectName: "remoteMeasurementCard"
                                            required property var modelData
                                            readonly property var host: modelData.host
                                            readonly property var measurement: modelData.measurement
                                            readonly property var snapshot: host ? host.workspaceSnapshot : ({})
                                            readonly property var recording: snapshot.recordings ?
                                                snapshot.recordings[measurement.id] || null : null
                                            readonly property var command: host ?
                                                (host.recordingCommands || {})[measurement.id] || ({}) : ({})
                                            readonly property string commandState: command.state || ""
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
                                                readonly property var targetCommand: targetHost ?
                                                    (targetHost.recordingCommands || {})[targetMeasurementId] || ({}) : ({})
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
                                                message: (targetAction === "startRecording" ? qsTr("Start %1 on the remote host?") :
                                                    qsTr("Stop %1 on the remote host? Other recordings continue.")).arg(targetName) +
                                                    (targetCommand.state === "acknowledged" ?
                                                        "\n\n" + qsTr("The previous request was not confirmed. Check the current recording status before retrying.") : "")
                                                onAccepted: {
                                                    if (!targetHost || targetHost !== remoteCard.host ||
                                                        targetMeasurementId !== remoteCard.measurement.id) {
                                                        remoteCard.commandFailure = qsTr("The selected remote measurement changed; no request was sent.");
                                                        return;
                                                    }
                                                    workspace.nowSeconds = Math.floor(Date.now() / 1000);
                                                    if (targetHost.connectionState !== "connected" ||
                                                        targetHost.workspaceSnapshot.controlEnabled !== true ||
                                                        targetHost.workspaceSnapshot.workerState !== "ready" ||
                                                        (remoteCard.recording &&
                                                         ["measurement-start", "measurement-stop"].includes(remoteCard.recording.pendingCommand)) ||
                                                        (targetAction === "stopRecording" &&
                                                            (!workspace.recordingFresh(remoteCard.recording, targetHost, targetMeasurementId) ||
                                                             remoteCard.recording.state !== "recording")) ||
                                                        (targetAction === "startRecording" &&
                                                            (remoteCard.measurement.state !== "recording-requested" ||
                                                             remoteCard.recording && !!remoteCard.recording.state))) {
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
                                                    text: remoteCard.measurement.displayName || remoteCard.measurement.name
                                                    font.pixelSize: Design.Theme.fontSizeHeading
                                                    font.weight: Font.DemiBold
                                                    elide: Text.ElideRight
                                                }
                                                Design.Label {
                                                    Layout.fillWidth: true
                                                    text: remoteCard.host ? qsTr("%1:%2 · %3")
                                                        .arg(remoteCard.host.peerHost).arg(remoteCard.host.peerPort)
                                                        .arg(remoteCard.host.connectionState) : ""
                                                    color: Design.Theme.secondary
                                                    wrapMode: Text.Wrap
                                                }
                                                Design.Label {
                                                    Layout.fillWidth: true
                                                    text: remoteCard.recording ? remoteCard.recording.state || qsTr("Awaiting capture confirmation")
                                                          : remoteCard.measurement.state || qsTr("Unknown")
                                                    color: Design.Theme.secondary
                                                }
                                                // The card summarises the measurement; the full
                                                // readouts live in the measurement view.
                                                Design.Label {
                                                    Layout.fillWidth: true
                                                    visible: remoteCard.recording && remoteCard.recording.state === "recording"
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
                                                        onClicked: workspace.selectRemoteMeasurement(remoteCard.host, remoteCard.measurement.id)
                                                    }
                                                    Design.Button {
                                                        objectName: "remoteMeasurementWindow"
                                                        text: qsTr("Open in own window")
                                                        width: Math.min(implicitWidth, parent.width)
                                                        visible: !workspace.remoteMeasurementId
                                                        onClicked: workspace.newRemoteWindowRequested(remoteCard.host, remoteCard.measurement.id)
                                                    }
                                                    Design.Button {
                                                        objectName: "remoteReport"
                                                        text: qsTr("Export report")
                                                        width: Math.min(implicitWidth, parent.width)
                                                        enabled: remoteCard.host && remoteCard.host.connectionState === "connected" &&
                                                                 (remoteCard.measurement.state === "preparing" ||
                                                                  remoteCard.measurement.state === "recorded")
                                                        onClicked: {
                                                            remoteReportLoader.active = true;
                                                            const report = remoteReportLoader.item as MeasurementReport;
                                                            report.backend.remoteHost = remoteCard.host;
                                                            report.openFor(remoteCard.measurement.id,
                                                                remoteCard.measurement.state === "recorded", []);
                                                        }
                                                    }
                                                    Design.Button {
                                                        objectName: "remoteStart"
                                                        text: qsTr("Start")
                                                        width: Math.min(implicitWidth, parent.width)
                                                        visible: remoteCard.measurement.state === "recording-requested" &&
                                                                 (!remoteCard.recording || !remoteCard.recording.state)
                                                        enabled: remoteCard.snapshot.controlEnabled === true && !!remoteCard.host &&
                                                                 remoteCard.host.connectionState === "connected" &&
                                                                 remoteCard.snapshot.workerState === "ready" &&
                                                                 remoteCard.measurement.state === "recording-requested" &&
                                                                 !remoteCard.waitingForWorker &&
                                                                 (!remoteCard.recording || !["measurement-start", "measurement-stop"].includes(remoteCard.recording.pendingCommand)) &&
                                                                 (!remoteCard.recording || !remoteCard.recording.state)
                                                        onClicked: { remoteCard.commandFailure = ""; remoteConfirm.openFor(remoteCard.host, remoteCard.measurement, "startRecording"); }
                                                    }
                                                    Design.Button {
                                                        objectName: "remoteStop"
                                                        text: qsTr("Stop")
                                                        width: Math.min(implicitWidth, parent.width)
                                                        visible: remoteCard.measurement.state === "recording-requested" &&
                                                                 !!remoteCard.recording &&
                                                                 ["starting", "recording", "persistence-error"].includes(remoteCard.recording.state)
                                                        enabled: remoteCard.snapshot.controlEnabled === true && !!remoteCard.host &&
                                                                 remoteCard.host.connectionState === "connected" &&
                                                                 remoteCard.snapshot.workerState === "ready" &&
                                                                 !!remoteCard.recording &&
                                                                 workspace.recordingFresh(remoteCard.recording, remoteCard.host, remoteCard.measurement.id) &&
                                                                 remoteCard.recording.state === "recording" &&
                                                                 !["measurement-start", "measurement-stop"].includes(remoteCard.recording.pendingCommand) &&
                                                                 !remoteCard.waitingForWorker
                                                        onClicked: { remoteCard.commandFailure = ""; remoteConfirm.openFor(remoteCard.host, remoteCard.measurement, "stopRecording"); }
                                                    }
                                                }
                                                Design.Label {
                                                    Layout.fillWidth: true
                                                    visible: text.length > 0
                                                    text: remoteCard.commandFailure || (remoteCard.commandMessage +
                                                        (remoteCard.commandState === "unknown" ?
                                                            " " + qsTr("Open Live to review before retrying.") : ""))
                                                    wrapMode: Text.Wrap
                                                }
                                            }
                                        }
                                    }
                        ColumnLayout {
                            objectName: "measurementEmptyState"
                            Layout.fillWidth: true
                            Layout.topMargin: 48
                            visible: !workspace.remoteContext && !workspace.remoteMeasurementId && workspace.localJobMeasurements.length === 0
                            spacing: 10
                            Design.Label {
                                Layout.alignment: Qt.AlignHCenter
                                text: qsTr("No measurements yet")
                                font.pixelSize: Design.Theme.fontSizeHeading
                                font.weight: Font.DemiBold
                            }
                            Design.Label {
                                Layout.alignment: Qt.AlignHCenter
                                Layout.maximumWidth: 420
                                horizontalAlignment: Text.AlignHCenter
                                text: workspace.contextJob && (workspace.contextJob.points || []).length ?
                                    qsTr("Start a measurement for “%1”. Calibration and location correction follow in the preparation.").arg(workspace.contextJob.name) :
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
                                onClicked: workspace.beginPreparation()
                            }
                            Design.ToolButton {
                                objectName: "observeWithoutRecording"
                                Layout.alignment: Qt.AlignHCenter
                                text: qsTr("Observe live without recording")
                                onClicked: workspace.observeLive()
                            }
                        }
                        Item { implicitHeight: 20 }
                    }
                }
                PreparationPane {
                    id: preparation
                    mode: workspace.page === "setup" ? "setup" : "measurement"
                    backend: workspaceProxy
                    Binding {
                        target: preparation
                        property: "selectedJobId"
                        value: workspace.remoteContext ? workspace.selectedRemoteJobId : workspace.selectedJobId
                    }
                    // A Binding: the pane assigns this itself when a measurement is picked inside it,
                    // which would otherwise detach it from the sidebar selection.
                    Binding {
                        target: preparation
                        property: "selectedMeasurementId"
                        value: workspace.remoteContext ? workspace.currentRemoteMeasurementId : workspace.selectedMeasurementId
                    }
                    onContextWarning: function(warning: string): void { workspace.contextWarning = warning; }
                    onSelectedJobIdChanged: {
                        if (workspace.remoteContext)
                            workspace.selectedRemoteJobId = selectedJobId;
                        else
                            workspace.selectedJobId = selectedJobId;
                    }
                    onMeasurementSelected: function(id) {
                        if (workspace.remoteContext) {
                            workspace.selectRemoteMeasurement(workspace.remoteBackend, id);
                            workspace.showPage("preparation");
                        } else {
                            workspace.selectMeasurement(id);
                        }
                    }
                    onLiveRequested: function(id) {
                        if (workspace.remoteContext)
                            workspace.selectRemoteMeasurement(workspace.remoteBackend, id);
                        else
                            workspace.selectMeasurement(id);
                        workspace.showPage("live");
                    }
                    onHistoryRequested: function(id) {
                        if (workspace.remoteContext)
                            workspace.selectRemoteMeasurement(workspace.remoteBackend, id);
                        else
                            workspace.selectMeasurement(id);
                        workspace.showPage("history");
                    }
                }
                Dashboard {
                    id: dashboard
                    measurement: workspace.currentRemoteMeasurementId ? workspace.remoteSelectedMeasurement : workspace.selectedMeasurement
                    backend: workspaceProxy
                    jobProfile: !workspace.remoteContext && workspace.selectedJob ? workspace.selectedJob.profile : null
                    history: workspace.page === "history" ||
                             (workspace.page === "events" && !!measurement && measurement.state === "recorded")
                    layoutInHeader: !workspace.remoteMeasurementId
                    selectedPointId: workspace.selectedPointId
                    eventMarkers: eventReview.point && point.id === eventReview.point.id ? eventReview.markers : []
                    markerCoverage: eventReview.markerCoverage
                    onVerificationRequested: workspace.retryVerification(workspace.selectedMeasurementId)
                    onHistoryRequested: workspace.showPage("history")
                    onPointSelected: function(measurementPointId) { workspace.selectedPointId = measurementPointId; }
                    onEventRequested: function(marker) {
                        workspace.showPage("events");
                        if (marker.kind === "clip")
                            eventReview.selectClip(marker.id);
                    }
                }
                EventReview {
                    id: eventReview
                    measurement: workspace.currentRemoteMeasurementId ? workspace.remoteSelectedMeasurement : workspace.selectedMeasurement
                    backend: workspaceProxy
                    player: EventAudioPlayer
                    measurementPointId: workspace.selectedPointId
                    active: workspace.page === "live" || workspace.page === "events" || workspace.page === "history"
                    onPointChosen: function(id) { workspace.selectedPointId = id; }
                    onReportRequested: function(clips) {
                        if (workspace.selectedMeasurement && !workspace.remoteContext)
                            eventReport.openFor(workspace.selectedMeasurement.id, true, clips);
                    }
                }
            }
        }
    }
    MeasurementReport { id: eventReport; objectName: "eventAudioReportDialog"; backend: workspaceProxy }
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
        remoteHost: workspace.contextHost
    }
    function measurementState(measurement: var): string {
        const recording = localProxy.recordings[measurement.id] || null;
        if (measurement.state === "recorded")
            return qsTr("Archive verified");
        if (measurement.state === "preparing")
            return qsTr("Preparation · not recording");
        if (measurement.state === "cancelled")
            return qsTr("Cancelled");
        if (localProxy.workerState !== "ready")
            return qsTr("Recording state unknown");
        if (!recording)
            return qsTr("Awaiting capture confirmation");
        switch (recording.state) {
        case "recording": return workspace.recordingFresh(recording) ? qsTr("Recording") : qsTr("Recording · outdated data");
        case "starting": return qsTr("Starting");
        case "stopped": return qsTr("Stopped · verifying archive");
        case "incomplete": return qsTr("Incomplete · verifying archive");
        case "failed": return qsTr("Recording failed");
        case "interrupted": return qsTr("Recording interrupted · can be deleted");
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
        title: qsTr("Delete “%1”?").arg(workspace.deletionName)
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
                    MeasurementWorkspace.deleteMeasurement(workspace.deletionId);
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
                    if (enabled && MeasurementWorkspace.renameMeasurement(workspace.selectedMeasurementId, nameField.text))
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
