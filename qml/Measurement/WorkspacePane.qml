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
    property string page: "overview"
    property bool focusMode: false
    property int sidebarWidth: 230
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
    readonly property var localWorkspace: measurementWorkspace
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
    readonly property string visibleError: remoteSessionId ? "" : verificationErrors[selectedSessionId] || (
        Object.keys(verificationErrors).some(function(id) { return verificationErrors[id] === measurementWorkspace.lastError; }) ? "" : measurementWorkspace.lastError)
    readonly property var selectedJob: measurementWorkspace.jobs.find(function(job) { return job.id === selectedJobId; }) || null
    readonly property var selectedSession: measurementWorkspace.sessions.find(function(session) { return session.id === selectedSessionId; }) || null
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
    onPageChanged: if (page !== "live") focusMode = false
    function recordingFresh(recording) {
        if (!recording || recording.fresh !== true || !recording.lastUpdateUtc)
            return false;
        return nowSeconds - Math.floor(new Date(recording.lastUpdateUtc).getTime() / 1000) < 5;
    }

    function selectFirstJob() {
        if (!selectedJobId && measurementWorkspace.jobs.length)
            selectedJobId = measurementWorkspace.jobs[0].id;
    }
    function selectSession(id) {
        selectedRemoteSessionId = "";
        selectedRemoteHost = null;
        remotePreparationContext = false;
        selectedSessionId = id;
        const session = measurementWorkspace.sessions.find(function(s) { return s.id === id; });
        if (session) {
            selectedJobId = session.jobId;
            page = session.state === "preparing" ? "preparation" : session.state === "recorded" ? "history" : "live";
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
        page = session && session.state === "recorded" ? "history" : "live";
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
        if (!measurementWorkspace.jobs.length)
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
        selectedRemoteHost = host;
        selectedRemoteSessionId = "";
        remotePreparationContext = true;
        selectedSessionId = "";
        const jobs = host.workspaceSnapshot.jobs || [];
        selectedRemoteJobId = jobs.length ? jobs[0].id : "";
        page = "preparation";
        Qt.callLater(function() {
            if (!jobs.length)
                preparation.createJob();
            else if (!jobs[0].points.length)
                preparation.addPoint();
            else
                preparation.prepareNew();
        });
    }
    onRemoteSelectedSessionChanged: {
        if (remoteSelectedSession)
            selectedRemoteJobId = remoteSelectedSession.jobId;
    }
    onRemoteSessionIdChanged: {
        updateSubscriptions();
        if (remoteSessionId)
            page = "live";
    }
    Component.onCompleted: {
        measurementWorkspace.initialize();
        selectFirstJob();
        updateSubscriptions();
        if (selectedSessionId)
            selectSession(selectedSessionId);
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
            visible: workspace.width >= 700 && !workspace.focusMode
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
                    objectName: "newRemoteMeasurement"
                    Layout.leftMargin: 16
                    visible: !workspace.remoteSessionId && !!workspace.remoteBackend
                    enabled: visible && workspace.remoteBackend.connectionState === "connected" &&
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
                    model: workspace.remoteSessionId ? [] : measurementWorkspace.sessions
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
                        visible: workspace.width < 700 && !workspace.focusMode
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
                visible: workspace.page !== "overview" && !workspace.focusMode
                Repeater {
                    model: [qsTr("Live"), qsTr("Preparation"), qsTr("History")]
                    delegate: Design.ToolButton {
                        font.pixelSize: 14
                        required property string modelData
                        required property int index
                        readonly property string targetPage: ["live", "preparation", "history"][index]
                        text: modelData
                        checkable: true
                        checked: workspace.page === targetPage
                        onClicked: workspace.page = targetPage
                    }
                }
                Item { Layout.fillWidth: true }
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
                currentIndex: workspace.page === "overview" ? 0 : workspace.page === "preparation" ? 1 : 2
                ScrollView {
                    id: overview
                    clip: true
                    contentWidth: availableWidth
                    ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                    ColumnLayout {
                        width: overview.availableWidth
                        spacing: 12
                        Design.Button {
                            Layout.margins: 16
                            text: qsTr("New measurement")
                            visible: workspace.width < 700 && !workspace.remoteSessionId
                            enabled: measurementWorkspace.ready
                            onClicked: workspace.beginPreparation()
                        }
                        Repeater {
                            model: workspace.remoteSessionId ? [] : measurementWorkspace.sessions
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
                                        visible: !!workspace.remoteSnapshot.sessions && workspace.remoteSnapshot.sessions.length > 0
                                        text: workspace.remoteBackend ? qsTr("Remote · %1:%2 · %3 · %4")
                                              .arg(workspace.remoteBackend.peerHost).arg(workspace.remoteBackend.peerPort).arg(workspace.remoteBackend.connectionState)
                                              .arg(workspace.remoteSnapshot.controlEnabled ? qsTr("control granted") : qsTr("read-only")) : ""
                                        font.bold: true
                                    }
                                    Repeater {
                                        model: (workspace.remoteSnapshot.sessions || []).filter(function(session) {
                                            return !workspace.remoteSessionId || session.id === workspace.remoteSessionId;
                                        })
                                        delegate: Design.Frame {
                                            id: remoteCard
                                            objectName: "remoteSessionCard"
                                            required property var modelData
                                            readonly property var recording: workspace.remoteSnapshot.recordings ?
                                                workspace.remoteSnapshot.recordings[modelData.id] || null : null
                                            property string commandId: ""
                                            property string commandMessage: ""
                                            property string action: ""
                                            property bool waitingForWorker: false
                                            property string commandState: ""
                                            onRecordingChanged: {
                                                if (waitingForWorker && recording && recording.fresh &&
                                                    recording.state && recording.state !== "starting" &&
                                                    (action !== "stopRecording" || recording.state !== "recording")) {
                                                    waitingForWorker = false;
                                                    commandMessage = qsTr("Worker status: %1").arg(recording.state);
                                                } else if (waitingForWorker && commandState === "pending" && recording &&
                                                           !recording.pendingCommand && recording.lastError) {
                                                    waitingForWorker = false;
                                                    commandMessage = recording.lastError;
                                                }
                                            }
                                            Layout.fillWidth: true
                                            Layout.margins: 12
                                            Connections {
                                                target: workspace.remoteBackend
                                                function onWorkspaceCommandFinished(id, response) {
                                                    if (id !== remoteCard.commandId)
                                                        return;
                                                    remoteCard.commandId = "";
                                                    remoteCard.commandState = response.state;
                                                    remoteCard.waitingForWorker = response.state === "pending" || response.state === "unknown";
                                                    remoteCard.commandMessage = response.state === "pending"
                                                        ? qsTr("Request queued; awaiting worker confirmation in session status.")
                                                        : response.error || response.state;
                                                }
                                            }
                                            Dialog {
                                                id: remoteConfirm
                                                title: remoteCard.action === "startRecording" ? qsTr("Start remote recording?") : qsTr("Stop remote recording?")
                                                modal: true
                                                standardButtons: Dialog.Yes | Dialog.Cancel
                                                onAccepted: {
                                                    remoteCard.commandId = workspace.remoteBackend.workspaceCommand(remoteCard.action,
                                                        {sessionId: remoteCard.modelData.id, confirmed: true});
                                                    remoteCard.commandMessage = remoteCard.commandId
                                                        ? qsTr("Sending request…") : qsTr("Remote control is unavailable.");
                                                }
                                            }
                                            ColumnLayout {
                                                width: parent.width
                                                Design.Label {
                                                    Layout.fillWidth: true
                                                    text: remoteCard.modelData.displayName || remoteCard.modelData.name
                                                    font.pixelSize: 18
                                                    font.bold: true
                                                    elide: Text.ElideRight
                                                }
                                                Design.Label {
                                                    Layout.fillWidth: true
                                                    text: remoteCard.recording ? remoteCard.recording.state || qsTr("Awaiting capture confirmation")
                                                          : remoteCard.modelData.state || qsTr("Unknown")
                                                    color: Design.Theme.secondary
                                                }
                                                LiveLevels {
                                                    Layout.fillWidth: true
                                                    compact: true
                                                    visible: Object.keys(point).length > 0
                                                    pointName: ""
                                                    point: remoteCard.recording && remoteCard.recording.points ?
                                                               remoteCard.recording.points[0] || {} : ({})
                                                    current: workspace.remoteBackend &&
                                                             workspace.remoteBackend.connectionState === "connected" &&
                                                             workspace.recordingFresh(remoteCard.recording) &&
                                                             remoteCard.recording.state === "recording"
                                                }
                                                RowLayout {
                                                    Design.Button {
                                                        text: qsTr("Open")
                                                        onClicked: workspace.selectRemoteSession(workspace.remoteBackend, remoteCard.modelData.id)
                                                    }
                                                    Design.Button {
                                                        objectName: "remoteSessionWindow"
                                                        text: qsTr("Open in own window")
                                                        visible: !workspace.remoteSessionId
                                                        onClicked: workspace.newRemoteWindowRequested(workspace.remoteBackend, remoteCard.modelData.id)
                                                    }
                                                    Design.Button {
                                                        objectName: "remoteReport"
                                                        text: qsTr("Export report")
                                                        enabled: workspace.remoteBackend.connectionState === "connected" &&
                                                                 (remoteCard.modelData.state === "preparing" ||
                                                                  remoteCard.modelData.state === "recorded")
                                                        onClicked: {
                                                            remoteReportLoader.active = true;
                                                            remoteReportLoader.item.openFor(remoteCard.modelData.id,
                                                                remoteCard.modelData.state === "recorded", workspace.remoteBackend);
                                                        }
                                                    }
                                                    Design.Button {
                                                        objectName: "remoteStart"
                                                        text: qsTr("Start")
                                                        enabled: workspace.remoteSnapshot.controlEnabled &&
                                                                 workspace.remoteBackend.connectionState === "connected" &&
                                                                 workspace.remoteSnapshot.workerState === "ready" &&
                                                                 remoteCard.modelData.state === "recording-requested" &&
                                                                 !remoteCard.commandId && !remoteCard.waitingForWorker &&
                                                                 (!remoteCard.recording || !remoteCard.recording.state)
                                                        onClicked: { remoteCard.action = "startRecording"; remoteConfirm.open(); }
                                                    }
                                                    Design.Button {
                                                        objectName: "remoteStop"
                                                        text: qsTr("Stop")
                                                        enabled: workspace.remoteSnapshot.controlEnabled &&
                                                                 workspace.remoteBackend.connectionState === "connected" &&
                                                                 remoteCard.recording &&
                                                                 workspace.recordingFresh(remoteCard.recording) &&
                                                                 remoteCard.recording.state === "recording" &&
                                                                 !remoteCard.commandId && !remoteCard.waitingForWorker
                                                        onClicked: { remoteCard.action = "stopRecording"; remoteConfirm.open(); }
                                                    }
                                                }
                                                Design.Label {
                                                    Layout.fillWidth: true
                                                    visible: remoteCard.commandMessage.length > 0
                                                    text: remoteCard.commandMessage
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
                }
                Dashboard {
                    session: workspace.currentRemoteSessionId ? workspace.remoteSelectedSession : workspace.selectedSession
                    remoteHost: workspace.currentRemoteSessionId ? workspace.remoteBackend : null
                    history: workspace.page === "history"
                    focusMode: workspace.focusMode
                    onPreparationRequested: workspace.page = "preparation"
                    onVerificationRequested: workspace.retryVerification(workspace.selectedSessionId)
                    onHistoryRequested: workspace.page = "history"
                }
            }
        }
    }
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
            text: qsTr("OpenForkMeasure documents measured levels, checks and data quality; it does not certify instruments or regulatory compliance. Checks are documented observations, not automatic pass/fail results. LC peak is an interpolated estimate. Missing data and incomplete intervals remain unknown. Profile comparisons, input quality and recording state are separate. Recordings store level data, not audio.")
        }
    }
}
