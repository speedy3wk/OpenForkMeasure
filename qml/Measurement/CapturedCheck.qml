pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs as NativeDialogs
import QtCore as Core
import QtQuick.Layouts
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Elements as Elements

InlineEditor {
    id: editor
    objectName: "capturedCheckDialog"
    property var point: null
    property var preview: null
    property var worker: null
    property var remoteHost: null
    property var workspaceBackend: null
    readonly property var measurementWorkspace: workspaceBackend
    property string calibrationSourceId: ""
    property string calibrationSourceName: ""
    property bool sourceLocked: false
    readonly property bool sourceOnly: calibrationSourceId !== ""
    readonly property string capturePointId: sourceOnly ? calibrationSourceId : point ? point.id : ""
    readonly property string inputSourceId: sourceOnly ? calibrationSourceId : point ? point.snapshot.sourceId : ""
    property string phase: "pre"
    property string operationId: ""
    property string inspectionError: ""
    property string remoteCommandId: ""
    property string remoteAction: ""
    property bool adjusting: false
    property string savedCheckId: ""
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
    readonly property bool sourceBlocked: sourceLocked || (remoteHost ? remoteSourceBlocked() :
        currentTimeMs > 0 && worker && inputSourceId && typeof worker.sourceMayBeRecording === "function" ?
            worker.sourceMayBeRecording(inputSourceId) : true)
    readonly property bool guidedAvailable: !remoteHost || remoteHost.workspaceSnapshot.guidedCaptureWorkflows === true
    busy: captureActive || !!remoteCommandId
    title: phase === "post" ? qsTr("Final calibration check") : qsTr("Microphone calibration")
    function remoteSourceBlocked(): bool {
        const status = remoteHost.workspaceSnapshot.workerStatus || {};
        return remoteHost.workspaceSnapshot.workerState !== "ready" ||
            (Number(status.activeSessions || 0) > 0 &&
             (!status.activeSourceIds || status.activeSourceIds.includes(point ? point.snapshot.sourceId : "")));
    }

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
    function remoteCommand(action: string, args: var): void {
        inspectionError = "";
        remoteAction = action;
        remoteCommandId = remoteHost.workspaceCommand(action, args);
        if (!remoteCommandId)
            inspectionError = qsTr("Remote control is unavailable.");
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
        if (remoteHost) {
            remoteCommand("inspectCapturedCheck", {pointId: point.id, checkSessionId: operationId});
            return;
        }
        preview = sourceOnly ? measurementWorkspace.inspectSourceAcousticCheck(calibrationSourceId, operationId) :
            guided ? measurementWorkspace.inspectGuidedCheck(point.id, archivePath.directory, phase === "post") :
            phase === "post" ? measurementWorkspace.inspectCapturedPostCheck(point.id, archivePath.directory) :
                               measurementWorkspace.inspectCapturedPreCheck(point.id, archivePath.directory);
        if (!preview.digest) {
            preview = null;
            inspectionError = measurementWorkspace.lastError;
        }
    }
    function inspectFinishedCapture(): void {
        if (!visible || !captureFresh || captureInspected || capture.state !== "stopped")
            return;
        captureInspected = true;
        if (!remoteHost)
            archivePath.directory = capture.directory + "/" + capturePointId;
        inspect();
    }
    function startCapture(): void {
        operationId = "";
        preview = null;
        savedCheckId = "";
        inspectionError = "";
        captureInspected = false;
        if (remoteHost) {
            remoteCommand("captureCheck", {pointId: point.id, phase: phase,
                referenceDb: referenceDb.value, frequencyHz: frequencyHz.value,
                durationSeconds: duration.value, confirmed: true});
            return;
        }
        const request = sourceOnly ? measurementWorkspace.prepareSourceAcousticCheck(calibrationSourceId,
            referenceDb.value, frequencyHz.value, duration.value) :
            measurementWorkspace.prepareAcousticCheck(point.id, phase,
                referenceDb.value, frequencyHz.value, duration.value);
        if (request.sessionId && worker.startRecording(request))
            operationId = request.sessionId;
        else
            inspectionError = measurementWorkspace.lastError || worker.lastError;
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
        if (sourceOnly) {
            if (!adjust) {
                close();
            } else if (measurementWorkspace.applySourceAcousticGain(calibrationSourceId, operationId,
                preview.digest, true)) {
                Qt.callLater(startCapture);
            } else {
                inspectionError = measurementWorkspace.lastError;
            }
            return;
        }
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
        const saved = guided ? measurementWorkspace.recordGuidedCheck(point.id, archivePath.directory, preview.digest, phase === "post") :
            phase === "post" ? measurementWorkspace.recordCapturedPostCheck(point.id, archivePath.directory, preview.digest, {
                operatorName: operatorName.text, observedUtc: observedUtc.text, calibrator: point.snapshot.chain.calibrator,
                evidenceReference: protocol.text, confirmedForThisMeasurement: confirmation.checked}) :
            measurementWorkspace.recordCapturedPreCheck(point.id, archivePath.directory, preview.digest, {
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
        target: editor.worker
        function onRecordingsChanged() {
            editor.currentTimeMs = Date.now();
            Qt.callLater(editor.syncObservation);
            editor.inspectFinishedCapture();
        }
    }
    Connections {
        target: editor.remoteHost
        function onWorkspaceCommandFinished(id: string, response: var): void {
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
    readonly property bool setupStep: !preview && !captureActive
    readonly property bool importing: importArchive.checked
    readonly property bool levelStable: !!preview && preview.stabilityAvailable === true &&
        preview.evidence.stabilityRangeDb <= 0.5
    // Deviations below the display resolution of the report need no gain change.
    readonly property bool deviationNegligible: !!preview && preview.levelsAvailable === true &&
        Math.abs(preview.evidence.deviationDb) < 0.1
    readonly property bool offersCorrection: guided && phase === "pre" && !!preview && !deviationNegligible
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
        visible: !editor.remoteHost && !!editor.worker && editor.worker.connectionState !== "ready"
        Design.SettingRow {
            label: qsTr("Recording engine not connected")
            value: qsTr("Connect it to measure the calibrator.")
            Design.Button {
                text: qsTr("Connect")
                enabled: !!editor.worker && !editor.captureActive
                onClicked: editor.worker.connectToWorker(true)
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
    Design.Disclosure {
        id: importArchive
        objectName: "importAcousticArchive"
        Layout.fillWidth: true
        visible: !editor.sourceOnly && !editor.remoteHost && !editor.captureActive && !editor.guided && !editor.preview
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
            value: editor.liveCheck && editor.liveCheck.levelsAvailable ? Number(editor.liveCheck.leqDb).toFixed(1) : "\u2014"
            unit: qsTr("dB")
            caption: editor.liveCheck && !editor.liveCheck.levelsAvailable ? qsTr("Waiting for signal") : ""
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
            .arg(editor.preview.levelsAvailable ? editor.formatDb(editor.preview.evidence.leqDb) : qsTr("unavailable"))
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
                value: editor.preview && editor.preview.levelsAvailable ? editor.formatDb(editor.preview.evidence.leqDb) : "\u2014"
                unit: qsTr("dB")
                caption: editor.preview && editor.preview.durationSeconds > 0 ?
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
        color: Design.Theme.secondary
        visible: editor.sourceBlocked && !editor.captureActive && !editor.busy &&
            (editor.offersCorrection || editor.setupStep && !editor.importing && !!editor.worker && editor.worker.connectionState === "ready")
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
            enabled: !!editor.worker && editor.worker.connectionState === "ready" && !editor.busy &&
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
            enabled: editor.captureFresh && !editor.remoteCommandId && editor.remoteRecordingCommand.busy !== true
            onClicked: editor.remoteHost ? editor.remoteCommand("stopRecording", {sessionId: editor.operationId, confirmed: true}) :
                editor.worker.stopRecording(editor.operationId)
        },
        Design.Button {
            objectName: "saveCapturedCheck"
            text: editor.sourceOnly ? qsTr("Done") : qsTr("Keep Check")
            highlighted: !editor.offersCorrection
            visible: !!editor.preview
            enabled: !editor.busy && !!editor.preview && (editor.guided ||
                confirmation.checked && !!operatorName.text && !!protocol.text && !!observedUtc.text)
            onClicked: editor.saveCheck(false)
        },
        Design.Button {
            objectName: "applyGuidedCalibration"
            text: qsTr("Apply Correction")
            highlighted: true
            visible: editor.offersCorrection
            enabled: !editor.busy && !!editor.preview && editor.preview.inputComplete === true &&
                editor.preview.stabilityAvailable === true && editor.preview.levelsAvailable === true &&
                editor.levelStable && !editor.sourceBlocked
            onClicked: editor.saveCheck(true)
        }
    ]
}
