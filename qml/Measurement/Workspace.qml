pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import SourceModel 1.0

ApplicationWindow {
    id: workspace
    title: qsTr("Sound level & protocol")
    width: 1100
    height: 760
    minimumWidth: 760
    minimumHeight: 540
    visible: false
    Material.theme: applicationAppearance.darkMode ? Material.Dark : Material.Light
    Material.accent: Material.Indigo
    signal newWindowRequested(string jobId)
    signal windowClosing
    readonly property color surfaceColor: applicationAppearance.darkMode ? "#22242A" : "#F4F6FA"
    readonly property color surfaceBorderColor: applicationAppearance.darkMode ? "#373A43" : "#E0E4EB"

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
        }
    }

    function selectFirstJob() {
        if (!selectedJobId && measurementWorkspace.jobs.length > 0)
            selectedJobId = measurementWorkspace.jobs[0].id;
    }

    onClosing: {
        windowClosing();
        Qt.callLater(function () {
            workspace.destroy();
        });
    }

    header: ToolBar {
        RowLayout {
            anchors.fill: parent
            anchors.margins: 8
            Label {
                text: qsTr("Measurement jobs")
                font.bold: true
                font.pixelSize: 16
                Layout.fillWidth: true
            }
            ToolButton {
                text: qsTr("New window")
                onClicked: workspace.newWindowRequested(workspace.selectedJobId)
            }
            ToolButton {
                text: qsTr("Refresh")
                onClicked: measurementWorkspace.initialize() && measurementWorkspace.reload()
            }
            ToolButton {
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
            spacing: 4
            Label {
                Layout.fillWidth: true
                text: qsTr("Plan and document sound measurements")
                font.pixelSize: 18
                font.bold: true
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Create a job, add measurement points, then prepare and record each measurement.")
                opacity: 0.76
                wrapMode: Text.WordWrap
            }
        }
        Label {
            Layout.fillWidth: true
            visible: measurementWorkspace.lastError.length > 0
            text: measurementWorkspace.lastError
            color: Material.color(Material.Red)
            wrapMode: Text.WordWrap
            Accessible.role: Accessible.AlertMessage
        }
        Companion {
            Layout.fillWidth: true
            worker: measurementWorker
            visible: Qt.platform.os !== "ios" && Qt.platform.os !== "android"
        }

        SplitView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            orientation: Qt.Horizontal

            ListView {
                id: jobsList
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
                        Label {
                            Layout.fillWidth: true
                            text: modelData.name
                            font.bold: true
                            elide: Text.ElideRight
                        }
                        Label {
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
                Label {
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
                        Label {
                            Layout.fillWidth: true
                            text: workspace.selectedJob ? workspace.selectedJob.name : qsTr("Select a job")
                            font.pixelSize: 24
                            font.bold: true
                            wrapMode: Text.WordWrap
                        }
                        Label {
                            visible: !!workspace.selectedJob
                            text: workspace.selectedJob && workspace.selectedJob.state === "draft" ? qsTr("Draft") : qsTr("Archived")
                            padding: 8
                            background: Rectangle {
                                radius: 8
                                color: workspace.surfaceColor
                                border.color: workspace.surfaceBorderColor
                            }
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        Layout.margins: 8
                        visible: !!workspace.selectedJob
                        text: workspace.selectedJob ? qsTr("%1 | %2").arg(workspace.selectedJob.profile.name).arg(workspace.selectedJob.profile.scope) : ""
                        wrapMode: Text.WordWrap
                        opacity: 0.78
                    }
                    Label {
                        Layout.fillWidth: true
                        Layout.margins: 8
                        visible: !!workspace.selectedJob
                        text: qsTr("Profile comparisons are informational, not a compliance certificate. Record pre- and post-checks for each measurement.")
                        wrapMode: Text.WordWrap
                        opacity: 0.72
                    }
                    Label {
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
                        Button {
                            objectName: "editMeasurementProfile"
                            text: qsTr("Change profile")
                            enabled: measurementWorkspace.ready && workspace.selectedJob && workspace.selectedJob.state === "draft"
                            onClicked: newJob.openFor(workspace.selectedJob)
                        }
                        Button {
                            text: qsTr("Add point")
                            enabled: measurementWorkspace.ready && workspace.selectedJob && workspace.selectedJob.state === "draft"
                            onClicked: pointDialog.openFor(null)
                        }
                        Button {
                            text: qsTr("Archive draft")
                            enabled: measurementWorkspace.ready && workspace.selectedJob && workspace.selectedJob.state === "draft"
                            onClicked: archiveDialog.open()
                        }
                    }
                    Repeater {
                        model: workspace.selectedJob ? workspace.selectedJob.points : []
                        delegate: Frame {
                            id: pointFrame
                            required property var modelData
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
                                Label {
                                    text: pointFrame.modelData.name
                                    font.bold: true
                                    wrapMode: Text.WordWrap
                                    Layout.fillWidth: true
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: qsTr("Source: %1\nMicrophone: %2 | Interface: %3 | Calibrator: %4").arg(pointFrame.modelData.sourceId).arg(pointFrame.modelData.chain.microphone).arg(pointFrame.modelData.chain.interface).arg(pointFrame.modelData.chain.calibrator)
                                    wrapMode: Text.WordWrap
                                    opacity: 0.76
                                }
                                Button {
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
                        worker: measurementWorker
                        Layout.fillWidth: true
                        Layout.margins: 8
                        visible: !!workspace.selectedJob
                        job: workspace.selectedJob
                    }
                }
            }
        }
    }

    Dialog {
        id: newJob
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
        width: Math.min(workspace.width - 48, 540)
        height: Math.min(implicitHeight, workspace.height - 48)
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
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: qsTr("Job / event name")
                }
                TextField {
                    id: jobName
                    objectName: "measurementJobName"
                    Layout.fillWidth: true
                    Accessible.name: qsTr("Job / event name")
                    maximumLength: 200
                    readOnly: !!newJob.editingJobId
                }
                ComboBox {
                    id: profile
                    objectName: "measurementJobProfile"
                    Layout.fillWidth: true
                    model: measurementWorkspace.profiles
                    textRole: "name"
                    Accessible.name: qsTr("Rule profile")
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: profile.currentIndex >= 0 ? measurementWorkspace.profiles[profile.currentIndex].scope : ""
                }
                Label {
                    text: newJob.editingJobId ? qsTr("Changes apply to new measurements only. Existing preparations, recordings and reports keep their original profile.") : qsTr("Select a measurement procedure or configure your own limits. Equipment checks and event duties are documented separately.")
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                }
                Label {
                    visible: customRationale.visible && newJob.preservedCustomRules.length > 0
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: qsTr("%1 additional saved rules are preserved unchanged.").arg(newJob.preservedCustomRules.length)
                }
                Label {
                    visible: customRationale.visible
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: qsTr("Custom threshold rationale / source")
                }
                TextField {
                    id: customRationale
                    objectName: "customThresholdRationale"
                    visible: profile.currentIndex >= 0 && measurementWorkspace.profiles[profile.currentIndex].id === "custom"
                    Layout.fillWidth: true
                    Accessible.name: qsTr("Custom threshold rationale / source")
                    maximumLength: 1000
                }
                Label {
                    visible: customRationale.visible
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: qsTr("Optional maximum Leq dB(A)")
                }
                TextField {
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
                Label {
                    visible: customRationale.visible
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: qsTr("Optional maximum sampled peak dB(C)")
                }
                TextField {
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
                Label {
                    Layout.fillWidth: true
                    visible: measurementWorkspace.lastError.length > 0
                    text: measurementWorkspace.lastError
                    color: Material.color(Material.Red)
                    wrapMode: Text.WordWrap
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    Button {
                        Layout.fillWidth: true
                        text: qsTr("Cancel")
                        onClicked: newJob.close()
                    }
                    Button {
                        objectName: "createMeasurementJob"
                        Layout.fillWidth: true
                        text: newJob.editingJobId ? qsTr("Save profile") : qsTr("Create")
                        enabled: jobName.text.trim().length > 0 && profile.currentIndex >= 0 && (!customRationale.visible || ((customLeqA.text.length === 0 || customLeqA.acceptableInput) && (customPeakC.text.length === 0 || customPeakC.acceptableInput) && ((customLeqA.text.length === 0 && customPeakC.text.length === 0 && newJob.preservedCustomRules.length === 0) ? customRationale.text.trim().length === 0 : customRationale.text.trim().length > 0)))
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
                            const saved = newJob.editingJobId ? measurementWorkspace.updateJobProfile(newJob.editingJobId, id, rules, rationale) : measurementWorkspace.createJob(jobName.text, id, rules, rationale);
                            if (saved) {
                                if (!newJob.editingJobId)
                                    workspace.selectedJobId = measurementWorkspace.jobs[measurementWorkspace.jobs.length - 1].id;
                                jobName.clear();
                                customRationale.clear();
                                customLeqA.clear();
                                customPeakC.clear();
                                newJob.close();
                            }
                        }
                    }
                }
            }
        }
    }

    Dialog {
        id: pointDialog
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
        width: Math.min(workspace.width - 48, 580)
        height: Math.min(workspace.height - 48, 580)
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
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Choose an existing Measurement source and enter the microphone, interface and calibrator used at this point.")
                    wrapMode: Text.WordWrap
                }
                TextField {
                    id: pointName
                    readOnly: !!pointDialog.editingPoint
                    Layout.fillWidth: true
                    placeholderText: qsTr("Measurement point name")
                    Accessible.name: placeholderText
                    maximumLength: 200
                }
                ComboBox {
                    id: source
                    visible: !pointDialog.editingPoint
                    Layout.fillWidth: true
                    model: SourceModel {
                        id: sources
                        list: sourceList
                        unrollGroups: true
                    }
                    textRole: "title"
                    Accessible.name: qsTr("Measurement source")
                }
                TextField {
                    id: microphone
                    readOnly: !!pointDialog.editingPoint
                    Layout.fillWidth: true
                    placeholderText: qsTr("Microphone model / serial number")
                    Accessible.name: placeholderText
                    maximumLength: 500
                }
                TextField {
                    id: audioInterface
                    readOnly: !!pointDialog.editingPoint
                    Layout.fillWidth: true
                    placeholderText: qsTr("Audio interface model / serial number")
                    Accessible.name: placeholderText
                    maximumLength: 500
                }
                TextField {
                    id: calibrator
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
                    Label {
                        Layout.fillWidth: true
                        font.bold: true
                        text: qsTr("Audience measurement locations")
                        wrapMode: Text.WordWrap
                    }
                    TextField {
                        id: microphoneLocation
                        objectName: "audienceMicrophoneLocation"
                        Layout.fillWidth: true
                        placeholderText: qsTr("Microphone location")
                        Accessible.name: placeholderText
                        maximumLength: 500
                    }
                    ComboBox {
                        id: correctionMethod
                        objectName: "audienceCorrectionMethod"
                        Layout.fillWidth: true
                        model: [qsTr("Direct measurement at the loudest audience location"), qsTr("Transfer corrections from a separate microphone location")]
                        Accessible.name: qsTr("Audience-location correction method")
                    }
                    TextField {
                        id: referenceA
                        objectName: "audienceReferenceA"
                        visible: correctionMethod.currentIndex === 1
                        readOnly: correctionMethod.currentIndex === 0
                        Layout.fillWidth: true
                        placeholderText: qsTr("Loudest audience location - A weighting")
                        Accessible.name: placeholderText
                        maximumLength: 500
                    }
                    TextField {
                        id: referenceC
                        objectName: "audienceReferenceC"
                        visible: correctionMethod.currentIndex === 1
                        readOnly: correctionMethod.currentIndex === 0
                        Layout.fillWidth: true
                        placeholderText: qsTr("Loudest audience location - C weighting")
                        Accessible.name: placeholderText
                        maximumLength: 500
                    }
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Correction = level at audience location minus level at microphone. A and C corrections are independent and applied once.")
                        wrapMode: Text.WordWrap
                        visible: correctionMethod.currentIndex === 1
                    }
                    TextField {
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
                    TextField {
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
                    TextField {
                        id: correctionEvidence
                        objectName: "audienceCorrectionEvidence"
                        Layout.fillWidth: true
                        visible: correctionMethod.currentIndex === 1
                        placeholderText: qsTr("Correction measurement / protocol reference")
                        Accessible.name: placeholderText
                        maximumLength: 1000
                    }
                }
                Label {
                    id: pointError
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    color: Material.color(Material.Red)
                }
                RowLayout {
                    Layout.alignment: Qt.AlignRight
                    Button {
                        text: qsTr("Cancel")
                        onClicked: pointDialog.close()
                    }
                    Button {
                        objectName: "saveAudienceLocations"
                        text: pointDialog.editingPoint ? qsTr("Save locations") : qsTr("Add point")
                        enabled: pointName.text.trim().length > 0 && (pointDialog.editingPoint || source.currentIndex >= 0) && microphone.text.trim().length > 0 && audioInterface.text.trim().length > 0 && calibrator.text.trim().length > 0 && (!audienceSetup.visible || (microphoneLocation.text.trim().length > 0 && (correctionMethod.currentIndex === 0 || (referenceA.text.trim().length > 0 && referenceC.text.trim().length > 0 && correctionA.acceptableInput && correctionC.acceptableInput && correctionA.text.trim().length > 0 && correctionC.text.trim().length > 0 && correctionEvidence.text.trim().length > 0))))
                        onClicked: {
                            const selected = pointDialog.editingPoint ? null : sources.getShared(source.currentIndex).data;
                            if (!pointDialog.editingPoint && (!selected || selected.objectName !== "Measurement")) {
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
                            const saved = pointDialog.editingPoint ? measurementWorkspace.updateAudienceLocation(workspace.selectedJobId, pointDialog.editingPoint.id, chain.audienceLocation) : measurementWorkspace.addPoint(workspace.selectedJobId, pointName.text, sources.get(source.currentIndex), chain);
                            if (saved) {
                                pointName.clear();
                                pointError.text = "";
                                pointDialog.close();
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
            Label {
                width: archiveScroll.availableWidth
                text: qsTr("The draft and its points will be retained, but no longer editable.")
                wrapMode: Text.WordWrap
            }
        }
        onAccepted: measurementWorkspace.archiveDraft(workspace.selectedJobId)
    }
}
