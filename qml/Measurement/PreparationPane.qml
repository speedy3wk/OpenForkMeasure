pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import OpenForkMeasure
import OpenForkMeasure.Design as Design

Page {
    id: workspace
    objectName: "preparationPane"
    title: qsTr("Preparation")
    width: 1100
    height: 760
    visible: true
    signal measurementSelected(string sessionId)
    signal liveRequested(string sessionId)
    signal historyRequested(string sessionId)
    signal contextWarning(string warning)
    // "setup": procedure and points of the job; "measurement": the selected measurement only.
    property string mode: "setup"
    property string selectedSessionId: ""
    // The proxy hides whether this pane talks to the local workspace or a remote
    // host; the pane only ever sees one backend.
    required property WorkspaceProxy backend
    readonly property WorkspaceProxy measurementWorkspace: backend
    property string pendingRequestId: ""
    property string pendingAction: ""
    property string newRemoteJobId: ""
    property bool awaitRemotePoint: false
    readonly property bool jobEditable: measurementWorkspace.ready && !!selectedJob && selectedJob.state === "draft"
    function createJob(continueToMeasurement: bool): void { newJob.openFor(!!continueToMeasurement); }
    function addPoint(continueToMeasurement: bool): void { pointDialog.openFor(!!continueToMeasurement); }
    function prepareNew(): void { sessionPreparation.prepareNew(); }
    function setUpRecording(session: var): void { sessionPreparation.setUpRecording(session); }
    function renameCurrentJob(): void { if (selectedJob) renameJob.openFor(selectedJob); }
    function archiveCurrentJob(): void { if (selectedJob) archiveDialog.open(); }
    function deleteCurrentJob(): void { if (selectedJob) jobDeletion.openFor(selectedJob); }
    function editProcedure(): void { if (selectedJob) profileDialog.openFor(selectedJob, null); }
    function openProfileLibrary(): void { profileLibrary.open(); }
    background: Rectangle { color: Design.Theme.background }
    SourceModel {
        id: sources
        list: Sources
        unrollGroups: true
    }
    // The local source list is a live model owned by QML; a remote host sends a
    // plain list. This is the only place that knows the difference.
    readonly property var sourceModel: backend.remote ? backend.measurementSources : sources
    readonly property string sourceTextRole: backend.remote ? "name" : "title"
    function sourceUuidAt(index: int): string {
        if (index < 0)
            return "";
        if (backend.remote)
            return (backend.measurementSources[index] || {}).uuid || "";
        return String(sources.get(index)).replace(/[{}]/g, "");
    }
    // Reverse lookup so editing a point preselects the source it already uses.
    function sourceIndexFor(uuid: string): int {
        if (!uuid)
            return -1;
        const wanted = String(uuid).replace(/[{}]/g, "");
        const count = backend.remote ? (backend.measurementSources || []).length : sources.count;
        for (let index = 0; index < count; ++index) {
            if (sourceUuidAt(index) === wanted)
                return index;
        }
        return -1;
    }

    // Every command returns a request id; only the reply carrying that id is
    // handled here, so a second pane issuing the same operation is unaffected.
    function runCommand(action: string, args: var): void {
        if (pendingRequestId)
            return;
        pendingAction = action;
        pendingRequestId = backend.call(action, args);
    }
    function resetContext(): void {
        workspace.pendingRequestId = "";
        workspace.pendingAction = "";
        workspace.newRemoteJobId = "";
        workspace.awaitRemotePoint = false;
        newJob.close();
        renameJob.close();
        pointDialog.close();
        archiveDialog.close();
        jobDeletion.close();
    }
    onBackendChanged: resetContext()
    Connections {
        target: workspace.backend
        function onRemoteHostChanged(): void { workspace.resetContext(); }
        function onCommandFinished(requestId: string, operation: string, state: string,
                                   error: string, result: var): void {
            if (requestId !== workspace.pendingRequestId)
                return;
            workspace.pendingRequestId = "";
            if (state !== "completed") {
                if (workspace.pendingAction === "addPoint" || workspace.pendingAction === "updateAudienceLocation")
                    pointError.text = error || qsTr("The request failed; refresh before retrying.");
                return;
            }
            if (workspace.pendingAction === "createJob") {
                workspace.newRemoteJobId = (result || {}).jobId || "";
                workspace.selectedJobId = workspace.newRemoteJobId;
                newJob.close();
            } else if (workspace.pendingAction === "renameJob") {
                renameJob.close();
            } else if (workspace.pendingAction === "addPoint") {
                workspace.awaitRemotePoint = pointDialog.continueToMeasurement;
                pointDialog.close();
            } else if (workspace.pendingAction === "updateAudienceLocation") {
                pointDialog.close();
            }
        }
    }

    property string selectedJobId: ""
    readonly property var selectedJob: measurementWorkspace.jobs.find(function(job: var): bool {
        return job.id === workspace.selectedJobId;
    }) || null

    onVisibleChanged: {
        if (visible) {
            measurementWorkspace.initialize();
            selectFirstJob();
        }
    }
    Connections {
        target: workspace.measurementWorkspace
        function onJobsChanged() {
            workspace.selectFirstJob();
            if (workspace.newRemoteJobId && workspace.selectedJob) {
                workspace.newRemoteJobId = "";
                const proceed = newJob.continueToMeasurement;
                Qt.callLater(function() { pointDialog.openFor(proceed); });
            } else if (workspace.awaitRemotePoint && workspace.selectedJob) {
                workspace.awaitRemotePoint = false;
                Qt.callLater(function() { sessionPreparation.prepareNew(); });
            }
        }
    }

    function selectFirstJob(): void {
        if (!measurementWorkspace.jobs.some(function(job: var): bool { return job.id === selectedJobId; })) {
            const first = measurementWorkspace.jobs.find(function(job: var): bool { return job.state === "draft"; });
            selectedJobId = first ? first.id : measurementWorkspace.jobs.length ? measurementWorkspace.jobs[0].id : "";
        }
    }

    ScrollView {
        id: detailScroll
        objectName: "measurementJobScroll"
        anchors.fill: parent
        clip: true
        contentWidth: availableWidth
        contentHeight: jobDetails.implicitHeight + 40
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        ColumnLayout {
            id: jobDetails
            width: Math.min(detailScroll.availableWidth - 32, 860)
            x: Math.max(16, (detailScroll.availableWidth - width) / 2)
            y: 16
            spacing: 12
            Design.Label {
                Layout.fillWidth: true
                visible: workspace.mode === "setup" && !!workspace.selectedJob && workspace.selectedJob.state !== "draft"
                text: qsTr("This job is archived. Its measurements remain available; its setup can no longer be changed.")
                color: Design.Theme.secondary
                wrapMode: Text.WordWrap
            }
            Design.Label {
                Layout.fillWidth: true
                visible: !workspace.selectedJob
                text: qsTr("Choose a job above or create a new one.")
                color: Design.Theme.secondary
                wrapMode: Text.WordWrap
            }

            Design.SectionHeader {
                Layout.topMargin: 8
                visible: workspace.mode === "setup" && !!workspace.selectedJob
                text: qsTr("Procedure & limits")
                Design.Button {
                    objectName: "editMeasurementProfile"
                    text: qsTr("Change…")
                    enabled: workspace.jobEditable
                    onClicked: workspace.editProcedure()
                }
            }
            Design.Card {
                visible: workspace.mode === "setup" && !!workspace.selectedJob
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.topMargin: 10
                    Layout.bottomMargin: 10
                    spacing: 4
                    Design.Label {
                        Layout.fillWidth: true
                        text: workspace.selectedJob ? workspace.selectedJob.profile.name : ""
                        font.weight: Font.DemiBold
                        wrapMode: Text.WordWrap
                    }
                    Design.Label {
                        Layout.fillWidth: true
                        visible: text.length > 0
                        text: workspace.selectedJob ? workspace.selectedJob.profile.scope || "" : ""
                        color: Design.Theme.secondary
                        wrapMode: Text.WordWrap
                        maximumLineCount: 3
                        elide: Text.ElideRight
                    }
                }
            }

            Design.SectionHeader {
                Layout.topMargin: 8
                visible: workspace.mode === "setup" && !!workspace.selectedJob
                text: qsTr("Measurement points")
                Design.Button {
                    objectName: "addMeasurementPoint"
                    text: qsTr("Add point…")
                    enabled: workspace.jobEditable
                    onClicked: workspace.addPoint(false)
                }
            }
            Design.Card {
                visible: workspace.mode === "setup" && !!workspace.selectedJob
                Design.Label {
                    Layout.fillWidth: true
                    Layout.topMargin: 10
                    Layout.bottomMargin: 10
                    visible: !!workspace.selectedJob && workspace.selectedJob.points.length === 0
                    text: qsTr("No measurement points yet. Add each microphone position you want to measure, for example FOH or Front row.")
                    color: Design.Theme.secondary
                    wrapMode: Text.WordWrap
                }
                Repeater {
                    model: workspace.selectedJob ? workspace.selectedJob.points : []
                    delegate: ColumnLayout {
                        id: pointRow
                        required property var modelData
                        required property int index
                        Layout.fillWidth: true
                        spacing: 2
                        Design.Divider { visible: pointRow.index > 0 }
                        RowLayout {
                            Layout.fillWidth: true
                            Layout.topMargin: 8
                            Design.Label {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                Layout.preferredWidth: 1
                                text: pointRow.modelData.name
                                font.weight: Font.DemiBold
                                elide: Text.ElideRight
                            }
                            Design.Label {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                Layout.preferredWidth: 1
                                horizontalAlignment: Text.AlignRight
                                text: (pointRow.modelData.chain.sourceSnapshot || {}).name || qsTr("Measurement source")
                                color: Design.Theme.secondary
                                elide: Text.ElideRight
                            }
                            Design.Button {
                                objectName: "editMeasurementPoint-" + pointRow.modelData.id
                                text: qsTr("Edit")
                                enabled: workspace.jobEditable
                                onClicked: pointDialog.openForEdit(pointRow.modelData)
                            }
                            Design.Button {
                                objectName: "deleteMeasurementPoint-" + pointRow.modelData.id
                                text: qsTr("Delete")
                                enabled: workspace.jobEditable
                                onClicked: pointDeletion.openFor(pointRow.modelData)
                            }
                        }
                        Design.Disclosure {
                            id: pointDetails
                            text: qsTr("Equipment")
                            Layout.bottomMargin: pointDetails.checked ? 0 : 6
                        }
                        Design.Label {
                            Layout.fillWidth: true
                            Layout.leftMargin: 18
                            Layout.bottomMargin: 8
                            visible: pointDetails.checked
                            wrapMode: Text.WordWrap
                            text: qsTr("Microphone: %1\nInterface: %2\nCalibrator: %3")
                                .arg(pointRow.modelData.chain.microphone).arg(pointRow.modelData.chain.interface)
                                .arg(pointRow.modelData.chain.calibrator)
                            color: Design.Theme.secondary
                        }
                    }
                }
            }

            Sessions {
                id: sessionPreparation
                backend: workspace.backend
                Layout.fillWidth: true
                visible: workspace.mode === "measurement" && !!workspace.selectedJob
                job: workspace.selectedJob
                selectedSessionId: workspace.selectedSessionId
                onMeasurementSelected: function(id) {
                    workspace.selectedSessionId = id;
                    workspace.measurementSelected(id);
                }
                onLiveRequested: function(id) { workspace.liveRequested(id); }
                onHistoryRequested: function(id) { workspace.historyRequested(id); }
                onContextWarning: function(warning: string): void { workspace.contextWarning(warning); }
            }
        }
    }

    ProfileDialog {
        id: profileDialog
        backend: workspace.backend
    }
    ProfileLibrary {
        id: profileLibrary
        backend: workspace.backend
        canChoose: workspace.jobEditable
        onProfileSelected: function(profile) { profileDialog.openFor(workspace.selectedJob, profile); }
    }
    Sheet {
        id: jobDeletion
        objectName: "deleteMeasurementJobDialog"
        scrollObjectName: "deleteMeasurementJobScroll"
        property string jobId: ""
        property string jobName: ""
        property int measurementCount: 0
        function openFor(job: var): void {
            jobDeletion.jobId = job.id;
            jobDeletion.jobName = job.name;
            jobDeletion.measurementCount = workspace.measurementWorkspace.sessions.filter(function(s: var): bool { return s.jobId === job.id; }).length;
            open();
        }
        title: qsTr("Delete “%1”?").arg(jobDeletion.jobName)
        preferredWidth: 520
        Design.Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: jobDeletion.measurementCount === 1 ?
                qsTr("The job and its measurement, including recordings and calibration archives, are removed permanently.") :
                qsTr("The job and its %1 measurements, including recordings and calibration archives, are removed permanently.").arg(jobDeletion.measurementCount)
        }
        Design.Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Design.Theme.secondary
            text: qsTr("Exported reports and external protocols are kept. Running recordings prevent deletion.")
        }
        Design.Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            visible: workspace.measurementWorkspace.lastError.length > 0
            text: workspace.measurementWorkspace.lastError
            color: Design.Theme.danger
        }
        actions: [
            Design.Button {
                text: qsTr("Archive Instead")
                visible: workspace.jobEditable && workspace.selectedJobId === jobDeletion.jobId
                onClicked: { jobDeletion.close(); archiveDialog.open(); }
            },
            Design.Button {
                text: qsTr("Cancel")
                onClicked: jobDeletion.close()
            },
            Design.Button {
                objectName: "confirmDeleteMeasurementJob"
                text: qsTr("Delete")
                highlighted: true
                destructive: true
                enabled: !workspace.backend.remote && workspace.backend.ready
                onClicked: {
                    if (!workspace.backend.deleteJob(jobDeletion.jobId))
                        return;
                    jobDeletion.close();
                    if (workspace.selectedSessionId)
                        workspace.measurementSelected("");
                    workspace.selectFirstJob();
                }
            }
        ]
    }
    Sheet {
        id: renameJob
        objectName: "renameMeasurementJobEditor"
        property string jobId: ""
        function openFor(job: var): void {
            jobId = job.id;
            renamedJobName.text = job.name;
            open();
        }
        title: qsTr("Rename job")
        preferredWidth: 420
        onOpened: {
            renamedJobName.forceActiveFocus();
            renamedJobName.selectAll();
        }
        Design.TextField {
            id: renamedJobName
            objectName: "renamedMeasurementJobName"
            Layout.fillWidth: true
            maximumLength: 200
            Accessible.name: qsTr("Job name")
            onAccepted: saveJobName.clicked()
        }
        actions: [
            Design.Button {
                text: qsTr("Cancel")
                onClicked: renameJob.close()
            },
            Design.Button {
                id: saveJobName
                objectName: "saveMeasurementJobName"
                text: qsTr("Rename")
                highlighted: true
                enabled: !workspace.pendingRequestId && renamedJobName.text.trim().length > 0
                onClicked: {
                    if (!enabled)
                        return;
                    workspace.runCommand("renameJob", {jobId: renameJob.jobId, name: renamedJobName.text});
                }
            }
        ]
    }
    Sheet {
        id: newJob
        objectName: "newMeasurementJobDialog"
        scrollObjectName: "newMeasurementJobScroll"
        property bool continueToMeasurement: false
        function openFor(proceed: bool): void {
            continueToMeasurement = proceed;
            jobName.text = "";
            profileForm.openFor(null);
            open();
        }
        title: qsTr("New job")
        subtitle: qsTr("A job bundles the procedure and the measurement points of an event or venue.")
        preferredWidth: 600
        onOpened: jobName.forceActiveFocus()
        Design.SectionHeader { text: qsTr("Name") }
        Design.TextField {
            id: jobName
            objectName: "measurementJobName"
            Layout.fillWidth: true
            placeholderText: qsTr("e.g. Summer festival 2026")
            Accessible.name: qsTr("Job name")
            maximumLength: 200
        }
        ProfileForm {
            id: profileForm
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            profiles: workspace.measurementWorkspace.profiles
            metrics: workspace.measurementWorkspace.metricCatalog || []
        }
        Design.Label {
            Layout.fillWidth: true
            visible: workspace.measurementWorkspace.lastError.length > 0
            text: workspace.measurementWorkspace.lastError
            color: Design.Theme.danger
            wrapMode: Text.WordWrap
        }
        actions: [
            Design.Button {
                text: qsTr("Cancel")
                onClicked: newJob.close()
            },
            Design.Button {
                objectName: "createMeasurementJob"
                text: qsTr("Create")
                highlighted: true
                enabled: !workspace.pendingRequestId && jobName.text.trim().length > 0 && profileForm.valid
                onClicked: {
                    const rules = profileForm.rules;
                    const id = profileForm.profileId;
                    const rationale = profileForm.rationale;
                    if (workspace.backend.remote) {
                        workspace.runCommand("createJob",
                            {name: jobName.text, profileId: id,
                             assessmentRules: rules, rationale: rationale});
                        return;
                    }
                    if (workspace.backend.createJob(jobName.text, id, rules, rationale)) {
                        const jobs = workspace.measurementWorkspace.jobs;
                        workspace.selectedJobId = jobs[jobs.length - 1].id;
                        const proceed = newJob.continueToMeasurement;
                        newJob.close();
                        Qt.callLater(function() { pointDialog.openFor(proceed); });
                    }
                }
            }
        ]
    }

    Sheet {
        id: pointDialog
        objectName: "audiencePointDialog"
        scrollObjectName: "audiencePointScroll"
        property bool continueToMeasurement: false
        function inheritEquipment() {
            const sourceId = workspace.sourceUuidAt(source.currentIndex);
            const points = workspace.measurementWorkspace.jobs.reduce(function(result: var, job: var): var { return result.concat(job.points || []); }, []);
            const previous = points.find(function(point: var): bool { return point.sourceId === sourceId; });
            if (previous) {
                microphone.text = previous.chain.microphone || "";
                audioInterface.text = previous.chain.interface || "";
                calibrator.text = previous.chain.calibrator || "";
                inheritedInterface = "";
                return;
            }
            // Otherwise suggest the most recently documented equipment and the source's audio device.
            const latest = points.length ? points[points.length - 1].chain || {} : {};
            const selected = !workspace.backend.remote && source.currentIndex >= 0 ? sources.getShared(source.currentIndex) : null;
            const device = selected && selected.data && typeof selected.data.toJSON === "function" ?
                selected.data.toJSON().deviceName || "" : "";
            if (!microphone.text.trim().length)
                microphone.text = latest.microphone || "";
            if (!audioInterface.text.trim().length || audioInterface.text === inheritedInterface)
                audioInterface.text = device || latest.interface || "";
            inheritedInterface = audioInterface.text;
            if (!calibrator.text.trim().length)
                calibrator.text = latest.calibrator || "";
        }
        property string inheritedInterface: ""
        // Empty when adding a point; the point id when editing one.
        property string editingPointId: ""
        readonly property bool editing: editingPointId.length > 0
        function openFor(proceed: bool): void {
            continueToMeasurement = !!proceed;
            editingPointId = "";
            pointName.text = "";
            microphone.text = "";
            audioInterface.text = "";
            calibrator.text = "";
            inheritedInterface = "";
            pointError.text = "";
            inheritEquipment();
            open();
        }
        function openForEdit(point: var): void {
            continueToMeasurement = false;
            editingPointId = String(point.id || "");
            pointName.text = point.name || "";
            microphone.text = (point.chain || {}).microphone || "";
            audioInterface.text = (point.chain || {}).interface || "";
            calibrator.text = (point.chain || {}).calibrator || "";
            inheritedInterface = "";
            pointError.text = "";
            const index = workspace.sourceIndexFor(point.sourceId);
            if (index >= 0)
                source.currentIndex = index;
            open();
        }
        title: editing ? qsTr("Edit measurement point") : qsTr("Add measurement point")
        subtitle: editing ? qsTr("Change the position, the live measurement that captures it, or the documented equipment.") :
                            qsTr("Name the position and choose the live measurement that captures it. Known equipment is filled in automatically.")
        preferredWidth: 560
        onOpened: pointName.forceActiveFocus()
        Design.SectionHeader { text: qsTr("Position") }
        Design.TextField {
            id: pointName
            objectName: "remotePointName"
            Layout.fillWidth: true
            placeholderText: qsTr("e.g. FOH")
            Accessible.name: qsTr("Measurement point name")
            maximumLength: 200
        }
        Design.SectionHeader { text: qsTr("Measurement source") }
        Design.ComboBox {
            id: source
            objectName: "remotePointSource"
            Layout.fillWidth: true
            model: workspace.sourceModel
            textRole: workspace.sourceTextRole
            Accessible.name: qsTr("Measurement source")
            onActivated: pointDialog.inheritEquipment()
        }
        Design.SectionHeader { text: qsTr("Equipment") }
        Design.TextField {
            id: microphone
            objectName: "remotePointMicrophone"
            Layout.fillWidth: true
            placeholderText: qsTr("Microphone model and serial number")
            Accessible.name: placeholderText
            maximumLength: 500
        }
        Design.TextField {
            id: audioInterface
            objectName: "remotePointInterface"
            Layout.fillWidth: true
            placeholderText: qsTr("Audio interface model and serial number")
            Accessible.name: placeholderText
            maximumLength: 500
        }
        Design.TextField {
            id: calibrator
            objectName: "remotePointCalibrator"
            Layout.fillWidth: true
            placeholderText: qsTr("Calibrator model and serial number")
            Accessible.name: placeholderText
            maximumLength: 500
        }
        Design.Label {
            id: pointError
            Layout.fillWidth: true
            visible: text.length > 0
            wrapMode: Text.WordWrap
            color: Design.Theme.danger
        }
        actions: [
            Design.Button {
                text: qsTr("Cancel")
                onClicked: pointDialog.close()
            },
            Design.Button {
                objectName: "saveAudienceLocations"
                text: pointDialog.editing ? qsTr("Save") : qsTr("Add")
                highlighted: true
                enabled: !workspace.pendingRequestId && pointName.text.trim().length > 0 && source.currentIndex >= 0 &&
                    microphone.text.trim().length > 0 && audioInterface.text.trim().length > 0 && calibrator.text.trim().length > 0
                onClicked: {
                    const selected = workspace.backend.remote ? null : sources.getShared(source.currentIndex).data;
                    if (!workspace.backend.remote && (!selected || selected.objectName !== "Measurement")) {
                        pointError.text = qsTr("Choose a live measurement, not a stored, calculated or remote source.");
                        return;
                    }
                    // Name an unused default live measurement after its point so Analysis shows where it measures.
                    const sourceUsed = workspace.measurementWorkspace.jobs.some(function(job: var): bool {
                        return (job.points || []).some(function(point: var): bool { return selected && point.sourceId === String(selected.uuid).replace(/[{}]/g, ""); });
                    });
                    if (selected && !sourceUsed && /^Measurement( \d+)?$/.test(selected.name))
                        selected.name = pointName.text.trim();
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
                    const sourceId = workspace.sourceUuidAt(source.currentIndex);
                    if (pointDialog.editing) {
                        if (workspace.backend.remote) {
                            workspace.runCommand("updatePoint",
                                {jobId: workspace.selectedJobId, pointId: pointDialog.editingPointId,
                                 name: pointName.text, sourceId: sourceId, chain: chain});
                            return;
                        }
                        if (workspace.backend.updatePoint(workspace.selectedJobId, pointDialog.editingPointId,
                                                          pointName.text, sourceId, chain)) {
                            pointDialog.close();
                        } else {
                            pointError.text = workspace.measurementWorkspace.lastError;
                        }
                        return;
                    }
                    if (workspace.backend.remote) {
                        workspace.runCommand("addPoint",
                            {jobId: workspace.selectedJobId, name: pointName.text,
                             sourceId: sourceId,
                             chain: chain, location: chain.audienceLocation || {}});
                        return;
                    }
                    if (workspace.backend.addPoint(workspace.selectedJobId, pointName.text,
                                                   sourceId, chain)) {
                        const proceed = pointDialog.continueToMeasurement;
                        pointDialog.close();
                        if (proceed)
                            Qt.callLater(function() { sessionPreparation.prepareNew(); });
                    } else {
                        pointError.text = workspace.measurementWorkspace.lastError;
                    }
                }
            }
        ]
    }

    ConfirmationDialog {
        id: pointDeletion
        objectName: "deleteMeasurementPointDialog"
        property var point: null
        function openFor(target: var): void {
            point = target;
            open();
        }
        title: qsTr("Delete this measurement point?")
        message: point ? qsTr("%1 and its documented equipment are removed from this job. Recorded measurements keep their own snapshot.").arg(point.name) : ""
        confirmText: qsTr("Delete")
        onAccepted: {
            if (!point)
                return;
            if (workspace.backend.remote) {
                workspace.runCommand("deletePoint", {jobId: workspace.selectedJobId, pointId: point.id});
                return;
            }
            if (!workspace.backend.deletePoint(workspace.selectedJobId, point.id))
                workspace.contextWarning(workspace.measurementWorkspace.lastError);
        }
    }

    ConfirmationDialog {
        id: archiveDialog
        objectName: "archiveMeasurementJobDialog"
        title: qsTr("Archive this job?")
        message: qsTr("The job and its measurements are kept, but its setup can no longer be changed or used for new measurements. Cancel measurements still in preparation first.")
        confirmText: qsTr("Archive")
        onAccepted: workspace.runCommand("archiveDraft", {jobId: workspace.selectedJobId})
    }
}
