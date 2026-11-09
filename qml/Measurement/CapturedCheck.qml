pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../Design" as Design

InlineEditor {
    id: editor
    objectName: "capturedCheckDialog"
    property var point: null
    property var preview: null
    property var worker: null
    property var remoteHost: null
    property var workspaceBackend: null
    readonly property var measurementWorkspace: workspaceBackend
    property string phase: "pre"
    property string operationId: ""
    property string inspectionError: ""
    property string remoteCommandId: ""
    property string remoteAction: ""
    property bool adjusting: false
    property string savedCheckId: ""
    property real maximumHeight: 460
    property bool captureInspected: false
    property double currentTimeMs: Date.now()
    readonly property string observerId: "guided-calibration-" + Date.now() + "-" + Math.random()
    property var observedWorker: null
    property string observedId: ""
    readonly property var capture: worker && operationId ? worker.recordings[operationId] || null : null
    readonly property var remoteRecordingCommand: remoteHost && operationId ?
        (remoteHost.recordingCommands || {})[operationId] || ({}) : ({})
    readonly property var liveCheck: capture && capture.points && capture.points.length ? capture.points[0].fieldCheck : null
    readonly property real captureAgeMs: {
        if (!capture)
            return NaN;
        if (remoteHost) {
            const age = remoteHost.recordingStatusAgeMs(operationId);
            return currentTimeMs > 0 && age >= 0 ? age : NaN;
        }
        return currentTimeMs - Date.parse(capture.lastUpdateUtc);
    }
    readonly property bool captureFresh: !!worker && worker.connectionState === "ready" && !!capture &&
        capture.fresh === true && Number.isFinite(captureAgeMs) && captureAgeMs < 5000
    readonly property bool captureActive: operationId !== "" &&
        (!capture || !capture.state ? !(capture && capture.lastError) :
            capture.state === "starting" || capture.state === "recording" || capture.state === "persistence-error")
    readonly property bool guided: !!operationId
    readonly property bool sourceBlocked: remoteHost ? remoteSourceBlocked() : currentTimeMs > 0 && worker && point &&
        typeof worker.sourceMayBeRecording === "function" ? worker.sourceMayBeRecording(point.snapshot.sourceId) : true
    readonly property bool guidedAvailable: !remoteHost || remoteHost.workspaceSnapshot.guidedCaptureWorkflows === true
    busy: captureActive || !!remoteCommandId
    implicitHeight: Math.min(fields.implicitHeight + 32, maximumHeight)
    height: implicitHeight
    title: phase === "post" ? qsTr("Final calibration check") : qsTr("Microphone calibration")
    signal measurementSelected(string sessionId)
    function remoteSourceBlocked() {
        const status = remoteHost.workspaceSnapshot.workerStatus || {};
        return remoteHost.workspaceSnapshot.workerState !== "ready" ||
            (Number(status.activeSessions || 0) > 0 &&
             (!status.activeSourceIds || status.activeSourceIds.includes(point ? point.snapshot.sourceId : "")));
    }

    function openFor(nextPoint, nextPhase = "pre") {
        if (busy)
            return;
        point = nextPoint;
        phase = nextPhase;
        preview = null;
        operationId = "";
        inspectionError = "";
        captureInspected = false;
        adjusting = false;
        savedCheckId = "";
        importArchive.checked = false;
        confirmation.checked = false;
        operatorName.text = "";
        protocol.text = "";
        observedUtc.text = "";
        const known = nextPoint.snapshot.chain.acousticCalibration || {};
        if (Number.isFinite(known.referenceDb) && Number.isFinite(known.frequencyHz)) {
            referenceDb.text = String(known.referenceDb);
            frequencyHz.text = String(known.frequencyHz);
            calibratorReference.currentIndex = known.frequencyHz === 1000 && known.referenceDb === 94 ? 0 :
                known.frequencyHz === 1000 && known.referenceDb === 114 ? 1 : 2;
        }
        open();
    }
    function syncObservation() {
        const id = visible && capture && capture.state ? operationId : "";
        if (observedWorker && (observedWorker !== worker || observedId !== id)) {
            observedWorker.releaseRecording(observedId, observerId);
            observedWorker = null;
            observedId = "";
        }
        if (worker && id && !observedId) {
            observedWorker = worker;
            observedId = id;
            worker.observeRecording(id, observerId);
        }
    }
    function remoteCommand(action, args) {
        inspectionError = "";
        remoteAction = action;
        remoteCommandId = remoteHost.workspaceCommand(action, args);
        if (!remoteCommandId)
            inspectionError = qsTr("Remote control is unavailable.");
    }
    function inspect() {
        inspectionError = "";
        if (remoteHost) {
            remoteCommand("inspectCapturedCheck", {pointId: point.id, checkSessionId: operationId});
            return;
        }
        preview = guided ? measurementWorkspace.inspectGuidedCheck(point.id, archivePath.text, phase === "post") :
            phase === "post" ? measurementWorkspace.inspectCapturedPostCheck(point.id, archivePath.text) :
                               measurementWorkspace.inspectCapturedPreCheck(point.id, archivePath.text);
        if (!preview.digest) {
            preview = null;
            inspectionError = measurementWorkspace.lastError;
        }
    }
    function inspectFinishedCapture() {
        if (!visible || !captureFresh || captureInspected || capture.state !== "stopped")
            return;
        captureInspected = true;
        if (!remoteHost)
            archivePath.text = capture.directory + "/" + point.id;
        inspect();
    }
    function startCapture() {
        operationId = "";
        preview = null;
        savedCheckId = "";
        inspectionError = "";
        captureInspected = false;
        if (remoteHost) {
            remoteCommand("captureCheck", {pointId: point.id, phase: phase,
                referenceDb: Number(referenceDb.text), frequencyHz: Number(frequencyHz.text),
                durationSeconds: duration.value, confirmed: true});
            return;
        }
        const request = measurementWorkspace.prepareAcousticCheck(point.id, phase,
            Number(referenceDb.text), Number(frequencyHz.text), duration.value);
        if (request.sessionId && worker.startRecording(request))
            operationId = request.sessionId;
        else
            inspectionError = measurementWorkspace.lastError || worker.lastError;
    }
    function finishAdjustment(replacement) {
        if (!replacement.id) {
            inspectionError = measurementWorkspace.lastError || qsTr("Calibration adjustment failed.");
            return;
        }
        const nextPoint = replacement.points.find(function(p) { return p.pointId === editor.point.pointId; });
        measurementSelected(replacement.id);
        if (!nextPoint) {
            inspectionError = qsTr("The replacement measurement point is unavailable.");
            return;
        }
        openFor(nextPoint);
        Qt.callLater(startCapture);
    }
    function saveCheck(adjust) {
        adjusting = adjust;
        if (adjust && savedCheckId) {
            if (remoteHost)
                remoteCommand("applyCapturedGain", {pointId: point.id, checkId: savedCheckId, confirmed: true});
            else
                finishAdjustment(measurementWorkspace.applyCapturedGain(point.id, savedCheckId, true));
            return;
        }
        if (remoteHost) {
            remoteCommand("recordCapturedCheck", {pointId: point.id, checkSessionId: operationId,
                expectedDigest: preview.digest, guided: true});
            return;
        }
        const saved = guided ? measurementWorkspace.recordGuidedCheck(point.id, archivePath.text, preview.digest, phase === "post") :
            phase === "post" ? measurementWorkspace.recordCapturedPostCheck(point.id, archivePath.text, preview.digest, {
                operatorName: operatorName.text, observedUtc: observedUtc.text, calibrator: point.snapshot.chain.calibrator,
                evidenceReference: protocol.text, confirmedForThisMeasurement: confirmation.checked}) :
            measurementWorkspace.recordCapturedPreCheck(point.id, archivePath.text, preview.digest, {
                operatorName: operatorName.text, observedUtc: observedUtc.text, calibrator: point.snapshot.chain.calibrator,
                evidenceReference: protocol.text, confirmedForThisMeasurement: confirmation.checked});
        if (!saved) {
            inspectionError = measurementWorkspace.lastError;
            return;
        }
        if (!adjust) {
            close();
            return;
        }
        const session = measurementWorkspace.sessions.find(function(s) {
            return s.points.some(function(p) { return p.id === editor.point.id; });
        });
        const updatedPoint = session ? session.points.find(function(p) { return p.id === editor.point.id; }) : null;
        if (!updatedPoint || !updatedPoint.checks.length) {
            inspectionError = qsTr("The documented calibration check is unavailable. Refresh this preparation.");
            return;
        }
        savedCheckId = updatedPoint.checks[updatedPoint.checks.length - 1].id;
        finishAdjustment(measurementWorkspace.applyCapturedGain(point.id, savedCheckId, true));
    }
    Connections {
        target: editor.worker
        function onRecordingsChanged() {
            editor.currentTimeMs = Date.now();
            Qt.callLater(editor.syncObservation);
            editor.inspectFinishedCapture();
        }
    }
    Connections {
        target: editor.remoteHost
        function onWorkspaceCommandFinished(id, response) {
            if (id !== editor.remoteCommandId)
                return;
            editor.remoteCommandId = "";
            if (response.state === "pending" && editor.remoteAction === "captureCheck") {
                editor.operationId = (response.result || {}).checkSessionId || "";
            } else if (response.state === "pending" && editor.remoteAction === "stopRecording") {
                editor.inspectionError = "";
            } else if (response.state !== "completed") {
                editor.inspectionError = response.error || qsTr("Capture state is unknown. Refresh before retrying.");
            } else if (editor.remoteAction === "inspectCapturedCheck") {
                editor.preview = response.result;
            } else if (editor.remoteAction === "recordCapturedCheck") {
                if (editor.adjusting) {
                    editor.savedCheckId = (response.result || {}).checkId || "";
                    if (!editor.savedCheckId)
                        editor.inspectionError = qsTr("The host did not return the documented check. Refresh this preparation.");
                    else
                        editor.remoteCommand("applyCapturedGain", {pointId: editor.point.id,
                            checkId: editor.savedCheckId, confirmed: true});
                } else {
                    editor.close();
                }
            } else if (editor.remoteAction === "applyCapturedGain") {
                editor.finishAdjustment(response.result || {});
            }
        }
    }
    onVisibleChanged: Qt.callLater(syncObservation)
    onWorkerChanged: Qt.callLater(syncObservation)
    onCaptureChanged: Qt.callLater(syncObservation)
    Component.onDestruction: if (observedWorker) observedWorker.releaseRecording(observedId, observerId)
    Timer {
        interval: 1000
        repeat: true
        running: editor.visible && !!editor.operationId
        onTriggered: editor.currentTimeMs = Date.now()
    }
    ScrollView {
        id: scroll
        objectName: "capturedCheckScroll"
        anchors.fill: parent
        contentWidth: availableWidth
        contentHeight: fields.implicitHeight
        clip: true
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        ColumnLayout {
            id: fields
            width: scroll.availableWidth
            height: implicitHeight
            spacing: 10
            Design.Label { text: editor.title; font.bold: true; font.pixelSize: 17; Layout.fillWidth: true; wrapMode: Text.WordWrap }
            Design.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: editor.point ? qsTr("%1 · %2").arg(editor.point.snapshot.name).arg(editor.point.snapshot.chain.calibrator) : ""
            }
            Design.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                visible: !editor.preview && !editor.captureActive
                text: qsTr("Fit the calibrator and switch it on. Select its known reference; the reading and timing are captured automatically.")
            }
            Design.Button {
                text: qsTr("Connect audio capture")
                visible: !editor.remoteHost && editor.worker && editor.worker.connectionState !== "ready"
                enabled: editor.worker && !editor.captureActive
                onClicked: editor.worker.connectToWorker(true)
            }
            Design.ComboBox {
                Layout.fillWidth: true
                visible: !editor.preview && !editor.captureActive && !importArchive.checked
                model: [qsTr("94 dB · 1 kHz"), qsTr("114 dB · 1 kHz"), qsTr("Other calibrator reference")]
                onActivated: {
                    if (currentIndex < 2) {
                        referenceDb.text = currentIndex === 0 ? "94" : "114";
                        frequencyHz.text = "1000";
                    }
                }
                id: calibratorReference
                Accessible.name: qsTr("Known calibrator reference, not inferred from input")
            }
            Design.TextField { id: referenceDb; objectName: "acousticReferenceDb"; text: "94"; Layout.fillWidth: true; visible: calibratorReference.currentIndex === 2 && !editor.preview; placeholderText: qsTr("Reference dB SPL") }
            Design.TextField { id: frequencyHz; objectName: "acousticFrequencyHz"; text: "1000"; Layout.fillWidth: true; visible: calibratorReference.currentIndex === 2 && !editor.preview; placeholderText: qsTr("Reference frequency Hz") }
            SpinBox { id: duration; objectName: "acousticDuration"; from: 3; to: 300; value: 5; visible: calibratorReference.currentIndex === 2 && !editor.preview; Accessible.name: qsTr("Capture seconds") }
            Design.Button {
                objectName: "startAcousticCheck"
                text: qsTr("Measure calibration")
                Layout.fillWidth: true
                visible: !editor.preview && !editor.captureActive && !importArchive.checked
                enabled: editor.worker && editor.worker.connectionState === "ready" && !editor.busy &&
                    editor.guidedAvailable && !editor.sourceBlocked
                onClicked: editor.startCapture()
            }
            ProgressBar {
                Layout.fillWidth: true
                visible: editor.captureActive
                indeterminate: !editor.liveCheck
                value: editor.liveCheck ? editor.liveCheck.durationSeconds / duration.value : 0
            }
            Design.Label {
                objectName: "acousticCaptureStatus"
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                visible: !!editor.capture
                text: editor.capture ? editor.capture.state + (editor.liveCheck ?
                    qsTr(" · %1 s · %2 dB").arg(Number(editor.liveCheck.durationSeconds).toFixed(1))
                        .arg(editor.liveCheck.levelsAvailable ? Number(editor.liveCheck.leqDb).toFixed(1) : qsTr("waiting for signal")) : "") +
                    (editor.remoteRecordingCommand.busy === true ? " · " + editor.remoteRecordingCommand.message : "") +
                    (!editor.captureFresh ? qsTr(" · reconnect to verify capture state") : "") : ""
            }
            Design.Button {
                objectName: "stopAcousticCheck"
                text: qsTr("Stop this check")
                visible: editor.captureActive
                enabled: editor.captureFresh && !editor.remoteCommandId && editor.remoteRecordingCommand.busy !== true
                onClicked: editor.remoteHost ? editor.remoteCommand("stopRecording", {sessionId: editor.operationId, confirmed: true}) : editor.worker.stopRecording(editor.operationId)
            }
            Design.Label {
                objectName: "capturedPreview"
                Layout.fillWidth: true
                visible: !!editor.preview
                wrapMode: Text.WordWrap
                text: editor.preview ? qsTr("Measured: %1 dB · deviation: %2 dB\nStability range: %3 dB · %4 s")
                    .arg(editor.preview.levelsAvailable ? Number(editor.preview.evidence.leqDb).toFixed(2) : qsTr("unavailable"))
                    .arg(editor.preview.levelsAvailable ? Number(editor.preview.evidence.deviationDb).toFixed(2) : qsTr("unavailable"))
                    .arg(editor.preview.stabilityAvailable ? Number(editor.preview.evidence.stabilityRangeDb).toFixed(2) : qsTr("unavailable"))
                    .arg(Number(editor.preview.durationSeconds).toFixed(1)) : ""
            }
            Design.Button {
                objectName: "applyGuidedCalibration"
                Layout.fillWidth: true
                text: qsTr("Apply calibration and measure again")
                visible: editor.guided && editor.phase === "pre" && !!editor.preview
                enabled: !editor.busy && !!editor.preview && editor.preview.inputComplete === true &&
                    editor.preview.stabilityAvailable === true && editor.preview.levelsAvailable === true &&
                    editor.preview.evidence.stabilityRangeDb <= 0.5 && !editor.sourceBlocked
                onClicked: editor.saveCheck(true)
            }
            Design.CheckBox {
                id: importArchive
                objectName: "importAcousticArchive"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: qsTr("Import external check evidence")
                visible: !editor.remoteHost && !editor.captureActive && !editor.guided
                contentItem: Design.Label { text: importArchive.text; wrapMode: Text.WordWrap; leftPadding: importArchive.indicator.width + importArchive.spacing }
            }
            Design.TextField {
                id: archivePath
                objectName: "capturedArchivePath"
                Layout.fillWidth: true
                visible: importArchive.checked && !editor.preview
                placeholderText: qsTr("Check archive directory")
                onTextChanged: {
                    editor.preview = null;
                    confirmation.checked = false;
                }
            }
            Design.Button { objectName: "inspectCapturedCheck"; Layout.fillWidth: true; Layout.minimumWidth: 0; text: qsTr("Inspect archive"); visible: importArchive.checked && !editor.preview; onClicked: editor.inspect() }
            Design.TextField { id: operatorName; objectName: "capturedOperator"; Layout.fillWidth: true; visible: !editor.guided && !!editor.preview; placeholderText: qsTr("Operator") }
            Design.TextField { id: observedUtc; objectName: "capturedObservedUtc"; Layout.fillWidth: true; visible: !editor.guided && !!editor.preview; placeholderText: qsTr("Observation start, ISO 8601 with UTC offset") }
            Design.TextField { id: protocol; objectName: "capturedProtocol"; Layout.fillWidth: true; visible: !editor.guided && !!editor.preview; placeholderText: qsTr("External protocol reference") }
            Design.CheckBox {
                id: confirmation
                objectName: "confirmCapturedMeasurement"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                visible: !editor.guided && !!editor.preview
                text: qsTr("This check was performed for this measurement.")
                contentItem: Design.Label { text: confirmation.text; wrapMode: Text.WordWrap; leftPadding: confirmation.indicator.width + confirmation.spacing }
            }
            Design.Label { Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Design.Theme.danger; text: editor.inspectionError || (editor.measurementWorkspace ? editor.measurementWorkspace.lastError : "") || (editor.capture ? editor.capture.lastError || editor.capture.error || "" : "") }
            Design.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                visible: editor.guided && !!editor.preview && editor.sourceBlocked
                text: qsTr("Waiting for the source stop to be confirmed before changing calibration.")
            }
            Design.Label { Layout.fillWidth: true; wrapMode: Text.WordWrap; visible: !editor.guidedAvailable; text: qsTr("Update the host to use guided calibration.") }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Design.Button { text: qsTr("Close"); Layout.fillWidth: true; Layout.minimumWidth: 0; enabled: !editor.busy; onClicked: editor.close() }
                Design.Button {
                    objectName: "saveCapturedCheck"
                    text: qsTr("Keep measured check")
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    visible: !!editor.preview
                    enabled: !editor.busy && !!editor.preview && (editor.guided ||
                        confirmation.checked && !!operatorName.text && !!protocol.text && !!observedUtc.text)
                    onClicked: editor.saveCheck(false)
                }
            }
            Design.Button { text: qsTr("Measure again"); Layout.fillWidth: true; Layout.minimumWidth: 0; visible: !!editor.preview; enabled: !editor.busy; onClicked: { editor.preview = null; editor.operationId = ""; editor.captureInspected = false; } }
            Design.Button { objectName: "retryCapturedInspection"; Layout.fillWidth: true; Layout.minimumWidth: 0; text: qsTr("Retry saved capture verification"); visible: !!editor.inspectionError && !editor.captureActive; onClicked: editor.inspect() }
        }
    }
}
