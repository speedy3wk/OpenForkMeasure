pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import OpenForkMeasure.Design as Design
import OpenForkMeasure

InlineEditor {
    id: editor
    objectName: "guidedLocationCorrection"
    property var point: null
    property var worker: null
    property var workspaceBackend: null
    property var remoteHost: null
    property string operationId: ""
    property string remoteCommandId: ""
    property string action: ""
    property string error: ""
    property var measurementCapture: null
    property var target: null
    property bool inspected: false
    property double nowMs: Date.now()
    property var liveLevel: ({})
    property var backgroundLevel: null
    property bool generatorStarted: false
    readonly property var generator: GeneratorModel
    readonly property bool guidedAvailable: !remoteHost || remoteHost.workspaceSnapshot.guidedCaptureWorkflows === true
    readonly property var capture: worker && operationId ? worker.recordings[operationId] || null : null
    readonly property var remoteRecordingCommand: remoteHost && operationId ?
        (remoteHost.recordingCommands || {})[operationId] || ({}) : ({})
    readonly property real captureAgeMs: {
        if (!capture)
            return NaN;
        if (remoteHost) {
            const age = remoteHost.recordingStatusAgeMs(operationId);
            return nowMs > 0 && age >= 0 ? age : NaN;
        }
        return nowMs - Date.parse(capture.lastUpdateUtc);
    }
    readonly property bool fresh: capture && capture.fresh === true &&
        worker.connectionState === "ready" && Number.isFinite(captureAgeMs) && captureAgeMs < 5000
    readonly property bool activeCapture: !!operationId && (!capture || !capture.state ?
        !(capture && capture.lastError) : ["starting", "recording", "persistence-error"].includes(capture.state))
    readonly property string observer: "location-" + Date.now() + "-" + Math.random()
    property string observedId: ""
    property var observedWorker: null
    busy: activeCapture || !!remoteCommandId
    readonly property bool localGenerator: !!generator && !remoteHost
    readonly property bool internalNoise: localGenerator && generator.enabled && generator.type === 0
    readonly property real signalAboveBackground: liveLevel.cDb !== undefined && backgroundLevel ?
        liveLevel.cDb - backgroundLevel.cDb : NaN

    function openFor(nextPoint: var): void {
        if (busy)
            return;
        point = nextPoint;
        measurementCapture = null;
        target = null;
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
    function remoteCommand(operation: string, args: var): void {
        action = operation;
        remoteCommandId = remoteHost.workspaceCommand(operation, args);
        if (!remoteCommandId)
            error = qsTr("Remote control is unavailable.");
    }
    function start(): void {
        error = "";
        inspected = false;
        const args = {pointId: point.id, position: measurementCapture ? "target" : "measurement",
            locationName: measurementCapture ? targetName.text : point.snapshot.name,
            durationSeconds: 20, signalSettings: {kind: internalNoise ? "internal-pink-noise" : "external-pink-noise", unchangedConfirmed: true},
            baselineId: measurementCapture ? measurementCapture.captureId : ""};
        if (remoteHost) {
            remoteCommand("captureLocation", args);
            return;
        }
        const request = workspaceBackend.prepareLocationCheck(args.pointId, args.position, args.locationName,
            args.durationSeconds, args.signalSettings, args.baselineId);
        if (request.sessionId && worker.startRecording(request))
            operationId = request.sessionId;
        else
            takeError(worker.lastError);
    }
    // The sheet is the only place that shows its errors, so the shared workspace error is consumed here.
    function takeError(fallback: string): string {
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
        if (generatorStarted && localGenerator)
            generator.enabled = false;
        generatorStarted = false;
    }
    function sourceLevel(): real {
        if (remoteHost || !point)
            return null;
        const shared = Sources.getByUUid(point.snapshot.sourceId);
        return levelFromSource(shared ? shared.data : null);
    }
    function levelFromSource(source: var): var {
        if (!source || typeof source.liveMeasurement !== "function")
            return null;
        const live = source.liveMeasurement();
        return live.available ? {aDb: live.slowADb, cDb: live.slowCDb} : null;
    }
    function refreshLevel(): void {
        const live = capture && capture.points && capture.points.length ?
            {aDb: capture.points[0].slowADb, cDb: capture.points[0].slowCDb} : sourceLevel();
        liveLevel = live && typeof live.aDb === "number" && typeof live.cDb === "number" ? live : {};
    }
    function backToStart() {
        measurementCapture = null;
        target = null;
        operationId = "";
        inspected = false;
        error = "";
        unchanged.checked = false;
    }
    function measureTargetAgain() {
        target = null;
        operationId = "";
        inspected = false;
        error = "";
        returned.checked = false;
    }
    function inspect() {
        if (remoteHost) {
            remoteCommand("inspectLocation", {pointId: point.id, captureId: operationId});
            return;
        }
        acceptResult(workspaceBackend.inspectLocationCheck(point.id, operationId));
    }
    function acceptResult(result: var): void {
        if (!result.captureId) {
            takeError(qsTr("The comparison capture could not be verified."));
            operationId = "";
            return;
        }
        error = "";
        if (result.position === "measurement")
            measurementCapture = result;
        else
            target = result;
        operationId = "";
        unchanged.checked = false;
    }
    function finish(session: var): void {
        if (!session.id) {
            takeError(qsTr("The measured correction could not be applied."));
            return;
        }
        stopStartedGenerator();
        close();
    }
    function sync() {
        const id = visible && capture && capture.state ? operationId : "";
        if (observedWorker && (observedWorker !== worker || observedId !== id)) {
            observedWorker.releaseRecording(observedId, observer);
            observedWorker = null;
            observedId = "";
        }
        if (worker && id && !observedId) {
            observedWorker = worker;
            observedId = id;
            worker.observeRecording(id, observer);
        }
        if (visible && fresh && capture.state === "stopped" && !inspected) {
            inspected = true;
            inspect();
        }
    }
    onCaptureChanged: Qt.callLater(sync)
    onWorkerChanged: Qt.callLater(sync)
    onVisibleChanged: Qt.callLater(sync)
    Component.onDestruction: if (observedWorker) observedWorker.releaseRecording(observedId, observer)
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
        target: editor.remoteHost
        function onWorkspaceCommandFinished(id: string, response: var): void {
            if (id !== editor.remoteCommandId)
                return;
            editor.remoteCommandId = "";
            if (response.state === "pending" && editor.action === "captureLocation") {
                editor.operationId = (response.result || {}).captureId || "";
            } else if (response.state === "pending" && editor.action === "stopRecording") {
                editor.error = "";
            } else if (response.state !== "completed") {
                editor.error = response.error || qsTr("Capture state is unknown; verify before retrying.");
            } else if (editor.action === "inspectLocation") {
                editor.acceptResult(response.result);
            } else if (editor.action === "applyLocation") {
                editor.finish(response.result);
            }
        }
    }
    readonly property int step: target ? 2 : measurementCapture ? 1 : 0
    readonly property real progress: capture && capture.points && capture.points.length ?
        Number(capture.points[0].committedFrames) / Number(capture.points[0].sampleRate) / 20 : 0
    function signedDb(value: real): string {
        return (value >= 0 ? "+" : "\u2212") + Math.abs(value).toFixed(2);
    }
    function levels(capture: var): string {
        return qsTr("A %1 dB · C %2 dB").arg(Number(capture.leqADb).toFixed(1)).arg(Number(capture.leqCDb).toFixed(1));
    }
    title: qsTr("Location correction")
    subtitle: point ? qsTr("%1 · from the monitoring location to where the audience listens").arg(point.snapshot.name) : ""

    RowLayout {
        Layout.fillWidth: true
        spacing: 6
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
                        font.pixelSize: Design.Theme.fontSizeBody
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
        Accessible.role: Accessible.StaticText
        Accessible.name: qsTr("Step %1 of 3").arg(editor.step + 1)
    }

    Design.Card {
        visible: !editor.remoteHost && !!editor.worker && editor.worker.connectionState !== "ready"
        Design.SettingRow {
            label: qsTr("Recording engine not connected")
            value: qsTr("Connect it to compare both locations.")
            Design.Button { text: qsTr("Connect"); onClicked: editor.worker.connectToWorker(true) }
        }
    }
    Design.Card {
        objectName: "locationMonitoringResult"
        visible: !!editor.measurementCapture
        Design.SettingRow {
            label: qsTr("Monitoring location · %1").arg(editor.point ? editor.point.snapshot.name : "")
            valueObjectName: "locationMonitoringLevels"
            value: editor.measurementCapture ? editor.levels(editor.measurementCapture) : ""
        }
        Design.Divider { visible: !!editor.target }
        Design.SettingRow {
            visible: !!editor.target
            label: qsTr("Target location · %1").arg(editor.target ? editor.target.locationName : "")
            value: editor.target ? editor.levels(editor.target) : ""
        }
    }
    Design.Label {
        Layout.fillWidth: true
        visible: !editor.target && !editor.activeCapture
        wrapMode: Text.WordWrap
        text: editor.measurementCapture ?
            qsTr("Move the microphone to the target location. Keep the test signal and all gains unchanged.") :
            qsTr("Place the microphone at its monitoring location and play broadband pink noise through the system, clearly above the background noise.")
    }
    Design.Card {
        visible: !editor.target && !editor.activeCapture && !!editor.measurementCapture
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
        visible: editor.localGenerator && !editor.target
        text: qsTr("Test signal")
    }
    Design.Card {
        objectName: "locationGenerator"
        visible: editor.localGenerator && !editor.target
        Design.SettingRow {
            label: qsTr("Pink noise from this computer")
            value: editor.measurementCapture ? qsTr("Locked until the comparison is complete.") : ""
            Design.Switch {
                objectName: "locationUseGenerator"
                checked: editor.internalNoise
                enabled: !editor.measurementCapture && !editor.busy
                Accessible.name: qsTr("Play pink noise from this computer")
                onToggled: {
                    editor.setGenerator(checked);
                    checked = Qt.binding(function(): bool { return editor.internalNoise; });
                }
            }
        }
        Design.Divider {}
        Design.SettingRow {
            label: qsTr("Level")
            Design.SpinBox {
                objectName: "locationGeneratorLevel"
                implicitWidth: 140
                from: -60
                to: 0
                editable: true
                value: editor.localGenerator ? Math.round(editor.generator.gain) : -20
                enabled: !editor.measurementCapture && !editor.busy
                textFromValue: function(value: int): string { return qsTr("%1 dBFS").arg(value); }
                valueFromText: function(text: string): int { return parseInt(text.replace("\u2212", "-")); }
                Accessible.name: qsTr("Test noise level in decibels relative to full scale")
                onValueModified: editor.generator.gain = value
            }
        }
        Design.Disclosure {
            id: generatorDetails
            Layout.bottomMargin: 6
            text: qsTr("Output and channels")
        }
        Loader {
            Layout.fillWidth: true
            active: editor.localGenerator && generatorDetails.checked
            visible: active
            enabled: !editor.measurementCapture && !editor.busy
            sourceComponent: GeneratorOutput {
                generator: editor.generator
            }
        }
    }
    Design.Card {
        objectName: "locationLiveLevel"
        visible: !editor.target && (editor.liveLevel.cDb !== undefined || editor.activeCapture)
        Accessible.role: Accessible.StaticText
        Accessible.name: liveReadout.label + " " + liveReadout.value + " " + liveReadout.unit + ". " + noiseReadout.label + " " + noiseReadout.value
        GridLayout {
            Layout.fillWidth: true
            columns: parent.width > 380 ? 2 : 1
            columnSpacing: 16
            rowSpacing: 10
            Design.Readout {
                id: liveReadout
                Layout.fillWidth: true
                label: qsTr("Level now")
                value: editor.liveLevel.cDb !== undefined ? editor.liveLevel.cDb.toFixed(1) : "\u2014"
                unit: qsTr("dB(C)")
                caption: editor.liveLevel.aDb !== undefined ? qsTr("%1 dB(A)").arg(editor.liveLevel.aDb.toFixed(1)) : ""
                valueSize: 28
            }
            Design.Readout {
                id: noiseReadout
                objectName: "locationSignalToNoise"
                Layout.fillWidth: true
                label: qsTr("Above background")
                value: Number.isFinite(editor.signalAboveBackground) ? (editor.signalAboveBackground >= 0 ? "+" : "\u2212") + Math.abs(editor.signalAboveBackground).toFixed(1) : "\u2014"
                unit: Number.isFinite(editor.signalAboveBackground) ? qsTr("dB") : ""
                valueSize: 28
                valueColor: Number.isFinite(editor.signalAboveBackground) && editor.signalAboveBackground < 10 ?
                    Design.Theme.warning : Design.Theme.foreground
                caption: !editor.backgroundLevel ? qsTr("Measure the background with the test noise off.") :
                    editor.signalAboveBackground < 10 ? qsTr("Too close to the background. Raise the test noise.") :
                    editor.measurementCapture ? qsTr("Background %1 dB(C), measured at the monitoring location").arg(editor.backgroundLevel.cDb.toFixed(1)) :
                    qsTr("Background %1 dB(C)").arg(editor.backgroundLevel.cDb.toFixed(1))
            }
        }
        Design.Button {
            objectName: "locationMeasureBackground"
            visible: !editor.measurementCapture && !editor.activeCapture && !editor.internalNoise && editor.liveLevel.cDb !== undefined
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
        visible: !editor.target && !editor.activeCapture
        text: editor.measurementCapture ? qsTr("Same test signal, system and input gains unchanged") :
            qsTr("Test noise is running clearly above the background noise")
        contentItem: Design.Label { text: unchanged.text; wrapMode: Text.WordWrap; leftPadding: unchanged.indicator.width + unchanged.spacing }
    }

    ColumnLayout {
        Layout.fillWidth: true
        visible: editor.activeCapture
        spacing: 10
        Design.Label {
            Layout.fillWidth: true
            text: editor.measurementCapture ? qsTr("Measuring the target location") : qsTr("Measuring the monitoring location")
            font.weight: Font.DemiBold
            wrapMode: Text.WordWrap
        }
        ProgressBar {
            Layout.fillWidth: true
            indeterminate: !editor.capture || !editor.capture.points || !editor.capture.points.length
            value: editor.progress
        }
        Design.Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Design.Theme.secondary
            text: editor.remoteRecordingCommand.busy === true ? editor.remoteRecordingCommand.message :
                editor.fresh ? qsTr("%1 of 20 s · keep the signal steady").arg(Math.min(20, editor.progress * 20).toFixed(0)) :
                qsTr("Waiting for the recording engine to confirm…")
        }
    }

    Design.Card {
        id: offsets
        objectName: "measuredLocationOffsets"
        readonly property string text: editor.target ? qsTr("A: %1 dB · C: %2 dB · Monitoring location → %3")
            .arg((editor.target.leqADb - editor.measurementCapture.leqADb).toFixed(2))
            .arg((editor.target.leqCDb - editor.measurementCapture.leqCDb).toFixed(2)).arg(editor.target.locationName) : ""
        visible: !!editor.target
        verticalPadding: 14
        spacing: 10
        Accessible.role: Accessible.StaticText
        Accessible.name: text
        GridLayout {
            Layout.fillWidth: true
            columns: offsets.width > 360 ? 2 : 1
            columnSpacing: 16
            rowSpacing: 10
            Design.Readout {
                Layout.fillWidth: true
                label: qsTr("A-weighted correction")
                value: editor.target ? editor.signedDb(editor.target.leqADb - editor.measurementCapture.leqADb) : "\u2014"
                unit: qsTr("dB")
            }
            Design.Readout {
                Layout.fillWidth: true
                label: qsTr("C-weighted correction")
                value: editor.target ? editor.signedDb(editor.target.leqCDb - editor.measurementCapture.leqCDb) : "\u2014"
                unit: qsTr("dB")
            }
        }
        Design.Label {
            Layout.fillWidth: true
            text: editor.target ? qsTr("Monitoring location → %1").arg(editor.target.locationName) : ""
            color: Design.Theme.secondary
            wrapMode: Text.WordWrap
        }
    }
    Design.CheckBox {
        id: returned
        objectName: "microphoneReturnedToMonitoringLocation"
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        visible: !!editor.target
        text: qsTr("The microphone is back at its monitoring location")
        contentItem: Design.Label { text: returned.text; wrapMode: Text.WordWrap; leftPadding: returned.indicator.width + returned.spacing }
    }
    Design.Label {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        color: Design.Theme.secondary
        visible: !!editor.target
        text: editor.internalNoise ?
            qsTr("The correction is added to this measurement and the test noise stops. The calibration check stays valid.") :
            qsTr("The correction is added to this measurement. The calibration check stays valid. Stop the test noise before recording.")
    }
    Design.Label {
        objectName: "locationCorrectionError"
        Layout.fillWidth: true
        visible: text.length > 0
        wrapMode: Text.WordWrap
        color: Design.Theme.danger
        Accessible.role: Accessible.AlertMessage
        text: editor.error || (editor.capture ? editor.capture.lastError || editor.capture.error || "" : "")
    }
    Design.Label {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        color: Design.Theme.secondary
        visible: !editor.guidedAvailable
        text: qsTr("Update the measurement host to use the guided location comparison.")
    }

    actions: [
        Design.Button { text: qsTr("Close"); enabled: !editor.busy; onClicked: editor.close() },
        Design.Button {
            objectName: "locationBackToStart"
            text: qsTr("Back")
            visible: !!editor.measurementCapture && !editor.target && !editor.activeCapture
            enabled: !editor.busy
            Accessible.name: qsTr("Back to the monitoring location")
            onClicked: editor.backToStart()
        },
        Design.Button {
            objectName: "locationMeasureTargetAgain"
            text: qsTr("Measure Target Again")
            visible: !!editor.target
            enabled: !editor.busy
            onClicked: editor.measureTargetAgain()
        },
        Design.Button {
            objectName: "startLocationCheck"
            highlighted: true
            visible: !editor.target && !editor.activeCapture
            text: editor.error ? qsTr("Measure Again") : editor.measurementCapture ? qsTr("Measure Target") : qsTr("Measure")
            enabled: !!editor.worker && editor.worker.connectionState === "ready" && !editor.busy &&
                unchanged.checked && editor.guidedAvailable && (!editor.measurementCapture || !!targetName.text.trim())
            onClicked: editor.start()
        },
        Design.Button {
            objectName: "stopLocationCheck"
            text: qsTr("Stop")
            visible: editor.activeCapture
            enabled: editor.fresh && !editor.remoteCommandId && editor.remoteRecordingCommand.busy !== true
            onClicked: editor.remoteHost ? editor.remoteCommand("stopRecording", {sessionId: editor.operationId, confirmed: true}) :
                editor.worker.stopRecording(editor.operationId)
        },
        Design.Button {
            objectName: "applyMeasuredLocation"
            text: qsTr("Apply Correction")
            highlighted: true
            visible: !!editor.target
            enabled: !editor.busy && !!editor.target && returned.checked
            onClicked: editor.remoteHost ? editor.remoteCommand("applyLocation", {
                pointId: editor.point.id, baselineId: editor.measurementCapture.captureId, targetId: editor.target.captureId, confirmed: true}) :
                editor.finish(editor.workspaceBackend.applyCapturedLocation(editor.point.id,
                    editor.measurementCapture.captureId, editor.target.captureId, true))
        }
    ]
}
