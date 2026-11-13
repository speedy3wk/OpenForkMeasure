pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import OpenForkMeasure.Design as Design

Item {
    id: pane
    objectName: "measurementSessions"
    property var job: null
    property var worker: null
    property var measurementWorkspace: emptyWorkspace
    property var remoteHost: null
    property string remoteCommandId: ""
    property string remoteAction: ""
    property string selectedSessionId: ""
    QtObject {
        id: emptyWorkspace
        property bool ready: false
        property var sessions: []
        property string lastError: ""
    }
    signal measurementSelected(string sessionId)
    signal liveRequested(string sessionId)
    signal historyRequested(string sessionId)
    function prepareNew() {
        measurementName.text = pane.job ? qsTr("Measurement %1").arg(
            pane.measurementWorkspace.sessions.filter(function(s) { return s.jobId === pane.job.id; }).length + 1) : "";
        const previous = pane.job ? pane.measurementWorkspace.sessions.filter(function(s) { return s.jobId === pane.job.id; }) : [];
        if (!operatorName.text && previous.length)
            operatorName.text = previous[previous.length - 1].operatorName;
        prepareDialog.open();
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
    onRemoteHostChanged: remoteCommandId = ""
    Connections {
        target: pane.remoteHost
        function onWorkspaceCommandFinished(id, response) {
            if (id !== pane.remoteCommandId)
                return;
            pane.remoteCommandId = "";
            if (response.state !== "completed") {
                pane.measurementWorkspace.lastError = response.error || qsTr("Remote result is unknown; refresh before retrying.");
                return;
            }
            if (pane.remoteAction === "prepareSession") {
                const sessionId = (response.result || {}).sessionId;
                prepareDialog.close();
                if (sessionId)
                    pane.measurementSelected(sessionId);
            } else if (pane.remoteAction === "externalPreCheck" || pane.remoteAction === "externalPostCheck") {
                checkDialog.close();
            } else if (pane.remoteAction === "cancelPreparation") {
                cancelDialog.close();
            } else if (pane.remoteAction === "applyCapturedGain" && gainConfirmation.point) {
                capturedDialog.point = gainConfirmation.point;
                capturedDialog.finishAdjustment(response.result || {});
            }
        }
    }
    readonly property var sessions: measurementWorkspace.sessions.filter(function (session) {
        return pane.job && session.jobId === pane.job.id && session.id === pane.selectedSessionId;
    })
    implicitHeight: content.implicitHeight
    implicitWidth: content.implicitWidth
    function setUpRecording(session) {
        if (pane.worker && session && session.state === "preparing")
            recordingDialog.openFor(session);
    }
    function assessmentStatus(status) {
        switch (status) {
        case "under-limit":
            return qsTr("Below limits in the recorded data");
        case "warning":
            return qsTr("Warning level reached");
        case "over-limit":
            return qsTr("Limit exceeded in the recorded data");
        case "not-assessable":
            return qsTr("Assessment unavailable");
        default:
            return status;
        }
    }
    // Reason and next step for an unavailable assessment.
    function assessmentDetail(assessment, recordingEvidence) {
        if (!assessment || assessment.status !== "not-assessable")
            return "";
        const points = assessment.points || [];
        const recordedPoints = (recordingEvidence || {}).points || [];
        const clipped = points.some(function(point) { return point.lowerBound === true; }) ||
            recordedPoints.some(function(point) { return Number(point.clippedSamples) > 0; });
        const incompleteWindow = points.some(function(point) {
            return (point.rules || []).some(function(rule) {
                return (rule.metric === "clock30mA" || rule.metric === "clock30mC") &&
                    rule.window && rule.window.complete === false;
            });
        });
        if (clipped) {
            const details = [qsTr("The input clipped; compliance cannot be confirmed.")];
            if (recordedPoints.some(function(point) {
                    return point.inputComplete === false || Number(point.missingSamples) > 0 ||
                        Number(point.invalidSamples) > 0;
                }))
                details.push(qsTr("Some input data is missing or invalid."));
            if (incompleteWindow)
                details.push(qsTr("The current 30-minute interval is incomplete."));
            details.push(qsTr("Next: reduce the input gain, calibrate again and repeat the measurement."));
            return details.join(" ");
        }
        let reason = "";
        for (const point of points) {
            reason = reason || point.reason || "";
            for (const rule of point.rules || [])
                reason = reason || (rule.status === "not-assessable" ? rule.reason || "" : "");
        }
        reason = reason || assessment.reason || qsTr("Some required values are unavailable.");
        const next = reason.indexOf("30-minute window is not complete") >= 0 ?
            qsTr("Next: record a complete clock-aligned 30-minute window to assess this limit.") :
            qsTr("Next: check the input and measurement chain, then record again.");
        return reason + " " + next;
    }
    function formatTime(iso) {
        const date = new Date(iso);
        return isNaN(date.getTime()) ? "" : date.toLocaleString(Qt.locale(), Locale.ShortFormat);
    }
    function levelText(value) {
        if (value === "-inf")
            return "-inf";
        return typeof value === "number" && Number.isFinite(value) ? value.toFixed(1) : qsTr("unavailable");
    }
    function latestCheck(point, phase) {
        const checks = point.checks || [];
        for (let i = checks.length - 1; i >= 0; --i) {
            const check = checks[i];
            const observation = check.observation || {};
            if (observation.phase !== phase || check.outdated ||
                checks.some(function(other) { return other.supersedesId === check.id; }))
                continue;
            if (observation.kind === "captured-observation") {
                if (!observation.levelsAvailable)
                    return qsTr("Captured check · reading unavailable");
                return qsTr("Captured check · %1 dB · deviation %2 dB%3")
                    .arg(levelText(observation.evidence.leqDb))
                    .arg(levelText(observation.evidence.deviationDb))
                    .arg(observation.inputComplete ? "" : qsTr(" · incomplete"));
            }
            return qsTr("External check · %1 dB · deviation %2 dB")
                .arg(levelText(observation.measuredDb)).arg(levelText(observation.deviationDb));
        }
        return checks.some(function(check) { return check.outdated && (check.observation || {}).phase === phase; }) ?
            qsTr("Outdated after the gain change · calibrate again") : qsTr("Not documented");
    }
    // Latest valid captured pre-check whose deviation is large enough to justify a gain change.
    function gainCorrectionCheck(point) {
        const checks = point.checks || [];
        return checks.slice().reverse().find(function(check) {
            const o = check.observation || {};
            return !check.outdated && o.kind === "captured-observation" && o.phase === "pre" && o.inputComplete &&
                o.levelsAvailable && o.stabilityAvailable && o.suggestedGainDb !== undefined &&
                Math.abs(o.evidence ? o.evidence.deviationDb : 0) >= 0.1 &&
                !checks.some(function(other) { return other.supersedesId === check.id; });
        }) || null;
    }
    function locationSummary(point) {
        const location = point.snapshot.chain.audienceLocation || {};
        if (location.enabled !== true)
            return location.enabled === false ? qsTr("Correction not applied") : qsTr("No location correction");
        return qsTr("Applied correction · A %1 dB · C %2 dB")
            .arg(levelText(location.correctionADb)).arg(levelText(location.correctionCDb));
    }
    function sessionStateText(state) {
        switch (state) {
        case "preparing": return qsTr("Preparation - not recording");
        case "cancelled": return qsTr("Cancelled");
        case "recorded": return qsTr("Recording imported - archive checked");
        case "recording-requested": return qsTr("Start requested - waiting for capture");
        default: return qsTr("Unknown measurement state");
        }
    }
    function recordingStateText(session) {
        if (session.state !== "recording-requested")
            return sessionStateText(session.state);
        if (!worker || worker.connectionState !== "ready")
            return qsTr("Recording state unknown - reconnect audio capture");
        const recording = worker.recordings[session.id];
        if (!recording)
            return qsTr("Start requested - open live measurement to check capture");
        switch (recording.state) {
        case "starting": return qsTr("Starting recording");
        case "recording": return qsTr("Recording");
        case "stopped": return qsTr("Stopped - review recording");
        case "incomplete": return qsTr("Incomplete - review recording");
        case "failed": return qsTr("Recording failed");
        case "interrupted": return qsTr("Recording interrupted");
        default: return qsTr("Unknown recording state");
        }
    }


    ColumnLayout {
        id: content
        anchors.fill: parent
        spacing: 16
        Repeater {
            model: pane.sessions
            delegate: ColumnLayout {
                id: sessionFrame
                required property var modelData
                readonly property bool preparing: modelData.state === "preparing"
                readonly property bool recorded: modelData.state === "recorded"
                Layout.fillWidth: true
                spacing: 12
                Design.Card {
                    verticalPadding: 14
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 4
                            RowLayout {
                                spacing: 8
                                Rectangle {
                                    implicitWidth: 8
                                    implicitHeight: 8
                                    radius: Design.Theme.radiusSmall
                                    color: sessionFrame.preparing ? Design.Theme.warning :
                                        sessionFrame.recorded ? Design.Theme.positive :
                                        sessionFrame.modelData.state === "cancelled" ? Design.Theme.secondary : Design.Theme.danger
                                }
                                Design.Label {
                                    Layout.fillWidth: true
                                    text: pane.recordingStateText(sessionFrame.modelData)
                                    font.weight: Font.DemiBold
                                    wrapMode: Text.WordWrap
                                }
                            }
                            Design.Label {
                                objectName: "preparedMeasurementProfile"
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                text: qsTr("%1 · revision %2").arg(sessionFrame.modelData.profile.name)
                                    .arg(sessionFrame.modelData.profile.revision) +
                                    (sessionFrame.modelData.profile.templateId ?
                                        qsTr(" · template version %1").arg(sessionFrame.modelData.profile.templateRevision) : "")
                                color: Design.Theme.secondary
                            }
                            Design.Label {
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                text: qsTr("%1 · prepared %2").arg(sessionFrame.modelData.operatorName)
                                    .arg(pane.formatTime(sessionFrame.modelData.createdUtc))
                                color: Design.Theme.secondary
                            }
                            Design.Label {
                                objectName: "sessionAssessment"
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                visible: sessionFrame.recorded
                                text: pane.assessmentStatus(sessionFrame.modelData.profileAssessment.status)
                            }
                            Design.Label {
                                objectName: "sessionAssessmentDetail"
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                visible: sessionFrame.recorded && text.length > 0
                                color: Design.Theme.secondary
                                text: sessionFrame.recorded ? pane.assessmentDetail(
                                    sessionFrame.modelData.profileAssessment, sessionFrame.modelData.recordingEvidence) : ""
                            }
                        }
                        Design.Button {
                            objectName: "sessionRecording"
                            Layout.alignment: Qt.AlignTop
                            highlighted: true
                            text: sessionFrame.preparing ? qsTr("Set Up Recording…") :
                                sessionFrame.recorded ? qsTr("Open History") : qsTr("Open Live")
                            enabled: !!pane.worker && sessionFrame.modelData.state !== "cancelled"
                            onClicked: {
                                if (sessionFrame.preparing)
                                    recordingDialog.openFor(sessionFrame.modelData);
                                else if (sessionFrame.recorded)
                                    pane.historyRequested(sessionFrame.modelData.id);
                                else
                                    pane.liveRequested(sessionFrame.modelData.id);
                            }
                        }
                    }
                }
                Design.SectionHeader {
                    Layout.topMargin: 8
                    text: qsTr("Measurement points")
                }
                Repeater {
                    model: sessionFrame.modelData.points
                    delegate: Design.Card {
                        id: sessionPoint
                        required property var modelData
                        readonly property var gainCheck: pane.gainCorrectionCheck(modelData)
                        readonly property bool preparing: sessionFrame?.preparing ?? false
                        readonly property bool recorded: sessionFrame?.recorded ?? false
                        verticalPadding: 8
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            Design.Label {
                                Layout.fillWidth: true
                                Layout.topMargin: 6
                                Layout.bottomMargin: 4
                                text: sessionPoint.modelData.snapshot.name
                                font.weight: Font.DemiBold
                                wrapMode: Text.WordWrap
                            }
                            Design.Divider {}
                            Design.SettingRow {
                                label: qsTr("Calibration")
                                value: pane.latestCheck(sessionPoint.modelData, "pre")
                                Design.Button {
                                    objectName: "applyAcousticGain"
                                    text: qsTr("Apply Gain…")
                                    visible: sessionPoint.preparing && !!sessionPoint.gainCheck
                                    onClicked: {
                                        gainConfirmation.point = sessionPoint.modelData;
                                        gainConfirmation.checkId = sessionPoint.gainCheck.id;
                                        gainConfirmation.proposedGainDb = sessionPoint.gainCheck.observation.suggestedGainDb;
                                        gainConfirmation.open();
                                    }
                                }
                                Design.Button {
                                    objectName: "capturedPreCheck"
                                    text: sessionPoint.modelData.preCheckStatus === "missing" ?
                                        qsTr("Calibrate…") : qsTr("Check Again…")
                                    visible: sessionPoint.preparing
                                    enabled: measurementWorkspace.ready && !capturedDialog.busy && !locationDialog.busy
                                    onClicked: {
                                        locationDialog.close();
                                        capturedDialog.openFor(sessionPoint.modelData, "pre");
                                    }
                                }
                            }
                            RangeWarning {
                                Layout.bottomMargin: 8
                                range: sessionPoint.preparing ? sessionPoint.modelData.measurementRange : null
                            }
                            Design.Divider { visible: sessionPoint.recorded }
                            Design.SettingRow {
                                visible: sessionPoint.recorded
                                label: qsTr("Post-check")
                                value: pane.latestCheck(sessionPoint.modelData, "post")
                                Design.Button {
                                    objectName: "capturedPostCheck"
                                    text: qsTr("Check…")
                                    enabled: measurementWorkspace.ready && !capturedDialog.busy && !locationDialog.busy
                                    onClicked: {
                                        locationDialog.close();
                                        capturedDialog.openFor(sessionPoint.modelData, "post");
                                    }
                                }
                            }
                            Design.Divider {}
                            Design.SettingRow {
                                label: qsTr("Location correction")
                                value: pane.locationSummary(sessionPoint.modelData)
                                valueObjectName: "measurementPointLocationStatus"
                                Design.Switch {
                                    objectName: "useLocationCorrection"
                                    visible: (sessionPoint.modelData.snapshot.chain.audienceLocation || {}).enabled !== undefined
                                    checked: (sessionPoint.modelData.snapshot.chain.audienceLocation || {}).enabled === true
                                    enabled: sessionPoint.preparing && !capturedDialog.busy && !locationDialog.busy
                                    Accessible.name: qsTr("Apply location correction")
                                    onClicked: {
                                        if (pane.remoteHost) {
                                            pane.remoteCommand("setLocationEnabled", {pointId: sessionPoint.modelData.id, enabled: checked});
                                        } else {
                                            measurementWorkspace.setLocationEnabled(sessionPoint.modelData.id, checked);
                                        }
                                    }
                                }
                                Design.Button {
                                    objectName: "determineLocationCorrection"
                                    text: qsTr("Determine…")
                                    visible: sessionPoint.preparing
                                    enabled: measurementWorkspace.ready && !capturedDialog.busy && !locationDialog.busy
                                    onClicked: {
                                        capturedDialog.close();
                                        locationDialog.openFor(sessionPoint.modelData);
                                    }
                                }
                            }
                            Design.Divider {}
                            RowLayout {
                                Layout.fillWidth: true
                                Layout.topMargin: 2
                                Layout.bottomMargin: 2
                                Design.Disclosure {
                                    id: externalChecks
                                    objectName: "showExternalChecks"
                                    text: qsTr("External instrument")
                                    visible: sessionPoint.preparing || sessionPoint.recorded
                                }
                                Design.Disclosure {
                                    id: checkHistory
                                    text: qsTr("Equipment & history")
                                }
                                Item { Layout.fillWidth: true }
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                Layout.leftMargin: 18
                                Layout.bottomMargin: 8
                                visible: externalChecks.checked
                                spacing: 8
                                Design.Label {
                                    Layout.fillWidth: true
                                    text: qsTr("Document a check that was made with a separate sound level meter.")
                                    color: Design.Theme.secondary
                                    wrapMode: Text.WordWrap
                                }
                                Flow {
                                    Layout.fillWidth: true
                                    spacing: 8
                                    Design.Button {
                                        objectName: "externalPreCheck"
                                        visible: sessionPoint.preparing
                                        text: qsTr("Document Pre-check…")
                                        enabled: measurementWorkspace.ready && sessionPoint.preparing
                                        onClicked: checkDialog.openFor(sessionPoint.modelData, null)
                                    }
                                    Design.Button {
                                        objectName: "externalPostCheck"
                                        visible: sessionPoint.recorded
                                        text: qsTr("Document Post-check…")
                                        enabled: measurementWorkspace.ready
                                        onClicked: checkDialog.openFor(sessionPoint.modelData, null, "post")
                                    }
                                }
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                Layout.leftMargin: 18
                                Layout.bottomMargin: 8
                                visible: checkHistory.checked
                                spacing: 8
                                Design.Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    text: qsTr("Microphone: %1\nInterface: %2\nCalibrator: %3")
                                        .arg(sessionPoint.modelData.snapshot.chain.microphone)
                                        .arg(sessionPoint.modelData.snapshot.chain.interface)
                                        .arg(sessionPoint.modelData.snapshot.chain.calibrator)
                                    color: Design.Theme.secondary
                                }
                                Repeater {
                                    model: sessionPoint.modelData.checks
                                    delegate: ColumnLayout {
                                        id: checkRecord
                                        required property var modelData
                                        readonly property var observation: modelData.observation
                                        readonly property bool superseded: sessionPoint.modelData.checks.some(function (check) {
                                            return check.supersedesId === checkRecord.modelData.id;
                                        })
                                        Layout.fillWidth: true
                                        spacing: 4
                                        Design.Divider {}
                                        Design.Label {
                                            Layout.fillWidth: true
                                            text: (observation.phase === "post" ? qsTr("Post-check") : qsTr("Pre-check")) + " · " +
                                                (observation.kind === "captured-observation" ? qsTr("captured") : qsTr("external instrument")) +
                                                " · " + pane.formatTime(observation.observedUtc) +
                                                (checkRecord.superseded ? qsTr(" · corrected") : "")
                                            font.weight: Font.DemiBold
                                            wrapMode: Text.WordWrap
                                        }
                                        Design.Label {
                                            Layout.fillWidth: true
                                            wrapMode: Text.WrapAnywhere
                                            color: Design.Theme.secondary
                                            text: observation.kind === "captured-observation" ?
                                                qsTr("Reference %1 dB · reading %2 dB · deviation %3 dB · stability %4 dB\n%5 s · %6 samples · clipped %7 · invalid %8\nOperator: %9 · protocol: %10\nInput: %11\nDigest: %12")
                                                    .arg(observation.evidence.referenceDb)
                                                    .arg(observation.levelsAvailable ? Number(observation.evidence.leqDb).toFixed(2) : qsTr("unavailable"))
                                                    .arg(observation.levelsAvailable ? Number(observation.evidence.deviationDb).toFixed(2) : qsTr("unavailable"))
                                                    .arg(observation.stabilityAvailable ? Number(observation.evidence.stabilityRangeDb).toFixed(2) : qsTr("unavailable"))
                                                    .arg(observation.durationSeconds)
                                                    .arg(observation.evidence.sampleCount)
                                                    .arg(observation.evidence.clippedSampleCount)
                                                    .arg(observation.evidence.invalidSampleCount)
                                                    .arg(observation.operatorName)
                                                    .arg(observation.evidenceReference)
                                                    .arg(observation.inputComplete ? qsTr("complete (observation, not a pass/fail result)") : qsTr("incomplete"))
                                                    .arg(observation.capturedDigest) :
                                                qsTr("Reference %1 dB · reading %2 dB · deviation %3 dB · stability %4 dB\n%5 Hz · %6 s\nOperator: %7 · protocol: %8")
                                                    .arg(observation.referenceDb)
                                                    .arg(observation.measuredDb)
                                                    .arg(Number(observation.deviationDb).toFixed(2))
                                                    .arg(observation.stabilityDb)
                                                    .arg(observation.frequencyHz)
                                                    .arg(observation.durationSeconds)
                                                    .arg(observation.operatorName)
                                                    .arg(observation.evidenceReference)
                                        }
                                        Design.Label {
                                            Layout.fillWidth: true
                                            visible: !!checkRecord.modelData.supersedesId
                                            text: qsTr("Correction · reason: %1").arg(checkRecord.modelData.reason)
                                            color: Design.Theme.secondary
                                            wrapMode: Text.WordWrap
                                        }
                                        Design.Button {
                                            text: qsTr("Correct…")
                                            visible: observation.kind === "external-observation"
                                            enabled: measurementWorkspace.ready && !checkRecord.superseded &&
                                                (observation.phase === "post" ? sessionPoint.recorded : sessionPoint.preparing)
                                            onClicked: checkDialog.openFor(sessionPoint.modelData, checkRecord.modelData)
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Layout.topMargin: 4
                    Design.Button {
                        objectName: "prepareReport"
                        text: sessionFrame.recorded ? qsTr("Export Report…") : qsTr("Export Preparation…")
                        enabled: (pane.remoteHost ? pane.remoteHost.connectionState === "connected" : measurementWorkspace.ready) &&
                                 sessionFrame.modelData.state !== "recording-requested"
                        onClicked: reportDialog.openFor(sessionFrame.modelData.id, sessionFrame.recorded, pane.remoteHost)
                    }
                    Item { Layout.fillWidth: true }
                    Design.Button {
                        text: qsTr("Cancel Measurement…")
                        destructive: true
                        visible: sessionFrame.preparing
                        enabled: measurementWorkspace.ready
                        onClicked: {
                            cancelDialog.sessionId = sessionFrame.modelData.id;
                            cancelDialog.open();
                        }
                    }
                }
            }
        }
    }

    Dialog {
        id: calibrationSheet
        objectName: "calibrationSheet"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent.width - 32, 580)
        height: Math.min(parent.height - 32, capturedDialog.implicitHeight)
        modal: true
        padding: 0
        closePolicy: Popup.NoAutoClose
        background: Rectangle { color: "transparent"; radius: Design.Theme.radiusXLarge }
        Overlay.modal: Rectangle { color: Design.Theme.scrim }
        contentItem: CapturedCheck {
            id: capturedDialog
            worker: pane.worker
            remoteHost: pane.remoteHost
            workspaceBackend: pane.measurementWorkspace
            maximumHeight: Math.max(160, Math.min(680, calibrationSheet.parent.height - 32))
            onOpened: calibrationSheet.open()
            onClosed: calibrationSheet.close()
        }
    }

    Dialog {
        id: locationSheet
        objectName: "locationCorrectionSheet"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent.width - 32, 580)
        height: Math.min(parent.height - 32, locationDialog.implicitHeight)
        modal: true
        padding: 0
        closePolicy: Popup.NoAutoClose
        background: Rectangle { color: "transparent"; radius: Design.Theme.radiusXLarge }
        Overlay.modal: Rectangle { color: Design.Theme.scrim }
        contentItem: LocationCheck {
            id: locationDialog
            worker: pane.worker
            remoteHost: pane.remoteHost
            workspaceBackend: pane.measurementWorkspace
            maximumHeight: Math.max(160, Math.min(680, locationSheet.parent.height - 32))
            onOpened: locationSheet.open()
            onClosed: locationSheet.close()
        }
    }

    Sheet {
        id: gainConfirmation
        objectName: "acousticGainConfirmation"
        property var point: null
        property string checkId: ""
        property real proposedGainDb: 0
        title: qsTr("Apply gain correction?")
        preferredWidth: 460
        Design.Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("The input gain of this measurement changes by %1 dB. Earlier calibration checks become outdated, so the calibration is checked again before recording.")
                .arg(gainConfirmation.proposedGainDb.toFixed(2))
        }
        actions: [
            Design.Button { text: qsTr("Cancel"); onClicked: gainConfirmation.close() },
            Design.Button {
                objectName: "confirmAcousticGain"
                text: qsTr("Apply and Recheck")
                highlighted: true
                enabled: !pane.remoteCommandId && !capturedDialog.busy && !locationDialog.busy
                onClicked: {
                    if (pane.remoteHost) {
                        pane.remoteCommand("applyCapturedGain", {pointId: gainConfirmation.point.id,
                            checkId: gainConfirmation.checkId, confirmed: true});
                        gainConfirmation.close();
                        return;
                    }
                    const session = pane.measurementWorkspace.applyCapturedGain(
                        gainConfirmation.point.id, gainConfirmation.checkId, true);
                    if (session.id) {
                        gainConfirmation.close();
                        capturedDialog.point = gainConfirmation.point;
                        capturedDialog.finishAdjustment(session);
                    }
                }
            }
        ]
    }
    PreparationReport {
        id: reportDialog
    }
    Recording {
        id: recordingDialog
        worker: pane.worker
        workspaceBackend: pane.measurementWorkspace
        remoteHost: pane.remoteHost
        onRecordingStarted: function(sessionId) {
            recordingDialog.close();
            pane.liveRequested(sessionId);
        }
    }

    Sheet {
        id: prepareDialog
        objectName: "prepareDialog"
        title: qsTr("New measurement")
        subtitle: !pane.job ? "" : (pane.job.points || []).length === 1 ?
            qsTr("Uses the procedure and the measurement point of “%1”. Calibration is done per measurement; recording starts later.").arg(pane.job.name) :
            qsTr("Uses the procedure and the %1 measurement points of “%2”. Calibration is done per measurement; recording starts later.").arg((pane.job.points || []).length).arg(pane.job.name)
        preferredWidth: 480
        onOpened: {
            measurementName.forceActiveFocus();
            measurementName.selectAll();
        }
        Design.SectionHeader { text: qsTr("Name") }
        Design.TextField {
            id: measurementName
            objectName: "measurementName"
            placeholderText: qsTr("Measurement name")
            Accessible.name: placeholderText
            Layout.fillWidth: true
            maximumLength: 200
        }
        Design.SectionHeader { text: qsTr("Operator") }
        Design.TextField {
            id: operatorName
            objectName: "operatorName"
            placeholderText: qsTr("Name or initials")
            Accessible.name: qsTr("Operator identification")
            Layout.fillWidth: true
            maximumLength: 200
            onAccepted: confirmPreparation.clicked()
        }
        Design.Label {
            text: measurementWorkspace.lastError
            visible: text.length > 0
            color: Design.Theme.danger
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
        }
        actions: [
            Design.Button {
                text: qsTr("Cancel")
                onClicked: prepareDialog.close()
            },
            Design.Button {
                id: confirmPreparation
                objectName: "confirmPreparation"
                text: qsTr("Create")
                highlighted: true
                enabled: !pane.remoteCommandId && !!pane.job && measurementName.text.trim().length > 0 && operatorName.text.trim().length > 0
                onClicked: {
                    if (!enabled)
                        return;
                    if (pane.remoteHost) {
                        pane.remoteCommand("prepareSession", {jobId: pane.job.id, name: measurementName.text,
                                                             operatorName: operatorName.text});
                        return;
                    }
                    if (measurementWorkspace.prepareSession(pane.job.id, measurementName.text, operatorName.text)) {
                        pane.measurementSelected(measurementWorkspace.sessions[measurementWorkspace.sessions.length - 1].id);
                        measurementName.clear();
                        prepareDialog.close();
                    }
                }
            }
        ]
    }

    Sheet {
        id: cancelDialog
        objectName: "cancelPreparationDialog"
        property string sessionId: ""
        title: qsTr("Cancel this measurement?")
        subtitle: qsTr("The measurement stays in the list as cancelled, together with its checks. Nothing is deleted.")
        preferredWidth: 460
        onOpened: cancellationReason.forceActiveFocus()
        Design.SectionHeader { text: qsTr("Reason") }
        Design.TextField {
            id: cancellationReason
            placeholderText: qsTr("e.g. Show cancelled")
            Accessible.name: qsTr("Reason")
            Layout.fillWidth: true
            maximumLength: 1000
        }
        Design.Label {
            text: measurementWorkspace.lastError
            visible: text.length > 0
            color: Design.Theme.danger
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
        }
        actions: [
            Design.Button {
                text: qsTr("Keep")
                onClicked: cancelDialog.close()
            },
            Design.Button {
                text: qsTr("Cancel Measurement")
                highlighted: true
                destructive: true
                enabled: cancellationReason.text.trim().length > 0
                onClicked: {
                    if (pane.remoteHost) {
                        pane.remoteCommand("cancelPreparation", {sessionId: cancelDialog.sessionId, reason: cancellationReason.text});
                        return;
                    }
                    if (measurementWorkspace.cancelPreparation(cancelDialog.sessionId, cancellationReason.text)) {
                        cancellationReason.clear();
                        cancelDialog.close();
                    }
                }
            }
        ]
    }

    component FieldLabel: Design.Label {
        Layout.alignment: Qt.AlignRight | Qt.AlignVCenter
        color: Design.Theme.secondary
    }

    Sheet {
        id: checkDialog
        objectName: "checkDialog"
        property var point: null
        property string supersedesId: ""
        property string phase: "pre"
        preferredWidth: 560
        title: supersedesId ? qsTr("Correct external check") :
            phase === "post" ? qsTr("External post-check") : qsTr("External pre-check")
        subtitle: (checkDialog.point ? qsTr("Calibrator: %1").arg(checkDialog.point.snapshot.chain.calibrator) + "\n" : "") +
            (checkDialog.phase === "post" ?
                qsTr("Only document a check made after this recording ended. It is an observation, not a pass/fail result.") :
                qsTr("Only document a check made for this measurement. It is an observation, not a pass/fail result."))

        function openFor(point, earlier, selectedPhase) {
            checkDialog.point = point;
            phase = earlier ? earlier.observation.phase : selectedPhase || "pre";
            supersedesId = earlier ? earlier.id : "";
            const observation = earlier ? earlier.observation : null;
            checkOperator.text = observation ? observation.operatorName : "";
            observedUtc.text = observation ? observation.observedUtc : new Date().toISOString();
            reference.text = observation ? String(observation.referenceDb) : "94";
            reading.text = observation ? String(observation.measuredDb) : "";
            frequency.text = observation ? String(observation.frequencyHz) : "1000";
            frequencyPreset.currentIndex = frequency.text === "250" ? 0 :
                frequency.text === "1000" ? 1 : 2;
            duration.text = observation ? String(observation.durationSeconds) : "";
            stability.text = observation ? String(observation.stabilityDb) : "";
            evidence.text = observation ? observation.evidenceReference : "";
            correctionReason.clear();
            open();
        }

        GridLayout {
            Layout.fillWidth: true
            columns: 2
            columnSpacing: 12
            rowSpacing: 8
            FieldLabel { text: qsTr("Operator") }
            Design.TextField {
                id: checkOperator
                objectName: "checkOperator"
                Layout.fillWidth: true
                placeholderText: qsTr("Name or initials")
                Accessible.name: qsTr("Operator identification")
                maximumLength: 200
            }
            FieldLabel { text: qsTr("Started") }
            ObservationTimeField {
                id: observedUtc
                objectName: "observedUtc"
                Layout.fillWidth: true
                Accessible.name: qsTr("Observation start")
            }
            FieldLabel { text: qsTr("Reference (dB SPL)") }
            Design.TextField {
                id: reference
                objectName: "referenceDb"
                Layout.fillWidth: true
                Accessible.name: qsTr("Reference level (dB SPL)")
                validator: DoubleValidator { bottom: 0; top: 200; locale: "en_US" }
                placeholderText: qsTr("dB SPL")
                inputMethodHints: Qt.ImhFormattedNumbersOnly
            }
            FieldLabel { text: qsTr("Reading (dB SPL)") }
            Design.TextField {
                id: reading
                objectName: "measuredDb"
                Layout.fillWidth: true
                Accessible.name: qsTr("Observed level (dB SPL)")
                validator: DoubleValidator { bottom: 0; top: 200; locale: "en_US" }
                placeholderText: qsTr("dB SPL")
                inputMethodHints: Qt.ImhFormattedNumbersOnly
            }
            FieldLabel { text: qsTr("Frequency (Hz)") }
            RowLayout {
                Layout.fillWidth: true
                Design.ComboBox {
                    id: frequencyPreset
                    Layout.preferredWidth: 150
                    model: [qsTr("250 Hz"), qsTr("1 kHz"), qsTr("Other…")]
                    Accessible.name: qsTr("Common check frequency")
                    onActivated: function(index) {
                        if (index === 0)
                            frequency.text = "250";
                        else if (index === 1)
                            frequency.text = "1000";
                    }
                }
                Design.TextField {
                    id: frequency
                    objectName: "frequencyHz"
                    visible: frequencyPreset.currentIndex === 2
                    Layout.fillWidth: true
                    Accessible.name: qsTr("Frequency (Hz)")
                    validator: DoubleValidator { bottom: 0.000001; top: 100000; locale: "en_US" }
                    placeholderText: qsTr("Hz")
                    inputMethodHints: Qt.ImhFormattedNumbersOnly
                }
            }
            FieldLabel { text: qsTr("Duration (s)") }
            Design.TextField {
                id: duration
                objectName: "durationSeconds"
                Layout.fillWidth: true
                Accessible.name: qsTr("Observation duration (s)")
                validator: DoubleValidator { bottom: 0.000001; locale: "en_US" }
                placeholderText: qsTr("seconds")
                inputMethodHints: Qt.ImhFormattedNumbersOnly
            }
            FieldLabel { text: qsTr("Stability (dB)") }
            Design.TextField {
                id: stability
                objectName: "stabilityDb"
                Layout.fillWidth: true
                placeholderText: qsTr("Observed level range")
                Accessible.name: qsTr("Observed level range / stability (dB)")
                validator: DoubleValidator { bottom: 0; locale: "en_US" }
                inputMethodHints: Qt.ImhFormattedNumbersOnly
            }
            FieldLabel { text: qsTr("Protocol") }
            Design.TextField {
                id: evidence
                objectName: "evidenceReference"
                Layout.fillWidth: true
                placeholderText: qsTr("Instrument protocol or reference")
                Accessible.name: qsTr("External instrument protocol / evidence reference")
                maximumLength: 1000
            }
            FieldLabel { text: qsTr("Reason"); visible: !!checkDialog.supersedesId }
            Design.TextField {
                id: correctionReason
                visible: !!checkDialog.supersedesId
                Layout.fillWidth: true
                placeholderText: qsTr("Why is it corrected? The original is kept.")
                Accessible.name: qsTr("Correction reason")
                maximumLength: 1000
            }
        }
        Design.Label {
            Layout.fillWidth: true
            text: qsTr("Use a period as decimal separator.")
            color: Design.Theme.secondary
            font.pixelSize: Design.Theme.fontSizeBody
        }
        Design.Label {
            Layout.fillWidth: true
            visible: text.length > 0
            text: measurementWorkspace.lastError
            color: Design.Theme.danger
            wrapMode: Text.WordWrap
        }
        actions: [
            Design.Button {
                text: qsTr("Cancel")
                onClicked: checkDialog.close()
            },
            Design.Button {
                objectName: "saveExternalCheck"
                text: qsTr("Save")
                highlighted: true
                enabled: !pane.remoteCommandId && checkOperator.text.trim().length > 0 && observedUtc.text.trim().length > 0 && reference.acceptableInput && reading.acceptableInput && frequency.acceptableInput && duration.acceptableInput && stability.acceptableInput && evidence.text.trim().length > 0 && (!checkDialog.supersedesId || correctionReason.text.trim().length > 0)
                onClicked: {
                    const observation = {
                        operatorName: checkOperator.text,
                        observedUtc: observedUtc.text,
                        calibrator: checkDialog.point.snapshot.chain.calibrator,
                        referenceDb: Number(reference.text),
                        measuredDb: Number(reading.text),
                        frequencyHz: Number(frequency.text),
                        durationSeconds: Number(duration.text),
                        stabilityDb: Number(stability.text),
                        evidenceReference: evidence.text,
                        supersedesId: checkDialog.supersedesId,
                        reason: correctionReason.text
                    };
                    if (pane.remoteHost) {
                        pane.remoteCommand(checkDialog.phase === "post" ? "externalPostCheck" : "externalPreCheck",
                                           {pointId: checkDialog.point.id, observation: observation});
                        return;
                    }
                    const saved = checkDialog.phase === "post" ?
                        measurementWorkspace.recordExternalPostCheck(checkDialog.point.id, observation) :
                        measurementWorkspace.recordExternalPreCheck(checkDialog.point.id, observation);
                    if (saved)
                        checkDialog.close();
                }
            }
        ]
    }
}
