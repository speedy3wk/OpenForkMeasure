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
            } else if (workspace.remoteAction === "addPoint") {
                workspace.awaitRemotePoint = true;
                pointDialog.close();
            } else if (workspace.remoteAction === "updateAudienceLocation") {
                pointDialog.close();
            }
        }
    }

    property string selectedJobId: ""
    property bool showArchivedJobs: false
    readonly property var selectableJobs: measurementWorkspace.jobs.filter(function(job) {
        return workspace.showArchivedJobs || job.state === "draft" || job.id === workspace.selectedJobId;
    })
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
            visible: !workspace.selectedSessionId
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
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ColumnLayout {
                    id: jobDetails
                    width: detailScroll.availableWidth
                    spacing: 12
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.margins: 8
                        visible: !workspace.selectedSessionId
                        Design.Label { text: qsTr("Job"); font.pixelSize: 14; font.bold: true }
                        Design.ComboBox {
                            objectName: "preparationJobSelector"
                            Layout.fillWidth: true
                            model: workspace.selectableJobs
                            textRole: "name"
                            currentIndex: workspace.selectableJobs.findIndex(function(job) { return job.id === workspace.selectedJobId; })
                            Accessible.name: qsTr("Job defining the sources and profile for new measurements")
                            onActivated: function(index) { workspace.selectedJobId = workspace.selectableJobs[index].id; }
                        }
                        Design.CheckBox {
                            text: qsTr("Archived")
                            checked: workspace.showArchivedJobs
                            onToggled: workspace.showArchivedJobs = checked
                        }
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
                            text: qsTr("Add point")
                            enabled: measurementWorkspace.ready && workspace.selectedJob && workspace.selectedJob.state === "draft"
                            onClicked: pointDialog.openFor(null)
                        }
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
                                Design.Button {
                                    objectName: "editAudienceLocations"
                                    text: qsTr("Audience locations & corrections")
                                    visible: !!workspace.selectedJob && workspace.selectedJob.profile.kind === "audience"
                                    enabled: !!workspace.selectedJob && workspace.selectedJob.state === "draft"
                                    onClicked: pointDialog.openFor(pointFrame.modelData)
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
    Dialog {
        id: newJob
        parent: Overlay.overlay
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
        modal: true
        padding: 20
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 540)
        height: Math.min(implicitHeight, parent.height - 48)
        onOpened: jobName.forceActiveFocus()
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
                    profiles: measurementWorkspace.profiles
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

    Dialog {
        id: pointDialog
        parent: Overlay.overlay
        objectName: "audiencePointDialog"
        property var editingPoint: null
        function openFor(point) {
            editingPoint = point;
            pointName.text = point ? point.name : "";
            microphone.text = point ? point.chain.microphone : "";
            audioInterface.text = point ? point.chain.interface : "";
            calibrator.text = point ? point.chain.calibrator : "";
            const location = point ? point.chain.audienceLocation || {} : {};
            correctionMethod.currentIndex = location.method === "transfer" ? 1 : 0;
            microphoneLocation.text = location.measurementLocation || "";
            referenceA.text = location.referenceLocationA || "";
            referenceC.text = location.referenceLocationC || "";
            correctionA.text = String(location.correctionADb || 0);
            correctionC.text = String(location.correctionCDb || 0);
            correctionEvidence.text = location.evidence || "";
            open();
            pointScroll.contentItem.contentY = 0;
        }
        title: editingPoint ? qsTr("Audience locations & corrections") : qsTr("Document measurement point")
        modal: true
        padding: 20
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 580)
        height: Math.min(parent.height - 48, 580)
        onOpened: {
            pointError.text = "";
            pointName.forceActiveFocus();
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
                    text: qsTr("Choose an existing Measurement source and enter the microphone, interface and calibrator used at this point.")
                    wrapMode: Text.WordWrap
                }
                Design.TextField {
                    id: pointName
                    objectName: "remotePointName"
                    readOnly: !!pointDialog.editingPoint
                    Layout.fillWidth: true
                    placeholderText: qsTr("Measurement point name")
                    Accessible.name: placeholderText
                    maximumLength: 200
                }
                Design.ComboBox {
                    id: source
                    objectName: "remotePointSource"
                    visible: !pointDialog.editingPoint
                    Layout.fillWidth: true
                    model: workspace.remoteHost ? workspace.remoteHost.workspaceSnapshot.measurementSources || [] : sources
                    textRole: workspace.remoteHost ? "name" : "title"
                    Accessible.name: qsTr("Measurement source")
                }
                Design.TextField {
                    id: microphone
                    objectName: "remotePointMicrophone"
                    readOnly: !!pointDialog.editingPoint
                    Layout.fillWidth: true
                    placeholderText: qsTr("Microphone model / serial number")
                    Accessible.name: placeholderText
                    maximumLength: 500
                }
                Design.TextField {
                    id: audioInterface
                    objectName: "remotePointInterface"
                    readOnly: !!pointDialog.editingPoint
                    Layout.fillWidth: true
                    placeholderText: qsTr("Audio interface model / serial number")
                    Accessible.name: placeholderText
                    maximumLength: 500
                }
                Design.TextField {
                    id: calibrator
                    objectName: "remotePointCalibrator"
                    readOnly: !!pointDialog.editingPoint
                    Layout.fillWidth: true
                    placeholderText: qsTr("Calibrator model / serial number")
                    Accessible.name: placeholderText
                    maximumLength: 500
                }
                ColumnLayout {
                    id: audienceSetup
                    Layout.fillWidth: true
                    visible: !!workspace.selectedJob && workspace.selectedJob.profile.kind === "audience"
                    Design.Label {
                        Layout.fillWidth: true
                        font.bold: true
                        text: qsTr("Audience measurement locations")
                        wrapMode: Text.WordWrap
                    }
                    Design.TextField {
                        id: microphoneLocation
                        objectName: "audienceMicrophoneLocation"
                        Layout.fillWidth: true
                        placeholderText: qsTr("Microphone location")
                        Accessible.name: placeholderText
                        maximumLength: 500
                    }
                    Design.ComboBox {
                        id: correctionMethod
                        objectName: "audienceCorrectionMethod"
                        Layout.fillWidth: true
                        model: [qsTr("Direct measurement at the loudest audience location"), qsTr("Transfer corrections from a separate microphone location")]
                        Accessible.name: qsTr("Audience-location correction method")
                    }
                    Design.TextField {
                        id: referenceA
                        objectName: "audienceReferenceA"
                        visible: correctionMethod.currentIndex === 1
                        readOnly: correctionMethod.currentIndex === 0
                        Layout.fillWidth: true
                        placeholderText: qsTr("Loudest audience location - A weighting")
                        Accessible.name: placeholderText
                        maximumLength: 500
                    }
                    Design.TextField {
                        id: referenceC
                        objectName: "audienceReferenceC"
                        visible: correctionMethod.currentIndex === 1
                        readOnly: correctionMethod.currentIndex === 0
                        Layout.fillWidth: true
                        placeholderText: qsTr("Loudest audience location - C weighting")
                        Accessible.name: placeholderText
                        maximumLength: 500
                    }
                    Design.Label {
                        Layout.fillWidth: true
                        text: qsTr("Correction = level at audience location minus level at microphone. A and C corrections are independent and applied once.")
                        wrapMode: Text.WordWrap
                        visible: correctionMethod.currentIndex === 1
                    }
                    Design.TextField {
                        id: correctionA
                        objectName: "audienceCorrectionA"
                        Layout.fillWidth: true
                        text: "0"
                        visible: correctionMethod.currentIndex === 1
                        placeholderText: qsTr("A correction (dB)")
                        Accessible.name: placeholderText
                        validator: DoubleValidator {
                            locale: "C"
                            bottom: -60
                            top: 60
                        }
                    }
                    Design.TextField {
                        id: correctionC
                        objectName: "audienceCorrectionC"
                        Layout.fillWidth: true
                        text: "0"
                        visible: correctionMethod.currentIndex === 1
                        placeholderText: qsTr("C correction (dB)")
                        Accessible.name: placeholderText
                        validator: DoubleValidator {
                            locale: "C"
                            bottom: -60
                            top: 60
                        }
                    }
                    Design.TextField {
                        id: correctionEvidence
                        objectName: "audienceCorrectionEvidence"
                        Layout.fillWidth: true
                        visible: correctionMethod.currentIndex === 1
                        placeholderText: qsTr("Correction measurement / protocol reference")
                        Accessible.name: placeholderText
                        maximumLength: 1000
                    }
                }
                Design.Label {
                    id: pointError
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    color: Material.color(Material.Red)
                }
                RowLayout {
                    Layout.alignment: Qt.AlignRight
                    Design.Button {
                        text: qsTr("Cancel")
                        onClicked: pointDialog.close()
                    }
                    Design.Button {
                        objectName: "saveAudienceLocations"
                        text: pointDialog.editingPoint ? qsTr("Save locations") : qsTr("Add point")
                        enabled: !workspace.remoteCommandId && pointName.text.trim().length > 0 && (pointDialog.editingPoint || source.currentIndex >= 0) && microphone.text.trim().length > 0 && audioInterface.text.trim().length > 0 && calibrator.text.trim().length > 0 && (!audienceSetup.visible || (microphoneLocation.text.trim().length > 0 && (correctionMethod.currentIndex === 0 || (referenceA.text.trim().length > 0 && referenceC.text.trim().length > 0 && correctionA.acceptableInput && correctionC.acceptableInput && correctionA.text.trim().length > 0 && correctionC.text.trim().length > 0 && correctionEvidence.text.trim().length > 0))))
                        onClicked: {
                            const selected = pointDialog.editingPoint || workspace.remoteHost ? null : sources.getShared(source.currentIndex).data;
                            if (!workspace.remoteHost && !pointDialog.editingPoint && (!selected || selected.objectName !== "Measurement")) {
                                pointError.text = qsTr("Select a local Measurement, not a stored, calculated or remote source.");
                                return;
                            }
                            const chain = {
                                microphone: microphone.text.trim(),
                                interface: audioInterface.text.trim(),
                                calibrator: calibrator.text.trim(),
                                sourceSnapshot: selected ? selected.toJSON() : ({})
                            };
                            if (audienceSetup.visible)
                                chain.audienceLocation = {
                                    measurementLocation: microphoneLocation.text.trim(),
                                    referenceLocationA: correctionMethod.currentIndex === 0 ? microphoneLocation.text.trim() : referenceA.text.trim(),
                                    referenceLocationC: correctionMethod.currentIndex === 0 ? microphoneLocation.text.trim() : referenceC.text.trim(),
                                    method: correctionMethod.currentIndex === 0 ? "direct" : "transfer",
                                    correctionADb: correctionMethod.currentIndex === 0 ? 0 : Number(correctionA.text),
                                    correctionCDb: correctionMethod.currentIndex === 0 ? 0 : Number(correctionC.text),
                                    evidence: correctionMethod.currentIndex === 0 ? "" : correctionEvidence.text.trim()
                                };
                            if (workspace.remoteHost) {
                                const remoteSources = workspace.remoteHost.workspaceSnapshot.measurementSources || [];
                                workspace.remoteCommand(pointDialog.editingPoint ? "updateAudienceLocation" : "addPoint",
                                    {jobId: workspace.selectedJobId,
                                     pointId: pointDialog.editingPoint ? pointDialog.editingPoint.id : "",
                                     name: pointName.text, sourceId: pointDialog.editingPoint ? "" : remoteSources[source.currentIndex].uuid,
                                     chain: chain, location: chain.audienceLocation || {}});
                                return;
                            }
                            const saved = pointDialog.editingPoint ? measurementWorkspace.updateAudienceLocation(workspace.selectedJobId, pointDialog.editingPoint.id, chain.audienceLocation) : measurementWorkspace.addPoint(workspace.selectedJobId, pointName.text, sources.get(source.currentIndex), chain);
                            if (saved) {
                                pointName.clear();
                                pointError.text = "";
                                pointDialog.close();
                                if (!pointDialog.editingPoint)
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
