pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import OpenForkMeasure
import OpenForkMeasure as Core
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Elements as Elements

Design.InlineEditor {
    id: editor

    property Core.measurementPoint point: ({})
    property var preview: null
    readonly property bool hasPreview: preview !== null
    readonly property bool waitingForFreeSource: sourceBlocked && captureActive === false && busy === false
    required property Host backend
    readonly property Host measurementWorkspace: backend
    property string calibrationSourceId: ""
    property string calibrationSourceName: ""
    property bool sourceLocked: false
    readonly property bool sourceOnly: calibrationSourceId !== ""
    readonly property string capturePointId: sourceOnly ? calibrationSourceId : point.id
    readonly property string inputSourceId: sourceOnly ? calibrationSourceId : point.snapshot.sourceId
    property string phase: "pre"
    property string operationId: ""
    property string inspectionError: ""
    // Local archive directory of the finished guided capture.
    property string captureDirectory: ""
    property string pendingRequestId: ""
    property string pendingAction: ""
    property bool adjusting: false
    property string savedCheckId: ""
    property bool captureInspected: false
    property double currentTimeMs: Date.now()
    readonly property string observerId: "guided-calibration-" + Date.now() + "-" + Math.random()
    property string observedId: ""
    property Host observedHost: null
    readonly property Core.recording capture: operationId ? backend.recordings.forMeasurement(operationId) : ({})
    readonly property Core.recordingCommand remoteRecordingCommand: backend.remote && operationId ? backend.recordingCommands.forMeasurement(operationId) : ({})
    readonly property var liveCheck: capture.valid && capture.points && capture.points.length ? capture.points[0].fieldCheck : null
    readonly property real captureAgeMs: {
        if (!capture.valid)
            return NaN;
        if (backend.remote) {
            const age = backend.recordingAgeMs(operationId);
            return currentTimeMs > 0 && age >= 0 ? age : NaN;
        }
        return currentTimeMs - Date.parse(capture.lastUpdateUtc);
    }
    readonly property bool captureFresh: backend.workerState === Core.ConnectionState.Ready && capture.valid && capture.fresh === true && Number.isFinite(captureAgeMs) && captureAgeMs < 5000
    readonly property bool captureActive: operationId !== "" && (!capture.valid || !capture.state ? !capture.lastError : capture.state === Core.RecordingState.Starting || capture.state === Core.RecordingState.Recording || capture.state === Core.RecordingState.PersistenceError)
    readonly property bool guided: !!operationId
    readonly property bool sourceBlocked: sourceLocked || (currentTimeMs > 0 && inputSourceId ? backend.sourceMayBeRecording(inputSourceId) : true)
    readonly property bool guidedAvailable: backend.guidedCaptureWorkflows
    readonly property bool setupStep: !preview && !captureActive
    readonly property bool levelStable: !!preview && preview.stabilityAvailable === true && preview.evidence.stabilityRangeDb <= 0.5
    // Deviations below the display resolution of the report need no gain change.
    readonly property bool deviationNegligible: !!preview && preview.levelsAvailable === true && Math.abs(preview.evidence.deviationDb) < 0.1
    readonly property bool offersCorrection: guided && phase === "pre" && !!preview && !deviationNegligible
    readonly property var previewEvidence: editor.field(editor.preview, "evidence") ?? null
    readonly property string inputGainText: editor.field(editor.preview, "inputGainText") ?? ""
    // Clipped levels are lower bounds: shown as such, never accepted as calibration.
    readonly property bool liveClipped: editor.numberField(editor.liveCheck, "clippedSamples") > 0
    readonly property bool previewClipped: editor.numberField(editor.previewEvidence, "clippedSampleCount") > 0
    readonly property var range: editor.field(editor.preview, "measurementRange") ?? null
    readonly property real clipLevelDb: editor.numberField(editor.range, "clipLevelDb")
    readonly property real headroomDb: editor.clipLevelDb - editor.numberField(editor.preview, "referenceDb")
    readonly property real liveLowerBoundDb: editor.liveClipped ? editor.numberField(editor.liveCheck, "leqDb") : NaN
    readonly property real previewLowerBoundDb: editor.previewClipped ? editor.numberField(editor.previewEvidence, "leqDb") : NaN
    readonly property string captureStatus: {
        if (!capture.valid)
            return "";
        const state = capture.state === Core.RecordingState.Starting ? qsTr("Starting…") : capture.state === Core.RecordingState.Recording ? qsTr("Measuring") : capture.state === Core.RecordingState.Stopped ? qsTr("Measurement finished") : capture.state === Core.RecordingState.PersistenceError ? qsTr("The measurement could not be saved") : capture.state === Core.RecordingState.Failed || capture.state === Core.RecordingState.Interrupted ? qsTr("Measurement stopped unexpectedly") : qsTr("Waiting for the recording engine");
        const parts = [state];
        if (liveCheck && capture.state === Core.RecordingState.Recording)
            parts.push(qsTr("%1 of %2 s").arg(Formatter.number(Number(liveCheck.durationSeconds), 1), duration.value));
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
            return sourceOnly ? qsTr("The source matches the calibrator. No gain adjustment is needed.") : qsTr("The input already matches the calibrator. Keep the check to document it for this measurement.");
        if (offersCorrection)
            return sourceOnly ? qsTr("Apply the correction to set this source's SPL gain. The measurement then runs again.") : qsTr("Apply the correction to align the input with the calibrator. The check then runs again.");
        return qsTr("Keep the check to document it for this measurement.");
    }

    signal contextWarning(string warning)

    function openForSource(sourceId: string, sourceName: string): void {
        openConfigured({}, "pre", sourceId, sourceName);
    }

    function openFor(nextPoint: Core.measurementPoint, nextPhase: string): void {
        openConfigured(nextPoint, nextPhase, "", "");
    }

    function openConfigured(nextPoint: Core.measurementPoint, nextPhase: string, sourceId: string, sourceName: string): void {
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
        captureDirectory = "";
        const known = nextPoint.snapshot.chain.acousticCalibration;
        if (known.available && Number.isFinite(known.referenceDb) && Number.isFinite(known.frequencyHz)) {
            referenceDb.value = known.referenceDb;
            frequencyHz.value = known.frequencyHz;
            calibratorReference.currentIndex = known.frequencyHz === 1000 && known.referenceDb === 94 ? 0 : known.frequencyHz === 1000 && known.referenceDb === 114 ? 1 : 2;
        } else {
            referenceDb.value = 94;
            frequencyHz.value = 1000;
            calibratorReference.currentIndex = 0;
        }
        open();
    }

    function syncObservation(): void {
        const id = visible && capture.valid && capture.state ? operationId : "";
        if (observedId && (observedId !== id || observedHost !== backend)) {
            if (observedHost)
                observedHost.releaseRecording(observedId, observerId);
            observedId = "";
            observedHost = null;
        }
        if (id && !observedId) {
            observedId = id;
            observedHost = backend;
            backend.observeRecording(id, observerId);
        }
    }

    function resetContext(): void {
        const mayBeRunning = editor.operationId !== "" && !editor.captureInspected;
        if (editor.observedId && editor.observedHost)
            editor.observedHost.releaseRecording(editor.observedId, editor.observerId);
        editor.pendingRequestId = "";
        editor.operationId = "";
        editor.observedId = "";
        editor.observedHost = null;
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

    function inspect(): void {
        inspectionError = "";
        if (sourceOnly) {
            runCommand("inspectSourceAcousticCheck", {
                sourceId: calibrationSourceId,
                captureId: operationId
            });
            return;
        }
        runCommand("inspectCapturedCheck", {
            measurementPointId: point.id,
            captureId: operationId,
            directory: captureDirectory,
            post: phase === "post"
        });
    }

    function inspectFinishedCapture(): void {
        if (!visible || !captureFresh || captureInspected || capture.state !== Core.RecordingState.Stopped)
            return;
        captureInspected = true;
        if (!backend.remote)
            captureDirectory = capture.directory + "/" + capturePointId;
        inspect();
    }

    function startCapture(): void {
        operationId = "";
        preview = null;
        savedCheckId = "";
        inspectionError = "";
        captureInspected = false;
        if (sourceOnly)
            runCommand("prepareSourceAcousticCheck", {
                sourceId: calibrationSourceId,
                referenceDb: referenceDb.value,
                frequencyHz: frequencyHz.value,
                durationSeconds: duration.value
            });
        else
            runCommand("captureCheck", {
                measurementPointId: point.id,
                phase: phase,
                referenceDb: referenceDb.value,
                frequencyHz: frequencyHz.value,
                durationSeconds: duration.value,
                confirmed: true
            });
    }

    function finishAdjustment(measurement: var): void {
        if (!measurement.id) {
            inspectionError = measurementWorkspace.lastError || qsTr("Calibration adjustment failed.");
            return;
        }
        let nextPoint = null;
        for (let i = 0; i < measurement.points.length; ++i) {
            if (measurement.points[i].id === editor.point.id) {
                nextPoint = measurement.points[i];
                break;
            }
        }
        if (!nextPoint) {
            inspectionError = qsTr("The measurement point is unavailable. Refresh this preparation.");
            return;
        }
        openFor(nextPoint, "pre");
        Qt.callLater(startCapture);
    }

    function saveCheck(adjust: bool): void {
        if (sourceOnly) {
            // A capture matching the calibrator becomes the source's calibration, valid wherever it is used.
            if (!adjust && deviationNegligible) {
                runCommand("confirmSourceCalibration", {
                    sourceId: calibrationSourceId,
                    captureId: operationId,
                    expectedDigest: preview.digest
                });
            } else if (!adjust) {
                close();
            } else {
                runCommand("applySourceAcousticGain", {
                    sourceId: calibrationSourceId,
                    captureId: operationId,
                    expectedDigest: preview.digest,
                    confirmed: true
                });
            }
            return;
        }
        adjusting = adjust;
        if (adjust && savedCheckId) {
            runCommand("applyCapturedGain", {
                measurementPointId: point.id,
                checkId: savedCheckId,
                confirmed: true
            });
            return;
        }
        runCommand("recordCapturedCheck", {
            measurementPointId: point.id,
            captureId: operationId,
            directory: captureDirectory,
            expectedDigest: preview.digest,
            post: phase === "post"
        });
    }

    function latestRecordedCheckId(): string {
        let measurement = null;
        const list = measurementWorkspace.measurements;
        for (let i = 0; i < list.length && !measurement; ++i) {
            const pts = list[i].points;
            for (let j = 0; j < pts.length; ++j) {
                if (pts[j].id === editor.point.id) {
                    measurement = list[i];
                    break;
                }
            }
        }
        let updatedPoint = null;
        if (measurement) {
            for (let j = 0; j < measurement.points.length; ++j) {
                if (measurement.points[j].id === editor.point.id) {
                    updatedPoint = measurement.points[j];
                    break;
                }
            }
        }
        return updatedPoint && updatedPoint.checks.length ? updatedPoint.checks[updatedPoint.checks.length - 1].id : "";
    }

    // Workspace data stays a QVariantMap; reading fields by key keeps these bindings compiled.
    function field(map: var, key: string): var {
        return map ? map[key] : undefined;
    }

    function numberField(map: var, key: string): real {
        const value = editor.field(map, key);
        return value === undefined || value === null ? NaN : Number(value);
    }

    function lowerBoundText(value: real, decimals: int): string {
        return Number.isFinite(value) ? "\u2265 " + Formatter.number(value, decimals) : "\u2014";
    }

    function formatDb(value: real): string {
        return Formatter.number(Number(value), 2);
    }

    objectName: "capturedCheckDialog"
    busy: captureActive || backend.isPending(pendingRequestId)
    title: phase === "post" ? qsTr("Final calibration check") : qsTr("Microphone calibration")
    scrollObjectName: "capturedCheckScroll"
    subtitle: sourceOnly ? calibrationSourceName : point.snapshot.chain.calibrator ? qsTr("%1 · %2").arg(point.snapshot.name, point.snapshot.chain.calibrator) : point.snapshot.name

    actions: [
        Design.Button {
            text: qsTr("Close")
            enabled: !editor.busy

            onClicked: editor.close()
        },
        Design.Button {
            objectName: "startAcousticCheck"
            text: qsTr("Measure")
            highlighted: true
            visible: editor.setupStep
            enabled: editor.backend.workerState === Core.ConnectionState.Ready && !editor.busy && editor.guidedAvailable && !editor.sourceBlocked

            onClicked: editor.startCapture()
        },
        Design.Button {
            objectName: "stopAcousticCheck"
            text: qsTr("Stop")
            visible: editor.captureActive
            enabled: editor.captureFresh && !editor.backend.isPending(editor.pendingRequestId) && editor.remoteRecordingCommand.busy !== true

            onClicked: editor.runCommand("stopRecording", {
                measurementId: editor.operationId,
                confirmed: true
            })
        },
        Design.Button {
            objectName: "saveCapturedCheck"
            text: editor.sourceOnly ? qsTr("Done") : qsTr("Keep Check")
            highlighted: !editor.offersCorrection
            visible: editor.hasPreview
            enabled: !editor.busy && !!editor.preview

            onClicked: editor.saveCheck(false)
        },
        Design.Button {
            objectName: "applyGuidedCalibration"
            text: qsTr("Apply Correction")
            highlighted: true
            visible: editor.offersCorrection
            enabled: !editor.busy && !!editor.preview && editor.preview.inputComplete === true && editor.preview.stabilityAvailable === true && editor.preview.levelsAvailable === true && editor.levelStable && !editor.sourceBlocked

            onClicked: editor.saveCheck(true)
        }
    ]

    onVisibleChanged: Qt.callLater(syncObservation)
    onBackendChanged: operationId && !captureInspected ? Qt.callLater(resetContext) : Qt.callLater(syncObservation)
    onCaptureChanged: Qt.callLater(syncObservation)
    Component.onDestruction: if (observedId)
        if (observedHost)
            observedHost.releaseRecording(observedId, observerId)

    Connections {
        function onRecordingsChanged() {
            editor.currentTimeMs = Date.now();
            Qt.callLater(editor.syncObservation);
            editor.inspectFinishedCapture();
        }

        function onCommandFinished(requestId: string, operation: string, state: string, error: string, result: var): void {
            if (requestId !== editor.pendingRequestId)
                return;
            editor.pendingRequestId = "";
            if (StateHelpers.command(state) === Core.CommandState.Pending && editor.pendingAction === "captureCheck") {
                editor.operationId = (result || {}).captureId || "";
            } else if (StateHelpers.command(state) === Core.CommandState.Completed && editor.pendingAction === "prepareSourceAcousticCheck") {
                editor.operationId = (result || {}).measurementId || "";
                editor.runCommand("startRecording", {
                    measurementId: editor.operationId,
                    confirmed: true,
                    request: result
                });
            } else if (StateHelpers.command(state) === Core.CommandState.Pending && editor.pendingAction === "startRecording") {
                editor.inspectionError = "";
            } else if (StateHelpers.command(state) === Core.CommandState.Pending && editor.pendingAction === "stopRecording") {
                editor.inspectionError = "";
            } else if (StateHelpers.command(state) !== Core.CommandState.Completed) {
                editor.inspectionError = error || qsTr("Capture state is unknown. Refresh before retrying.");
            } else if (editor.pendingAction === "inspectCapturedCheck" || editor.pendingAction === "inspectSourceAcousticCheck") {
                editor.preview = result;
            } else if (editor.pendingAction === "recordCapturedCheck") {
                if (editor.adjusting) {
                    editor.savedCheckId = (result || {}).checkId || editor.latestRecordedCheckId();
                    if (!editor.savedCheckId)
                        editor.inspectionError = qsTr("The host did not return the documented check. Refresh this preparation.");
                    else
                        editor.runCommand("applyCapturedGain", {
                            measurementPointId: editor.point.id,
                            checkId: editor.savedCheckId,
                            confirmed: true
                        });
                } else {
                    editor.close();
                }
            } else if (editor.pendingAction === "applyCapturedGain") {
                editor.finishAdjustment(result || {});
            } else if (editor.pendingAction === "confirmSourceCalibration") {
                editor.close();
            } else if (editor.pendingAction === "applySourceAcousticGain") {
                Qt.callLater(editor.startCapture);
            }
        }

        target: editor.backend
    }

    Timer {
        interval: 1000
        repeat: true
        running: editor.visible && !!editor.operationId

        onTriggered: editor.currentTimeMs = Date.now()
    }

    Design.Card {
        visible: editor.backend.remote === false && editor.backend.workerState !== Core.ConnectionState.Ready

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
        visible: editor.setupStep
        text: qsTr("Place the calibrator on the microphone, switch it on and press Measure.")
        color: Design.Theme.secondary
        wrapMode: Text.WordWrap
    }

    Design.Card {
        visible: editor.setupStep

        Design.SettingRow {
            label: qsTr("Calibrator reference")

            Design.ComboBox {
                id: calibratorReference

                implicitWidth: 200
                model: [qsTr("94 dB · 1 kHz"), qsTr("114 dB · 1 kHz"), qsTr("Other…")]
                Accessible.name: qsTr("Known calibrator reference")

                onActivated: {
                    if (currentIndex < 2) {
                        referenceDb.value = currentIndex === 0 ? 94 : 114;
                        frequencyHz.value = 1000;
                    }
                }
            }
        }

        Design.Divider {
            visible: calibratorReference.currentIndex === 2
        }

        Design.SettingRow {
            visible: calibratorReference.currentIndex === 2
            label: qsTr("Reference level")

            Design.DoubleSpinBox {
                id: referenceDb

                compact: false
                objectName: "acousticReferenceDb"
                from: 60
                to: 150
                value: 94
                step: 0.1
                decimals: 1
                implicitWidth: 130
                Accessible.name: qsTr("Reference level in dB SPL")

                onValueModified: function (newValue: real) {
                    referenceDb.value = newValue;
                }
            }

            Design.Label {
                text: qsTr("dB SPL")
                color: Design.Theme.secondary
            }
        }

        Design.Divider {
            visible: calibratorReference.currentIndex === 2
        }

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

            Design.Label {
                text: qsTr("Hz")
                color: Design.Theme.secondary
            }
        }

        Design.Divider {
            visible: calibratorReference.currentIndex === 2
        }

        Design.SettingRow {
            visible: calibratorReference.currentIndex === 2
            label: qsTr("Duration")

            Design.SpinBox {
                id: duration

                objectName: "acousticDuration"
                from: 3
                to: 300
                value: 5
                Accessible.name: qsTr("Measurement duration in seconds")
            }

            Design.Label {
                text: qsTr("s")
                color: Design.Theme.secondary
            }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        visible: editor.captureActive
        spacing: 10

        Design.Readout {
            label: qsTr("Calibrator level")
            value: editor.liveClipped ? editor.lowerBoundText(editor.liveLowerBoundDb, 1) : editor.liveCheck && editor.liveCheck.levelsAvailable ? Formatter.number(editor.liveCheck.leqDb, 1) : "\u2014"
            unit: qsTr("dB")
            valueColor: editor.liveClipped ? Design.Theme.warning : Design.Theme.foreground
            caption: editor.liveClipped ? qsTr("Input clipped: reduce the input gain") : editor.liveCheck && !editor.liveCheck.levelsAvailable ? qsTr("Waiting for signal") : ""
            valueSize: Design.Theme.fontSizeReadoutLarge
        }

        Design.ProgressBar {
            Layout.fillWidth: true
            indeterminate: !editor.liveCheck
            value: editor.liveCheck ? editor.liveCheck.durationSeconds / duration.value : 0
        }
    }

    Design.Label {
        objectName: "acousticCaptureStatus"
        Layout.fillWidth: true
        visible: editor.capture.valid && !editor.preview
        text: editor.captureStatus
        color: Design.Theme.secondary
        wrapMode: Text.WordWrap
    }

    Design.Card {
        id: result

        readonly property string text: editor.preview ? qsTr("Measured: %1 dB · deviation: %2 dB · Stability range: %3 dB · %4 s").arg(editor.previewClipped ? editor.lowerBoundText(editor.previewLowerBoundDb, 2) : editor.preview.levelsAvailable ? editor.formatDb(editor.preview.evidence.leqDb) : qsTr("unavailable")).arg(editor.preview.levelsAvailable ? editor.formatDb(editor.preview.evidence.deviationDb) : qsTr("unavailable")).arg(editor.preview.stabilityAvailable ? editor.formatDb(editor.preview.evidence.stabilityRangeDb) : qsTr("unavailable")).arg(Formatter.number(editor.preview.durationSeconds, 1)) : ""

        objectName: "capturedPreview"
        visible: editor.hasPreview
        verticalPadding: 14
        spacing: 10
        Accessible.role: Accessible.StaticText
        Accessible.name: text

        GridLayout {
            Layout.fillWidth: true
            columns: result.width > Design.Breakpoints.calibrationResult ? 3 : 1
            columnSpacing: 16
            rowSpacing: 10

            Design.Readout {
                Layout.fillWidth: true
                label: qsTr("Measured")
                value: editor.previewClipped ? editor.lowerBoundText(editor.previewLowerBoundDb, 2) : editor.preview && editor.preview.levelsAvailable ? editor.formatDb(editor.preview.evidence.leqDb) : "\u2014"
                unit: qsTr("dB")
                valueColor: editor.previewClipped ? Design.Theme.warning : Design.Theme.foreground
                caption: editor.previewClipped ? qsTr("input clipped") : editor.preview && editor.preview.durationSeconds > 0 ? qsTr("over %1 s").arg(Formatter.number(editor.preview.durationSeconds, 1)) : ""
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
                valueColor: editor.preview && editor.preview.stabilityAvailable && !editor.levelStable ? Design.Theme.warning : Design.Theme.foreground
                caption: editor.preview && editor.preview.stabilityAvailable ? qsTr("level range") : qsTr("not available")
            }
        }
    }

    Design.Label {
        objectName: "calibrationHeadroom"
        Layout.fillWidth: true
        visible: Number.isFinite(editor.clipLevelDb)
        text: !visible ? "" : qsTr("After this calibration, the input clips at %1 dB SPL (peak), %2 dB above the calibrator level.").arg(Formatter.number(editor.clipLevelDb, 1)).arg(Formatter.number(editor.headroomDb, 1))
        color: Design.Theme.secondary
        wrapMode: Text.WordWrap
    }

    Design.Label {
        objectName: "calibrationInputGain"
        Layout.fillWidth: true
        visible: editor.inputGainText.length > 0
        text: qsTr("Input volume (system): %1").arg(editor.inputGainText)
        color: Design.Theme.secondary
        wrapMode: Text.WordWrap
    }

    Elements.RangeWarning {
        range: editor.range
    }

    RowLayout {
        Layout.fillWidth: true
        visible: editor.hasPreview
        spacing: 12

        Design.Label {
            Layout.fillWidth: true
            text: editor.verdict
            wrapMode: Text.WordWrap
        }

        Design.Button {
            text: qsTr("Measure Again")
            enabled: !editor.busy

            onClicked: {
                editor.preview = null;
                editor.operationId = "";
                editor.captureInspected = false;
            }
        }
    }

    Design.Label {
        Layout.fillWidth: true
        visible: text.length > 0
        wrapMode: Text.WordWrap
        color: Design.Theme.danger
        text: editor.inspectionError || (editor.measurementWorkspace ? editor.measurementWorkspace.lastError : "") || (editor.capture.valid ? editor.capture.lastError || editor.capture.error || "" : "")
    }

    Design.Label {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        color: Design.Theme.secondary
        visible: editor.waitingForFreeSource && (editor.offersCorrection || editor.setupStep && editor.backend.workerState === Core.ConnectionState.Ready)
        text: editor.sourceLocked ? qsTr("Stop generator automation before calibrating this source.") : editor.offersCorrection ? qsTr("Waiting for the input to become free before changing calibration.") : qsTr("This input is in use by a running recording.")
    }

    Design.Label {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        color: Design.Theme.secondary
        visible: !editor.guidedAvailable
        text: qsTr("Update the measurement host to use guided calibration.")
    }
}
