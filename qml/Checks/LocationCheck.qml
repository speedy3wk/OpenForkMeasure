pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import OpenForkMeasure.Design as Design
import OpenForkMeasure
import OpenForkMeasure as Core

Design.InlineEditor {
    id: editor

    property Core.measurementPoint point: ({})
    required property WorkspaceProxy backend
    readonly property WorkspaceProxy workspaceBackend: backend
    property string operationId: ""
    property string pendingRequestId: ""
    property string action: ""
    property string error: ""
    property locationCheckCapture measurementCapture
    property locationCheckCapture target
    property locationCheckCapture emptyCapture
    readonly property bool hasMeasurementCapture: editor.measurementCapture.captureId !== ""
    readonly property bool hasTarget: editor.target.captureId !== ""
    readonly property bool targetStepIdle: hasTarget === false && activeCapture === false
    property bool inspected: false
    property double nowMs: Date.now()
    property var liveLevel: ({})
    property var backgroundLevel: null
    property bool generatorStarted: false
    readonly property GeneratorModel generator: GeneratorModel
    readonly property bool guidedAvailable: backend.guidedCaptureWorkflows
    readonly property Core.recording capture: operationId ? backend.recordings.forMeasurement(operationId) : ({})
    readonly property Core.recordingCommand remoteRecordingCommand: backend.remote && operationId ? backend.recordingCommands.forMeasurement(operationId) : ({})
    readonly property real captureAgeMs: {
        if (!capture.valid)
            return NaN;
        if (backend.remote) {
            const age = backend.recordingAgeMs(operationId);
            return nowMs > 0 && age >= 0 ? age : NaN;
        }
        return nowMs - Date.parse(capture.lastUpdateUtc);
    }
    readonly property bool fresh: capture.valid && capture.fresh === true && backend.workerState === Core.ConnectionState.Ready && Number.isFinite(captureAgeMs) && captureAgeMs < 5000
    readonly property bool activeCapture: !!operationId && (!capture.valid || !capture.state ? !capture.lastError : capture.state === Core.RecordingState.Starting || capture.state === Core.RecordingState.Recording || capture.state === Core.RecordingState.PersistenceError)
    readonly property string observer: "location-" + Date.now() + "-" + Math.random()
    property string observedId: ""
    readonly property bool localGenerator: !!generator && !backend.remote
    readonly property bool internalNoise: localGenerator && generator.enabled && generator.type === 0
    readonly property real signalAboveBackground: liveLevel.cDb !== undefined && backgroundLevel ? liveLevel.cDb - backgroundLevel.cDb : NaN
    readonly property int step: editor.hasTarget ? 2 : editor.hasMeasurementCapture ? 1 : 0
    readonly property real progress: capture.valid && capture.points && capture.points.length ? Number(capture.points[0].committedFrames) / Number(capture.points[0].sampleRate) / 20 : 0
    // The corrections the measured transfer gives each weighting curve; the captures were already
    // checked for a steady noise level, so a target here is usable.
    readonly property locationTransferPreview transfer: editor.backend.locationTransferPreview(editor.measurementCapture, editor.target)

    signal contextWarning(string warning)

    function openFor(nextPoint: Core.measurementPoint): void {
        if (busy)
            return;
        point = nextPoint;
        editor.measurementCapture = editor.emptyCapture;
        editor.target = editor.emptyCapture;
        operationId = "";
        inspected = false;
        error = "";
        backgroundLevel = null;
        liveLevel = {};
        targetName.text = "";
        unchanged.checked = false;
        returned.checked = false;
        open();
    }

    function runCommand(operation: string, args: var): void {
        action = operation;
        pendingRequestId = backend.call(operation, args);
    }

    function start(): void {
        error = "";
        inspected = false;
        const args = {
            measurementPointId: point.id,
            position: editor.hasMeasurementCapture ? "target" : "measurement",
            locationName: editor.hasMeasurementCapture ? targetName.text : point.snapshot.name,
            durationSeconds: 20,
            signalSettings: {
                kind: internalNoise ? "internal-pink-noise" : "external-pink-noise",
                unchangedConfirmed: true
            },
            baselineId: editor.measurementCapture.captureId
        };
        if (backend.remote) {
            action = "captureLocation";
            pendingRequestId = backend.captureLocation(args.measurementPointId, args.position, args.locationName, args.durationSeconds, args.signalSettings, args.baselineId);
            return;
        }
        const request = backend.prepareLocationCheck(args.measurementPointId, args.position, args.locationName, args.durationSeconds, args.signalSettings, args.baselineId);
        const measurementId = request.measurementId;
        if (measurementId && backend.startRecordingRequest(request))
            operationId = measurementId;
        else
            takeError(backend.lastError);
    }

    // The sheet is the only place that shows its errors, so the shared workspace error is consumed here.
    function takeError(fallback: string): void {
        error = workspaceBackend.lastError || fallback;
        workspaceBackend.clearError();
    }

    function setGenerator(on: bool): void {
        if (!localGenerator || on === internalNoise)
            return;
        if (on) {
            if (!backgroundLevel && liveLevel.cDb !== undefined)
                backgroundLevel = liveLevel;
            generator.type = 0;
            generatorStarted = true;
        }
        generator.enabled = on;
    }

    function stopStartedGenerator(): void {
        if (generatorStarted && generator)
            generator.enabled = false;
        generatorStarted = false;
    }

    function resetContext(): void {
        const mayBeRunning = editor.operationId !== "" && !editor.inspected;
        editor.stopStartedGenerator();
        editor.pendingRequestId = "";
        editor.operationId = "";
        editor.observedId = "";
        editor.measurementCapture = editor.emptyCapture;
        editor.target = editor.emptyCapture;
        editor.close();
        if (mayBeRunning)
            editor.contextWarning(qsTr("The location check may still be running on the original host. Review it before starting another."));
    }

    function sourceLevel(): var {
        if (backend.remote || !point.id)
            return null;
        const shared = Sources.getById(point.snapshot.sourceId);
        return levelFromSource(shared ? shared.data : null);
    }

    function levelFromSource(source: var): var {
        if (!source || typeof source.liveObservation !== "function")
            return null;
        const live = source.liveObservation();
        return live.available ? {
            aDb: live.slowADb,
            cDb: live.slowCDb
        } : null;
    }

    function refreshLevel(): void {
        const live = capture.valid && capture.points && capture.points.length ? {
            aDb: capture.points[0].slowADb,
            cDb: capture.points[0].slowCDb
        } : sourceLevel();
        liveLevel = live && typeof live.aDb === "number" && typeof live.cDb === "number" ? live : {};
    }

    function backToStart(): void {
        editor.measurementCapture = editor.emptyCapture;
        editor.target = editor.emptyCapture;
        operationId = "";
        inspected = false;
        error = "";
        unchanged.checked = false;
    }

    function measureTargetAgain(): void {
        editor.target = editor.emptyCapture;
        operationId = "";
        inspected = false;
        error = "";
        returned.checked = false;
    }

    function inspect(): void {
        if (backend.remote) {
            runCommand("inspectLocation", {
                measurementPointId: point.id,
                captureId: operationId
            });
            return;
        }
        acceptResult(workspaceBackend.inspectLocationCheck(point.id, operationId));
    }

    function acceptResult(result: locationCheckCapture): void {
        if (!result.captureId) {
            takeError(qsTr("The comparison capture could not be verified."));
            operationId = "";
            return;
        }
        error = "";
        if (result.monitoring)
            editor.measurementCapture = result;
        else
            editor.target = result;
        operationId = "";
        unchanged.checked = false;
    }

    function finish(success: bool): void {
        if (!success) {
            takeError(qsTr("The measured correction could not be applied."));
            return;
        }
        stopStartedGenerator();
        close();
    }

    function sync() {
        const id = visible && capture.valid && capture.state ? operationId : "";
        if (observedId && observedId !== id) {
            backend.releaseRecording(observedId, observer);
            observedId = "";
        }
        if (id && !observedId) {
            observedId = id;
            backend.observeRecording(id, observer);
        }
        if (visible && fresh && capture.state === Core.RecordingState.Stopped && !inspected) {
            inspected = true;
            inspect();
        }
    }

    function correctionText(value: real): string {
        return transfer.available ? Formatter.signedNumber(value, 2) : "\u2014";
    }

    function levels(capture: locationCheckCapture): string {
        return qsTr("A %1 dB · C %2 dB").arg(Formatter.number(capture.leqADb, 1), Formatter.number(capture.leqCDb, 1));
    }

    objectName: "guidedLocationCorrection"
    scrollObjectName: "locationCheckScroll"
    busy: activeCapture || !!pendingRequestId
    title: qsTr("Location correction")
    subtitle: point.id ? qsTr("%1 · from the monitoring location to where the audience listens").arg(point.snapshot.name) : ""

    actions: [
        Design.Button {
            text: qsTr("Close")
            enabled: !editor.busy

            onClicked: editor.close()
        },
        Design.Button {
            objectName: "locationBackToStart"
            text: qsTr("Back")
            visible: editor.hasMeasurementCapture && editor.targetStepIdle
            enabled: !editor.busy
            Accessible.name: qsTr("Back to the monitoring location")

            onClicked: editor.backToStart()
        },
        Design.Button {
            objectName: "locationMeasureTargetAgain"
            text: qsTr("Measure Target Again")
            visible: editor.hasTarget
            enabled: !editor.busy

            onClicked: editor.measureTargetAgain()
        },
        Design.Button {
            objectName: "startLocationCheck"
            highlighted: true
            visible: editor.targetStepIdle
            text: editor.error ? qsTr("Measure Again") : editor.hasMeasurementCapture ? qsTr("Measure Target") : qsTr("Measure")
            enabled: editor.backend.workerState === Core.ConnectionState.Ready && !editor.busy && unchanged.checked && editor.guidedAvailable && (!editor.hasMeasurementCapture || !!targetName.text.trim())

            onClicked: editor.start()
        },
        Design.Button {
            objectName: "stopLocationCheck"
            text: qsTr("Stop")
            visible: editor.activeCapture
            enabled: editor.fresh && !editor.pendingRequestId && editor.remoteRecordingCommand.busy !== true

            onClicked: editor.runCommand("stopRecording", {
                measurementId: editor.operationId,
                confirmed: true
            })
        },
        Design.Button {
            objectName: "applyMeasuredLocation"
            text: qsTr("Apply Correction")
            highlighted: true
            visible: editor.hasTarget
            enabled: !editor.busy && editor.hasTarget && returned.checked

            onClicked: {
                if (editor.backend.remote) {
                    editor.runCommand("applyLocation", {
                        measurementPointId: editor.point.id,
                        baselineId: editor.measurementCapture.captureId,
                        targetId: editor.target.captureId,
                        confirmed: true
                    });
                    return;
                }
                editor.finish(editor.backend.applyCapturedLocation(editor.point.id, editor.measurementCapture.captureId, editor.target.captureId, true));
            }
        }
    ]

    onCaptureChanged: Qt.callLater(sync)
    onBackendChanged: Qt.callLater(sync)
    onVisibleChanged: Qt.callLater(sync)
    Component.onDestruction: if (observedId)
        backend.releaseRecording(observedId, observer)
    onClosed: stopStartedGenerator()

    Timer {
        interval: 500
        repeat: true
        running: editor.visible

        onTriggered: {
            editor.nowMs = Date.now();
            editor.refreshLevel();
            editor.sync();
        }
    }

    Connections {
        function onRemoteHostChanged(): void {
            editor.resetContext();
        }

        function onLocalWorkerChanged(): void {
            editor.observedId = "";
            Qt.callLater(editor.sync);
        }

        function onCommandFinished(requestId: string, operation: string, state: string, error: string, result: var): void {
            if (requestId !== editor.pendingRequestId)
                return;
            editor.pendingRequestId = "";
            if (StateHelpers.command(state) === Core.CommandState.Pending && editor.action === "captureLocation") {
                editor.operationId = (result || {}).captureId || "";
            } else if (StateHelpers.command(state) === Core.CommandState.Pending && editor.action === "stopRecording") {
                editor.error = "";
            } else if (StateHelpers.command(state) !== Core.CommandState.Completed) {
                editor.error = error || qsTr("Capture state is unknown; verify before retrying.");
            } else if (editor.action === "inspectLocation") {
                editor.acceptResult(editor.backend.locationCaptureFromReply(result));
            } else if (editor.action === "applyLocation") {
                editor.finish(!!result && !!result.id);
            }
        }

        target: editor.backend
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 6
        Accessible.role: Accessible.StaticText
        Accessible.name: qsTr("Step %1 of 3").arg(editor.step + 1)

        Repeater {
            model: [qsTr("Monitoring location"), qsTr("Target location"), qsTr("Apply")]

            delegate: RowLayout {
                id: stepItem

                required property string modelData
                required property int index
                readonly property bool done: stepItem.index < editor.step
                readonly property bool current: stepItem.index === editor.step

                Layout.fillWidth: true
                spacing: 6

                Rectangle {
                    implicitWidth: 22
                    implicitHeight: 22
                    radius: width / 2
                    color: stepItem.current || stepItem.done ? Design.Theme.accent : "transparent"
                    border.color: stepItem.current || stepItem.done ? Design.Theme.accent : Design.Theme.border

                    Design.Label {
                        anchors.centerIn: parent
                        text: stepItem.done ? "\u2713" : String(stepItem.index + 1)
                        font.pointSize: Design.Theme.fontSizeBody
                        font.weight: Font.DemiBold
                        color: stepItem.current || stepItem.done ? Design.Theme.onAccent : Design.Theme.secondary
                    }
                }

                Design.Label {
                    Layout.fillWidth: true
                    text: stepItem.modelData
                    elide: Text.ElideRight
                    font.weight: stepItem.current ? Font.DemiBold : Font.Normal
                    color: stepItem.current ? Design.Theme.foreground : Design.Theme.secondary
                }
            }
        }
    }

    Design.Card {
        visible: editor.backend.remote === false && editor.backend.workerState !== Core.ConnectionState.Ready

        Design.SettingRow {
            label: qsTr("Audio engine not connected")
            value: qsTr("Connect it to compare both locations.")

            Design.Button {
                text: qsTr("Connect")

                onClicked: editor.backend.connectWorker()
            }
        }
    }

    Design.Card {
        objectName: "locationMonitoringResult"
        visible: editor.hasMeasurementCapture

        Design.SettingRow {
            label: qsTr("Monitoring location · %1").arg(editor.point.snapshot.name)
            valueObjectName: "locationMonitoringLevels"
            value: editor.hasMeasurementCapture ? editor.levels(editor.measurementCapture) : ""
        }

        Design.Divider {
            visible: editor.hasTarget
        }

        Design.SettingRow {
            visible: editor.hasTarget
            label: qsTr("Target location · %1").arg(editor.target.locationName)
            value: editor.hasTarget ? editor.levels(editor.target) : ""
        }
    }

    Design.Label {
        Layout.fillWidth: true
        visible: editor.targetStepIdle
        wrapMode: Text.WordWrap
        text: editor.hasMeasurementCapture ? qsTr("Move the microphone to the target location. Keep the test signal and all gains unchanged.") : qsTr("Place the microphone at its monitoring location and play broadband pink noise through the system, clearly above the background noise.")
    }

    Design.Card {
        visible: editor.targetStepIdle && editor.hasMeasurementCapture

        Design.SettingRow {
            label: qsTr("Target location")

            Design.TextField {
                id: targetName

                objectName: "locationCorrectionTarget"
                implicitWidth: 220
                enabled: !editor.busy
                placeholderText: qsTr("e.g. Front of audience")
                Accessible.name: qsTr("Target location name")
            }
        }
    }

    Design.SectionHeader {
        visible: editor.localGenerator && !editor.hasTarget
        text: qsTr("Test signal")
    }

    Design.Card {
        objectName: "locationGenerator"
        visible: editor.localGenerator && !editor.hasTarget

        Design.SettingRow {
            label: qsTr("Pink noise from this computer")
            value: editor.hasMeasurementCapture ? qsTr("Locked until the comparison is complete.") : ""

            Design.Switch {
                objectName: "locationUseGenerator"
                checked: editor.internalNoise
                enabled: !editor.hasMeasurementCapture && !editor.busy
                Accessible.name: qsTr("Play pink noise from this computer")

                onToggled: {
                    editor.setGenerator(checked);
                    checked = Qt.binding(function (): bool {
                        return editor.internalNoise;
                    });
                }
            }
        }

        Design.Divider {
        }

        Design.SettingRow {
            label: qsTr("Level")

            Design.SpinBox {
                objectName: "locationGeneratorLevel"
                implicitWidth: 140
                from: -60
                to: 0
                editable: true
                value: editor.localGenerator ? Math.round(editor.generator.gain) : -20
                enabled: !editor.hasMeasurementCapture && !editor.busy
                textFromValue: function (value: int, locale: var): string {
                    return qsTr("%1 dBFS").arg(value);
                }
                valueFromText: function (text: string, locale: var): int {
                    return parseInt(text.replace("\u2212", "-"));
                }
                Accessible.name: qsTr("Test noise level in decibels relative to full scale")

                onValueModified: editor.generator.gain = value
            }
        }

        Design.Disclosure {
            id: generatorDetails

            objectName: "locationGeneratorDetails"
            Layout.bottomMargin: 6
            text: qsTr("Output and channels")
        }

        Loader {
            Layout.fillWidth: true
            active: editor.localGenerator && generatorDetails.checked
            visible: active
            enabled: !editor.hasMeasurementCapture && !editor.busy

            sourceComponent: GeneratorOutput {
                generator: editor.generator
            }
        }
    }

    Design.Card {
        objectName: "locationLiveLevel"
        visible: editor.hasTarget === false && (editor.liveLevel.cDb !== undefined || editor.activeCapture)
        // The readouts are taller than a setting row, so the card needs more
        // room above and below than the default padding gives them.
        verticalPadding: Design.Theme.spacingLarge
        Accessible.role: Accessible.StaticText
        Accessible.name: liveReadout.label + " " + liveReadout.value + " " + liveReadout.unit + ". " + noiseReadout.label + " " + noiseReadout.value

        GridLayout {
            Layout.fillWidth: true
            columns: parent.width > Design.Breakpoints.locationCapture ? 2 : 1
            columnSpacing: 16
            rowSpacing: 10

            Design.Readout {
                id: liveReadout

                Layout.fillWidth: true
                label: qsTr("Level now")
                value: editor.liveLevel.cDb !== undefined ? Formatter.number(editor.liveLevel.cDb, 1) : "\u2014"
                unit: qsTr("dB(C)")
                caption: editor.liveLevel.aDb !== undefined ? qsTr("%1 dB(A)").arg(Formatter.number(editor.liveLevel.aDb, 1)) : ""
                valueSize: Design.Theme.fontSizeReadout
            }

            Design.Readout {
                id: noiseReadout

                objectName: "locationSignalToNoise"
                Layout.fillWidth: true
                label: qsTr("Above background")
                value: Number.isFinite(editor.signalAboveBackground) ? Formatter.signedNumber(editor.signalAboveBackground, 1) : "\u2014"
                unit: Number.isFinite(editor.signalAboveBackground) ? qsTr("dB") : ""
                valueSize: Design.Theme.fontSizeReadout
                valueColor: Number.isFinite(editor.signalAboveBackground) && editor.signalAboveBackground < 10 ? Design.Theme.warning : Design.Theme.foreground
                caption: !editor.backgroundLevel ? qsTr("Measure the background with the test noise off.") : editor.signalAboveBackground < 10 ? qsTr("Too close to the background. Raise the test noise.") : editor.hasMeasurementCapture ? qsTr("Background %1 dB(C), measured at the monitoring location").arg(Formatter.number(editor.backgroundLevel.cDb, 1)) : qsTr("Background %1 dB(C)").arg(Formatter.number(editor.backgroundLevel.cDb, 1))
            }
        }

        Design.Button {
            objectName: "locationMeasureBackground"
            visible: editor.hasMeasurementCapture === false && editor.activeCapture === false && editor.internalNoise === false && editor.liveLevel.cDb !== undefined
            text: qsTr("Use as Background")
            Accessible.name: qsTr("Use the current level as background noise")

            onClicked: editor.backgroundLevel = editor.liveLevel
        }
    }

    Design.CheckBox {
        id: unchanged

        objectName: "locationSignalUnchanged"
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        visible: editor.targetStepIdle
        text: editor.hasMeasurementCapture ? qsTr("Same test signal, system and input gains unchanged") : qsTr("Test noise is running clearly above the background noise")

        contentItem: Design.Label {
            text: unchanged.text
            wrapMode: Text.WordWrap
            leftPadding: unchanged.indicator.width + unchanged.spacing
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        visible: editor.activeCapture
        spacing: 10

        Design.Label {
            Layout.fillWidth: true
            text: editor.hasMeasurementCapture ? qsTr("Measuring the target location") : qsTr("Measuring the monitoring location")
            font.weight: Font.DemiBold
            wrapMode: Text.WordWrap
        }

        Design.ProgressBar {
            Layout.fillWidth: true
            indeterminate: !editor.capture.valid || !editor.capture.points || !editor.capture.points.length
            value: editor.progress
        }

        Design.Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Design.Theme.secondary
            text: editor.remoteRecordingCommand.busy === true ? editor.remoteRecordingCommand.message : editor.fresh ? qsTr("%1 of 20 s · keep the signal steady").arg(Formatter.number(Math.min(20, editor.progress * 20), 0)) : qsTr("Waiting for the recording engine to confirm…")
        }
    }

    Design.Card {
        id: offsets

        readonly property string text: editor.hasTarget ? qsTr("Third-octave transfer · Monitoring location → %1").arg(editor.target.locationName) : ""

        objectName: "measuredLocationOffsets"
        visible: editor.hasTarget
        verticalPadding: 14
        spacing: 10
        Accessible.role: Accessible.StaticText
        Accessible.name: text

        GridLayout {
            Layout.fillWidth: true
            columns: offsets.width > Design.Breakpoints.locationOffsets ? 2 : 1
            columnSpacing: 16
            rowSpacing: 10

            Design.Readout {
                Layout.fillWidth: true
                label: qsTr("A-weighted correction")
                value: editor.correctionText(editor.transfer.correctionA)
                unit: qsTr("dB")
            }

            Design.Readout {
                Layout.fillWidth: true
                label: qsTr("C-weighted correction")
                value: editor.correctionText(editor.transfer.correctionC)
                unit: qsTr("dB")
            }

            Design.Readout {
                Layout.fillWidth: true
                label: qsTr("Z-weighted correction")
                value: editor.correctionText(editor.transfer.correctionZ)
                unit: qsTr("dB")
            }

            Design.Readout {
                Layout.fillWidth: true
                label: qsTr("Random error per band")
                value: editor.transfer.available && editor.transfer.randomErrorDb > 0 ? "\u00b1" + Formatter.number(editor.transfer.randomErrorDb, 2) : "\u2014"
                unit: qsTr("dB")
            }

            Design.Readout {
                Layout.fillWidth: true
                label: qsTr("Bands measured")
                value: editor.transfer.available ? String(editor.transfer.bandCount) : "\u2014"
                unit: qsTr("1/3 oct")
            }
        }

        Design.Label {
            Layout.fillWidth: true
            text: editor.hasTarget ? qsTr("Monitoring location → %1. The test noise stayed steady in both captures.").arg(editor.target.locationName) : ""
            color: Design.Theme.secondary
            wrapMode: Text.WordWrap
        }
    }

    Design.CheckBox {
        id: returned

        objectName: "microphoneReturnedToMonitoringLocation"
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        visible: editor.hasTarget
        text: qsTr("The microphone is back at its monitoring location")

        contentItem: Design.Label {
            text: returned.text
            wrapMode: Text.WordWrap
            leftPadding: returned.indicator.width + returned.spacing
        }
    }

    Design.Label {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        color: Design.Theme.secondary
        visible: editor.hasTarget
        text: editor.internalNoise ? qsTr("The correction is added to this measurement and the test noise stops. The calibration check stays valid.") : qsTr("The correction is added to this measurement. The calibration check stays valid. Stop the test noise before recording.")
    }

    Design.Label {
        objectName: "locationCorrectionError"
        Layout.fillWidth: true
        visible: text.length > 0
        wrapMode: Text.WordWrap
        color: Design.Theme.danger
        Accessible.role: Accessible.AlertMessage
        text: editor.error || (editor.capture.valid ? editor.capture.lastError || editor.capture.error || "" : "")
    }

    Design.Label {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        color: Design.Theme.secondary
        visible: !editor.guidedAvailable
        text: qsTr("Update the measurement host to use the guided location comparison.")
    }
}
