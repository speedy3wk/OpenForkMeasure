pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as Basic
import QtQuick.Controls.Material
import QtQuick.Layouts
import "../Design" as Design
import "../elements" as Elements

Design.Pane {
    id: workspace
    objectName: "measurementWorkspacePane"
    padding: 0
    property string selectedJobId: ""
    property string selectedSessionId: ""
    property string selectedPointId: ""
    property string page: "overview"
    property bool focusMode: false
    property int sidebarWidth: 230
    readonly property bool compactNavigation: width < Math.max(700,
        Math.max(newLocalMeasurement.implicitWidth,
                 remoteBackend && !remoteSessionId ? newRemoteMeasurement.implicitWidth : 0) +
        sidebar.padding * 2 + 420)
    property string deletionId: ""
    property string deletionName: ""
    property int nowSeconds: Math.floor(Date.now() / 1000)
    readonly property string observerId: "workspace-" + Date.now() + "-" + Math.random()
    property var observedIds: []
    property var verificationAttempts: ({})
    property var verificationErrors: ({})
    property var remoteHostContext: null
    property string remoteSessionId: ""
    property var selectedRemoteHost: null
    property string selectedRemoteSessionId: ""
    property string selectedRemoteJobId: ""
    property bool remotePreparationContext: false
    property bool remoteInitialPagePending: false
    readonly property var localWorkspace: measurementWorkspace
    readonly property var audioPlayer: typeof eventAudioPlayer !== "undefined" ? eventAudioPlayer : null
    readonly property string currentRemoteSessionId: remoteSessionId || selectedRemoteSessionId
    readonly property bool remoteContext: !!currentRemoteSessionId || remotePreparationContext
    readonly property var remoteBackend: remoteSessionId ? remoteHostContext : remoteContext ? selectedRemoteHost :
        (typeof remoteClient !== "undefined" ? remoteClient.selectedHost : null)
    readonly property var remoteSnapshot: remoteBackend ? remoteBackend.workspaceSnapshot : ({})
    readonly property var remoteSelectedSession: (remoteSnapshot.sessions || []).find(function(session) {
        return session.id === workspace.currentRemoteSessionId;
    }) || null
    readonly property var remoteSidebarEntries: {
        const hosts = remoteSessionId ? (remoteHostContext ? [remoteHostContext] : []) :
            (typeof remoteClient !== "undefined" ? remoteClient.hosts : []);
        const entries = [];
        for (const host of hosts) {
            for (const session of host.workspaceSnapshot.sessions || []) {
                if (!remoteSessionId || session.id === remoteSessionId)
                    entries.push({host: host, session: session});
            }
        }
        return entries;
    }
    readonly property var overviewRemoteEntries: {
        if (!remoteContext)
            return compactNavigation ? remoteSidebarEntries : [];
        return (remoteSnapshot.sessions || []).filter(function(session) {
            return remoteSessionId ? session.id === remoteSessionId : session.jobId === selectedRemoteJobId;
        }).map(function(session) { return {host: remoteBackend, session: session}; });
    }
    readonly property string visibleError: remoteSessionId ? "" : verificationErrors[selectedSessionId] || (
        Object.keys(verificationErrors).some(function(id) { return verificationErrors[id] === measurementWorkspace.lastError; }) ? "" : measurementWorkspace.lastError)
    readonly property var selectedJob: measurementWorkspace.jobs.find(function(job) { return job.id === selectedJobId; }) || null
    readonly property var selectedSession: measurementWorkspace.sessions.find(function(session) { return session.id === selectedSessionId; }) || null
    readonly property var contextJobs: remoteContext ? remoteSnapshot.jobs || [] : measurementWorkspace.jobs
    readonly property string contextJobId: remoteContext ? selectedRemoteJobId : selectedJobId
    readonly property var contextJob: contextJobs.find(function(job) { return job.id === contextJobId; }) || null
    readonly property var localJobSessions: measurementWorkspace.sessions.filter(function(session) {
        return session.jobId === workspace.selectedJobId;
    })
    readonly property bool deletable: {
        if (!selectedSession)
            return false;
        if (selectedSession.state !== "recording-requested")
            return true;
        const data = measurementWorker.recordings[selectedSessionId];
        return measurementWorker.connectionState === "ready" && !!data && data.fresh === true &&
            (data.state === "stopped" || data.state === "incomplete" || data.state === "failed");
    }
    signal newWindowRequested(string jobId, string sessionId)
    signal newRemoteWindowRequested(var host, string sessionId)
    QtObject {
        id: remoteWorkspace
        readonly property bool ready: !!workspace.remoteBackend &&
                                      workspace.remoteBackend.connectionState === "connected" &&
                                      workspace.remoteSnapshot.controlEnabled === true
        readonly property var jobs: workspace.remoteSnapshot.jobs || []
        readonly property var sessions: workspace.remoteSnapshot.sessions || []
        readonly property var profiles: workspace.remoteSnapshot.profiles || []
        readonly property var metricCatalog: workspace.remoteSnapshot.metricCatalog || []
        property string lastError: ""
        function initialize() { return true; }
        function reload() { return true; }
    }
    QtObject {
        id: remoteWorker
        readonly property string connectionState: workspace.remoteBackend &&
            workspace.remoteBackend.connectionState === "connected" ? workspace.remoteSnapshot.workerState || "disconnected" : "disconnected"
        readonly property var recordings: workspace.remoteSnapshot.recordings || ({})
        readonly property var status: workspace.remoteSnapshot.workerStatus || ({})
        readonly property string lastError: ""
        function recordingFor(id) { return recordings[id] || {}; }
        function observeRecording(id, observer) {}
        function releaseRecording(id, observer) {}
    }
    Loader {
        id: remoteReportLoader
        active: false
        sourceComponent: PreparationReport {
            objectName: "remotePreparationReportDialog"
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
    onPageChanged: if (page !== "live") focusMode = false
    function recordingFresh(recording, host = null, sessionId = "") {
        if (!recording || recording.fresh !== true || !recording.lastUpdateUtc)
            return false;
        if (host) {
            const age = host.recordingStatusAgeMs(sessionId);
            return nowSeconds > 0 && age >= 0 && age < 5000;
        }
        return nowSeconds - Math.floor(new Date(recording.lastUpdateUtc).getTime() / 1000) < 5;
    }

    function selectFirstJob() {
        if (!measurementWorkspace.jobs.some(function(job) { return job.id === selectedJobId; })) {
            const first = measurementWorkspace.jobs.find(function(job) { return job.state === "draft"; });
            selectedJobId = first ? first.id : measurementWorkspace.jobs.length ? measurementWorkspace.jobs[0].id : "";
        }
    }
    function selectFirstPoint() {
        const session = currentRemoteSessionId ? remoteSelectedSession : selectedSession;
        const points = session ? session.points || [] : [];
        if (!points.some(function(point) { return point.id === workspace.selectedPointId; }))
            selectedPointId = points.length ? points[0].id : "";
    }
    function selectJob(id) {
        if (remoteContext) {
            selectedRemoteJobId = id;
            selectedRemoteSessionId = "";
            remotePreparationContext = true;
        } else {
            selectedJobId = id;
            selectedSessionId = "";
        }
        page = "overview";
    }
    function sessionPage(session) {
        return session && session.state === "preparing" ? "preparation" :
            session && session.state === "recorded" ? "history" : "live";
    }
    function selectSession(id) {
        selectedRemoteSessionId = "";
        selectedRemoteHost = null;
        remotePreparationContext = false;
        selectedSessionId = id;
        const session = measurementWorkspace.sessions.find(function(s) { return s.id === id; });
        if (session) {
            selectedJobId = session.jobId;
            page = sessionPage(session);
        }
    }
    function selectRemoteSession(host, id) {
        if (!host || (remoteSessionId && (host !== remoteHostContext || id !== remoteSessionId)))
            return;
        selectedRemoteHost = host;
        selectedRemoteSessionId = id;
        remotePreparationContext = true;
        selectedSessionId = "";
        const session = (host.workspaceSnapshot.sessions || []).find(function(s) { return s.id === id; });
        selectedRemoteJobId = session ? session.jobId : "";
        page = sessionPage(session);
    }
    function initializeRemotePage() {
        if (remoteSessionId && remoteInitialPagePending && remoteSelectedSession) {
            page = sessionPage(remoteSelectedSession);
            remoteInitialPagePending = false;
        }
    }
    function updateSubscriptions() {
        const ids = remoteSessionId ? [] : measurementWorkspace.sessions.filter(function(s) { return s.state === "recording-requested"; }).map(function(s) { return s.id; });
        for (const id of observedIds)
            if (ids.indexOf(id) < 0)
                measurementWorker.releaseRecording(id, observerId);
        for (const id of ids)
            if (observedIds.indexOf(id) < 0)
                measurementWorker.observeRecording(id, observerId);
        observedIds = ids;
    }
    function verifyCompleted() {
        if (remoteSessionId || measurementWorker.connectionState !== "ready")
            return;
        for (const session of measurementWorkspace.sessions) {
            if (session.state !== "recording-requested")
                continue;
            const recording = measurementWorker.recordings[session.id];
            if (!recording || recording.fresh !== true || (recording.state !== "stopped" && recording.state !== "incomplete") || !recording.directory)
                continue;
            if (verificationAttempts[session.id] === recording.directory)
                continue;
            const attempts = Object.assign({}, verificationAttempts);
            attempts[session.id] = recording.directory;
            verificationAttempts = attempts;
            const imported = measurementWorkspace.importRecordedSession(session.id, recording.directory);
            const errors = Object.assign({}, verificationErrors);
            if (imported) {
                delete errors[session.id];
                if (workspace.selectedSessionId === session.id && workspace.page === "live")
                    workspace.page = "history";
            } else {
                errors[session.id] = measurementWorkspace.lastError;
            }
            verificationErrors = errors;
        }
    }
    function retryVerification(id) {
        const attempts = Object.assign({}, verificationAttempts);
        delete attempts[id];
        verificationAttempts = attempts;
        verifyCompleted();
    }
    function beginPreparation() {
        selectedRemoteSessionId = "";
        selectedRemoteHost = null;
        remotePreparationContext = false;
        page = "preparation";
        selectedSessionId = "";
        selectFirstJob();
        if (selectedJob && selectedJob.state !== "draft") {
            const draft = measurementWorkspace.jobs.find(function(job) { return job.state === "draft"; });
            selectedJobId = draft ? draft.id : "";
        }
        if (!selectedJob)
            preparation.createJob();
        else if (selectedJob && !selectedJob.points.length)
            preparation.addPoint();
        else
            preparation.prepareNew();
    }
    function beginRemotePreparation() {
        const host = remoteBackend;
        if (!host || host.connectionState !== "connected" || !host.workspaceSnapshot.controlEnabled)
            return;
        const previousJobId = selectedRemoteHost === host ? selectedRemoteJobId : "";
        selectedRemoteHost = host;
        selectedRemoteSessionId = "";
        remotePreparationContext = true;
        selectedSessionId = "";
        const jobs = host.workspaceSnapshot.jobs || [];
        const job = jobs.find(function(entry) { return entry.id === previousJobId && entry.state === "draft"; }) ||
            jobs.find(function(entry) { return entry.state === "draft"; }) || null;
        selectedRemoteJobId = job ? job.id : "";
        page = "preparation";
        Qt.callLater(function() {
            if (workspace.remoteBackend !== host || workspace.selectedRemoteJobId !== (job ? job.id : ""))
                return;
            if (!job)
                preparation.createJob();
            else if (!job.points.length)
                preparation.addPoint();
            else
                preparation.prepareNew();
        });
    }
    onRemoteSelectedSessionChanged: {
        if (remoteSelectedSession) {
            selectedRemoteJobId = remoteSelectedSession.jobId;
            initializeRemotePage();
        }
        selectFirstPoint();
    }
    onSelectedSessionChanged: selectFirstPoint()
    onCurrentRemoteSessionIdChanged: selectFirstPoint()
    onRemoteSessionIdChanged: {
        updateSubscriptions();
        remoteInitialPagePending = !!remoteSessionId;
        if (remoteSessionId) {
            page = "live";
            initializeRemotePage();
        }
    }
    Component.onCompleted: {
        if (measurementWorkspace.initialize() && !remoteSessionId)
            measurementWorkspace.ensureDefaultJob();
        selectFirstJob();
        updateSubscriptions();
        if (selectedSessionId)
            selectSession(selectedSessionId);
        if (remoteSessionId) {
            remoteInitialPagePending = true;
            initializeRemotePage();
        }
    }
    Component.onDestruction: {
        for (const id of observedIds)
            measurementWorker.releaseRecording(id, observerId);
    }
    Connections {
        target: measurementWorkspace
        function onJobsChanged() { workspace.selectFirstJob(); }
        function onSessionsChanged() {
            if (workspace.selectedSessionId && !workspace.selectedSession) {
                workspace.selectedSessionId = "";
                workspace.page = "overview";
            }
            Qt.callLater(workspace.updateSubscriptions);
            if (workspace.page === "live" && workspace.selectedSession && workspace.selectedSession.state === "recorded")
                workspace.page = "history";
            Qt.callLater(workspace.verifyCompleted);
        }
    }
    Connections {
        target: measurementWorker
        function onRecordingsChanged() { Qt.callLater(workspace.verifyCompleted); }
    }

    SplitView {
        anchors.fill: parent
        orientation: Qt.Horizontal
        handle: Elements.ResizeHandle { vertical: true }
        Design.Pane {
            id: sidebar
            objectName: "measurementSidebar"
            visible: !workspace.compactNavigation && !workspace.focusMode
            SplitView.preferredWidth: workspace.sidebarWidth
            SplitView.minimumWidth: 170
            SplitView.maximumWidth: Math.min(440, Math.max(170, workspace.width - 360))
            onWidthChanged: if (visible && width > 0) workspace.sidebarWidth = Math.round(width)
            padding: 12
            background: Rectangle {
                color: Design.Theme.surface
                border.color: Design.Theme.border
            }
            ColumnLayout {
                anchors.fill: parent
                spacing: 12
                Design.Label {
                    objectName: "measurementSidebarTitle"
                    text: qsTr("Measurements")
                    font.pixelSize: 18
                    font.bold: true
                }
                Design.Button {
                    id: newRemoteMeasurement
                    objectName: "newRemoteMeasurement"
                    Layout.leftMargin: 16
                    visible: !workspace.remoteSessionId && !!workspace.remoteBackend
                    enabled: visible && !!workspace.remoteBackend && workspace.remoteBackend.connectionState === "connected" &&
                             workspace.remoteSnapshot.controlEnabled === true
                    text: qsTr("Prepare on selected host")
                    onClicked: workspace.beginRemotePreparation()
                }
                Design.Button {
                    Layout.fillWidth: true
                    text: qsTr("Overview")
                    objectName: "measurementOverview"
                    highlighted: workspace.page === "overview"
                    onClicked: workspace.page = "overview"
                }
                Design.Button {
                    id: newLocalMeasurement
                    objectName: "newLocalMeasurement"
                    Layout.fillWidth: true
                    text: qsTr("New measurement")
                    visible: !workspace.remoteSessionId
                    enabled: measurementWorkspace.ready
                    onClicked: workspace.beginPreparation()
                }
                ListView {
                    id: sessionList
                    Layout.fillWidth: true
                    visible: count > 0
                    Layout.fillHeight: visible
                    model: workspace.remoteSessionId ? [] : workspace.localJobSessions
                    spacing: 4
                    clip: true
                    ScrollBar.vertical: ScrollBar {}
                    delegate: ItemDelegate {
                        id: entry
                        required property var modelData
                        width: sessionList.width
                        highlighted: modelData.id === workspace.selectedSessionId && workspace.page !== "overview"
                        background: Rectangle {
                            radius: Design.Theme.radius
                            color: entry.highlighted ? Design.Theme.selection : entry.hovered ? Design.Theme.raised : "transparent"
                            border.color: entry.activeFocus ? Design.Theme.accent : "transparent"
                        }
                        contentItem: ColumnLayout {
                            Design.Label {
                                Layout.fillWidth: true
                                text: entry.modelData.displayName || entry.modelData.name
                                font.bold: true
                                elide: Text.ElideRight
                            }
                            Design.Label {
                                Layout.fillWidth: true
                                font.pixelSize: 11
                                color: Design.Theme.secondary
                                text: workspace.sessionState(entry.modelData)
                                elide: Text.ElideRight
                            }
                        }
                        onClicked: workspace.selectSession(modelData.id)
                    }
                }
                Design.Label {
                    visible: workspace.remoteSidebarEntries.length > 0
                    text: qsTr("Remote sessions")
                    font.bold: true
                }
                ListView {
                    id: remoteSessionList
                    objectName: "remoteSessionList"
                    visible: workspace.remoteSidebarEntries.length > 0
                    Layout.fillWidth: true
                    Layout.fillHeight: visible
                    clip: true
                    model: workspace.remoteSidebarEntries
                    ScrollBar.vertical: ScrollBar {}
                    delegate: ItemDelegate {
                        id: remoteEntry
                        objectName: "remoteSidebarSession"
                        required property var modelData
                        width: remoteSessionList.width
                        highlighted: modelData.host === workspace.remoteBackend &&
                                     modelData.session.id === workspace.currentRemoteSessionId
                        contentItem: ColumnLayout {
                            Design.Label {
                                Layout.fillWidth: true
                                text: remoteEntry.modelData.session.displayName || remoteEntry.modelData.session.name
                                font.bold: true
                                elide: Text.ElideRight
                            }
                            Design.Label {
                                Layout.fillWidth: true
                                font.pixelSize: 11
                                color: Design.Theme.secondary
                                text: remoteEntry.modelData.host.peerHost + ":" + remoteEntry.modelData.host.peerPort +
                                      " · " + remoteEntry.modelData.host.connectionState
                                elide: Text.ElideRight
                            }
                        }
                        onClicked: workspace.selectRemoteSession(modelData.host, modelData.session.id)
                    }
                }
                Item {
                    Layout.fillHeight: true
                    visible: !sessionList.visible && !remoteSessionList.visible
                }
                Design.Label {
                    Layout.fillWidth: true
                    visible: !workspace.remoteSessionId
                    text: measurementWorker.connectionState === "ready" ? qsTr("Input connected") : measurementWorker.connectionState === "disconnected" ? qsTr("Input not connected") : qsTr("Input: %1").arg(measurementWorker.connectionState)
                    color: Design.Theme.secondary
                    wrapMode: Text.WordWrap
                }
                Design.ToolButton {
                    Layout.fillWidth: true
                    text: qsTr("Measurement methods & limits")
                    onClicked: limits.open()
                }
            }
        }
        ColumnLayout {
            SplitView.fillWidth: true
            SplitView.minimumWidth: 320
            spacing: 0
            Design.Pane {
                Layout.fillWidth: true
                padding: 16
                RowLayout {
                    anchors.fill: parent
                    Design.ToolButton {
                        text: qsTr("Overview")
                        font.pixelSize: 14
                        visible: workspace.compactNavigation && !workspace.focusMode
                        onClicked: workspace.page = "overview"
                    }
                    Design.Label {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: workspace.page === "overview" ? qsTr("Overview") : workspace.remoteSelectedSession ?
                              workspace.remoteSelectedSession.displayName || workspace.remoteSelectedSession.name :
                              workspace.selectedSession ? workspace.selectedSession.displayName || workspace.selectedSession.name : qsTr("Preparation")
                        font.pixelSize: 23
                        font.bold: true
                        elide: Text.ElideRight
                    }
                    Design.ToolButton {
                        objectName: "stopEventAudioGlobal"
                        text: qsTr("Stop audio")
                        font.pixelSize: 14
                        visible: eventReview.playerBusy
                        onClicked: workspace.audioPlayer.stop()
                    }
                    Design.ToolButton {
                        objectName: "measurementFocus"
                        font.pixelSize: 14
                        text: workspace.focusMode ? qsTr("Leave focus") : qsTr("Focus")
                        visible: workspace.page === "live"
                        checked: workspace.focusMode
                        onClicked: workspace.focusMode = !workspace.focusMode
                    }
                    Design.ToolButton {
                        text: qsTr("Rename")
                        font.pixelSize: 14
                        visible: !!workspace.selectedSession && workspace.page !== "overview" && !workspace.focusMode && workspace.width >= 800
                        onClicked: {
                            nameField.text = workspace.selectedSession.displayName || workspace.selectedSession.name;
                            rename.open();
                        }
                    }
                    Design.ToolButton {
                        text: workspace.width < 800 ? qsTr("Window") : qsTr("Open in own window")
                        font.pixelSize: 14
                        visible: !!workspace.selectedSession && workspace.page !== "overview" && !workspace.focusMode && workspace.width >= 800
                        onClicked: workspace.newWindowRequested(workspace.selectedJobId, workspace.selectedSessionId)
                    }
                    Design.ToolButton {
                        objectName: "deleteMeasurement"
                        text: qsTr("Delete")
                        font.pixelSize: 14
                        visible: !!workspace.selectedSession && workspace.page !== "overview" && !workspace.focusMode && workspace.width >= 800
                        enabled: workspace.deletable
                        onClicked: workspace.confirmDeletion()
                    }
                    Design.ToolButton {
                        id: actionsButton
                        text: qsTr("Actions")
                        font.pixelSize: 14
                        visible: !!workspace.selectedSession && workspace.page !== "overview" && !workspace.focusMode && workspace.width < 800
                        onClicked: actions.open()
                        Menu {
                            id: actions
                            y: actionsButton.height
                            MenuItem {
                                text: qsTr("Rename")
                                onTriggered: {
                                    nameField.text = workspace.selectedSession.displayName || workspace.selectedSession.name;
                                    rename.open();
                                }
                            }
                            MenuItem {
                                text: qsTr("Open in own window")
                                onTriggered: workspace.newWindowRequested(workspace.selectedJobId, workspace.selectedSessionId)
                            }
                            MenuItem {
                                text: qsTr("Delete measurement")
                                enabled: workspace.deletable
                                onTriggered: workspace.confirmDeletion()
                            }
                        }
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                Layout.bottomMargin: 8
                visible: !workspace.focusMode && !workspace.remoteSessionId
                Design.Label { text: qsTr("Job"); color: Design.Theme.secondary }
                Design.ComboBox {
                    objectName: "measurementJobSelector"
                    Layout.fillWidth: true
                    model: workspace.contextJobs
                    textRole: "name"
                    currentIndex: workspace.contextJobs.findIndex(function(job) { return job.id === workspace.contextJobId; })
                    Accessible.name: qsTr("Select measurement job")
                    onActivated: function(index) { workspace.selectJob(workspace.contextJobs[index].id); }
                }
            }
            Flow {
                Layout.fillWidth: true
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                visible: workspace.page !== "overview" && !workspace.focusMode
                spacing: 2
                Repeater {
                    model: [qsTr("Preparation"), qsTr("Live"), qsTr("Events"), qsTr("History")]
                    delegate: Design.ToolButton {
                        objectName: "measurementPage_" + targetPage
                        font.pixelSize: 14
                        required property string modelData
                        required property int index
                        readonly property string targetPage: ["preparation", "live", "events", "history"][index]
                        text: modelData
                        checkable: true
                        checked: workspace.page === targetPage
                        onClicked: workspace.page = targetPage
                    }
                }
            }
            Design.Label {
                Layout.fillWidth: true
                Layout.margins: 12
                visible: workspace.visibleError.length > 0
                text: workspace.visibleError
                color: Design.Theme.danger
                wrapMode: Text.WordWrap
                Accessible.role: Accessible.AlertMessage
            }
            Design.Label {
                Layout.fillWidth: true
                Layout.leftMargin: 16
                visible: !!workspace.audioPlayer && workspace.audioPlayer.state === "error" &&
                         workspace.page !== "events"
                text: workspace.audioPlayer ? workspace.audioPlayer.lastError : ""
                color: Design.Theme.danger
                wrapMode: Text.WordWrap
                Accessible.role: Accessible.AlertMessage
            }
            Design.Label {
                objectName: "remoteContextStatus"
                Layout.fillWidth: true
                Layout.leftMargin: 16
                visible: workspace.remoteContext && !!workspace.remoteBackend
                text: workspace.remoteBackend ? qsTr("%1:%2 · %3 · %4 · last update %5")
                    .arg(workspace.remoteBackend.peerHost).arg(workspace.remoteBackend.peerPort)
                    .arg(workspace.remoteBackend.connectionState)
                    .arg(workspace.remoteSnapshot.controlEnabled ? qsTr("control granted") : qsTr("read-only"))
                    .arg(workspace.remoteSnapshot.lastUpdateUtc ?
                         Qt.formatDateTime(new Date(workspace.remoteSnapshot.lastUpdateUtc), Qt.DefaultLocaleShortDate) :
                         qsTr("unavailable")) : ""
                color: Design.Theme.secondary
                wrapMode: Text.Wrap
            }
            StackLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.fillHeight: true
                currentIndex: workspace.page === "overview" ? 0 : workspace.page === "preparation" ? 1 :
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
                            Layout.margins: 16
                            visible: !!workspace.contextJob
                            text: workspace.contextJob ?
                                qsTr("%1 · %2 · %3")
                                    .arg(workspace.contextJob.name)
                                    .arg((workspace.contextJob.points || []).length === 1 ?
                                         qsTr("1 measurement point") :
                                         qsTr("%1 measurement points").arg((workspace.contextJob.points || []).length))
                                    .arg(workspace.contextJob.profile.name) : ""
                            font.pixelSize: 18
                            font.bold: true
                            wrapMode: Text.WordWrap
                        }
                        Design.Button {
                            Layout.margins: 16
                            text: qsTr("New measurement")
                            visible: workspace.compactNavigation && !workspace.remoteSessionId
                            enabled: measurementWorkspace.ready
                            onClicked: workspace.beginPreparation()
                        }
                        Design.Button {
                            objectName: "newRemoteMeasurementCompact"
                            Layout.margins: 16
                            text: qsTr("Prepare on selected host")
                            visible: workspace.compactNavigation && !workspace.remoteSessionId && !!workspace.remoteBackend
                            enabled: visible && !!workspace.remoteBackend && workspace.remoteBackend.connectionState === "connected" &&
                                     workspace.remoteSnapshot.controlEnabled === true
                            onClicked: workspace.beginRemotePreparation()
                        }
                        Repeater {
                            model: workspace.remoteContext ? [] : workspace.localJobSessions
                            delegate: Design.Frame {
                                id: card
                                objectName: "localSessionCard"
                                required property var modelData
                                Layout.fillWidth: true
                                Layout.margins: 12
                                ColumnLayout {
                                    width: parent.width
                                    RowLayout {
                                        Layout.fillWidth: true
                                        Design.Label {
                                            Layout.fillWidth: true
                                            text: card.modelData.displayName || card.modelData.name
                                            font.pixelSize: 18
                                            font.bold: true
                                            elide: Text.ElideRight
                                        }
                                        Design.Button {
                                            text: qsTr("Open")
                                            onClicked: workspace.selectSession(card.modelData.id)
                                        }
                                    }
                                    Design.Label {
                                        Layout.fillWidth: true
                                        text: workspace.sessionState(card.modelData)
                                        color: Design.Theme.secondary
                                        wrapMode: Text.WordWrap
                                    }
                                    Design.Label {
                                        Layout.fillWidth: true
                                        visible: !!workspace.verificationErrors[card.modelData.id]
                                        text: workspace.verificationErrors[card.modelData.id] || ""
                                        color: Design.Theme.danger
                                        wrapMode: Text.WordWrap
                                    }
                                    LiveLevels {
                                        Layout.fillWidth: true
                                        compact: true
                                        visible: Object.keys(point).length > 0
                                        pointName: ""
                                        point: {
                                            const data = measurementWorker.recordings[card.modelData.id];
                                            const points = data ? data.points || [] : card.modelData.recordingEvidence.points || [];
                                            return points[0] || {};
                                        }
                                        profileRules: {
                                            const data = measurementWorker.recordings[card.modelData.id];
                                            const result = card.modelData.state === "recorded" ? card.modelData.profileAssessment :
                                                data && data.points ? measurementWorkspace.assessRecording(card.modelData.id, data.points, current) : {};
                                            const assessmentPoint = (result.points || []).find(function(p) { return p.id === point.id; });
                                            return assessmentPoint ? assessmentPoint.rules || [] : [];
                                        }
                                        current: {
                                            const data = measurementWorker.recordings[card.modelData.id];
                                            return card.modelData.state === "recorded" || workspace.recordingFresh(data) && data.state === "recording" && measurementWorker.connectionState === "ready";
                                        }
                                    }
                                }
                            }
                        }
                                    Design.Label {
                                        Layout.fillWidth: true
                                        Layout.leftMargin: 16
                                        visible: workspace.remoteContext && !!workspace.remoteSnapshot.sessions && workspace.remoteSnapshot.sessions.length > 0
                                        text: workspace.remoteBackend ? qsTr("Remote · %1:%2 · %3 · %4")
                                              .arg(workspace.remoteBackend.peerHost).arg(workspace.remoteBackend.peerPort).arg(workspace.remoteBackend.connectionState)
                                              .arg(workspace.remoteSnapshot.controlEnabled ? qsTr("control granted") : qsTr("read-only")) : ""
                                        font.bold: true
                                    }
                                    Repeater {
                                        model: workspace.overviewRemoteEntries
                                        delegate: Design.Frame {
                                            id: remoteCard
                                            objectName: "remoteSessionCard"
                                            required property var modelData
                                            readonly property var host: modelData.host
                                            readonly property var session: modelData.session
                                            readonly property var snapshot: host ? host.workspaceSnapshot : ({})
                                            readonly property var recording: snapshot.recordings ?
                                                snapshot.recordings[session.id] || null : null
                                            readonly property var command: host ?
                                                (host.recordingCommands || {})[session.id] || ({}) : ({})
                                            readonly property string commandState: command.state || ""
                                            readonly property string commandMessage: command.message || ""
                                            readonly property bool waitingForWorker: command.busy === true
                                            property string commandFailure: ""
                                            Layout.fillWidth: true
                                            Layout.margins: 12
                                            ConfirmationDialog {
                                                id: remoteConfirm
                                                objectName: "remoteRecordingConfirmation"
                                                property var targetHost: null
                                                property string targetSessionId: ""
                                                property string targetName: ""
                                                property string targetAction: ""
                                                readonly property var targetCommand: targetHost ?
                                                    (targetHost.recordingCommands || {})[targetSessionId] || ({}) : ({})
                                                function openFor(host, session, action) {
                                                    targetHost = host;
                                                    targetSessionId = session.id;
                                                    targetName = session.displayName || session.name || "";
                                                    targetAction = action;
                                                    open();
                                                }
                                                title: targetAction === "startRecording" ? qsTr("Start remote recording?") : qsTr("Stop remote recording?")
                                                confirmText: targetAction === "startRecording" ? qsTr("Start recording") : qsTr("Stop recording")
                                                message: (targetAction === "startRecording" ? qsTr("Start %1 on the remote host?") :
                                                    qsTr("Stop %1 on the remote host? Other recordings continue.")).arg(targetName) +
                                                    (targetCommand.state === "acknowledged" ?
                                                        "\n\n" + qsTr("The previous request was not confirmed. Check the current recording status before retrying.") : "")
                                                onAccepted: {
                                                    if (!targetHost || targetHost !== remoteCard.host ||
                                                        targetSessionId !== remoteCard.session.id) {
                                                        remoteCard.commandFailure = qsTr("The selected remote session changed; no request was sent.");
                                                        return;
                                                    }
                                                    workspace.nowSeconds = Math.floor(Date.now() / 1000);
                                                    if (targetHost.connectionState !== "connected" ||
                                                        targetHost.workspaceSnapshot.controlEnabled !== true ||
                                                        targetHost.workspaceSnapshot.workerState !== "ready" ||
                                                        (remoteCard.recording &&
                                                         ["session-start", "session-stop"].includes(remoteCard.recording.pendingCommand)) ||
                                                        (targetAction === "stopRecording" &&
                                                            (!workspace.recordingFresh(remoteCard.recording, targetHost, targetSessionId) ||
                                                             remoteCard.recording.state !== "recording")) ||
                                                        (targetAction === "startRecording" &&
                                                            (remoteCard.session.state !== "recording-requested" ||
                                                             remoteCard.recording && !!remoteCard.recording.state))) {
                                                        remoteCard.commandFailure = qsTr("The remote recording status changed; review it before retrying.");
                                                        return;
                                                    }
                                                    const id = targetHost.workspaceCommand(targetAction,
                                                        {sessionId: targetSessionId, confirmed: true});
                                                    remoteCard.commandFailure = !id && targetCommand.busy !== true
                                                        ? qsTr("Remote control is unavailable.") : "";
                                                }
                                            }
                                            ColumnLayout {
                                                width: parent.width
                                                Design.Label {
                                                    Layout.fillWidth: true
                                                    text: remoteCard.session.displayName || remoteCard.session.name
                                                    font.pixelSize: 18
                                                    font.bold: true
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
                                                          : remoteCard.session.state || qsTr("Unknown")
                                                    color: Design.Theme.secondary
                                                }
                                                LiveLevels {
                                                    Layout.fillWidth: true
                                                    compact: true
                                                    visible: Object.keys(point).length > 0
                                                    pointName: ""
                                                    point: remoteCard.recording && remoteCard.recording.points ?
                                                               remoteCard.recording.points[0] || {} : ({})
                                                    current: remoteCard.host &&
                                                             remoteCard.host.connectionState === "connected" &&
                                                             workspace.recordingFresh(remoteCard.recording, remoteCard.host, remoteCard.session.id) &&
                                                             remoteCard.recording.state === "recording"
                                                }
                                                Flow {
                                                    Layout.fillWidth: true
                                                    spacing: 8
                                                    Design.Button {
                                                        objectName: "openRemoteSession"
                                                        text: qsTr("Open")
                                                        width: Math.min(implicitWidth, parent.width)
                                                        onClicked: workspace.selectRemoteSession(remoteCard.host, remoteCard.session.id)
                                                    }
                                                    Design.Button {
                                                        objectName: "remoteSessionWindow"
                                                        text: qsTr("Open in own window")
                                                        width: Math.min(implicitWidth, parent.width)
                                                        visible: !workspace.remoteSessionId
                                                        onClicked: workspace.newRemoteWindowRequested(remoteCard.host, remoteCard.session.id)
                                                    }
                                                    Design.Button {
                                                        objectName: "remoteReport"
                                                        text: qsTr("Export report")
                                                        width: Math.min(implicitWidth, parent.width)
                                                        enabled: remoteCard.host && remoteCard.host.connectionState === "connected" &&
                                                                 (remoteCard.session.state === "preparing" ||
                                                                  remoteCard.session.state === "recorded")
                                                        onClicked: {
                                                            remoteReportLoader.active = true;
                                                            remoteReportLoader.item.openFor(remoteCard.session.id,
                                                                remoteCard.session.state === "recorded", remoteCard.host);
                                                        }
                                                    }
                                                    Design.Button {
                                                        objectName: "remoteStart"
                                                        text: qsTr("Start")
                                                        width: Math.min(implicitWidth, parent.width)
                                                        visible: remoteCard.session.state === "recording-requested" &&
                                                                 (!remoteCard.recording || !remoteCard.recording.state)
                                                        enabled: remoteCard.snapshot.controlEnabled === true && !!remoteCard.host &&
                                                                 remoteCard.host.connectionState === "connected" &&
                                                                 remoteCard.snapshot.workerState === "ready" &&
                                                                 remoteCard.session.state === "recording-requested" &&
                                                                 !remoteCard.waitingForWorker &&
                                                                 (!remoteCard.recording || !["session-start", "session-stop"].includes(remoteCard.recording.pendingCommand)) &&
                                                                 (!remoteCard.recording || !remoteCard.recording.state)
                                                        onClicked: { remoteCard.commandFailure = ""; remoteConfirm.openFor(remoteCard.host, remoteCard.session, "startRecording"); }
                                                    }
                                                    Design.Button {
                                                        objectName: "remoteStop"
                                                        text: qsTr("Stop")
                                                        width: Math.min(implicitWidth, parent.width)
                                                        visible: remoteCard.session.state === "recording-requested" &&
                                                                 !!remoteCard.recording &&
                                                                 ["starting", "recording", "persistence-error"].includes(remoteCard.recording.state)
                                                        enabled: remoteCard.snapshot.controlEnabled === true && !!remoteCard.host &&
                                                                 remoteCard.host.connectionState === "connected" &&
                                                                 remoteCard.snapshot.workerState === "ready" &&
                                                                 !!remoteCard.recording &&
                                                                 workspace.recordingFresh(remoteCard.recording, remoteCard.host, remoteCard.session.id) &&
                                                                 remoteCard.recording.state === "recording" &&
                                                                 !["session-start", "session-stop"].includes(remoteCard.recording.pendingCommand) &&
                                                                 !remoteCard.waitingForWorker
                                                        onClicked: { remoteCard.commandFailure = ""; remoteConfirm.openFor(remoteCard.host, remoteCard.session, "stopRecording"); }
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
                        Design.Label {
                            Layout.fillWidth: true
                            Layout.margins: 24
                            visible: !measurementWorkspace.sessions.length &&
                                     !(workspace.remoteSnapshot.sessions && workspace.remoteSnapshot.sessions.length)
                            text: qsTr("Prepare a measurement, or observe an existing source in Live without recording.")
                            wrapMode: Text.WordWrap
                        }
                        Design.Button {
                            Layout.margins: 16
                            text: qsTr("Observe without recording")
                            visible: !workspace.remoteSessionId
                            onClicked: {
                                workspace.selectSession("");
                                workspace.page = "live";
                            }
                        }
                    }
                }
                PreparationPane {
                    id: preparation
                    workspaceBackend: workspace.remoteContext ? remoteWorkspace : workspace.localWorkspace
                    remoteHost: workspace.remoteContext ? workspace.remoteBackend : null
                    workerBackend: workspace.remoteContext ? remoteWorker : measurementWorker
                    Binding {
                        target: preparation
                        property: "selectedJobId"
                        value: workspace.remoteContext ? workspace.selectedRemoteJobId : workspace.selectedJobId
                    }
                    selectedSessionId: workspace.remoteContext ? workspace.currentRemoteSessionId : workspace.selectedSessionId
                    onSelectedJobIdChanged: {
                        if (workspace.remoteContext)
                            workspace.selectedRemoteJobId = selectedJobId;
                        else
                            workspace.selectedJobId = selectedJobId;
                    }
                    onMeasurementSelected: function(id) {
                        if (workspace.remoteContext) {
                            workspace.selectRemoteSession(workspace.remoteBackend, id);
                            workspace.page = "preparation";
                        } else {
                            workspace.selectSession(id);
                        }
                    }
                    onLiveRequested: function(id) {
                        if (workspace.remoteContext)
                            workspace.selectRemoteSession(workspace.remoteBackend, id);
                        else
                            workspace.selectSession(id);
                        workspace.page = "live";
                    }
                    onHistoryRequested: function(id) {
                        if (workspace.remoteContext)
                            workspace.selectRemoteSession(workspace.remoteBackend, id);
                        else
                            workspace.selectSession(id);
                        workspace.page = "history";
                    }
                }
                Dashboard {
                    id: dashboard
                    session: workspace.currentRemoteSessionId ? workspace.remoteSelectedSession : workspace.selectedSession
                    remoteHost: workspace.currentRemoteSessionId ? workspace.remoteBackend : null
                    history: workspace.page === "history" ||
                             (workspace.page === "events" && !!session && session.state === "recorded")
                    focusMode: workspace.focusMode
                    selectedPointId: workspace.selectedPointId
                    eventMarkers: eventReview.point && point.id === eventReview.point.id ? eventReview.markers : []
                    markerCoverage: eventReview.markerCoverage
                    onPreparationRequested: workspace.page = "preparation"
                    onVerificationRequested: workspace.retryVerification(workspace.selectedSessionId)
                    onHistoryRequested: workspace.page = "history"
                    onPointSelected: function(pointId) { workspace.selectedPointId = pointId; }
                    onEventRequested: function(marker) {
                        workspace.page = "events";
                        if (marker.kind === "clip")
                            eventReview.selectClip(marker.id);
                    }
                }
                EventReview {
                    id: eventReview
                    session: workspace.currentRemoteSessionId ? workspace.remoteSelectedSession : workspace.selectedSession
                    remoteHost: workspace.remoteContext ? workspace.remoteBackend : null
                    workspaceBackend: workspace.localWorkspace
                    worker: measurementWorker
                    player: workspace.audioPlayer
                    pointId: workspace.selectedPointId
                    active: workspace.page === "live" || workspace.page === "events" || workspace.page === "history"
                    onPointChosen: function(id) { workspace.selectedPointId = id; }
                    onReportRequested: function(clips) {
                        if (workspace.selectedSession && !workspace.remoteContext)
                            eventReport.openFor(workspace.selectedSession.id, true, null, clips);
                    }
                }
            }
        }
    }
    PreparationReport { id: eventReport; objectName: "eventAudioReportDialog" }
    function sessionState(session) {
        const recording = measurementWorker.recordings[session.id];
        if (session.state === "recorded")
            return qsTr("Archive verified");
        if (session.state === "preparing")
            return qsTr("Preparation · not recording");
        if (session.state === "cancelled")
            return qsTr("Cancelled");
        if (measurementWorker.connectionState !== "ready")
            return qsTr("Recording state unknown");
        if (!recording)
            return qsTr("Awaiting capture confirmation");
        switch (recording.state) {
        case "recording": return workspace.recordingFresh(recording) ? qsTr("Recording") : qsTr("Recording · outdated data");
        case "starting": return qsTr("Starting");
        case "stopped": return qsTr("Stopped · verifying archive");
        case "incomplete": return qsTr("Incomplete · verifying archive");
        case "failed": return qsTr("Recording failed");
        default: return recording.state || qsTr("Awaiting capture confirmation");
        }
    }
    function confirmDeletion() {
        deletionId = selectedSession.id;
        deletionName = selectedSession.displayName || selectedSession.name;
        deletion.open();
    }
    Basic.Dialog {
        id: deletion
        objectName: "deleteMeasurementConfirmation"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Permanently delete measurement?")
        width: Math.min(parent.width - 32, 480)
        height: Math.min(parent.height - 32, 250)
        padding: 20
        background: Rectangle {
            color: Design.Theme.raised
            radius: 14
            border.color: Design.Theme.border
        }
        header: Design.Label {
            text: deletion.title
            padding: 20
            font.pixelSize: 20
            font.bold: true
            wrapMode: Text.WordWrap
        }
        contentItem: Design.Label {
            font.pixelSize: 14
            wrapMode: Text.WordWrap
            text: qsTr("Delete %1 and its raw recording archives? This cannot be undone. Exported reports and external protocols remain unchanged. Active or unconfirmed recordings cannot be deleted.").arg(workspace.deletionName)
        }
        footer: Item {
            implicitHeight: 66
            RowLayout {
                anchors.fill: parent
                anchors.margins: 16
                spacing: 8
                Item { Layout.fillWidth: true }
                Design.Button {
                    objectName: "cancelMeasurementDeletion"
                    text: qsTr("Cancel")
                    font.pixelSize: 14
                    onClicked: deletion.reject()
                }
                Design.Button {
                    objectName: "confirmMeasurementDeletion"
                    text: qsTr("Delete")
                    font.pixelSize: 14
                    onClicked: deletion.accept()
                }
            }
        }
        onAccepted: measurementWorkspace.deleteSession(workspace.deletionId)
    }
    Dialog {
        id: rename
        anchors.centerIn: parent
        modal: true
        title: qsTr("Rename measurement")
        standardButtons: Dialog.Ok | Dialog.Cancel
        Design.TextField {
            id: nameField
            width: 300
            maximumLength: 200
            Accessible.name: qsTr("Measurement name")
        }
        onAccepted: measurementWorkspace.renameSession(workspace.selectedSessionId, nameField.text)
    }
    Dialog {
        id: limits
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(workspace.width - 32, 560)
        height: Math.min(parent.height - 32, 300)
        modal: true
        title: qsTr("Measurement methods & limits")
        standardButtons: Dialog.Close
        Design.Label {
            width: parent.width
            wrapMode: Text.WordWrap
            text: qsTr("OpenForkMeasure documents measured levels, checks and data quality; it does not certify instruments or regulatory compliance. Checks are documented observations, not automatic pass/fail results. LC peak is an interpolated estimate. Missing data and incomplete intervals remain unknown. Profile comparisons, input quality and recording state are separate. Recordings store level data; event audio is optional.")
        }
    }
}
