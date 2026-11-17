pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs as NativeDialogs
import QtCore as Core
import QtQuick.Layouts
import OpenForkMeasure
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Elements as Elements

Design.InlineEditor {
    id: editor
    objectName: "capturedCheckDialog"
    property var point: null
    property var preview: null
    required property WorkspaceProxy backend
    readonly property WorkspaceProxy measurementWorkspace: backend
    property string calibrationSourceId: ""
    property string calibrationSourceName: ""
    property Measurement hardwareGainMeasurement: null
    property bool sourceLocked: false
    readonly property bool sourceOnly: calibrationSourceId !== ""
    readonly property string capturePointId: sourceOnly ? calibrationSourceId : point ? point.id : ""
    readonly property string inputSourceId: sourceOnly ? calibrationSourceId : point ? point.snapshot.sourceId : ""
    readonly property Measurement localGainMeasurement:
        editor.backend.remote ? null : editor.hardwareGainMeasurement
    property real hardwareGainRevisionAtCapture: -1
    readonly property bool hardwareGainChangedSinceCapture: editor.localGainMeasurement !== null &&
        editor.hardwareGainRevisionAtCapture >= 0 &&
        editor.localGainMeasurement.hardwareInputGainRevision !== editor.hardwareGainRevisionAtCapture
    property string phase: "pre"
    property string operationId: ""
    property string inspectionError: ""
    property string pendingRequestId: ""
    property string pendingAction: ""
    signal contextWarning(string warning)
    property bool adjusting: false
    property string savedCheckId: ""
    property bool captureInspected: false
    property double currentTimeMs: Date.now()
    readonly property string observerId: "guided-calibration-" + Date.now() + "-" + Math.random()
    property string observedId: ""
    readonly property var capture: operationId ? backend.recordings[operationId] || null : null
    readonly property var remoteRecordingCommand: backend.remote && operationId ?
        (backend.recordingCommands || {})[operationId] || ({}) : ({})
    readonly property var liveCheck: capture && capture.points && capture.points.length ? capture.points[0].fieldCheck : null
    readonly property real captureAgeMs: {
        if (!capture)
            return NaN;
        if (backend.remote) {
            const age = backend.recordingAgeMs(operationId);
            return currentTimeMs > 0 && age >= 0 ? age : NaN;
        }
        return currentTimeMs - Date.parse(capture.lastUpdateUtc);
    }
    readonly property bool captureFresh: backend.workerState === "ready" && !!capture &&
        capture.fresh === true && Number.isFinite(captureAgeMs) && captureAgeMs < 5000
    readonly property bool captureActive: operationId !== "" &&
        (!capture || !capture.state ? !(capture && capture.lastError) :
            capture.state === "starting" || capture.state === "recording" || capture.state === "persistence-error")
    readonly property bool guided: !!operationId
    readonly property bool sourceBlocked: sourceLocked ||
        (currentTimeMs > 0 && inputSourceId ? backend.sourceMayBeRecording(inputSourceId) : true)
    readonly property bool guidedAvailable: backend.guidedCaptureWorkflows
    busy: captureActive || !!pendingRequestId
    title: phase === "post" ? qsTr("Final calibration check") : qsTr("Microphone calibration")
    function openForSource(sourceId: string, sourceName: string): void {
        openConfigured(null, "pre", sourceId, sourceName);
    }
    function openFor(nextPoint: var, nextPhase: string): void {
        openConfigured(nextPoint, nextPhase, "", "");
    }
    function openConfigured(nextPoint: var, nextPhase: string, sourceId: string, sourceName: string): void {
        if (busy)
            return;
        if (sourceId && measurementWorkspace)
            measurementWorkspace.clearError();
        point = nextPoint;
        calibrationSourceId = sourceId;
        calibrationSourceName = sourceName;
        phase = nextPhase;
        preview = null;
        operationId = "";
        hardwareGainRevisionAtCapture = -1;
        inspectionError = "";
        captureInspected = false;
        adjusting = false;
        savedCheckId = "";
        importArchive.checked = false;
        confirmation.checked = false;
        operatorName.text = "";
        protocol.text = "";
        observedUtc.text = "";
        const known = nextPoint ? nextPoint.snapshot.chain.acousticCalibration || {} : {};
        if (Number.isFinite(known.referenceDb) && Number.isFinite(known.frequencyHz)) {
            referenceDb.value = known.referenceDb;
            frequencyHz.value = known.frequencyHz;
            calibratorReference.currentIndex = known.frequencyHz === 1000 && known.referenceDb === 94 ? 0 :
                known.frequencyHz === 1000 && known.referenceDb === 114 ? 1 : 2;
        } else {
            referenceDb.value = 94;
            frequencyHz.value = 1000;
            calibratorReference.currentIndex = 0;
        }
        open();
    }
    function syncObservation(): void {
        const id = visible && capture && capture.state ? operationId : "";
        if (observedId && observedId !== id) {
            backend.releaseRecording(observedId, observerId);
            observedId = "";
        }
        if (id && !observedId) {
            observedId = id;
            backend.observeRecording(id, observerId);
        }
    }
    function resetContext(): void {
        const mayBeRunning = editor.operationId !== "" && !editor.captureInspected;
        editor.pendingRequestId = "";
        editor.operationId = "";
        editor.observedId = "";
        editor.preview = null;
        editor.close();
        if (mayBeRunning)
            editor.contextWarning(qsTr("The calibration check may still be running on the original host. Review it before starting another."));
    }
    function runCommand(action: string, args: var): void {
        inspectionError = "";
        pendingAction = action;
        pendingRequestId = backend.call(action, args);
    }
    function localFolderPath(folderUrl: url): string {
        const url = folderUrl.toString();
        if (!url.startsWith("file://"))
            return url;
        let path = decodeURIComponent(url.substring(7));
        if (Qt.platform.os === "windows") {
            if (/^\/[A-Za-z]:\//.test(path))
                path = path.substring(1);
            else if (!path.startsWith("/"))
                path = "//" + path;
        }
        return path;
    }
    function inspect(): void {
        inspectionError = "";
        if (editor.hardwareGainChangedSinceCapture) {
            preview = null;
            inspectionError = qsTr("The reported input gain changed during or after this check. Measure again.");
            return;
        }
        if (backend.remote) {
            runCommand("inspectCapturedCheck", {pointId: point.id, checkSessionId: operationId});
            return;
        }
        preview = sourceOnly ? measurementWorkspace.inspectSourceAcousticCheck(calibrationSourceId, operationId) :
            guided ? measurementWorkspace.inspectGuidedCheck(point.id, archivePath.directory, phase === "post") :
            measurementWorkspace.inspectCapturedCheck(point.id, operationId, archivePath.directory,
                                                      phase === "post");
        if (!preview.digest) {
            preview = null;
            inspectionError = measurementWorkspace.lastError;
        }
    }
    function inspectFinishedCapture(): void {
        if (!visible || !captureFresh || captureInspected || capture.state !== "stopped")
            return;
        captureInspected = true;
        if (!backend.remote)
            archivePath.directory = capture.directory + "/" + capturePointId;
        inspect();
    }
    function startCapture(): void {
        operationId = "";
        preview = null;
        hardwareGainRevisionAtCapture = editor.backend.remote || !editor.localGainMeasurement ? -1 :
            editor.localGainMeasurement.hardwareInputGainRevision;
        savedCheckId = "";
        inspectionError = "";
        captureInspected = false;
        if (backend.remote) {
            pendingAction = "captureCheck";
            pendingRequestId = backend.captureCheck(point.id, phase, referenceDb.value,
                frequencyHz.value, duration.value);
            return;
        }
        const request = sourceOnly ? backend.prepareSourceAcousticCheck(calibrationSourceId,
            referenceDb.value, frequencyHz.value, duration.value) :
            backend.prepareAcousticCheck(point.id, phase,
                referenceDb.value, frequencyHz.value, duration.value);
        if (request.sessionId && backend.startRecordingRequest(request))
            operationId = request.sessionId;
        else
            inspectionError = backend.lastError;
    }
    // The gain changes in place; the same point then needs a fresh calibration check.
    function finishAdjustment(session: var): void {
        if (!session.id) {
            inspectionError = measurementWorkspace.lastError || qsTr("Calibration adjustment failed.");
            return;
        }
        const nextPoint = session.points.find(function(p: var): bool { return p.id === editor.point.id; });
        if (!nextPoint) {
            inspectionError = qsTr("The measurement point is unavailable. Refresh this preparation.");
            return;
        }
        openFor(nextPoint, "pre");
        Qt.callLater(startCapture);
    }
    function saveCheck(adjust: bool): void {
        if (editor.hardwareGainChangedSinceCapture) {
            preview = null;
            inspectionError = qsTr("The reported input gain changed during or after this check. Measure again.");
            return;
        }
        if (editor.sourceOnly) {
            if (!adjust && (!editor.localGainMeasurement ||
                            editor.localGainMeasurement.hardwareInputGainCalibrationValid)) {
                editor.close();
            } else if (editor.measurementWorkspace.applySourceAcousticGain(editor.calibrationSourceId,
                editor.operationId, String(editor.preview["digest"] || ""), true, !adjust)) {
                if (adjust)
                    Qt.callLater(editor.startCapture);
                else
                    editor.close();
            } else {
                editor.inspectionError = editor.measurementWorkspace.lastError;
            }
            return;
        }
        adjusting = adjust;
        if (adjust && savedCheckId) {
            if (backend.remote)
                runCommand("applyCapturedGain", {pointId: point.id, checkId: savedCheckId, confirmed: true});
            else
                finishAdjustment(measurementWorkspace.applyCapturedGain(point.id, savedCheckId, true));
            return;
        }
        if (backend.remote) {
            runCommand("recordCapturedCheck", {pointId: point.id, checkSessionId: operationId,
                expectedDigest: preview.digest, guided: guided});
            return;
        }
        const saved = measurementWorkspace.recordCapturedCheck(point.id, operationId, archivePath.directory,
            preview.digest, {
                operatorName: operatorName.text, observedUtc: observedUtc.text, calibrator: point.snapshot.chain.calibrator,
                evidenceReference: protocol.text, confirmedForThisMeasurement: confirmation.checked},
            phase === "post", guided);
        if (!saved) {
            inspectionError = measurementWorkspace.lastError;
            return;
        }
        if (!adjust) {
            close();
            return;
        }
        const session = measurementWorkspace.sessions.find(function(s: var): bool {
            return s.points.some(function(p: var): bool { return p.id === editor.point.id; });
        });
        const updatedPoint = session ? session.points.find(function(p: var): bool { return p.id === editor.point.id; }) : null;
        if (!updatedPoint || !updatedPoint.checks.length) {
            inspectionError = qsTr("The documented calibration check is unavailable. Refresh this preparation.");
            return;
        }
        savedCheckId = updatedPoint.checks[updatedPoint.checks.length - 1].id;
        finishAdjustment(measurementWorkspace.applyCapturedGain(point.id, savedCheckId, true));
    }
    Connections {
        target: editor.localGainMeasurement
        function onHardwareInputGainChanged(): void {
            if (editor.hardwareGainChangedSinceCapture) {
                editor.preview = null;
                editor.inspectionError = qsTr("The reported input gain changed during or after this check. Measure again.");
            }
        }
    }
    Connections {
        target: editor.backend
        function onRemoteHostChanged(): void {
            editor.resetContext();
        }
        function onLocalWorkerChanged(): void {
            editor.observedId = "";
            Qt.callLater(editor.syncObservation);
        }
        function onRecordingsChanged() {
            editor.currentTimeMs = Date.now();
            Qt.callLater(editor.syncObservation);
            editor.inspectFinishedCapture();
        }
        function onCommandFinished(requestId: string, operation: string, state: string,
                                   error: string, result: var): void {
            if (requestId !== editor.pendingRequestId)
                return;
            editor.pendingRequestId = "";
            if (state === "pending" && editor.pendingAction === "captureCheck") {
                editor.operationId = (result || {}).checkSessionId || "";
            } else if (state === "pending" && editor.pendingAction === "stopRecording") {
                editor.inspectionError = "";
            } else if (state !== "completed") {
                editor.inspectionError = error || qsTr("Capture state is unknown. Refresh before retrying.");
            } else if (editor.pendingAction === "inspectCapturedCheck") {
                editor.preview = result;
            } else if (editor.pendingAction === "recordCapturedCheck") {
                if (editor.adjusting) {
                    editor.savedCheckId = (result || {}).checkId || "";
                    if (!editor.savedCheckId)
                        editor.inspectionError = qsTr("The host did not return the documented check. Refresh this preparation.");
                    else
                        editor.runCommand("applyCapturedGain", {pointId: editor.point.id,
                            checkId: editor.savedCheckId, confirmed: true});
                } else {
                    editor.close();
                }
            } else if (editor.pendingAction === "applyCapturedGain") {
                editor.finishAdjustment(result || {});
            }
        }
    }
    onVisibleChanged: Qt.callLater(syncObservation)
    onBackendChanged: Qt.callLater(syncObservation)
    onCaptureChanged: Qt.callLater(syncObservation)
    Component.onDestruction: if (observedId) backend.releaseRecording(observedId, observerId)
    Timer {
        interval: 1000
        repeat: true
        running: editor.visible && !!editor.operationId
        onTriggered: editor.currentTimeMs = Date.now()
    }
    readonly property bool setupStep: !preview && !captureActive
    readonly property bool importing: importArchive.checked
    readonly property bool levelStable: !!preview && preview.stabilityAvailable === true &&
        preview.evidence.stabilityRangeDb <= 0.5
    // Deviations below the display resolution of the report need no gain change.
    readonly property bool deviationNegligible: !!preview && preview.levelsAvailable === true &&
        Math.abs(preview.evidence.deviationDb) < 0.1
    readonly property bool offersCorrection: guided && phase === "pre" && !!preview && !deviationNegligible
    // Workspace data stays a QVariantMap; reading fields by key keeps these bindings compiled.
    function field(map: var, key: string): var {
        return map ? map[key] : undefined;
    }
    function numberField(map: var, key: string): real {
        const value = editor.field(map, key);
        return value === undefined || value === null ? NaN : Number(value);
    }
    readonly property var previewEvidence: editor.field(editor.preview, "evidence") ?? null
    // Clipped levels are lower bounds: shown as such, never accepted as calibration.
    readonly property bool liveClipped: editor.numberField(editor.liveCheck, "clippedSamples") > 0
    readonly property bool previewClipped: editor.numberField(editor.previewEvidence, "clippedSampleCount") > 0
    readonly property var range: editor.field(editor.preview, "measurementRange") ?? null
    readonly property real clipLevelDb: editor.numberField(editor.range, "clipLevelDb")
    readonly property real headroomDb: editor.clipLevelDb - editor.numberField(editor.preview, "referenceDb")
    readonly property real liveLowerBoundDb: editor.liveClipped ? editor.numberField(editor.liveCheck, "leqDb") : NaN
    readonly property real previewLowerBoundDb: editor.previewClipped ? editor.numberField(editor.previewEvidence, "leqDb") : NaN
    function lowerBoundText(value: real, decimals: int): string {
        return Number.isFinite(value) ? "\u2265 " + value.toFixed(decimals) : "\u2014";
    }
    readonly property string captureStatus: {
        if (!capture)
            return "";
        const state = capture.state === "starting" ? qsTr("Starting…") :
            capture.state === "recording" ? qsTr("Measuring") :
            capture.state === "stopped" ? qsTr("Measurement finished") :
            capture.state === "persistence-error" ? qsTr("The measurement could not be saved") :
            capture.state === "failed" || capture.state === "interrupted" ? qsTr("Measurement stopped unexpectedly") :
            qsTr("Waiting for the recording engine");
        const parts = [state];
        if (liveCheck && capture.state === "recording")
            parts.push(qsTr("%1 of %2 s").arg(Number(liveCheck.durationSeconds).toFixed(1)).arg(duration.value));
        if (remoteRecordingCommand.busy === true && remoteRecordingCommand.message)
            parts.push(remoteRecordingCommand.message);
        if (!captureFresh)
            parts.push(qsTr("reconnect to confirm the current state"));
        return parts.join(" · ");
    }
    readonly property string verdict: {
        if (!preview)
            return "";
        if (preview.inputComplete === false)
            return qsTr("Parts of the input were missing during the measurement. Measure again.");
        if (previewClipped)
            return qsTr("The input clipped. Reduce the input gain, then measure again.");
        if (preview.levelsAvailable !== true)
            return qsTr("No calibrator level was detected. Check that the calibrator is on and fitted.");
        if (preview.stabilityAvailable !== true)
            return qsTr("Not enough valid one-second windows to assess stability. Measure again.");
        if (preview.stabilityAvailable === true && !levelStable)
            return qsTr("The level was not stable enough. Check the calibrator fit and measure again.");
        if (guided && phase === "pre" && deviationNegligible)
            return sourceOnly ? qsTr("The source matches the calibrator. No gain adjustment is needed.") :
                qsTr("The input already matches the calibrator. Keep the check to document it for this measurement.");
        if (offersCorrection)
            return qsTr("Apply the correction to align the input with the calibrator. The check then runs again.");
        return qsTr("Keep the check to document it for this measurement.");
    }
    function formatDb(value: real): string {
        return Number(value).toFixed(2);
    }
    scrollObjectName: "capturedCheckScroll"
    subtitle: sourceOnly ? calibrationSourceName : point ? (point.snapshot.chain.calibrator ?
        qsTr("%1 · %2").arg(point.snapshot.name).arg(point.snapshot.chain.calibrator) : point.snapshot.name) : ""

    Design.Card {
        visible: !editor.backend.remote && editor.backend.workerState !== "ready"
        Design.SettingRow {
            label: qsTr("Audio engine not connected")
            value: qsTr("Connect it to measure the calibrator.")
            Design.Button {
                text: qsTr("Connect")
                enabled: !editor.captureActive
                onClicked: editor.backend.connectWorker()
            }
        }
    }
    Design.Label {
        Layout.fillWidth: true
        visible: editor.setupStep && !editor.importing
        text: qsTr("Fit the calibrator on the microphone and switch it on. Level and timing are captured automatically.")
        color: Design.Theme.secondary
        wrapMode: Text.WordWrap
    }
    Design.Label {
        Layout.fillWidth: true
        visible: editor.sourceOnly
        text: qsTr("Changes this source's SPL gain. Prepare measurements again after adjustment; existing recordings remain unchanged.")
        color: Design.Theme.secondary
        wrapMode: Text.WordWrap
    }
    Design.Card {
        visible: editor.setupStep && !editor.importing
        Design.SettingRow {
            label: qsTr("Calibrator reference")
            Design.ComboBox {
                id: calibratorReference
                implicitWidth: 200
                model: [qsTr("94 dB · 1 kHz"), qsTr("114 dB · 1 kHz"), qsTr("Other…")]
                onActivated: {
                    if (currentIndex < 2) {
                        referenceDb.value = currentIndex === 0 ? 94 : 114;
                        frequencyHz.value = 1000;
                    }
                }
                Accessible.name: qsTr("Known calibrator reference")
            }
        }
        Design.Divider { visible: calibratorReference.currentIndex === 2 }
        Design.SettingRow {
            visible: calibratorReference.currentIndex === 2
            label: qsTr("Reference level")
            Elements.FloatSpinBox {
                id: referenceDb
                onValueModified: function(newValue: real) { referenceDb.value = newValue; }
                objectName: "acousticReferenceDb"
                from: 60
                to: 150
                value: 94
                step: 0.1
                decimals: 1
                implicitWidth: 130
                Accessible.name: qsTr("Reference level in dB SPL")
            }
            Design.Label { text: qsTr("dB SPL"); color: Design.Theme.secondary }
        }
        Design.Divider { visible: calibratorReference.currentIndex === 2 }
        Design.SettingRow {
            visible: calibratorReference.currentIndex === 2
            label: qsTr("Frequency")
            Design.SpinBox {
                id: frequencyHz
                objectName: "acousticFrequencyHz"
                from: 20
                to: 20000
                value: 1000
                stepSize: 10
                editable: true
                inputMethodHints: Qt.ImhDigitsOnly
                implicitWidth: 130
                Accessible.name: qsTr("Reference frequency in Hz")
            }
            Design.Label { text: qsTr("Hz"); color: Design.Theme.secondary }
        }
        Design.Divider { visible: calibratorReference.currentIndex === 2 }
        Design.SettingRow {
            visible: calibratorReference.currentIndex === 2
            label: qsTr("Duration")
            Design.SpinBox { id: duration; objectName: "acousticDuration"; from: 3; to: 300; value: 5; Accessible.name: qsTr("Measurement duration in seconds") }
            Design.Label { text: qsTr("s"); color: Design.Theme.secondary }
        }
    }
    HardwareInputGain {
        measurement: editor.localGainMeasurement
        busy: editor.sourceBlocked
    }
    Design.Disclosure {
        id: importArchive
        objectName: "importAcousticArchive"
        Layout.fillWidth: true
        visible: !editor.sourceOnly && !editor.backend.remote && !editor.captureActive && !editor.guided && !editor.preview
        text: qsTr("Use a check recorded by another instrument")
    }
    Design.Card {
        visible: editor.importing && !editor.preview
        verticalPadding: 14
        spacing: 6
        Design.Label { text: qsTr("Check archive folder"); color: Design.Theme.secondary }
        RowLayout {
            Layout.fillWidth: true
            Design.Label {
                id: archivePath
                objectName: "capturedArchivePath"
                Layout.fillWidth: true
                visible: editor.importing && !editor.preview
                property string directory: ""
                text: directory || qsTr("No folder chosen")
                elide: Text.ElideMiddle
                color: Design.Theme.secondary
                onDirectoryChanged: {
                    editor.preview = null;
                    confirmation.checked = false;
                }
            }
            Design.Button {
                text: qsTr("Choose…")
                onClicked: archiveFolderDialog.open()
            }
        }
        NativeDialogs.FolderDialog {
            id: archiveFolderDialog
            title: qsTr("Choose check archive folder")
            currentFolder: Core.StandardPaths.standardLocations(Core.StandardPaths.HomeLocation)[0]
            onAccepted: {
                archivePath.directory = editor.localFolderPath(selectedFolder);
            }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        visible: editor.captureActive
        spacing: 10
        Design.Readout {
            label: qsTr("Calibrator level")
            value: editor.liveClipped ? editor.lowerBoundText(editor.liveLowerBoundDb, 1) :
                editor.liveCheck && editor.liveCheck.levelsAvailable ? Number(editor.liveCheck.leqDb).toFixed(1) : "\u2014"
            unit: qsTr("dB")
            valueColor: editor.liveClipped ? Design.Theme.warning : Design.Theme.foreground
            caption: editor.liveClipped ? qsTr("Input clipped: reduce the input gain") :
                editor.liveCheck && !editor.liveCheck.levelsAvailable ? qsTr("Waiting for signal") : ""
            valueSize: 44
        }
        ProgressBar {
            Layout.fillWidth: true
            indeterminate: !editor.liveCheck
            value: editor.liveCheck ? editor.liveCheck.durationSeconds / duration.value : 0
        }
    }
    Design.Label {
        objectName: "acousticCaptureStatus"
        Layout.fillWidth: true
        visible: !!editor.capture && !editor.preview
        text: editor.captureStatus
        color: Design.Theme.secondary
        wrapMode: Text.WordWrap
    }

    Design.Card {
        id: result
        objectName: "capturedPreview"
        readonly property string text: editor.preview ? qsTr("Measured: %1 dB · deviation: %2 dB · Stability range: %3 dB · %4 s")
            .arg(editor.previewClipped ? editor.lowerBoundText(editor.previewLowerBoundDb, 2) :
                editor.preview.levelsAvailable ? editor.formatDb(editor.preview.evidence.leqDb) : qsTr("unavailable"))
            .arg(editor.preview.levelsAvailable ? editor.formatDb(editor.preview.evidence.deviationDb) : qsTr("unavailable"))
            .arg(editor.preview.stabilityAvailable ? editor.formatDb(editor.preview.evidence.stabilityRangeDb) : qsTr("unavailable"))
            .arg(Number(editor.preview.durationSeconds).toFixed(1)) : ""
        visible: !!editor.preview
        verticalPadding: 14
        spacing: 10
        Accessible.role: Accessible.StaticText
        Accessible.name: text
        GridLayout {
            Layout.fillWidth: true
            columns: result.width > 440 ? 3 : 1
            columnSpacing: 16
            rowSpacing: 10
            Design.Readout {
                Layout.fillWidth: true
                label: qsTr("Measured")
                value: editor.previewClipped ? editor.lowerBoundText(editor.previewLowerBoundDb, 2) :
                    editor.preview && editor.preview.levelsAvailable ? editor.formatDb(editor.preview.evidence.leqDb) : "\u2014"
                unit: qsTr("dB")
                valueColor: editor.previewClipped ? Design.Theme.warning : Design.Theme.foreground
                caption: editor.previewClipped ? qsTr("input clipped") : editor.preview && editor.preview.durationSeconds > 0 ?
                    qsTr("over %1 s").arg(Number(editor.preview.durationSeconds).toFixed(1)) : ""
            }
            Design.Readout {
                Layout.fillWidth: true
                label: qsTr("Deviation")
                value: editor.preview && editor.preview.levelsAvailable ? editor.formatDb(editor.preview.evidence.deviationDb) : "\u2014"
                unit: qsTr("dB")
                caption: qsTr("from the reference")
            }
            Design.Readout {
                Layout.fillWidth: true
                label: qsTr("Stability")
                value: editor.preview && editor.preview.stabilityAvailable ? editor.formatDb(editor.preview.evidence.stabilityRangeDb) : "\u2014"
                unit: qsTr("dB")
                valueColor: editor.preview && editor.preview.stabilityAvailable && !editor.levelStable ?
                    Design.Theme.warning : Design.Theme.foreground
                caption: editor.preview && editor.preview.stabilityAvailable ? qsTr("level range") : qsTr("not available")
            }
        }
    }
    Design.Label {
        objectName: "calibrationHeadroom"
        Layout.fillWidth: true
        visible: Number.isFinite(editor.clipLevelDb)
        text: !visible ? "" : qsTr("After this calibration, the input clips at %1 dB SPL (peak), %2 dB above the calibrator level.")
            .arg(editor.clipLevelDb.toFixed(1))
            .arg(editor.headroomDb.toFixed(1))
        color: Design.Theme.secondary
        wrapMode: Text.WordWrap
    }
    RangeWarning {
        range: editor.range
    }
    RowLayout {
        Layout.fillWidth: true
        visible: !!editor.preview
        spacing: 12
        Design.Label {
            Layout.fillWidth: true
            text: editor.verdict
            wrapMode: Text.WordWrap
        }
        Design.Button {
            text: editor.importing ? qsTr("Choose Another…") : qsTr("Measure Again")
            enabled: !editor.busy
            onClicked: {
                editor.preview = null;
                editor.operationId = "";
                editor.captureInspected = false;
            }
        }
    }
    Design.Card {
        visible: !editor.guided && !!editor.preview
        verticalPadding: 14
        spacing: 8
        Design.Label { text: qsTr("Documentation"); font.weight: Font.DemiBold }
        Design.TextField { id: operatorName; objectName: "capturedOperator"; Layout.fillWidth: true; visible: !editor.guided && !!editor.preview; placeholderText: qsTr("Operator") }
        ObservationTimeField {
            id: observedUtc
            objectName: "capturedObservedUtc"
            Layout.fillWidth: true
            visible: !editor.guided && !!editor.preview
            Accessible.name: qsTr("Check observation date and time")
        }
        Design.TextField { id: protocol; objectName: "capturedProtocol"; Layout.fillWidth: true; visible: !editor.guided && !!editor.preview; placeholderText: qsTr("Protocol or certificate reference") }
        Design.CheckBox {
            id: confirmation
            objectName: "confirmCapturedMeasurement"
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            visible: !editor.guided && !!editor.preview
            text: qsTr("This check was performed for this measurement.")
            contentItem: Design.Label { text: confirmation.text; wrapMode: Text.WordWrap; leftPadding: confirmation.indicator.width + confirmation.spacing }
        }
    }

    Design.Label {
        Layout.fillWidth: true
        visible: text.length > 0
        wrapMode: Text.WordWrap
        color: Design.Theme.danger
        text: editor.inspectionError || (editor.measurementWorkspace ? editor.measurementWorkspace.lastError : "") ||
            (editor.capture ? editor.capture.lastError || editor.capture.error || "" : "")
    }
    Design.Label {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        color: Design.Theme.danger
        visible: editor.hardwareGainChangedSinceCapture
        text: qsTr("The reported input gain changed since this check began. Repeat the measurement before applying calibration.")
    }
    Design.Label {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        color: Design.Theme.secondary
        visible: editor.sourceBlocked && !editor.captureActive && !editor.busy &&
            (editor.offersCorrection || editor.setupStep && !editor.importing && editor.backend.workerState === "ready")
        text: editor.sourceLocked ? qsTr("Stop generator automation before calibrating this source.") :
            editor.offersCorrection ? qsTr("Waiting for the input to become free before changing calibration.") :
            qsTr("This input is in use by a running recording.")
    }
    Design.Label {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        color: Design.Theme.secondary
        visible: !editor.guidedAvailable
        text: qsTr("Update the measurement host to use guided calibration.")
    }

    actions: [
        Design.Button { text: qsTr("Close"); enabled: !editor.busy; onClicked: editor.close() },
        Design.Button {
            objectName: "retryCapturedInspection"
            text: qsTr("Verify Again")
            visible: !!editor.inspectionError && !editor.captureActive && (!!editor.operationId || editor.importing)
            onClicked: editor.inspect()
        },
        Design.Button {
            objectName: "startAcousticCheck"
            text: qsTr("Measure")
            highlighted: true
            visible: editor.setupStep && !editor.importing
            enabled: editor.backend.workerState === "ready" && !editor.busy &&
                editor.guidedAvailable && !editor.sourceBlocked
            onClicked: editor.startCapture()
        },
        Design.Button {
            objectName: "inspectCapturedCheck"
            text: qsTr("Inspect")
            highlighted: true
            visible: editor.importing && !editor.preview
            enabled: archivePath.directory.length > 0
            onClicked: editor.inspect()
        },
        Design.Button {
            objectName: "stopAcousticCheck"
            text: qsTr("Stop")
            visible: editor.captureActive
            enabled: editor.captureFresh && !editor.pendingRequestId && editor.remoteRecordingCommand.busy !== true
            onClicked: editor.runCommand("stopRecording", {sessionId: editor.operationId, confirmed: true})
        },
        Design.Button {
            objectName: "saveCapturedCheck"
            text: editor.sourceOnly ? qsTr("Done") : qsTr("Keep Check")
            highlighted: !editor.offersCorrection
            visible: !!editor.preview
            enabled: !editor.busy && !!editor.preview && (editor.guided ||
                confirmation.checked && !!operatorName.text && !!protocol.text && !!observedUtc.text) &&
                !editor.hardwareGainChangedSinceCapture
            onClicked: editor.saveCheck(false)
        },
        Design.Button {
            objectName: "applyGuidedCalibration"
            text: qsTr("Apply Correction")
            highlighted: true
            visible: editor.offersCorrection
            enabled: !editor.busy && !!editor.preview && editor.preview.inputComplete === true &&
                editor.preview.stabilityAvailable === true && editor.preview.levelsAvailable === true &&
                editor.levelStable && !editor.sourceBlocked && !editor.hardwareGainChangedSinceCapture
            onClicked: editor.saveCheck(true)
        }
    ]
}
