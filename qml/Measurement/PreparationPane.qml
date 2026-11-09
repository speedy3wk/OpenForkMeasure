pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import SourceModel 1.0
import "../Design" as Design

Page {
    id: workspace
    title: qsTr("Preparation")
    width: 1100
    height: 760
    visible: true
    Material.theme: applicationAppearance.darkMode ? Material.Dark : Material.Light
    Material.accent: Material.Indigo
    signal newWindowRequested(string jobId)
    signal windowClosing
    signal measurementSelected(string sessionId)
    signal liveRequested(string sessionId)
    signal historyRequested(string sessionId)
    property string selectedSessionId: ""
    property var workspaceBackend: emptyWorkspace
    property var workerBackend: null
    property var remoteHost: null
    readonly property var measurementWorkspace: workspaceBackend
    property string remoteCommandId: ""
    property string remoteAction: ""
    property string newRemoteJobId: ""
    property bool awaitRemotePoint: false
    function createJob() { newJob.openFor(null); }
    function addPoint() { pointDialog.openFor(null); }
    function prepareNew() { sessionPreparation.prepareNew(); }
    function reveal(item) {
        Qt.callLater(function() {
            const y = item.mapToItem(jobDetails, 0, 0).y;
            detailScroll.contentItem.contentY = Math.max(0, Math.min(y,
                detailScroll.contentItem.contentHeight - detailScroll.availableHeight));
        });
    }
    readonly property color surfaceColor: Design.Theme.surface
    readonly property color surfaceBorderColor: Design.Theme.border
    background: Rectangle { color: Design.Theme.background }
    QtObject {
        id: emptyWorkspace
        property bool ready: false
        property var jobs: []
        property var sessions: []
        property var profiles: []
        property string lastError: ""
        function initialize() { return false; }
        function reload() { return false; }
    }
    SourceModel {
        id: sources
        list: sourceList
        unrollGroups: true
    }

    function remoteCommand(action, args) {
        if (!remoteHost || remoteCommandId)
            return;
        measurementWorkspace.lastError = "";
        remoteAction = action;
        remoteCommandId = remoteHost.workspaceCommand(action, args);
        if (!remoteCommandId)
            measurementWorkspace.lastError = qsTr("Remote control is unavailable.");
    }
    onRemoteHostChanged: {
        remoteCommandId = "";
        newRemoteJobId = "";
        if (newJob) newJob.close();
        if (renameJob) renameJob.close();
        if (pointDialog) pointDialog.close();
        if (archiveDialog) archiveDialog.close();
        if (jobDeletion) jobDeletion.close();
    }
    Connections {
        target: workspace.remoteHost
        function onWorkspaceCommandFinished(id, response) {
            if (id !== workspace.remoteCommandId)
                return;
            workspace.remoteCommandId = "";
            if (response.state !== "completed") {
                workspace.measurementWorkspace.lastError = response.error || qsTr("Remote result is unknown; refresh before retrying.");
                if (workspace.remoteAction === "addPoint" || workspace.remoteAction === "updateAudienceLocation")
                    pointError.text = workspace.measurementWorkspace.lastError;
                return;
            }
            if (workspace.remoteAction === "createJob") {
                workspace.newRemoteJobId = (response.result || {}).jobId || "";
                workspace.selectedJobId = workspace.newRemoteJobId;
                newJob.close();
            } else if (workspace.remoteAction === "renameJob") {
                renameJob.close();
            } else if (workspace.remoteAction === "addPoint") {
                workspace.awaitRemotePoint = true;
                pointDialog.close();
            } else if (workspace.remoteAction === "updateAudienceLocation") {
                pointDialog.close();
            }
        }
    }

    property string selectedJobId: ""
    readonly property var selectedJob: {
        const jobs = measurementWorkspace.jobs;
        for (let i = 0; i < jobs.length; ++i) {
            if (jobs[i].id === selectedJobId)
                return jobs[i];
        }
        return null;
    }

    onVisibleChanged: {
        if (visible) {
            measurementWorkspace.initialize();
            selectFirstJob();
        }
    }
    Connections {
        target: measurementWorkspace
        function onJobsChanged() {
            workspace.selectFirstJob();
            if (workspace.newRemoteJobId && workspace.selectedJob) {
                workspace.newRemoteJobId = "";
                Qt.callLater(function() { pointDialog.openFor(null); });
            } else if (workspace.awaitRemotePoint && workspace.selectedJob) {
                workspace.awaitRemotePoint = false;
                Qt.callLater(function() { sessionPreparation.prepareNew(); });
            }
        }
    }

    function selectFirstJob() {
        if (!measurementWorkspace.jobs.some(function(job) { return job.id === selectedJobId; })) {
            const first = measurementWorkspace.jobs.find(function(job) { return job.state === "draft"; });
            selectedJobId = first ? first.id : measurementWorkspace.jobs.length ? measurementWorkspace.jobs[0].id : "";
        }
    }

    header: ToolBar {
        background: Rectangle {
            color: Design.Theme.surface
            border.color: Design.Theme.border
        }
        RowLayout {
            anchors.fill: parent
            anchors.margins: 8
            Item { Layout.fillWidth: true }
            Design.ToolButton {
                objectName: "prepareMeasurement"
                text: qsTr("New measurement")
                enabled: measurementWorkspace.ready && workspace.selectedJob && workspace.selectedJob.state === "draft" && workspace.selectedJob.points.length > 0
                onClicked: sessionPreparation.prepareNew()
            }
            Design.ToolButton {
                objectName: "newMeasurementJob"
                text: qsTr("New job")
                enabled: measurementWorkspace.ready
                onClicked: newJob.openFor(null)
            }
            Design.ToolButton {
                text: "..."
                Accessible.name: qsTr("Preparation actions")
                onClicked: preparationActions.open()
                Menu {
                    id: preparationActions
                    MenuItem {
                        objectName: "manageMeasurementProfiles"
                        text: qsTr("Profile library")
                        onTriggered: profileLibrary.open()
                    }
                    MenuItem {
                        text: qsTr("Refresh")
                        onTriggered: measurementWorkspace.initialize() && measurementWorkspace.reload()
                    }
                }
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 12

        ColumnLayout {
            Layout.fillWidth: true
            visible: !workspace.selectedSessionId && !newJob.expanded && !pointDialog.expanded
            spacing: 4
            Design.Label {
                Layout.fillWidth: true
                text: qsTr("Job setup")
                font.pixelSize: 18
                font.bold: true
                wrapMode: Text.WordWrap
            }
            Design.Label {
                Layout.fillWidth: true
                text: qsTr("A job groups a procedure, sources and measurement points. Each measurement stores its own snapshot of this setup.")
                opacity: 0.76
                wrapMode: Text.WordWrap
            }
        }
        Design.Label {
            Layout.fillWidth: true
            visible: measurementWorkspace.lastError.length > 0
            text: measurementWorkspace.lastError
            color: Material.color(Material.Red)
            wrapMode: Text.WordWrap
            Accessible.role: Accessible.AlertMessage
        }
        SplitView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            orientation: Qt.Horizontal

            ScrollView {
                id: detailScroll
                objectName: "measurementJobScroll"
                SplitView.fillWidth: true
                SplitView.minimumWidth: 320
                clip: true
                contentHeight: jobDetails.implicitHeight
                contentWidth: availableWidth
                onContentHeightChanged: {
                    const slot = newJob.expanded ? jobEditorSlot : pointDialog.expanded ? pointEditorSlot :
                        sessionPreparation.openEditorSlot;
                    if (slot)
                        workspace.reveal(slot);
                }
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ColumnLayout {
                    id: jobDetails
                    width: detailScroll.availableWidth
                    Layout.minimumWidth: 0
                    spacing: 12
                    Item {
                        id: jobEditorSlot
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        Layout.maximumWidth: jobDetails.width
                        implicitHeight: newJob.expanded ? newJob.height : 0
                        visible: newJob.expanded
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.margins: 8
                        Design.Label {
                            Layout.fillWidth: true
                            text: workspace.selectedJob ? workspace.selectedJob.name : qsTr("Select a job")
                            font.pixelSize: 20
                            font.bold: true
                            wrapMode: Text.WordWrap
                        }
                        Design.Label {
                            visible: !!workspace.selectedJob
                            text: workspace.selectedJob && workspace.selectedJob.state === "draft" ? qsTr("Active job") : qsTr("Archived")
                            padding: 8
                            background: Rectangle {
                                radius: 8
                                color: workspace.surfaceColor
                                border.color: workspace.surfaceBorderColor
                            }
                        }
                        Design.ToolButton {
                            text: "..."
                            enabled: !!workspace.selectedJob
                            Accessible.name: qsTr("Job actions")
                            onClicked: jobActions.open()
                            Menu {
                                id: jobActions
                                MenuItem {
                                    objectName: "renameMeasurementJob"
                                    text: qsTr("Rename job...")
                                    enabled: measurementWorkspace.ready && workspace.selectedJob && workspace.selectedJob.state === "draft"
                                    onTriggered: renameJob.openFor(workspace.selectedJob)
                                }
                                MenuItem {
                                    text: qsTr("Archive job")
                                    enabled: measurementWorkspace.ready && workspace.selectedJob && workspace.selectedJob.state === "draft"
                                    onTriggered: archiveDialog.open()
                                }
                                MenuItem {
                                    objectName: "deleteMeasurementJob"
                                    text: workspace.remoteHost ? qsTr("Delete job on host only") : qsTr("Delete job...")
                                    enabled: !workspace.remoteHost && measurementWorkspace.ready && !!workspace.selectedJob
                                    onTriggered: jobDeletion.openFor(workspace.selectedJob)
                                }
                            }
                        }
                    }
                    Item {
                        id: renameEditorSlot
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        implicitHeight: renameJob.expanded ? renameJob.height : 0
                        visible: renameJob.expanded
                    }
                    Design.CheckBox {
                        id: jobSetup
                        objectName: "showMeasurementJobSetup"
                        Layout.fillWidth: true
                        Layout.margins: 8
                        visible: !!workspace.selectedSessionId
                        checked: !workspace.selectedSessionId
                        text: qsTr("Job setup for future measurements")
                        contentItem: Design.Label {
                            text: jobSetup.text
                            wrapMode: Text.WordWrap
                            leftPadding: jobSetup.indicator.width + jobSetup.spacing
                            verticalAlignment: Text.AlignVCenter
                        }
                    }
                    Design.Label {
                        Layout.fillWidth: true
                        Layout.margins: 8
                        visible: !workspace.selectedSessionId || jobSetup.checked
                        text: qsTr("PROCEDURE & LIMITS")
                        font.pixelSize: 12
                        font.bold: true
                        color: Design.Theme.secondary
                    }
                    Design.Label {
                        Layout.fillWidth: true
                        Layout.margins: 8
                        visible: !!workspace.selectedJob && (!workspace.selectedSessionId || jobSetup.checked)
                        text: workspace.selectedJob ? workspace.selectedJob.profile.name : ""
                        wrapMode: Text.WordWrap
                        opacity: 0.78
                        Accessible.description: workspace.selectedJob ? workspace.selectedJob.profile.scope : ""
                        HoverHandler { id: procedureHelp }
                        ToolTip.visible: procedureHelp.hovered
                        ToolTip.text: workspace.selectedJob ? workspace.selectedJob.profile.scope : ""
                    }
                    Design.Label {
                        Layout.fillWidth: true
                        Layout.margins: 8
                        visible: !workspace.selectedJob
                        text: qsTr("Choose a job to review its procedure and points, or create a new job to get started.")
                        wrapMode: Text.WordWrap
                    }
                    Flow {
                        Layout.fillWidth: true
                        Layout.margins: 8
                        spacing: 8
                        visible: !workspace.selectedSessionId || jobSetup.checked
                        Design.Button {
                            objectName: "editMeasurementProfile"
                            text: qsTr("Procedure & limits...")
                            enabled: measurementWorkspace.ready && workspace.selectedJob && workspace.selectedJob.state === "draft"
                            onClicked: profileDialog.openFor(workspace.selectedJob)
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.margins: 8
                        visible: !!workspace.selectedJob && (!workspace.selectedSessionId || jobSetup.checked)
                        Design.Label {
                            Layout.fillWidth: true
                            text: qsTr("MEASUREMENT POINTS") + "  /  " + (workspace.selectedJob ? workspace.selectedJob.points.length : 0)
                            font.pixelSize: 12
                            font.bold: true
                            color: Design.Theme.secondary
                        }
                        Design.Button {
                            text: qsTr("Add measurement point")
                            enabled: measurementWorkspace.ready && workspace.selectedJob && workspace.selectedJob.state === "draft"
                            onClicked: pointDialog.openFor(null)
                        }
                    }
                    Item {
                        id: pointEditorSlot
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        Layout.maximumWidth: jobDetails.width
                        implicitHeight: pointDialog.expanded ? pointDialog.height : 0
                        visible: pointDialog.expanded
                        onYChanged: if (visible) workspace.reveal(pointEditorSlot)
                    }
                    Repeater {
                        model: workspace.selectedJob ? workspace.selectedJob.points : []
                        delegate: Design.Frame {
                            id: pointFrame
                            required property var modelData
                            visible: !workspace.selectedSessionId || jobSetup.checked
                            Layout.fillWidth: true
                            Layout.margins: 8
                            padding: 10
                            background: Rectangle {
                                color: workspace.surfaceColor
                                radius: 10
                                border.color: workspace.surfaceBorderColor
                            }
                            ColumnLayout {
                                width: parent.width
                                Design.Label {
                                    text: pointFrame.modelData.name
                                    font.bold: true
                                    wrapMode: Text.WordWrap
                                    Layout.fillWidth: true
                                }
                                Design.Label {
                                    Layout.fillWidth: true
                                    text: (pointFrame.modelData.chain.sourceSnapshot || {}).name || qsTr("Source: %1").arg(pointFrame.modelData.sourceId)
                                    wrapMode: Text.WordWrap
                                    opacity: 0.76
                                }
                                Design.CheckBox {
                                    id: pointDetails
                                    text: qsTr("Equipment & source details")
                                    Layout.fillWidth: true
                                    contentItem: Design.Label {
                                        text: pointDetails.text
                                        wrapMode: Text.WordWrap
                                        leftPadding: pointDetails.indicator.width + pointDetails.spacing
                                        verticalAlignment: Text.AlignVCenter
                                    }
                                }
                                Design.Label {
                                    Layout.fillWidth: true
                                    visible: pointDetails.checked
                                    wrapMode: Text.WordWrap
                                    text: qsTr("Microphone: %1\nInterface: %2\nCalibrator: %3\nSource ID: %4")
                                        .arg(pointFrame.modelData.chain.microphone).arg(pointFrame.modelData.chain.interface)
                                        .arg(pointFrame.modelData.chain.calibrator).arg(pointFrame.modelData.sourceId)
                                    color: Design.Theme.secondary
                                }
                            }
                        }
                    }
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.margins: 8
                        implicitHeight: 1
                        color: Design.Theme.border
                        visible: !!workspace.selectedJob
                    }
                    Design.Label {
                        objectName: "preparationMeasurementHeading"
                        Layout.fillWidth: true
                        Layout.margins: 8
                        text: workspace.selectedSessionId ? qsTr("THIS MEASUREMENT") : qsTr("NEXT MEASUREMENT")
                        font.bold: true
                        font.pixelSize: 12
                        color: Design.Theme.secondary
                        visible: !!workspace.selectedJob
                    }
                    Sessions {
                        id: sessionPreparation
                        onEditorOpened: function(item) { workspace.reveal(item); }
                        measurementWorkspace: workspace.measurementWorkspace
                        remoteHost: workspace.remoteHost
                        worker: workspace.workerBackend
                        Layout.fillWidth: true
                        Layout.margins: 8
                        visible: !!workspace.selectedJob
                        job: workspace.selectedJob
                        selectedSessionId: workspace.selectedSessionId
                        onMeasurementSelected: function(id) {
                            workspace.selectedSessionId = id;
                            workspace.measurementSelected(id);
                        }
                        onLiveRequested: function(id) { workspace.liveRequested(id); }
                        onHistoryRequested: function(id) { workspace.historyRequested(id); }
                    }
                }
            }
        }
    }

    ProfileDialog {
        id: profileDialog
        workspaceBackend: workspace.measurementWorkspace
        remoteHost: workspace.remoteHost
    }
    ProfileLibrary {
        id: profileLibrary
        workspaceBackend: workspace.measurementWorkspace
        remoteHost: workspace.remoteHost
        canChoose: !!workspace.selectedJob && workspace.selectedJob.state === "draft"
        onProfileSelected: function(profile) { profileDialog.openFor(workspace.selectedJob, profile); }
    }
    Dialog {
        id: jobDeletion
        objectName: "deleteMeasurementJobDialog"
        property string jobId: ""
        property string jobName: ""
        property int measurementCount: 0
        function openFor(job) {
            jobDeletion.jobId = job.id;
            jobDeletion.jobName = job.name;
            jobDeletion.measurementCount = measurementWorkspace.sessions.filter(function(s) { return s.jobId === job.id; }).length;
            open();
        }
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(parent.width - 48, 540)
        height: Math.min(implicitHeight, parent.height - 48)
        padding: 20
        title: qsTr("Delete job?")
        background: Rectangle {
            color: Design.Theme.background
            radius: Design.Theme.radius
            border.color: Design.Theme.border
        }
        contentItem: Flickable {
            id: jobDeletionScroll
            objectName: "deleteMeasurementJobScroll"
            clip: true
            implicitHeight: contentHeight
            contentHeight: jobDeletionFields.implicitHeight
            ScrollBar.vertical: ScrollBar {}
            ColumnLayout {
                id: jobDeletionFields
                width: jobDeletionScroll.width
                spacing: 16
                Design.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: qsTr("Permanently remove \"%1\" and its %2 measurements, including recording and guided-check archives? Exports, external protocols, the journal and Analysis sources are retained. Active or unconfirmed captures prevent deletion.").arg(jobDeletion.jobName).arg(jobDeletion.measurementCount)
                }
                Design.Button {
                    Layout.fillWidth: true
                    text: qsTr("Keep job")
                    onClicked: jobDeletion.close()
                }
                Design.Button {
                    Layout.fillWidth: true
                    text: qsTr("Archive instead...")
                    visible: !!workspace.selectedJob && workspace.selectedJob.state === "draft"
                    onClicked: { jobDeletion.close(); archiveDialog.open(); }
                }
                Design.Button {
                    objectName: "confirmDeleteMeasurementJob"
                    Layout.fillWidth: true
                    text: qsTr("Delete job and measurement data")
                    enabled: !workspace.remoteHost && measurementWorkspace.ready
                    onClicked: {
                        if (measurementWorkspace.deleteJob(jobDeletion.jobId)) {
                            jobDeletion.close();
                            if (workspace.selectedSessionId)
                                workspace.measurementSelected("");
                            workspace.selectFirstJob();
                        }
                    }
                }
                Design.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    visible: measurementWorkspace.lastError.length > 0
                    text: measurementWorkspace.lastError
                    color: Design.Theme.danger
                }
            }
        }
    }
    InlineEditor {
        id: renameJob
        objectName: "renameMeasurementJobEditor"
        parent: renameEditorSlot
        property string jobId: ""
        function openFor(job) {
            jobId = job.id;
            renamedJobName.text = job.name;
            open();
        }
        title: qsTr("Rename job")
        padding: 20
        width: parent.width
        implicitHeight: renameFields.implicitHeight + 40
        height: implicitHeight
        onOpened: {
            workspace.reveal(renameEditorSlot);
            renamedJobName.forceActiveFocus();
            renamedJobName.selectAll();
        }
        ColumnLayout {
            id: renameFields
            anchors.fill: parent
            Design.TextField {
                id: renamedJobName
                objectName: "renamedMeasurementJobName"
                Layout.fillWidth: true
                maximumLength: 200
                Accessible.name: qsTr("Job name")
            }
            RowLayout {
                Layout.fillWidth: true
                Design.Button {
                    text: qsTr("Cancel")
                    onClicked: renameJob.close()
                }
                Design.Button {
                    objectName: "saveMeasurementJobName"
                    text: qsTr("Save")
                    Layout.fillWidth: true
                    enabled: !workspace.remoteCommandId && renamedJobName.text.trim().length > 0
                    onClicked: {
                        if (workspace.remoteHost)
                            workspace.remoteCommand("renameJob", {jobId: renameJob.jobId, name: renamedJobName.text});
                        else if (measurementWorkspace.renameJob(renameJob.jobId, renamedJobName.text))
                            renameJob.close();
                    }
                }
            }
        }
    }
    InlineEditor {
        id: newJob
        parent: jobEditorSlot
        objectName: "newMeasurementJobDialog"
        function openFor(job) {
            jobName.text = "";
            profileForm.openFor(null);
            open();
            jobForm.contentY = 0;
        }
        title: qsTr("New measurement job")
        background: Rectangle {
            color: Design.Theme.background
            radius: Design.Theme.radius
            border.color: Design.Theme.border
        }
        padding: 20
        width: parent.width
        height: Math.min(jobFields.implicitHeight + 40, 460, detailScroll.availableHeight)
        onOpened: { jobName.forceActiveFocus(); workspace.reveal(jobEditorSlot); }
        contentItem: Flickable {
            id: jobForm
            objectName: "newMeasurementJobScroll"
            clip: true
            contentHeight: jobFields.implicitHeight
            implicitHeight: contentHeight
            ScrollBar.vertical: ScrollBar {}
            ColumnLayout {
                id: jobFields
                width: jobForm.width
                spacing: 12
                Design.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: qsTr("Job / event name")
                }
                Design.TextField {
                    id: jobName
                    objectName: "measurementJobName"
                    Layout.fillWidth: true
                    Accessible.name: qsTr("Job / event name")
                    maximumLength: 200
                }
                ProfileForm {
                    id: profileForm
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    profiles: measurementWorkspace.profiles
                    metrics: measurementWorkspace.metricCatalog || []
                }
                Design.Label {
                    Layout.fillWidth: true
                    visible: measurementWorkspace.lastError.length > 0
                    text: measurementWorkspace.lastError
                    color: Material.color(Material.Red)
                    wrapMode: Text.WordWrap
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    Design.Button {
                        Layout.fillWidth: true
                        text: qsTr("Cancel")
                        onClicked: newJob.close()
                    }
                    Design.Button {
                        objectName: "createMeasurementJob"
                        Layout.fillWidth: true
                        text: qsTr("Create job")
                        enabled: !workspace.remoteCommandId && jobName.text.trim().length > 0 && profileForm.valid
                        onClicked: {
                            const rules = profileForm.rules;
                            const id = profileForm.profileId;
                            const rationale = profileForm.rationale;
                            if (workspace.remoteHost) {
                                workspace.remoteCommand("createJob",
                                    {name: jobName.text, profileId: id,
                                     assessmentRules: rules, rationale: rationale});
                                return;
                            }
                            if (measurementWorkspace.createJob(jobName.text, id, rules, rationale)) {
                                workspace.selectedJobId = measurementWorkspace.jobs[measurementWorkspace.jobs.length - 1].id;
                                jobName.clear();
                                newJob.close();
                                Qt.callLater(function() { pointDialog.openFor(null); });
                            }
                        }
                    }
                }
            }
        }
    }

    InlineEditor {
        id: pointDialog
        parent: pointEditorSlot
        objectName: "audiencePointDialog"
        function inheritEquipment() {
            const sourceId = workspace.remoteHost ?
                ((workspace.remoteHost.workspaceSnapshot.measurementSources || [])[source.currentIndex] || {}).uuid :
                source.currentIndex >= 0 ? String(sources.get(source.currentIndex)).replace(/[{}]/g, "") : "";
            const points = workspace.measurementWorkspace.jobs.reduce(function(result, job) { return result.concat(job.points || []); }, []);
            const previous = points.find(function(point) { return point.sourceId === sourceId; });
            if (previous) {
                microphone.text = previous.chain.microphone || "";
                audioInterface.text = previous.chain.interface || "";
                calibrator.text = previous.chain.calibrator || "";
            }
        }
        function openFor() {
            pointName.text = "";
            microphone.text = "";
            audioInterface.text = "";
            calibrator.text = "";
            inheritEquipment();
            open();
            pointScroll.contentItem.contentY = 0;
        }
        title: qsTr("New measurement point")
        padding: 20
        width: parent.width
        height: Math.min(pointFields.implicitHeight + 40, 420, detailScroll.availableHeight)
        onOpened: {
            pointError.text = "";
            pointName.forceActiveFocus();
            workspace.reveal(pointEditorSlot);
        }
        ScrollView {
            id: pointScroll
            objectName: "audiencePointScroll"
            anchors.fill: parent
            clip: true
            contentWidth: availableWidth
            contentHeight: pointFields.implicitHeight
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            ColumnLayout {
                id: pointFields
                width: pointScroll.availableWidth
                spacing: 12
                Design.Label {
                    Layout.fillWidth: true
                    text: qsTr("Choose the source and name the measurement point. Known equipment is reused; add identification only if it is missing.")
                    wrapMode: Text.WordWrap
                }
                Design.TextField {
                    id: pointName
                    objectName: "remotePointName"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Measurement point, e.g. FOH")
                    Accessible.name: placeholderText
                    maximumLength: 200
                }
                Design.ComboBox {
                    id: source
                    objectName: "remotePointSource"
                    Layout.fillWidth: true
                    model: workspace.remoteHost ? workspace.remoteHost.workspaceSnapshot.measurementSources || [] : sources
                    textRole: workspace.remoteHost ? "name" : "title"
                    Accessible.name: qsTr("Measurement source")
                    onActivated: pointDialog.inheritEquipment()
                }
                Design.TextField {
                    id: microphone
                    objectName: "remotePointMicrophone"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Microphone model / serial number")
                    Accessible.name: placeholderText
                    maximumLength: 500
                }
                Design.TextField {
                    id: audioInterface
                    objectName: "remotePointInterface"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Audio interface model / serial number")
                    Accessible.name: placeholderText
                    maximumLength: 500
                }
                Design.TextField {
                    id: calibrator
                    objectName: "remotePointCalibrator"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Calibrator model / serial number")
                    Accessible.name: placeholderText
                    maximumLength: 500
                }
                Design.Label {
                    id: pointError
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    color: Material.color(Material.Red)
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    Design.Button {
                        Layout.fillWidth: true
                        text: qsTr("Cancel")
                        onClicked: pointDialog.close()
                    }
                    Design.Button {
                        objectName: "saveAudienceLocations"
                        Layout.fillWidth: true
                        text: qsTr("Add measurement point")
                        enabled: !workspace.remoteCommandId && pointName.text.trim().length > 0 && source.currentIndex >= 0 &&
                            microphone.text.trim().length > 0 && audioInterface.text.trim().length > 0 && calibrator.text.trim().length > 0
                        onClicked: {
                            const selected = workspace.remoteHost ? null : sources.getShared(source.currentIndex).data;
                            if (!workspace.remoteHost && (!selected || selected.objectName !== "Measurement")) {
                                pointError.text = qsTr("Select a local Measurement, not a stored, calculated or remote source.");
                                return;
                            }
                            const chain = {
                                microphone: microphone.text.trim(),
                                interface: audioInterface.text.trim(),
                                calibrator: calibrator.text.trim(),
                                sourceSnapshot: selected ? selected.toJSON() : ({})
                            };
                            chain.audienceLocation = selected && selected.locationCorrection &&
                                Object.keys(selected.locationCorrection).length ? selected.locationCorrection : {
                                    measurementLocation: pointName.text.trim(),
                                    referenceLocationA: pointName.text.trim(),
                                    referenceLocationC: pointName.text.trim(),
                                    method: "direct", correctionADb: 0, correctionCDb: 0, evidence: ""
                                };
                            if (workspace.remoteHost) {
                                const remoteSources = workspace.remoteHost.workspaceSnapshot.measurementSources || [];
                                workspace.remoteCommand("addPoint",
                                    {jobId: workspace.selectedJobId,
                                     name: pointName.text, sourceId: remoteSources[source.currentIndex].uuid,
                                     chain: chain, location: chain.audienceLocation || {}});
                                return;
                            }
                            const saved = measurementWorkspace.addPoint(workspace.selectedJobId, pointName.text, sources.get(source.currentIndex), chain);
                            if (saved) {
                                pointName.clear();
                                pointError.text = "";
                                pointDialog.close();
                                Qt.callLater(function() { sessionPreparation.prepareNew(); });
                            } else {
                                pointError.text = measurementWorkspace.lastError;
                            }
                        }
                    }
                }
            }
        }
    }

    Dialog {
        id: archiveDialog
        title: qsTr("Archive this job?")
        background: Rectangle {
            color: Design.Theme.background
            radius: Design.Theme.radius
            border.color: Design.Theme.border
        }
        modal: true
        padding: 20
        anchors.centerIn: parent
        width: Math.min(workspace.width - 48, 468)
        implicitHeight: 320
        height: Math.min(workspace.height - 48, implicitHeight)
        standardButtons: Dialog.Ok | Dialog.Cancel
        contentItem: ScrollView {
            id: archiveScroll
            clip: true
            Design.Label {
                width: archiveScroll.availableWidth
                text: qsTr("The job and its measurements are retained, but its setup can no longer be edited or used for new preparations. Cancel any pending preparations before archiving.")
                wrapMode: Text.WordWrap
            }
        }
        onAccepted: {
            if (workspace.remoteHost)
                workspace.remoteCommand("archiveDraft", {jobId: workspace.selectedJobId});
            else
                measurementWorkspace.archiveDraft(workspace.selectedJobId);
        }
    }
}
