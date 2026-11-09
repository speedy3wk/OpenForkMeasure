pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import "../Design" as Design

Item {
    id: pane
    property var job: null
    property var worker: null
    property var measurementWorkspace: emptyWorkspace
    property var remoteHost: null
    property string remoteCommandId: ""
    property string remoteAction: ""
    property string selectedSessionId: ""
    readonly property var openEditorSlot: gainConfirmation.expanded ? gainEditorSlot :
        prepareDialog.expanded ? preparationEditorSlot : null
    QtObject {
        id: emptyWorkspace
        property bool ready: false
        property var sessions: []
        property string lastError: ""
    }
    signal measurementSelected(string sessionId)
    signal liveRequested(string sessionId)
    signal historyRequested(string sessionId)
    signal editorOpened(var item)
    function prepareNew() {
        measurementName.text = pane.job ? qsTr("Measurement %1").arg(
            pane.measurementWorkspace.sessions.filter(function(s) { return s.jobId === pane.job.id; }).length + 1) : "";
        const previous = pane.job ? pane.measurementWorkspace.sessions.filter(function(s) { return s.jobId === pane.job.id; }) : [];
        if (!operatorName.text && previous.length)
            operatorName.text = previous[previous.length - 1].operatorName;
        prepareDialog.open();
        pane.editorOpened(preparationEditorSlot);
        measurementName.forceActiveFocus();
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
            } else if (pane.remoteAction === "applyCapturedGain" || pane.remoteAction === "setLocationEnabled") {
                const replacement = response.result || {};
                if (replacement.id)
                    pane.measurementSelected(replacement.id);
            }
        }
    }
    readonly property color surfaceColor: Design.Theme.surface
    readonly property color surfaceBorderColor: Design.Theme.border
    readonly property var sessions: measurementWorkspace.sessions.filter(function (session) {
        return pane.job && session.jobId === pane.job.id && session.id === pane.selectedSessionId;
    })
    implicitHeight: content.implicitHeight
    implicitWidth: content.implicitWidth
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
            if (observation.phase !== phase || checks.some(function(other) { return other.supersedesId === check.id; }))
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
        return qsTr("Not documented");
    }
    function locationSummary(point) {
        const location = point.snapshot.chain.audienceLocation || {};
        if (location.enabled !== true)
            return location.enabled === false ? qsTr("Correction not applied") : qsTr("No location correction");
        return qsTr("Applied correction · A %1 dB · C %2 dB")
            .arg(levelText(location.correctionADb)).arg(levelText(location.correctionCDb));
    }
    function assessmentText(result, session) {
        const audience = result.profile.kind === "audience";
        let text = qsTr("Profile comparison: %1\n%2").arg(assessmentStatus(result.status)).arg(result.reason || "") +
            "\n" + (result.scope || "") + "\n" + (result.lex8hScope || "") +
            "\n" + qsTr("Profile revision: %1\nSource: %2").arg(result.profile.revision).arg(result.profile.source);
        for (const point of result.points || []) {
            const prepared = session.points.find(function (p) { return p.id === point.id; });
            text += "\n\n" + (prepared ? prepared.snapshot.name : point.id) + ": " + assessmentStatus(point.status);
            if (!audience)
               text += "\nLAE: " + levelText(point.metrics.laeDb) +
                   " dB(A)\nLEX,8h: " + levelText(point.metrics.lex8hDb) + " dB(A)";
            for (const rule of point.rules || []) {
               text += "\n" + (rule.label || rule.metric) + ": " + levelText(rule.observedDb) +
                   " / " + rule.limitDb + " " + (rule.unit || "dB") + ": " + assessmentStatus(rule.referenceStatus || rule.status);
               if (rule.reason)
                   text += "\n" + rule.reason;
            }
            if (point.reason)
               text += "\n" + point.reason;
        }
        if (audience)
            text += "\n\n" + (result.durationBasis || "");
        return text;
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

        RowLayout {
            Layout.fillWidth: true
            visible: !pane.selectedSessionId
            Design.Label {
                visible: !pane.selectedSessionId
                text: qsTr("Prepare a new measurement")
                font.bold: true
                font.pixelSize: 18
                Layout.fillWidth: true
            }
            Design.Button {
                objectName: "prepareMeasurement"
                text: qsTr("New measurement")
                visible: !pane.selectedSessionId
                enabled: measurementWorkspace.ready && pane.job && pane.job.state === "draft"
                onClicked: pane.prepareNew()
            }
        }
        Item {
            id: preparationEditorSlot
            Layout.fillWidth: true
            implicitHeight: prepareDialog.expanded ? prepareDialog.implicitHeight : 0
            visible: prepareDialog.expanded
        }
        Item {
            id: gainEditorSlot
            Layout.fillWidth: true
            implicitHeight: gainConfirmation.expanded ? gainConfirmation.implicitHeight : 0
            visible: gainConfirmation.expanded
        }
        Design.Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("Previous measurements remain in Overview and the sidebar. Preparing a new measurement freezes this job's current procedure and points.")
            visible: !pane.selectedSessionId
            opacity: 0.76
        }
        Repeater {
            model: pane.sessions
            delegate: Design.Frame {
                id: sessionFrame
                required property var modelData
                Layout.fillWidth: true
                padding: 16
                background: Rectangle {
                    color: pane.surfaceColor
                    radius: 10
                    border.color: pane.surfaceBorderColor
                }
                ColumnLayout {
                    width: parent.width
                    spacing: 12
                    Design.Label {
                        text: sessionFrame.modelData.displayName || sessionFrame.modelData.name
                        font.bold: true
                        font.pixelSize: 16
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                    }
                    Design.Button {
                        objectName: "sessionRecording"
                        Layout.fillWidth: true
                        highlighted: true
                        text: sessionFrame.modelData.state === "preparing" ? qsTr("Set up recording") :
                            sessionFrame.modelData.state === "recorded" ? qsTr("Open history") : qsTr("Open live measurement")
                        enabled: pane.worker && sessionFrame.modelData.state !== "cancelled"
                        onClicked: {
                            if (sessionFrame.modelData.state === "preparing")
                                recordingDialog.openFor(sessionFrame.modelData);
                            else if (sessionFrame.modelData.state === "recorded")
                                pane.historyRequested(sessionFrame.modelData.id);
                            else
                                pane.liveRequested(sessionFrame.modelData.id);
                        }
                    }
                    Design.Label {
                        objectName: "preparedMeasurementProfile"
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        text: qsTr("Frozen procedure: %1 / Revision %2").arg(sessionFrame.modelData.profile.name)
                            .arg(sessionFrame.modelData.profile.revision) +
                            (sessionFrame.modelData.profile.templateId ?
                                qsTr(" / Template version %1").arg(sessionFrame.modelData.profile.templateRevision) : "")
                        color: Design.Theme.secondary
                    }
                    Design.Label {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        text: pane.recordingStateText(sessionFrame.modelData) + "\n" +
                            qsTr("Operator: %1 | Created: %2").arg(sessionFrame.modelData.operatorName).arg(sessionFrame.modelData.createdUtc)
                        opacity: 0.76
                    }
                    Design.Label {
                        objectName: "sessionAssessment"
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        visible: sessionFrame.modelData.state === "recorded"
                        text: pane.assessmentStatus(sessionFrame.modelData.profileAssessment.status)
                    }
                    Repeater {
                        model: sessionFrame.modelData.points
                        delegate: Design.Frame {
                            id: sessionPoint
                            required property var modelData
                            Layout.fillWidth: true
                            padding: 12
                            background: Rectangle {
                                color: pane.surfaceColor
                                radius: 8
                                border.color: pane.surfaceBorderColor
                            }
                            ColumnLayout {
                                width: parent.width
                                spacing: 8
                                Design.Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    text: sessionPoint.modelData.snapshot.name
                                    font.bold: true
                                }
                                Design.Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    text: qsTr("Pre-check: %1\nPost-check: %2")
                                        .arg(pane.latestCheck(sessionPoint.modelData, "pre"))
                                        .arg(pane.latestCheck(sessionPoint.modelData, "post"))
                                    opacity: 0.78
                                }
                                Design.Label {
                                    objectName: "measurementPointLocationStatus"
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    text: pane.locationSummary(sessionPoint.modelData)
                                    color: Design.Theme.secondary
                                }
                                Design.Button {
                                    id: capturedPreAction
                                    objectName: "capturedPreCheck"
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    text: qsTr("Guided calibration / pre-check")
                                    contentItem: Design.Label {
                                        text: capturedPreAction.text
                                        font: capturedPreAction.font
                                        wrapMode: Text.Wrap
                                        horizontalAlignment: Text.AlignHCenter
                                    }
                                    visible: !!sessionFrame && sessionFrame.modelData.state === "preparing"
                                    enabled: !!sessionFrame && measurementWorkspace.ready && sessionFrame.modelData.state === "preparing" &&
                                        !capturedDialog.busy && !locationDialog.busy
                                    onClicked: {
                                        locationDialog.close();
                                        capturedDialog.openFor(sessionPoint.modelData);
                                    }
                                }
                                Design.Button {
                                    objectName: "determineLocationCorrection"
                                    Layout.fillWidth: true
                                    text: qsTr("Determine location correction")
                                    visible: !!sessionFrame && sessionFrame.modelData.state === "preparing"
                                    enabled: measurementWorkspace.ready && !capturedDialog.busy && !locationDialog.busy
                                    onClicked: {
                                        capturedDialog.close();
                                        locationDialog.openFor(sessionPoint.modelData);
                                    }
                                }
                                Design.CheckBox {
                                    objectName: "useLocationCorrection"
                                    Layout.fillWidth: true
                                    text: qsTr("Use measured location correction")
                                    visible: (sessionPoint.modelData.snapshot.chain.audienceLocation || {}).enabled !== undefined
                                    checked: (sessionPoint.modelData.snapshot.chain.audienceLocation || {}).enabled === true
                                    enabled: !!sessionFrame && sessionFrame.modelData.state === "preparing" && !capturedDialog.busy && !locationDialog.busy
                                    onClicked: {
                                        if (pane.remoteHost) {
                                            pane.remoteCommand("setLocationEnabled", {pointId: sessionPoint.modelData.id, enabled: checked});
                                        } else {
                                            const replacement = measurementWorkspace.setLocationEnabled(sessionPoint.modelData.id, checked);
                                            if (replacement.id)
                                                pane.measurementSelected(replacement.id);
                                        }
                                    }
                                }
                                Design.Button {
                                    id: capturedPostAction
                                    objectName: "capturedPostCheck"
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    text: qsTr("Guided post-check")
                                    contentItem: Design.Label {
                                        text: capturedPostAction.text
                                        font: capturedPostAction.font
                                        wrapMode: Text.Wrap
                                        horizontalAlignment: Text.AlignHCenter
                                    }
                                    visible: !!sessionFrame && sessionFrame.modelData.state === "recorded"
                                    enabled: !!sessionFrame && measurementWorkspace.ready && sessionFrame.modelData.state === "recorded" &&
                                        !capturedDialog.busy && !locationDialog.busy
                                    onClicked: {
                                        locationDialog.close();
                                        capturedDialog.openFor(sessionPoint.modelData, "post");
                                    }
                                }
                                Design.CheckBox {
                                    id: externalChecks
                                    objectName: "showExternalChecks"
                                    text: qsTr("Document a check from an external instrument instead")
                                    Layout.fillWidth: true
                                    contentItem: Design.Label {
                                        text: externalChecks.text
                                        wrapMode: Text.WordWrap
                                        leftPadding: externalChecks.indicator.width + externalChecks.spacing
                                        verticalAlignment: Text.AlignVCenter
                                    }
                                }
                                Design.CheckBox {
                                    id: checkHistory
                                    text: qsTr("Equipment, check history & technical evidence")
                                    Layout.fillWidth: true
                                    contentItem: Design.Label {
                                        text: checkHistory.text
                                        wrapMode: Text.WordWrap
                                        leftPadding: checkHistory.indicator.width + checkHistory.spacing
                                        verticalAlignment: Text.AlignVCenter
                                    }
                                }
                                Design.Label {
                                    visible: checkHistory.checked
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    text: qsTr("Microphone: %1\nInterface: %2\nCalibrator: %3")
                                        .arg(sessionPoint.modelData.snapshot.chain.microphone)
                                        .arg(sessionPoint.modelData.snapshot.chain.interface)
                                        .arg(sessionPoint.modelData.snapshot.chain.calibrator)
                                    color: Design.Theme.secondary
                                }
                                Design.Button {
                                    objectName: "externalPreCheck"
                                    visible: externalChecks.checked
                                    text: qsTr("Document external pre-check")
                                    enabled: !!sessionFrame && measurementWorkspace.ready && sessionFrame.modelData.state === "preparing"
                                    onClicked: checkDialog.openFor(sessionPoint.modelData, null)
                                }
                                Design.Button {
                                    id: postCheckAction
                                    objectName: "externalPostCheck"
                                    visible: externalChecks.checked
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    text: qsTr("Document external post-check")
                                    contentItem: Design.Label {
                                        text: postCheckAction.text
                                        font: postCheckAction.font
                                        wrapMode: Text.Wrap
                                        horizontalAlignment: Text.AlignHCenter
                                    }
                                    enabled: !!sessionFrame && measurementWorkspace.ready && sessionFrame.modelData.state === "recorded"
                                    onClicked: checkDialog.openFor(sessionPoint.modelData, null, "post")
                                }
                                Repeater {
                                    model: sessionPoint.modelData.checks
                                    delegate: ColumnLayout {
                                        id: checkRecord
                                        required property var modelData
                                        readonly property bool superseded: sessionPoint.modelData.checks.some(function (check) {
                                            return check.supersedesId === checkRecord.modelData.id;
                                        })
                                        Layout.fillWidth: true
                                        Design.Button {
                                            id: gainAction
                                            objectName: "applyAcousticGain"
                                            Layout.fillWidth: true
                                            Layout.minimumWidth: 0
                                            text: qsTr("Apply gain and repeat pre-check")
                                            visible: checkRecord.modelData.observation.kind === "captured-observation" &&
                                                checkRecord.modelData.observation.phase === "pre" &&
                                                checkRecord.modelData.observation.inputComplete &&
                                                checkRecord.modelData.observation.levelsAvailable &&
                                                checkRecord.modelData.observation.stabilityAvailable &&
                                                checkRecord.modelData.observation.suggestedGainDb !== undefined
                                            enabled: sessionFrame.modelData.state === "preparing"
                                            contentItem: Design.Label {
                                                text: gainAction.text
                                                font: gainAction.font
                                                wrapMode: Text.Wrap
                                                horizontalAlignment: Text.AlignHCenter
                                            }
                                            onClicked: {
                                                gainConfirmation.point = sessionPoint.modelData;
                                                gainConfirmation.checkId = checkRecord.modelData.id;
                                                gainConfirmation.proposedGainDb = checkRecord.modelData.observation.suggestedGainDb;
                                                gainConfirmation.open();
                                            }
                                        }
                                        Design.Label {
                                            Layout.fillWidth: true
                                            wrapMode: Text.WrapAnywhere
                                            visible: checkHistory.checked
                                            text: (checkRecord.modelData.observation.phase === "post" ? qsTr("Post-check") : qsTr("Pre-check")) + "\n" +
                                                (checkRecord.modelData.observation.kind === "captured-observation" ?
                                                qsTr("Captured Z observation - not assessed\nObserved (operator-declared): %1\nReference: %2 dB / reading: %3 dB\nDeviation: %4 dB / stability: %5 dB\nDuration: %6 s / samples: %7\nClipped samples: %8 / invalid samples: %9\nOperator: %10\nProtocol: %11\nInput coverage: %12\nDigest: %13\nCheck ID: %14")
                                                    .arg(checkRecord.modelData.observation.observedUtc)
                                                    .arg(checkRecord.modelData.observation.evidence.referenceDb)
                                                    .arg(checkRecord.modelData.observation.levelsAvailable ? Number(checkRecord.modelData.observation.evidence.leqDb).toFixed(3) : qsTr("unavailable"))
                                                    .arg(checkRecord.modelData.observation.levelsAvailable ? Number(checkRecord.modelData.observation.evidence.deviationDb).toFixed(3) : qsTr("unavailable"))
                                                    .arg(checkRecord.modelData.observation.stabilityAvailable ? Number(checkRecord.modelData.observation.evidence.stabilityRangeDb).toFixed(3) : qsTr("unavailable"))
                                                    .arg(checkRecord.modelData.observation.durationSeconds)
                                                    .arg(checkRecord.modelData.observation.evidence.sampleCount)
                                                    .arg(checkRecord.modelData.observation.evidence.clippedSampleCount)
                                                    .arg(checkRecord.modelData.observation.evidence.invalidSampleCount)
                                                    .arg(checkRecord.modelData.observation.operatorName)
                                                    .arg(checkRecord.modelData.observation.evidenceReference)
                                                    .arg(checkRecord.modelData.observation.inputComplete ? qsTr("complete, not a pass/fail result") : qsTr("incomplete"))
                                                    .arg(checkRecord.modelData.observation.capturedDigest)
                                                    .arg(checkRecord.modelData.id) :
                                                qsTr("External observation - not assessed%1\nObserved: %2\nReference: %3 dB / reading: %4 dB\nDeviation: %5 dB / stability: %6 dB\nFrequency: %7 Hz / duration: %8 s\nOperator: %9\nProtocol: %10\nCheck ID: %11")
                                                    .arg(checkRecord.superseded ? qsTr(" / superseded") : "")
                                                    .arg(checkRecord.modelData.observation.observedUtc)
                                                    .arg(checkRecord.modelData.observation.referenceDb)
                                                    .arg(checkRecord.modelData.observation.measuredDb)
                                                    .arg(Number(checkRecord.modelData.observation.deviationDb).toFixed(3))
                                                    .arg(checkRecord.modelData.observation.stabilityDb)
                                                    .arg(checkRecord.modelData.observation.frequencyHz)
                                                    .arg(checkRecord.modelData.observation.durationSeconds)
                                                    .arg(checkRecord.modelData.observation.operatorName)
                                                    .arg(checkRecord.modelData.observation.evidenceReference)
                                                    .arg(checkRecord.modelData.id))
                                        }
                                        Design.Label {
                                            Layout.fillWidth: true
                                            visible: checkHistory.checked && !!checkRecord.modelData.supersedesId
                                            text: qsTr("Corrects: %1\nReason: %2").arg(checkRecord.modelData.supersedesId || "").arg(checkRecord.modelData.reason)
                                            wrapMode: Text.WrapAnywhere
                                        }
                                        Design.Button {
                                            text: qsTr("Append correction")
                                            visible: checkHistory.checked && checkRecord.modelData.observation.kind === "external-observation"
                                            enabled: !!sessionFrame && measurementWorkspace.ready && !checkRecord.superseded &&
                                                (checkRecord.modelData.observation.phase === "post" ?
                                                    sessionFrame.modelData.state === "recorded" : sessionFrame.modelData.state === "preparing")
                                            onClicked: checkDialog.openFor(sessionPoint.modelData, checkRecord.modelData)
                                        }
                                    }
                                }
                            }
                        }
                    }
                    Design.Button {
                        objectName: "prepareReport"
                        text: sessionFrame.modelData.state === "recorded" ? qsTr("Export recording evidence") : qsTr("Export preparation evidence")
                        enabled: (pane.remoteHost ? pane.remoteHost.connectionState === "connected" : measurementWorkspace.ready) && sessionFrame.modelData.state !== "recording-requested"
                        onClicked: reportDialog.openFor(sessionFrame.modelData.id, sessionFrame.modelData.state === "recorded", pane.remoteHost)
                    }
                    Design.Button {
                        text: qsTr("Cancel preparation")
                        visible: sessionFrame.modelData.state === "preparing"
                        enabled: measurementWorkspace.ready && sessionFrame.modelData.state === "preparing"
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
        width: Math.min(parent.width - 32, 620)
        height: Math.min(parent.height - 32, capturedDialog.implicitHeight)
        modal: true
        padding: 0
        closePolicy: Popup.NoAutoClose
        contentItem: CapturedCheck {
            id: capturedDialog
            onMeasurementSelected: function(id) { pane.measurementSelected(id); }
            worker: pane.worker
            remoteHost: pane.remoteHost
            workspaceBackend: pane.measurementWorkspace
            maximumHeight: Math.max(160, Math.min(640, calibrationSheet.parent.height - 32))
            onOpened: calibrationSheet.open()
            onClosed: calibrationSheet.close()
        }
    }

    Dialog {
        id: locationSheet
        objectName: "locationCorrectionSheet"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent.width - 32, 620)
        height: Math.min(parent.height - 32, locationDialog.implicitHeight)
        modal: true
        padding: 0
        closePolicy: Popup.NoAutoClose
        contentItem: LocationCheck {
            id: locationDialog
            worker: pane.worker
            remoteHost: pane.remoteHost
            workspaceBackend: pane.measurementWorkspace
            maximumHeight: Math.max(160, Math.min(640, locationSheet.parent.height - 32))
            onMeasurementSelected: function(id) { pane.measurementSelected(id); }
            onCalibrationRequested: function(point) { capturedDialog.openFor(point); }
            onOpened: locationSheet.open()
            onClosed: locationSheet.close()
        }
    }

    InlineEditor {
        id: gainConfirmation
        objectName: "acousticGainConfirmation"
        property var point: null
        property string checkId: ""
        property real proposedGainDb: 0
        parent: gainEditorSlot
        width: parent.width
        implicitHeight: gainFields.implicitHeight + 40
        height: implicitHeight
        title: qsTr("Apply measured gain correction")
        padding: 20
        onOpened: pane.editorOpened(gainEditorSlot)
        ColumnLayout {
            id: gainFields
            anchors.fill: parent
            Design.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("Measured calibration gain: %1 dB. Apply it to the shared source and repeat the calibration check. Earlier measurement snapshots stay unchanged.")
                    .arg(gainConfirmation.proposedGainDb.toFixed(3))
            }
            RowLayout {
                Layout.fillWidth: true
                Design.Button { text: qsTr("Cancel"); onClicked: gainConfirmation.close() }
                Design.Button {
                    text: qsTr("Apply and recheck")
                    Layout.fillWidth: true
                    enabled: !pane.remoteCommandId && !capturedDialog.busy && !locationDialog.busy
                    onClicked: {
                        if (pane.remoteHost) {
                            pane.remoteCommand("applyCapturedGain", {pointId: gainConfirmation.point.id,
                                checkId: gainConfirmation.checkId, confirmed: true});
                            gainConfirmation.close();
                            return;
                        }
                        const replacement = pane.measurementWorkspace.applyCapturedGain(
                            gainConfirmation.point.id, gainConfirmation.checkId, true);
                        if (replacement.id) {
                            gainConfirmation.close();
                            capturedDialog.point = gainConfirmation.point;
                            capturedDialog.finishAdjustment(replacement);
                        }
                    }
                }
            }
        }
    }
    PreparationReport {
        id: reportDialog
    }
    Recording {
        id: recordingDialog
        worker: pane.worker
        workspaceBackend: pane.measurementWorkspace
        remoteHost: pane.remoteHost
        onReportRequested: function(sessionId) { reportDialog.openFor(sessionId, true, pane.remoteHost); }
        onRecordingStarted: function(sessionId) {
            recordingDialog.close();
            pane.liveRequested(sessionId);
        }
    }

    InlineEditor {
        id: prepareDialog
        objectName: "prepareDialog"
        parent: preparationEditorSlot
        padding: 20
        width: parent.width
        title: qsTr("Prepare an individual measurement")
        ColumnLayout {
            width: parent.width
            spacing: 12
            Design.Label {
                text: qsTr("The job profile and measurement points will be copied. Checks from earlier measurements are not carried over. This does not start recording.")
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            Design.TextField {
                id: measurementName
                objectName: "measurementName"
                placeholderText: qsTr("Measurement name")
                Accessible.name: placeholderText
                Layout.fillWidth: true
                maximumLength: 200
            }
            Design.TextField {
                id: operatorName
                objectName: "operatorName"
                placeholderText: qsTr("Operator identification")
                Accessible.name: placeholderText
                Layout.fillWidth: true
                maximumLength: 200
            }
            Design.Label {
                text: measurementWorkspace.lastError
                color: Material.color(Material.Red)
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Design.Button {
                    text: qsTr("Cancel")
                    onClicked: prepareDialog.close()
                }
                Design.Button {
                    objectName: "confirmPreparation"
                    text: qsTr("Prepare")
                    enabled: !pane.remoteCommandId && !!pane.job && measurementName.text.trim().length > 0 && operatorName.text.trim().length > 0
                    onClicked: {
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
            }
        }
    }

    Dialog {
        id: cancelDialog
        property string sessionId: ""
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        padding: 20
        width: Math.min(parent.width - 48, 540)
        title: qsTr("Cancel measurement preparation")
        ColumnLayout {
            width: parent.width
            spacing: 12
            Design.Label {
                text: qsTr("The preparation and all observations remain in the journal. Nothing is deleted.")
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
            }
            Design.TextField {
                id: cancellationReason
                placeholderText: qsTr("Reason")
                Accessible.name: placeholderText
                Layout.fillWidth: true
                maximumLength: 1000
            }
            Design.Label {
                text: measurementWorkspace.lastError
                color: Material.color(Material.Red)
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Design.Button {
                    text: qsTr("Keep preparation")
                    onClicked: cancelDialog.close()
                }
                Design.Button {
                    text: qsTr("Cancel preparation")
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
            }
        }
    }

    Dialog {
        id: checkDialog
        objectName: "checkDialog"
        property var point: null
        property string supersedesId: ""
        property string phase: "pre"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        padding: 20
        width: Math.min(parent.width - 48, 580)
        height: Math.min(parent.height - 48, 740)
        title: supersedesId ? qsTr("Correct external observation") :
            phase === "post" ? qsTr("Document external post-check") : qsTr("Document external pre-check")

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
            duration.text = observation ? String(observation.durationSeconds) : "";
            stability.text = observation ? String(observation.stabilityDb) : "";
            evidence.text = observation ? observation.evidenceReference : "";
            correctionReason.clear();
            open();
        }

        ScrollView {
            id: checkScroll
            anchors.fill: parent
            clip: true
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            ColumnLayout {
                width: checkScroll.availableWidth
                spacing: 12
                Design.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: checkDialog.phase === "post" ?
                        qsTr("Record a post-check only if it was performed after this recording ended. It is an observation, not a pass/fail calibration result. Enter decimal values with a period.") :
                        qsTr("Record a check only if it was performed for this measurement, after preparation. It is an observation, not a pass/fail calibration result. Enter decimal values with a period.")
                }
                Design.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: checkDialog.point ? qsTr("Calibrator: %1").arg(checkDialog.point.snapshot.chain.calibrator) : ""
                }
                Design.TextField {
                    id: checkOperator
                    objectName: "checkOperator"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Operator identification")
                    Accessible.name: placeholderText
                    maximumLength: 200
                }
                Design.TextField {
                    id: observedUtc
                    objectName: "observedUtc"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Observation start (ISO 8601 with UTC offset)")
                    Accessible.name: placeholderText
                    maximumLength: 40
                }
                Design.TextField {
                    id: reference
                    objectName: "referenceDb"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Reference level (dB SPL)")
                    Accessible.name: placeholderText
                    validator: DoubleValidator {
                        bottom: 0
                        top: 200
                        locale: "en_US"
                    }
                }
                Design.TextField {
                    id: reading
                    objectName: "measuredDb"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Observed level (dB SPL)")
                    Accessible.name: placeholderText
                    validator: DoubleValidator {
                        bottom: 0
                        top: 200
                        locale: "en_US"
                    }
                }
                Design.TextField {
                    id: frequency
                    objectName: "frequencyHz"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Frequency (Hz)")
                    Accessible.name: placeholderText
                    validator: DoubleValidator {
                        bottom: 0.000001
                        top: 100000
                        locale: "en_US"
                    }
                }
                Design.TextField {
                    id: duration
                    objectName: "durationSeconds"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Observation duration (s)")
                    Accessible.name: placeholderText
                    validator: DoubleValidator {
                        bottom: 0.000001
                        locale: "en_US"
                    }
                }
                Design.TextField {
                    id: stability
                    objectName: "stabilityDb"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Observed level range / stability (dB)")
                    Accessible.name: placeholderText
                    validator: DoubleValidator {
                        bottom: 0
                        locale: "en_US"
                    }
                }
                Design.TextField {
                    id: evidence
                    objectName: "evidenceReference"
                    Layout.fillWidth: true
                    placeholderText: qsTr("External instrument protocol / evidence reference")
                    Accessible.name: placeholderText
                    maximumLength: 1000
                }
                Design.TextField {
                    id: correctionReason
                    visible: !!checkDialog.supersedesId
                    Layout.fillWidth: true
                    placeholderText: qsTr("Correction reason (original is retained)")
                    Accessible.name: placeholderText
                    maximumLength: 1000
                }
                Design.Label {
                    Layout.fillWidth: true
                    text: measurementWorkspace.lastError
                    color: Material.color(Material.Red)
                    wrapMode: Text.WordWrap
                }
                RowLayout {
                    Layout.alignment: Qt.AlignRight
                    Design.Button {
                        text: qsTr("Cancel")
                        onClicked: checkDialog.close()
                    }
                    Design.Button {
                        objectName: "saveExternalCheck"
                        text: qsTr("Save check record")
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
                }
            }
        }
    }
}
