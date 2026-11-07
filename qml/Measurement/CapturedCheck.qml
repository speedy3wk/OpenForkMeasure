pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import "../Design" as Design

Dialog {
    id: dialog
    objectName: "capturedCheckDialog"
    property var point: null
    property var preview: null
    property var worker: null
    property var remoteHost: null
    property var workspaceBackend: emptyWorkspace
    readonly property var measurementWorkspace: workspaceBackend
    QtObject { id: emptyWorkspace; property string lastError: "" }
    property string remoteCommandId: ""
    property string remoteAction: ""
    property string phase: "pre"
    property string operationId: ""
    property bool captureInspected: false
    property string inspectionError: ""
    property double currentTimeMs: Date.now()
    readonly property string observerId: "captured-check-" + Date.now() + "-" + Math.random()
    property string observedSessionId: ""
    property var observedWorker: null
    readonly property var capture: {
        const snapshots = worker ? worker.recordings : {};
        return operationId && snapshots[operationId] ? worker.recordingFor(operationId) : null;
    }
    readonly property var liveCheck: capture && capture.points && capture.points.length ? capture.points[0].fieldCheck : null
    readonly property bool captureRegistered: !!capture && !!capture.state && !!capture.lastUpdateUtc
    readonly property bool captureFresh: !!worker && worker.connectionState === "ready" &&
        !!capture && capture.fresh === true && !!capture.lastUpdateUtc &&
        Number.isFinite(Date.parse(capture.lastUpdateUtc)) && currentTimeMs - Date.parse(capture.lastUpdateUtc) < 5000
    readonly property bool captureActive: operationId !== "" &&
        (!capture || !capture.state ? !(capture && capture.lastError) :
            capture.state === "starting" || capture.state === "recording" || capture.state === "persistence-error")
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    padding: 20
    width: Math.min(parent.width - 48, 620)
    height: Math.min(parent.height - 48, 740)
    title: phase === "post" ? qsTr("Guided acoustic post-check") : qsTr("Guided acoustic pre-check")
    closePolicy: captureActive ? Popup.NoAutoClose : Popup.CloseOnEscape
    background: Rectangle {
        color: Design.Theme.background
        radius: 12
    }

    function openFor(point, phase = "pre") {
        dialog.point = point;
        dialog.phase = phase;
        operationId = "";
        captureInspected = false;
        inspectionError = "";
        preview = null;
        archivePath.clear();
        operatorName.clear();
        protocol.clear();
        observedUtc.text = new Date().toISOString();
        confirmation.checked = false;
        importArchive.checked = false;
        scroll.contentItem.contentY = 0;
        open();
    }

    function syncObservation() {
        const id = visible && captureRegistered ? operationId : "";
        if (observedWorker && (observedWorker !== worker || observedSessionId !== id)) {
            observedWorker.releaseRecording(observedSessionId, observerId);
            observedSessionId = "";
            observedWorker = null;
        }
        if (worker && id && !observedSessionId) {
            observedSessionId = id;
            observedWorker = worker;
            worker.observeRecording(id, observerId);
        }
    }
    function remoteCommand(action, args) {
        if (!remoteHost || remoteCommandId)
            return;
        inspectionError = "";
        remoteAction = action;
        remoteCommandId = remoteHost.workspaceCommand(action, args);
        if (!remoteCommandId)
            inspectionError = qsTr("Remote control is unavailable.");
    }
    Connections {
        target: dialog.remoteHost
        function onWorkspaceCommandFinished(id, response) {
            if (id !== dialog.remoteCommandId)
                return;
            dialog.remoteCommandId = "";
            if (dialog.remoteAction === "captureCheck" && response.state === "pending") {
                dialog.operationId = (response.result || {}).checkSessionId || "";
                if (!dialog.operationId)
                    dialog.inspectionError = qsTr("The server did not identify the check capture.");
            } else if (dialog.remoteAction === "stopRecording" && response.state === "pending") {
                dialog.inspectionError = qsTr("Waiting for worker confirmation.");
            } else if (response.state !== "completed") {
                dialog.inspectionError = response.error || qsTr("Remote result is unknown; check capture status before retrying.");
                if (dialog.remoteAction === "inspectCapturedCheck")
                    dialog.captureInspected = false;
            } else if (dialog.remoteAction === "inspectCapturedCheck") {
                const result = response.result || {};
                dialog.preview = result.digest ? result : null;
                dialog.inspectionError = dialog.preview ? "" : qsTr("The server could not verify the capture.");
                confirmation.checked = false;
            } else if (dialog.remoteAction === "recordCapturedCheck") {
                dialog.close();
            }
        }
    }
    function startPreparedCapture(request) {
        if (!request.sessionId || !worker.startRecording(request))
            return;
        captureInspected = false;
        inspectionError = "";
        preview = null;
        confirmation.checked = false;
        // Queue the start first; subscribe only after the worker confirms this session exists.
        operationId = request.sessionId;
    }
    function inspectFinishedCapture() {
        if (!visible || !captureFresh || captureInspected ||
            (capture.state !== "stopped" && capture.state !== "incomplete"))
            return;
        captureInspected = true;
        if (!remoteHost)
            archivePath.text = capture.directory + "/" + point.id;
        observedUtc.text = capture.startedUtc;
        inspect();
    }
    onOperationIdChanged: {
        Qt.callLater(dialog.syncObservation);
        inspectFinishedCapture();
    }
    onWorkerChanged: Qt.callLater(dialog.syncObservation)
    onCaptureRegisteredChanged: Qt.callLater(dialog.syncObservation)
    onVisibleChanged: {
        currentTimeMs = Date.now();
        Qt.callLater(dialog.syncObservation);
        inspectFinishedCapture();
    }
    Component.onDestruction: {
        if (observedWorker && observedSessionId)
            observedWorker.releaseRecording(observedSessionId, observerId);
    }

    Connections {
        target: dialog.worker
        function onRecordingsChanged() {
            dialog.currentTimeMs = Date.now();
            Qt.callLater(dialog.syncObservation);
            dialog.inspectFinishedCapture();
        }
    }
    Timer {
        interval: 1000
        repeat: true
        running: dialog.visible && dialog.operationId !== ""
        onTriggered: dialog.currentTimeMs = Date.now()
    }

    function inspect() {
        if (remoteHost) {
            remoteCommand("inspectCapturedCheck", {pointId: point.id, checkSessionId: operationId});
            return;
        }
        const result = phase === "post"
            ? measurementWorkspace.inspectCapturedPostCheck(point.id, archivePath.text)
            : measurementWorkspace.inspectCapturedPreCheck(point.id, archivePath.text);
        preview = result.digest ? result : null;
        inspectionError = preview ? "" : measurementWorkspace.lastError || qsTr("Archive verification failed. Retry inspecting the saved capture.");
        confirmation.checked = false;
        if (preview) {
            Qt.callLater(function() {
                scroll.contentItem.contentY = Math.max(0, Math.min(resultPreview.y,
                    scroll.contentItem.contentHeight - scroll.contentItem.height));
            });
        }
    }

    component ActionButton: Design.Button {
        id: action
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        contentItem: Label {
            text: action.text
            font: action.font
            wrapMode: Text.Wrap
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
    }

    ScrollView {
        id: scroll
        objectName: "capturedCheckScroll"
        anchors.fill: parent
        clip: true
        contentWidth: availableWidth
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        ColumnLayout {
            width: scroll.availableWidth
            spacing: 12
            Design.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                visible: !dialog.preview && !dialog.captureActive
                text: dialog.phase === "pre" ?
                    qsTr("1. Fit the documented calibrator to the microphone and switch it on.\n2. Check its reference level and frequency below, then start the automatic capture.\n3. Review the measured level and stability, then save. If adjustment is needed, use Apply gain and repeat pre-check in the measurement history.") :
                    qsTr("1. After recording, fit the same calibrator to the microphone and switch it on.\n2. Keep the measurement gain unchanged and start the automatic capture.\n3. Review and save the result to document the final check. A post-check never changes gain.")
            }
            ActionButton {
                text: qsTr("Connect audio capture")
                visible: !dialog.remoteHost && dialog.worker && dialog.worker.connectionState !== "ready"
                enabled: dialog.worker && (dialog.worker.connectionState === "disconnected" || dialog.worker.connectionState === "error")
                onClicked: dialog.worker.connectToWorker(true)
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("Calibrator settings")
                font.bold: true
                font.pixelSize: 16
                visible: !dialog.captureActive && !dialog.preview
            }
            Design.TextField {
                id: referenceDb
                objectName: "acousticReferenceDb"
                Layout.fillWidth: true
                text: "94"
                placeholderText: qsTr("Calibrator reference (dB SPL)")
                Accessible.name: placeholderText
                enabled: !dialog.captureActive
                visible: !dialog.captureActive && !dialog.preview
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("Nominal calibrator frequency (Hz, not measured here)")
                visible: !dialog.captureActive && !dialog.preview
            }
            Design.TextField {
                id: frequencyHz
                objectName: "acousticFrequencyHz"
                Layout.fillWidth: true
                text: "1000"
                placeholderText: qsTr("Nominal calibrator frequency (Hz, not measured here)")
                Accessible.name: placeholderText
                enabled: !dialog.captureActive
                visible: !dialog.captureActive && !dialog.preview
            }
            SpinBox {
                id: duration
                objectName: "acousticDuration"
                from: 3
                to: 300
                value: 5
                Accessible.name: qsTr("Capture duration in seconds (3-300)")
                enabled: !dialog.captureActive
                visible: !dialog.captureActive && !dialog.preview
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("Capture duration: %1 seconds; stability uses complete one-second windows, not an automatic acceptance threshold.").arg(duration.value)
                visible: !dialog.captureActive && !dialog.preview
            }
            ActionButton {
                objectName: "startAcousticCheck"
                text: qsTr("Start automatic %1-second check").arg(duration.value)
                visible: !dialog.captureActive && !dialog.preview
                enabled: dialog.worker && dialog.worker.connectionState === "ready" && !dialog.captureActive &&
                         !dialog.remoteCommandId && (!dialog.remoteHost || dialog.remoteHost.workspaceSnapshot.controlEnabled)
                onClicked: {
                    if (dialog.remoteHost) {
                        dialog.remoteCommand("captureCheck", {pointId: dialog.point.id, phase: dialog.phase,
                            referenceDb: Number(referenceDb.text), frequencyHz: Number(frequencyHz.text),
                            durationSeconds: duration.value, confirmed: true});
                        return;
                    }
                    const request = measurementWorkspace.prepareAcousticCheck(dialog.point.id, dialog.phase,
                        Number(referenceDb.text), Number(frequencyHz.text), duration.value);
                    dialog.startPreparedCapture(request);
                }
            }
            Label {
                objectName: "acousticCaptureStatus"
                Layout.fillWidth: true
                wrapMode: Text.WrapAnywhere
                text: {
                    if (!dialog.capture)
                        return "";
                    let status = qsTr("Capture: %1\nStarted: %2\n%3")
                        .arg(dialog.capture.state || qsTr("waiting for confirmation")).arg(dialog.capture.startedUtc || "")
                        .arg(dialog.capture.lastError || dialog.capture.error || "");
                    if (!dialog.captureFresh)
                        status += qsTr("\nCapture state is not current. Reconnect and wait for confirmation; a lost connection does not confirm that capture stopped.");
                    if (dialog.liveCheck)
                        status += qsTr("\nCaptured: %1 s\nZ level: %2 dB / stability range: %3 dB")
                            .arg(Number(dialog.liveCheck.durationSeconds).toFixed(1))
                            .arg(dialog.liveCheck.levelsAvailable ? Number(dialog.liveCheck.leqDb).toFixed(2) : qsTr("unavailable"))
                            .arg(dialog.liveCheck.stabilityAvailable ? Number(dialog.liveCheck.stabilityRangeDb).toFixed(2) : qsTr("unavailable"));
                    return status;
                }
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Saved capture")
                font.bold: true
                font.pixelSize: 16
                visible: !dialog.captureActive
            }
            ActionButton {
                objectName: "retryCapturedInspection"
                text: qsTr("Retry archive verification")
                visible: !!dialog.inspectionError && !dialog.captureActive && !dialog.preview
                enabled: dialog.remoteHost ? !!dialog.operationId && !dialog.remoteCommandId : archivePath.text.trim().length > 0
                onClicked: dialog.inspect()
            }
            ActionButton {
                text: qsTr("New capture / change reference")
                visible: !!dialog.preview && !dialog.captureActive
                onClicked: {
                    dialog.preview = null;
                    dialog.operationId = "";
                    dialog.captureInspected = false;
                    dialog.inspectionError = "";
                    confirmation.checked = false;
                }
            }
            ActionButton {
                text: qsTr("Reconnect / check capture state")
                visible: dialog.operationId !== ""
                enabled: dialog.worker && dialog.worker.connectionState === "ready"
                onClicked: dialog.syncObservation()
            }
            ActionButton {
                objectName: "stopAcousticCheck"
                text: qsTr("Stop capture")
                visible: dialog.captureActive
                enabled: dialog.captureFresh
                onClicked: stopConfirmation.open()
            }
            Design.CheckBox {
                id: importArchive
                objectName: "importAcousticArchive"
                Layout.fillWidth: true
                visible: !dialog.remoteHost && !dialog.captureActive && !dialog.preview
                text: qsTr("Import an existing check archive instead")
                contentItem: Label {
                    text: importArchive.text
                    wrapMode: Text.WordWrap
                    leftPadding: importArchive.indicator.width + importArchive.spacing
                    verticalAlignment: Text.AlignVCenter
                }
            }
            Design.TextField {
                id: archivePath
                objectName: "capturedArchivePath"
                Layout.fillWidth: true
                placeholderText: qsTr("Capture archive folder")
                Accessible.name: placeholderText
                enabled: !dialog.captureActive
                visible: importArchive.checked && !dialog.captureActive && !dialog.preview
                onTextChanged: {
                    dialog.preview = null;
                    dialog.inspectionError = "";
                    confirmation.checked = false;
                }
            }
            ActionButton {
                objectName: "inspectCapturedCheck"
                visible: importArchive.checked && !dialog.captureActive && !dialog.preview
                text: qsTr("Inspect archive")
                enabled: !dialog.captureActive && archivePath.text.trim().length > 0
                onClicked: dialog.inspect()
            }
            Label {
                id: resultPreview
                visible: !!dialog.preview
                objectName: "capturedPreview"
                Layout.fillWidth: true
                padding: 12
                wrapMode: Text.WrapAnywhere
                background: Rectangle {
                    color: Design.Theme.surface
                    radius: 8
                    border.color: Design.Theme.border
                }
                text: dialog.preview ? qsTr("Captured Z level - not assessed\nReference: %1 dB / reading: %2 dB\nDeviation: %3 dB / stability: %4 dB\nDuration: %5 s / samples: %6\nInput coverage: %7\nDigest: %8")
                    .arg(dialog.preview.evidence.referenceDb)
                    .arg(dialog.preview.levelsAvailable ? Number(dialog.preview.evidence.leqDb).toFixed(3) : qsTr("unavailable"))
                    .arg(dialog.preview.levelsAvailable ? Number(dialog.preview.evidence.deviationDb).toFixed(3) : qsTr("unavailable"))
                    .arg(dialog.preview.stabilityAvailable ? Number(dialog.preview.evidence.stabilityRangeDb).toFixed(3) : qsTr("unavailable"))
                    .arg(dialog.preview.durationSeconds).arg(dialog.preview.evidence.sampleCount)
                    .arg(dialog.preview.inputComplete ? qsTr("complete (not a pass/fail result)") : qsTr("incomplete"))
                    .arg(dialog.preview.digest) : qsTr("No verified archive selected.")
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                visible: !!dialog.preview
                text: dialog.phase === "pre" ?
                    qsTr("Next: document and save this check. If gain needs adjustment, use Apply gain and repeat pre-check in the measurement history, create a new preparation and perform a new captured pre-check before recording. Saving alone does not apply gain or confirm acceptance.") :
                    qsTr("Next: document and save the post-check, then export the measurement protocol. Keep the recording gain unchanged.")
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: dialog.point ? qsTr("Documented calibrator: %1").arg(dialog.point.snapshot.chain.calibrator) : ""
            }
            Design.TextField {
                id: operatorName
                visible: !!dialog.preview
                objectName: "capturedOperator"
                Layout.fillWidth: true
                placeholderText: qsTr("Operator identification")
                Accessible.name: placeholderText
                maximumLength: 200
            }
            Design.TextField {
                id: observedUtc
                visible: !!dialog.preview
                objectName: "capturedObservedUtc"
                Layout.fillWidth: true
                placeholderText: qsTr("Actual observation start (ISO 8601 with UTC offset)")
                Accessible.name: placeholderText
                maximumLength: 40
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                visible: !!dialog.preview
                text: qsTr("The start time is your declaration, not a verified native clock timestamp. The full check interval must be after preparation and already elapsed.")
            }
            Design.TextField {
                id: protocol
                visible: !!dialog.preview
                objectName: "capturedProtocol"
                Layout.fillWidth: true
                placeholderText: qsTr("Calibrator certificate / protocol reference")
                Accessible.name: placeholderText
                maximumLength: 1000
            }
            Design.CheckBox {
                id: confirmation
                visible: !!dialog.preview
                objectName: "confirmCapturedMeasurement"
                Layout.fillWidth: true
                text: qsTr("I performed this acoustic check for this measurement using the documented chain and calibrator.")
                contentItem: Label {
                    text: confirmation.text
                    wrapMode: Text.WordWrap
                    leftPadding: confirmation.indicator.width + confirmation.spacing
                    verticalAlignment: Text.AlignVCenter
                }
            }
            Label {
                Layout.fillWidth: true
                text: dialog.inspectionError || measurementWorkspace.lastError ||
                    (dialog.capture ? dialog.capture.lastError || dialog.capture.error || "" : dialog.worker ? dialog.worker.lastError : "")
                color: Design.Theme.danger
                wrapMode: Text.WordWrap
            }
            GridLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.maximumWidth: scroll.availableWidth
                columns: dialog.width < 480 ? 1 : 2
                Design.Button {
                    id: cancelAction
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: qsTr("Cancel")
                    enabled: !dialog.captureActive
                    contentItem: Label {
                        text: cancelAction.text
                        font: cancelAction.font
                        wrapMode: Text.Wrap
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                    onClicked: dialog.close()
                }
                Design.Button {
                    id: saveAction
                    visible: !!dialog.preview
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    objectName: "saveCapturedCheck"
                    text: qsTr("Save check record")
                    contentItem: Label {
                        text: saveAction.text
                        font: saveAction.font
                        wrapMode: Text.Wrap
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                    enabled: !dialog.remoteCommandId && !!dialog.preview && confirmation.checked && operatorName.text.trim().length > 0 && protocol.text.trim().length > 0 && observedUtc.text.trim().length > 0
                    onClicked: {
                        const documentation = {
                            operatorName: operatorName.text,
                            observedUtc: observedUtc.text,
                            calibrator: dialog.point.snapshot.chain.calibrator,
                            evidenceReference: protocol.text,
                            confirmedForThisMeasurement: confirmation.checked
                        };
                        if (dialog.remoteHost) {
                            dialog.remoteCommand("recordCapturedCheck", {pointId: dialog.point.id,
                                checkSessionId: dialog.operationId, expectedDigest: dialog.preview.digest,
                                documentation: documentation});
                            return;
                        }
                        const saved = dialog.phase === "post"
                            ? measurementWorkspace.recordCapturedPostCheck(dialog.point.id, archivePath.text, dialog.preview.digest, documentation)
                            : measurementWorkspace.recordCapturedPreCheck(dialog.point.id, archivePath.text, dialog.preview.digest, documentation);
                        if (saved)
                            dialog.close();
                    }
                }
            }
        }
    }
    Dialog {
        id: stopConfirmation
        objectName: "capturedStopConfirmation"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.max(0, Math.min(parent ? parent.width - 48 : 480, 480))
        height: Math.max(0, Math.min(parent ? parent.height - 48 : 320, 320))
        title: qsTr("Stop this acoustic check?")
        standardButtons: Dialog.Cancel | Dialog.Ok
        onAccepted: {
            if (dialog.remoteHost)
                dialog.remoteCommand("stopRecording", {sessionId: dialog.operationId, confirmed: true});
            else
                dialog.worker.stopRecording(dialog.operationId);
        }
        contentItem: ScrollView {
            id: stopScroll
            clip: true
            contentWidth: availableWidth
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            Design.Label {
                width: stopScroll.availableWidth
                wrapMode: Text.Wrap
                text: qsTr("The remaining check data will be saved. The saved capture will be verified, but a shorter or incomplete check may require a new capture.")
            }
        }
    }
}
