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
            } else if (workspace.remoteAction === "updateJobProfile") {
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
        if (!selectedJobId && measurementWorkspace.jobs.length > 0)
            selectedJobId = measurementWorkspace.jobs[0].id;
    }

    header: ToolBar {
        RowLayout {
            anchors.fill: parent
            anchors.margins: 8
            Design.Label {
                text: qsTr("Source, checks & profile")
                font.bold: true
                font.pixelSize: 16
                Layout.fillWidth: true
            }
            Design.ToolButton {
                text: qsTr("New measurement")
                enabled: measurementWorkspace.ready && workspace.selectedJob && workspace.selectedJob.points.length > 0
                onClicked: sessionPreparation.prepareNew()
            }
            Design.ToolButton {
                text: qsTr("Refresh")
                onClicked: measurementWorkspace.initialize() && measurementWorkspace.reload()
            }
            Design.ToolButton {
                objectName: "newMeasurementJob"
                text: qsTr("New job")
                enabled: measurementWorkspace.ready
                onClicked: newJob.openFor(null)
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
                text: qsTr("Plan and document sound measurements")
                font.pixelSize: 18
                font.bold: true
                wrapMode: Text.WordWrap
            }
            Design.Label {
                Layout.fillWidth: true
                text: qsTr("Create a job, add measurement points, then prepare and record each measurement.")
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

            ListView {
                id: jobsList
                visible: false
                SplitView.preferredWidth: 280
                SplitView.minimumWidth: 200
                clip: true
                model: measurementWorkspace.jobs
                spacing: 4
                ScrollBar.vertical: ScrollBar {}
                delegate: ItemDelegate {
                    required property var modelData
                    width: ListView.view.width
                    highlighted: workspace.selectedJobId === modelData.id
                    contentItem: ColumnLayout {
                        spacing: 3
                        Design.Label {
                            Layout.fillWidth: true
                            text: modelData.name
                            font.bold: true
                            elide: Text.ElideRight
                        }
                        Design.Label {
                            Layout.fillWidth: true
                            text: (modelData.state === "draft" ? qsTr("Draft") : qsTr("Archived")) + " | " + (modelData.points.length === 1 ? qsTr("1 point") : qsTr("%1 points").arg(modelData.points.length))
                            opacity: 0.72
                            font.pixelSize: 12
                            elide: Text.ElideRight
                        }
                    }
                    Accessible.name: modelData.name + ", " + (modelData.state === "draft" ? qsTr("Draft") : qsTr("Archived")) + ", " + qsTr("%1 points").arg(modelData.points.length)
                    onClicked: workspace.selectedJobId = modelData.id
                }
                Design.Label {
                    anchors.fill: parent
                    anchors.margins: 12
                    visible: jobsList.count === 0
                    wrapMode: Text.WordWrap
                    text: qsTr("No jobs yet. Create one to document the purpose and measurement points.")
                }
            }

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
                        visible: !workspace.selectedSessionId && measurementWorkspace.jobs.length > 1
                        Design.Label { text: qsTr("Preparation job"); font.pixelSize: 14 }
                        Design.ComboBox {
                            objectName: "preparationJobSelector"
                            Layout.fillWidth: true
                            model: measurementWorkspace.jobs
                            textRole: "name"
                            currentIndex: measurementWorkspace.jobs.findIndex(function(job) { return job.id === workspace.selectedJobId; })
                            Accessible.name: qsTr("Job defining the sources and profile for new measurements")
                            onActivated: function(index) { workspace.selectedJobId = measurementWorkspace.jobs[index].id; }
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.margins: 8
                        Design.Label {
                            Layout.fillWidth: true
                            text: workspace.selectedJob ? workspace.selectedJob.name : qsTr("Select a job")
                            font.pixelSize: 24
                            font.bold: true
                            wrapMode: Text.WordWrap
                        }
                        Design.Label {
                            visible: !!workspace.selectedJob && !workspace.selectedSessionId
                            text: workspace.selectedJob && workspace.selectedJob.state === "draft" ? qsTr("Draft") : qsTr("Archived")
                            padding: 8
                            background: Rectangle {
                                radius: 8
                                color: workspace.surfaceColor
                                border.color: workspace.surfaceBorderColor
                            }
                        }
                    }
                    Design.Label {
                        Layout.fillWidth: true
                        Layout.margins: 8
                        visible: !!workspace.selectedJob
                        text: workspace.selectedJob ? qsTr("%1 | %2").arg(workspace.selectedJob.profile.name).arg(workspace.selectedJob.profile.scope) : ""
                        wrapMode: Text.WordWrap
                        opacity: 0.78
                    }
                    Design.Label {
                        Layout.fillWidth: true
                        Layout.margins: 8
                        visible: !workspace.selectedJob
                        text: qsTr("Choose a job to review its points and measurement history, or create a new job to get started.")
                        wrapMode: Text.WordWrap
                    }
                    Flow {
                        Layout.fillWidth: true
                        Layout.margins: 8
                        spacing: 8
                        Design.Button {
                            objectName: "editMeasurementProfile"
                            text: qsTr("Change profile")
                            enabled: measurementWorkspace.ready && workspace.selectedJob && workspace.selectedJob.state === "draft"
                            onClicked: newJob.openFor(workspace.selectedJob)
                        }
                        Design.Button {
                            text: qsTr("Add point")
                            enabled: measurementWorkspace.ready && workspace.selectedJob && workspace.selectedJob.state === "draft"
                            onClicked: pointDialog.openFor(null)
                        }
                        Design.Button {
                            text: qsTr("Archive draft")
                            enabled: measurementWorkspace.ready && workspace.selectedJob && workspace.selectedJob.state === "draft"
                            onClicked: archiveDialog.open()
                        }
                    }
                    Repeater {
                        model: workspace.selectedJob ? workspace.selectedJob.points : []
                        delegate: Design.Frame {
                            id: pointFrame
                            required property var modelData
                            visible: !workspace.selectedSessionId
                            Layout.fillWidth: true
                            Layout.margins: 8
                            padding: 14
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
                                    text: qsTr("Source: %1\nMicrophone: %2 | Interface: %3 | Calibrator: %4").arg(pointFrame.modelData.sourceId).arg(pointFrame.modelData.chain.microphone).arg(pointFrame.modelData.chain.interface).arg(pointFrame.modelData.chain.calibrator)
                                    wrapMode: Text.WordWrap
                                    opacity: 0.76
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

    Dialog {
        id: newJob
        parent: Overlay.overlay
        objectName: "newMeasurementJobDialog"
        property string editingJobId: ""
        property var preservedCustomRules: []
        property var leqRule: null
        property var peakRule: null
        function openFor(job) {
            editingJobId = job ? job.id : "";
            jobName.text = job ? job.name : "";
            const profiles = measurementWorkspace.profiles;
            profile.currentIndex = job ? profiles.findIndex(function (p) {
                return p.id === job.profile.id;
            }) : 0;
            customLeqA.text = "";
            customPeakC.text = "";
            const extraRules = [];
            leqRule = null;
            peakRule = null;
            customRationale.text = job && job.profile.id === "custom" && job.profile.assessmentRules.length > 0 ? job.profile.source : "";
            if (job && job.profile.id === "custom") {
                for (const rule of job.profile.assessmentRules) {
                    if (rule.metric === "leqADb" && !leqRule) {
                        leqRule = rule;
                        customLeqA.text = String(rule.limitDb);
                    } else if (rule.metric === "sampledPeakCDb" && !peakRule) {
                        peakRule = rule;
                        customPeakC.text = String(rule.limitDb);
                    } else {
                        extraRules.push(rule);
                    }
                }
            }
            preservedCustomRules = extraRules;
            open();
            jobForm.contentY = 0;
        }
        title: editingJobId ? qsTr("Change measurement profile") : qsTr("New measurement job")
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
                    readOnly: !!newJob.editingJobId
                }
                Design.ComboBox {
                    id: profile
                    objectName: "measurementJobProfile"
                    Layout.fillWidth: true
                    model: measurementWorkspace.profiles
                    textRole: "name"
                    Accessible.name: qsTr("Rule profile")
                }
                Design.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: profile.currentIndex >= 0 ? measurementWorkspace.profiles[profile.currentIndex].scope : ""
                }
                Design.Label {
                    text: newJob.editingJobId ? qsTr("Changes apply to new measurements only. Existing preparations, recordings and reports keep their original profile.") : qsTr("Select a measurement procedure or configure your own limits. Equipment checks and event duties are documented separately.")
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                }
                Design.Label {
                    visible: customRationale.visible && newJob.preservedCustomRules.length > 0
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: qsTr("%1 additional saved rules are preserved unchanged.").arg(newJob.preservedCustomRules.length)
                }
                Design.Label {
                    visible: customRationale.visible
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: qsTr("Custom threshold rationale / source")
                }
                Design.TextField {
                    id: customRationale
                    objectName: "customThresholdRationale"
                    visible: profile.currentIndex >= 0 && measurementWorkspace.profiles[profile.currentIndex].id === "custom"
                    Layout.fillWidth: true
                    Accessible.name: qsTr("Custom threshold rationale / source")
                    maximumLength: 1000
                }
                Design.Label {
                    visible: customRationale.visible
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: qsTr("Optional maximum Leq dB(A)")
                }
                Design.TextField {
                    id: customLeqA
                    objectName: "customLeqAThreshold"
                    visible: customRationale.visible
                    Layout.fillWidth: true
                    Accessible.name: qsTr("Optional maximum Leq dB(A)")
                    validator: DoubleValidator {
                        locale: "C"
                        bottom: -300
                        top: 300
                    }
                    inputMethodHints: Qt.ImhFormattedNumbersOnly
                }
                Design.Label {
                    visible: customRationale.visible
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: qsTr("Optional maximum sampled peak dB(C)")
                }
                Design.TextField {
                    id: customPeakC
                    objectName: "customPeakCThreshold"
                    visible: customRationale.visible
                    Layout.fillWidth: true
                    Accessible.name: qsTr("Optional maximum sampled peak dB(C)")
                    validator: DoubleValidator {
                        locale: "C"
                        bottom: -300
                        top: 300
                    }
                    inputMethodHints: Qt.ImhFormattedNumbersOnly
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
                        text: newJob.editingJobId ? qsTr("Save profile") : qsTr("Create")
                        enabled: !workspace.remoteCommandId && jobName.text.trim().length > 0 && profile.currentIndex >= 0 && (!customRationale.visible || ((customLeqA.text.length === 0 || customLeqA.acceptableInput) && (customPeakC.text.length === 0 || customPeakC.acceptableInput) && ((customLeqA.text.length === 0 && customPeakC.text.length === 0 && newJob.preservedCustomRules.length === 0) ? customRationale.text.trim().length === 0 : customRationale.text.trim().length > 0)))
                        onClicked: {
                            const rules = customRationale.visible ? newJob.preservedCustomRules.slice() : [];
                            if (customRationale.visible && customLeqA.text.length > 0)
                                rules.push(Object.assign({}, newJob.leqRule || {
                                    id: "custom-leq-a",
                                    metric: "leqADb",
                                    comparison: "less-or-equal"
                                }, {
                                    limitDb: Number(customLeqA.text)
                                }));
                            if (customRationale.visible && customPeakC.text.length > 0)
                                rules.push(Object.assign({}, newJob.peakRule || {
                                    id: "custom-peak-c",
                                    metric: "sampledPeakCDb",
                                    comparison: "less-or-equal"
                                }, {
                                    limitDb: Number(customPeakC.text)
                                }));
                            const id = measurementWorkspace.profiles[profile.currentIndex].id;
                            const rationale = customRationale.visible ? customRationale.text : "";
                            if (workspace.remoteHost) {
                                workspace.remoteCommand(newJob.editingJobId ? "updateJobProfile" : "createJob",
                                    {jobId: newJob.editingJobId, name: jobName.text, profileId: id,
                                     assessmentRules: rules, rationale: rationale});
                                return;
                            }
                            const saved = newJob.editingJobId ? measurementWorkspace.updateJobProfile(newJob.editingJobId, id, rules, rationale) : measurementWorkspace.createJob(jobName.text, id, rules, rationale);
                            if (saved) {
                                if (!newJob.editingJobId)
                                    workspace.selectedJobId = measurementWorkspace.jobs[measurementWorkspace.jobs.length - 1].id;
                                jobName.clear();
                                customRationale.clear();
                                customLeqA.clear();
                                customPeakC.clear();
                                newJob.close();
                                if (!newJob.editingJobId)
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
        title: qsTr("Archive this draft?")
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
                text: qsTr("The draft and its points will be retained, but no longer editable.")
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
