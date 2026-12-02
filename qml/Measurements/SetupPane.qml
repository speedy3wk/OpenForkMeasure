pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenForkMeasure
import OpenForkMeasure as Core
import OpenForkMeasure.Design as Design

Design.Page {
    id: setupPane

    property bool stopAvailable: false
    // "setup": profile and points of the job; "measurement": the selected measurement only.
    property string mode: "setup"
    property string selectedMeasurementId: ""
    // The proxy hides whether this pane talks to the local workspace or a remote
    // host; the pane only ever sees one backend.
    required property WorkspaceProxy backend
    readonly property WorkspaceProxy measurementWorkspace: backend
    property string pendingRequestId: ""
    property string pendingAction: ""
    property string newRemoteJobId: ""
    property bool awaitRemotePoint: false
    readonly property bool jobEditable: measurementWorkspace.ready && !!selectedJob && selectedJob.state === Core.JobState.Draft
    readonly property bool hasSelectedJob: selectedJob !== null
    // The local source list is a live model owned by QML; a remote host sends a
    // plain list. This is the only place that knows the difference.
    readonly property var sourceModel: backend.remote ? backend.inputSources : sources
    readonly property string sourceTextRole: backend.remote ? "name" : "title"

    // Ids of the inputs that exist now; a point or preparation whose input is missing is flagged.
    // Rebuilt after the model finished each change, so it never reads a half-updated list.
    property var availableSourceIds: []
    property string selectedJobId: ""
    readonly property var selectedJob: measurementWorkspace.jobs.find(function (job: var): bool {
        return job.id === setupPane.selectedJobId;
    }) || null

    signal measurementSelected(string measurementId)
    signal liveRequested(string measurementId)
    signal stopRequested(string measurementId)
    signal historyRequested(string measurementId)
    signal contextWarning(string warning)

    function createJob(continueToMeasurement: bool): void {
        newJob.openFor(!!continueToMeasurement);
    }

    function addPoint(continueToMeasurement: bool): void {
        pointDialog.openFor(!!continueToMeasurement);
    }

    function prepareNew(): void {
        measurementPreparation.prepareNew();
    }

    function setUpRecording(measurement: var): void {
        measurementPreparation.setUpRecording(measurement);
    }

    function renameCurrentJob(): void {
        if (selectedJob)
            renameJob.openFor(selectedJob);
    }

    function editCurrentJobDetails(): void {
        if (selectedJob)
            jobDetailsEditor.openFor(selectedJob);
    }

    function archiveCurrentJob(): void {
        if (selectedJob)
            archiveDialog.open();
    }

    function deleteCurrentJob(): void {
        if (selectedJob)
            jobDeletion.openFor(selectedJob);
    }

    function editProfile(): void {
        if (selectedJob)
            profileDialog.openFor(selectedJob, null);
    }

    function openProfileLibrary(): void {
        profileLibrary.open();
    }

    function sourceUuidAt(index: int): string {
        if (index < 0)
            return "";
        if (backend.remote)
            return (backend.inputSources[index] || {}).uuid || "";
        return String(sources.get(index)).replace(/[{}]/g, "");
    }

    // Reverse lookup so editing a point preselects the source it already uses.
    function sourceIndexFor(uuid: string): int {
        if (!uuid)
            return -1;
        const wanted = String(uuid).replace(/[{}]/g, "");
        const count = backend.remote ? (backend.inputSources || []).length : sources.count;
        for (let index = 0; index < count; ++index) {
            if (sourceUuidAt(index) === wanted)
                return index;
        }
        return -1;
    }

    function refreshAvailableSourceIds(): void {
        const count = backend.remote ? (backend.inputSources || []).length : sources.count;
        const ids = [];
        for (let index = 0; index < count; ++index)
            ids.push(sourceUuidAt(index));
        availableSourceIds = ids;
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
        setupPane.pendingRequestId = "";
        setupPane.pendingAction = "";
        setupPane.newRemoteJobId = "";
        setupPane.awaitRemotePoint = false;
        newJob.close();
        renameJob.close();
        jobDetailsEditor.close();
        pointDialog.close();
        archiveDialog.close();
        jobDeletion.close();
    }

    function selectFirstJob(): void {
        if (!measurementWorkspace.jobs.some(function (job: var): bool {
            return job.id === selectedJobId;
        })) {
            const first = measurementWorkspace.jobs.find(function (job: Core.job): bool {
                return job.state === Core.JobState.Draft;
            });
            selectedJobId = first ? first.id : measurementWorkspace.jobs.length ? measurementWorkspace.jobs[0].id : "";
        }
    }

    objectName: "setupPane"
    title: qsTr("Preparation")
    width: 1100
    height: 760
    visible: true

    background: Rectangle {
        color: Design.Theme.background
    }

    // Capture the initial source snapshot after the SourceModel is queryable.
    Component.onCompleted: refreshAvailableSourceIds()
    onBackendChanged: {
        resetContext();
        refreshAvailableSourceIds();
    }
    onVisibleChanged: {
        if (visible) {
            measurementWorkspace.initialize();
            selectFirstJob();
        }
    }

    SourceModel {
        id: sources

        list: Sources
        unrollGroups: true
    }

    Connections {
        function onRowsInserted(): void {
            setupPane.refreshAvailableSourceIds();
        }

        function onRowsRemoved(): void {
            setupPane.refreshAvailableSourceIds();
        }

        function onRowsMoved(): void {
            setupPane.refreshAvailableSourceIds();
        }

        function onModelReset(): void {
            setupPane.refreshAvailableSourceIds();
        }

        target: sources
    }

    Connections {
        function onInputSourcesChanged(): void {
            setupPane.refreshAvailableSourceIds();
        }

        target: setupPane.backend
    }

    Connections {
        function onRemoteHostChanged(): void {
            setupPane.resetContext();
        }

        function onCommandFinished(requestId: string, operation: string, state: string, error: string, result: var): void {
            if (requestId !== setupPane.pendingRequestId)
                return;
            setupPane.pendingRequestId = "";
            if (StateHelpers.command(state) !== Core.CommandState.Completed) {
                if (setupPane.pendingAction === "addPoint" || setupPane.pendingAction === "updateAudienceLocation")
                    pointError.text = error || qsTr("The request failed; refresh before retrying.");
                return;
            }
            if (setupPane.pendingAction === "createJob") {
                setupPane.newRemoteJobId = (result || {}).jobId || "";
                setupPane.selectedJobId = setupPane.newRemoteJobId;
                newJob.close();
            } else if (setupPane.pendingAction === "renameJob") {
                renameJob.close();
            } else if (setupPane.pendingAction === "updateJobDetails") {
                jobDetailsEditor.close();
            } else if (setupPane.pendingAction === "addPoint") {
                setupPane.awaitRemotePoint = pointDialog.continueToMeasurement;
                pointDialog.close();
            } else if (setupPane.pendingAction === "updateAudienceLocation") {
                pointDialog.close();
            }
        }

        target: setupPane.backend
    }

    Connections {
        function onJobsChanged() {
            setupPane.selectFirstJob();
            if (setupPane.newRemoteJobId && setupPane.selectedJob) {
                setupPane.newRemoteJobId = "";
                const proceed = newJob.continueToMeasurement;
                Qt.callLater(function () {
                    pointDialog.openFor(proceed);
                });
            } else if (setupPane.awaitRemotePoint && setupPane.selectedJob) {
                setupPane.awaitRemotePoint = false;
                Qt.callLater(function () {
                    measurementPreparation.prepareNew();
                });
            }
        }

        target: setupPane.measurementWorkspace
    }

    Design.ScrollView {
        id: detailScroll

        objectName: "measurementJobScroll"
        anchors.fill: parent
        clip: true
        contentWidth: availableWidth
        contentHeight: jobDetails.implicitHeight + 40
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

        ColumnLayout {
            id: jobDetails

            width: Math.max(0, Math.min(detailScroll.availableWidth - 2 * Design.Theme.spacingXLarge, Design.Theme.detailPageMaxWidth))
            x: (detailScroll.availableWidth - width) / 2
            y: 16
            spacing: 12

            Design.Label {
                Layout.fillWidth: true
                visible: setupPane.mode === "setup" && setupPane.hasSelectedJob && setupPane.selectedJob.state !== Core.JobState.Draft
                text: qsTr("This job is archived. Its measurements remain available; its setup can no longer be changed.")
                color: Design.Theme.secondary
                wrapMode: Text.WordWrap
            }

            Design.Label {
                Layout.fillWidth: true
                visible: !setupPane.selectedJob
                text: qsTr("Choose a job above or create a new one.")
                color: Design.Theme.secondary
                wrapMode: Text.WordWrap
            }

            Design.SectionHeader {
                Layout.topMargin: 8
                visible: setupPane.mode === "setup" && setupPane.hasSelectedJob
                text: qsTr("Profile & limits")

                Design.Button {
                    objectName: "editMeasurementProfile"
                    text: qsTr("Change…")
                    enabled: setupPane.jobEditable

                    onClicked: setupPane.editProfile()
                }
            }

            Design.Card {
                visible: setupPane.mode === "setup" && setupPane.hasSelectedJob

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.topMargin: 10
                    Layout.bottomMargin: 10
                    spacing: 4

                    Design.Label {
                        Layout.fillWidth: true
                        text: setupPane.selectedJob ? setupPane.selectedJob.profile.name : ""
                        font.weight: Font.DemiBold
                        wrapMode: Text.WordWrap
                    }

                    Design.Label {
                        Layout.fillWidth: true
                        visible: text.length > 0
                        text: setupPane.selectedJob ? setupPane.selectedJob.profile.scope || "" : ""
                        color: Design.Theme.secondary
                        wrapMode: Text.WordWrap
                        maximumLineCount: 3
                        elide: Text.ElideRight
                    }
                }
            }

            Design.SectionHeader {
                Layout.topMargin: 8
                visible: setupPane.mode === "setup" && setupPane.hasSelectedJob
                text: qsTr("Measurement points")

                Design.Button {
                    objectName: "addMeasurementPoint"
                    text: qsTr("Add point…")
                    enabled: setupPane.jobEditable

                    onClicked: setupPane.addPoint(false)
                }
            }

            Design.Card {
                visible: setupPane.mode === "setup" && setupPane.hasSelectedJob

                Design.Label {
                    Layout.fillWidth: true
                    Layout.topMargin: 10
                    Layout.bottomMargin: 10
                    visible: setupPane.hasSelectedJob && setupPane.selectedJob.points.length === 0
                    text: qsTr("No measurement points yet. Add each microphone position you want to measure, for example FOH or Front row.")
                    color: Design.Theme.secondary
                    wrapMode: Text.WordWrap
                }

                Design.Label {
                    Layout.fillWidth: true
                    visible: setupPane.backend.remote
                    text: qsTr("Edit or remove measurement points directly on the measurement host.")
                    color: Design.Theme.secondary
                    wrapMode: Text.WordWrap
                }

                Repeater {
                    model: setupPane.selectedJob ? setupPane.selectedJob.points : []

                    delegate: ColumnLayout {
                        id: pointRow

                        required property jobPoint modelData
                        required property int index
                        // A point never switches inputs by itself; one whose input is gone waits for a new choice.
                        readonly property bool inputUnavailable: !setupPane.backend.remote && setupPane.availableSourceIds.indexOf(String(modelData.sourceId).replace(/[{}]/g, "")) < 0

                        Layout.fillWidth: true
                        spacing: 2

                        Design.Divider {
                            visible: pointRow.index > 0
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            Layout.topMargin: 8

                            // The point name leads and the capturing source follows it,
                            // so the row reads as "FOH - Measurement".
                            Design.Label {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                Layout.preferredWidth: 1
                                text: {
                                    const source = (pointRow.modelData.chain.sourceSnapshot || {}).name;
                                    return source ? pointRow.modelData.name + " \u2013 " + source : pointRow.modelData.name;
                                }
                                font.weight: Font.DemiBold
                                elide: Text.ElideRight
                            }

                            Design.Button {
                                objectName: "editMeasurementPoint-" + pointRow.modelData.id
                                text: qsTr("Edit")
                                enabled: setupPane.jobEditable && !setupPane.backend.remote

                                onClicked: pointDialog.openForEdit(pointRow.modelData)
                            }

                            Design.Button {
                                objectName: "deleteMeasurementPoint-" + pointRow.modelData.id
                                text: qsTr("Delete")
                                enabled: setupPane.jobEditable && !setupPane.backend.remote

                                onClicked: pointDeletion.openFor(pointRow.modelData)
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            Layout.bottomMargin: pointDetails.checked ? 0 : 6

                            Design.Disclosure {
                                id: pointDetails

                                text: qsTr("Equipment")
                            }

                            Item {
                                Layout.fillWidth: true
                            }

                            Design.Label {
                                objectName: "pointInputUnavailable-" + pointRow.modelData.id
                                visible: pointRow.inputUnavailable
                                text: qsTr("Input unavailable. Choose a new one.")
                                font.pointSize: Design.Theme.fontSizeCaption
                                color: Design.Theme.danger
                            }
                        }

                        Design.Label {
                            Layout.fillWidth: true
                            Layout.leftMargin: 18
                            Layout.bottomMargin: 8
                            visible: pointDetails.checked
                            wrapMode: Text.WordWrap
                            text: qsTr("Microphone: %1\nInterface: %2\nCalibrator: %3").arg(pointRow.modelData.chain.microphone, pointRow.modelData.chain.interface, pointRow.modelData.chain.calibrator)
                            color: Design.Theme.secondary
                        }
                    }
                }
            }

            MeasurementList {
                id: measurementPreparation

                backend: setupPane.backend
                Layout.fillWidth: true
                visible: setupPane.mode === "measurement" && setupPane.hasSelectedJob
                job: setupPane.selectedJob
                selectedMeasurementId: setupPane.selectedMeasurementId
                stopAvailable: setupPane.stopAvailable
                availableSourceIds: setupPane.backend.remote ? null : setupPane.availableSourceIds

                onMeasurementSelected: function (id) {
                    setupPane.selectedMeasurementId = id;
                    setupPane.measurementSelected(id);
                }
                onLiveRequested: function (id) {
                    setupPane.liveRequested(id);
                }
                onStopRequested: function (id) {
                    setupPane.stopRequested(id);
                }
                onHistoryRequested: function (id) {
                    setupPane.historyRequested(id);
                }
                onContextWarning: function (warning: string): void {
                    setupPane.contextWarning(warning);
                }
                onChooseInputRequested: function (jobPointId: string): void {
                    const point = (setupPane.selectedJob ? setupPane.selectedJob.points : []).find(function (entry: var): bool {
                        return entry.id === jobPointId;
                    });
                    if (point && setupPane.jobEditable)
                        pointDialog.openForEdit(point);
                }
            }
        }
    }

    ProfileDialog {
        id: profileDialog

        backend: setupPane.backend
    }

    ProfileLibrary {
        id: profileLibrary

        backend: setupPane.backend
        canChoose: setupPane.jobEditable

        onProfileSelected: function (profile) {
            profileDialog.openFor(setupPane.selectedJob, profile);
        }
    }

    Design.Sheet {
        id: jobDeletion

        property string jobId: ""
        property string jobName: ""
        property int measurementCount: 0

        function openFor(job: var): void {
            jobDeletion.jobId = job.id;
            jobDeletion.jobName = job.name;
            let count = 0;
            const list = setupPane.measurementWorkspace.measurements;
            for (let i = 0; i < list.length; ++i) {
                if (list[i].jobId === job.id)
                    ++count;
            }
            jobDeletion.measurementCount = count;
            open();
        }

        objectName: "deleteMeasurementJobDialog"
        scrollObjectName: "deleteMeasurementJobScroll"
        title: qsTr("Delete “%1”?").arg(jobDeletion.jobName)
        preferredWidth: 520

        actions: [
            Design.Button {
                text: qsTr("Archive Instead")
                visible: setupPane.jobEditable && setupPane.selectedJobId === jobDeletion.jobId

                onClicked: {
                    jobDeletion.close();
                    archiveDialog.open();
                }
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
                enabled: !setupPane.backend.remote && setupPane.backend.ready

                onClicked: {
                    if (!setupPane.backend.deleteJob(jobDeletion.jobId))
                        return;
                    jobDeletion.close();
                    if (setupPane.selectedMeasurementId)
                        setupPane.measurementSelected("");
                    setupPane.selectFirstJob();
                }
            }
        ]

        Design.Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: jobDeletion.measurementCount === 1 ? qsTr("The job and its measurement, including recordings and calibration archives, are removed permanently.") : qsTr("The job and its %1 measurements, including recordings and calibration archives, are removed permanently.").arg(jobDeletion.measurementCount)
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
            visible: setupPane.measurementWorkspace.lastError.length > 0
            text: setupPane.measurementWorkspace.lastError
            color: Design.Theme.danger
        }
    }

    Design.Sheet {
        id: renameJob

        property string jobId: ""

        function openFor(job: var): void {
            jobId = job.id;
            renamedJobName.text = job.name;
            open();
        }

        objectName: "renameMeasurementJobEditor"
        title: qsTr("Rename job")
        preferredWidth: 420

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
                enabled: !setupPane.pendingRequestId && renamedJobName.text.trim().length > 0

                onClicked: {
                    if (!enabled)
                        return;
                    setupPane.runCommand("renameJob", {
                        jobId: renameJob.jobId,
                        name: renamedJobName.text
                    });
                }
            }
        ]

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
    }

    Design.Sheet {
        id: jobDetailsEditor

        property string jobId: ""

        function openFor(job: var): void {
            jobId = job.id;
            jobVenue.text = job.venue || "";
            jobClient.text = job.client || "";
            open();
        }

        objectName: "measurementJobDetailsEditor"
        title: qsTr("Job details")
        preferredWidth: 420

        actions: [
            Design.Button {
                text: qsTr("Cancel")

                onClicked: jobDetailsEditor.close()
            },
            Design.Button {
                id: saveJobDetails

                objectName: "saveMeasurementJobDetails"
                text: qsTr("Save")
                highlighted: true
                enabled: !setupPane.pendingRequestId

                onClicked: {
                    if (!enabled)
                        return;
                    setupPane.runCommand("updateJobDetails", {
                        jobId: jobDetailsEditor.jobId,
                        venue: jobVenue.text,
                        client: jobClient.text
                    });
                }
            }
        ]

        onOpened: jobVenue.forceActiveFocus()

        Design.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("Both entries are optional and are printed in the report when given. The date comes from the recording.")
        }

        Design.TextField {
            id: jobVenue

            objectName: "measurementJobVenue"
            Layout.fillWidth: true
            maximumLength: 200
            placeholderText: qsTr("Venue")
            Accessible.name: qsTr("Venue")
        }

        Design.TextField {
            id: jobClient

            objectName: "measurementJobClient"
            Layout.fillWidth: true
            maximumLength: 200
            placeholderText: qsTr("Client")
            Accessible.name: qsTr("Client")

            onAccepted: saveJobDetails.clicked()
        }
    }

    Design.Sheet {
        id: newJob

        property bool continueToMeasurement: false

        function openFor(proceed: bool): void {
            continueToMeasurement = proceed;
            jobName.text = "";
            profileForm.openFor(null);
            open();
        }

        objectName: "newMeasurementJobDialog"
        scrollObjectName: "newMeasurementJobScroll"
        title: qsTr("New job")
        subtitle: qsTr("A job bundles the profile and the measurement points of an event or venue.")
        preferredWidth: 600

        actions: [
            Design.Button {
                text: qsTr("Cancel")

                onClicked: newJob.close()
            },
            Design.Button {
                objectName: "createMeasurementJob"
                text: qsTr("Create")
                highlighted: true
                enabled: !setupPane.pendingRequestId && jobName.text.trim().length > 0 && profileForm.valid

                onClicked: {
                    const rules = profileForm.rules;
                    const id = profileForm.profileId;
                    const rationale = profileForm.rationale;
                    if (setupPane.backend.remote) {
                        setupPane.runCommand("createJob", {
                            name: jobName.text,
                            profileId: id,
                            assessmentRules: rules,
                            rationale: rationale
                        });
                        return;
                    }
                    if (setupPane.backend.createJob(jobName.text, id, rules, rationale)) {
                        const jobs = setupPane.measurementWorkspace.jobs;
                        setupPane.selectedJobId = jobs[jobs.length - 1].id;
                        const proceed = newJob.continueToMeasurement;
                        newJob.close();
                        Qt.callLater(function () {
                            pointDialog.openFor(proceed);
                        });
                    }
                }
            }
        ]

        onOpened: jobName.forceActiveFocus()

        Design.SectionHeader {
            text: qsTr("Name")
        }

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
            profiles: setupPane.measurementWorkspace.profiles
            metrics: setupPane.measurementWorkspace.metricCatalog || []
        }

        Design.Label {
            Layout.fillWidth: true
            visible: setupPane.measurementWorkspace.lastError.length > 0
            text: setupPane.measurementWorkspace.lastError
            color: Design.Theme.danger
            wrapMode: Text.WordWrap
        }
    }

    Design.Sheet {
        id: pointDialog

        property bool continueToMeasurement: false
        property string inheritedInterface: ""
        // Empty when adding a point; the point id when editing one.
        property string editingPointId: ""
        readonly property bool editing: editingPointId.length > 0

        function inheritEquipment() {
            const sourceId = setupPane.sourceUuidAt(source.currentIndex);
            const jobs = setupPane.measurementWorkspace.jobs;
            const points = [];
            for (let i = 0; i < jobs.length; ++i) {
                const jobPoints = jobs[i].points;
                for (let j = 0; j < jobPoints.length; ++j)
                    points.push(jobPoints[j]);
            }
            const previous = points.find(function (point: var): bool {
                return point.sourceId === sourceId;
            });
            if (previous) {
                microphone.text = previous.chain.microphone || "";
                audioInterface.text = previous.chain.interface || "";
                calibrator.text = previous.chain.calibrator || "";
                inheritedInterface = "";
                return;
            }
            // Otherwise suggest the most recently documented equipment and the source's audio device.
            const latest = points.length ? points[points.length - 1].chain || {} : {};
            const selected = !setupPane.backend.remote && source.currentIndex >= 0 ? sources.getShared(source.currentIndex) : null;
            const device = selected && selected.data && typeof selected.data.toJSON === "function" ? selected.data.toJSON().deviceName || "" : "";
            if (!microphone.text.trim().length)
                microphone.text = latest.microphone || "";
            if (!audioInterface.text.trim().length || audioInterface.text === inheritedInterface)
                audioInterface.text = device || latest.interface || "";
            inheritedInterface = audioInterface.text;
            if (!calibrator.text.trim().length)
                calibrator.text = latest.calibrator || "";
        }

        function openFor(proceed: bool): void {
            continueToMeasurement = !!proceed;
            editingPointId = "";
            pointName.text = "";
            microphone.text = "";
            audioInterface.text = "";
            calibrator.text = "";
            inheritedInterface = "";
            pointError.text = "";
            if (source.currentIndex < 0 && source.count > 0)
                source.currentIndex = 0;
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
            // An input that no longer exists is not replaced by another one; the operator chooses.
            source.currentIndex = setupPane.sourceIndexFor(point.sourceId);
            open();
        }

        objectName: "audiencePointDialog"
        scrollObjectName: "audiencePointScroll"
        title: editing ? qsTr("Edit measurement point") : qsTr("Add measurement point")
        subtitle: editing ? qsTr("Change the position, the live measurement that captures it, or the documented equipment.") : qsTr("Name the position and choose the live measurement that captures it. Known equipment is filled in automatically.")
        preferredWidth: 560

        actions: [
            Design.Button {
                text: qsTr("Cancel")

                onClicked: pointDialog.close()
            },
            Design.Button {
                objectName: "saveAudienceLocations"
                text: pointDialog.editing ? qsTr("Save") : qsTr("Add")
                highlighted: true
                enabled: !setupPane.pendingRequestId && pointName.text.trim().length > 0 && source.currentIndex >= 0 && microphone.text.trim().length > 0 && audioInterface.text.trim().length > 0 && calibrator.text.trim().length > 0

                onClicked: {
                    const selected = setupPane.backend.remote ? null : sources.getShared(source.currentIndex).data;
                    if (!setupPane.backend.remote && (!selected || selected.objectName !== "Input")) {
                        pointError.text = qsTr("Choose a live measurement, not a stored, calculated or remote source.");
                        return;
                    }
                    // Name an unused default live measurement after its point so Analysis shows where it measures.
                    const sourceUsed = setupPane.measurementWorkspace.jobs.some(function (job: var): bool {
                        return (job.points || []).some(function (point: var): bool {
                            return selected && point.sourceId === String(selected.uuid).replace(/[{}]/g, "");
                        });
                    });
                    if (selected && !sourceUsed && /^Input( \d+)?$/.test(selected.name))
                        selected.name = pointName.text.trim();
                    const chain = {
                        microphone: microphone.text.trim(),
                        interface: audioInterface.text.trim(),
                        calibrator: calibrator.text.trim(),
                        sourceSnapshot: selected ? selected.toJSON() : ({})
                    };
                    chain.audienceLocation = selected && selected.locationCorrection && selected.locationCorrection.available ? selected.locationCorrection : {
                        measurementLocation: pointName.text.trim(),
                        referenceLocation: pointName.text.trim(),
                        method: "direct",
                        bands: [],
                        evidence: ""
                    };
                    const sourceId = setupPane.sourceUuidAt(source.currentIndex);
                    if (pointDialog.editing) {
                        if (setupPane.backend.updatePoint(setupPane.selectedJobId, pointDialog.editingPointId, pointName.text, sourceId, chain)) {
                            pointDialog.close();
                        } else {
                            pointError.text = setupPane.measurementWorkspace.lastError;
                        }
                        return;
                    }
                    if (setupPane.backend.remote) {
                        setupPane.runCommand("addPoint", {
                            jobId: setupPane.selectedJobId,
                            name: pointName.text,
                            sourceId: sourceId,
                            chain: chain,
                            location: chain.audienceLocation || {}
                        });
                        return;
                    }
                    if (setupPane.backend.addPoint(setupPane.selectedJobId, pointName.text, sourceId, chain)) {
                        const proceed = pointDialog.continueToMeasurement;
                        pointDialog.close();
                        if (proceed)
                            Qt.callLater(function () {
                                measurementPreparation.prepareNew();
                            });
                    } else {
                        pointError.text = setupPane.measurementWorkspace.lastError;
                    }
                }
            }
        ]

        onOpened: pointName.forceActiveFocus()

        Design.SectionHeader {
            text: qsTr("Position")
        }

        Design.TextField {
            id: pointName

            objectName: "remotePointName"
            Layout.fillWidth: true
            placeholderText: qsTr("e.g. FOH")
            Accessible.name: qsTr("Measurement point name")
            maximumLength: 200
        }

        Design.SectionHeader {
            text: qsTr("Input source")
        }

        Design.ComboBox {
            id: source

            objectName: "remotePointSource"
            Layout.fillWidth: true
            model: setupPane.sourceModel
            textRole: setupPane.sourceTextRole
            displayText: source.currentIndex < 0 ? qsTr("Choose an input…") : source.currentText
            Accessible.name: qsTr("Input source")

            onActivated: pointDialog.inheritEquipment()
        }

        Design.Label {
            Layout.fillWidth: true
            visible: pointDialog.editing && source.currentIndex < 0
            text: qsTr("The input this point used is no longer available. Choose a new input for it.")
            color: Design.Theme.danger
            wrapMode: Text.WordWrap
        }

        Design.SectionHeader {
            text: qsTr("Equipment")
        }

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
    }

    Design.ConfirmationDialog {
        id: pointDeletion

        property var point: null

        function openFor(target: var): void {
            point = target;
            open();
        }

        objectName: "deleteMeasurementPointDialog"
        title: qsTr("Delete this measurement point?")
        message: point ? qsTr("%1 and its documented equipment are removed from this job. Recorded measurements keep their own snapshot.").arg(point.name) : ""
        confirmText: qsTr("Delete")

        onAccepted: {
            if (!point)
                return;
            // A refusal stays in the workspace error, which the measurements page shows once.
            setupPane.backend.deletePoint(setupPane.selectedJobId, point.id);
        }
    }

    Design.ConfirmationDialog {
        id: archiveDialog

        objectName: "archiveMeasurementJobDialog"
        title: qsTr("Archive this job?")
        message: qsTr("The job and its measurements are kept, but its setup can no longer be changed or used for new measurements. Cancel measurements still in preparation first.")
        confirmText: qsTr("Archive")

        onAccepted: setupPane.runCommand("archiveDraft", {
            jobId: setupPane.selectedJobId
        })
    }
}
