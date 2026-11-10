pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../Design" as Design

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
    readonly property var generator: typeof generatorModel !== "undefined" ? generatorModel : null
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
    signal measurementSelected(string sessionId)
    signal calibrationRequested(var nextPoint)

    function openFor(nextPoint) {
        if (busy)
            return;
        point = nextPoint;
        measurementCapture = null;
        target = null;
        operationId = "";
        inspected = false;
        error = "";
        targetName.text = (point.snapshot.chain.audienceLocation || {}).referenceLocationA || "";
        unchanged.checked = false;
        returned.checked = false;
        open();
    }
    function remoteCommand(operation, args) {
        action = operation;
        remoteCommandId = remoteHost.workspaceCommand(operation, args);
        if (!remoteCommandId)
            error = qsTr("Remote control is unavailable.");
    }
    function start() {
        error = "";
        inspected = false;
        const args = {pointId: point.id, position: measurementCapture ? "target" : "measurement",
            locationName: measurementCapture ? targetName.text : point.snapshot.name,
            durationSeconds: 20, signalSettings: {kind: internalNoise.checked ? "internal-pink-noise" : "external-pink-noise", unchangedConfirmed: true},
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
            error = workspaceBackend.lastError || worker.lastError;
    }
    function inspect() {
        if (remoteHost) {
            remoteCommand("inspectLocation", {pointId: point.id, captureId: operationId});
            return;
        }
        acceptResult(workspaceBackend.inspectLocationCheck(point.id, operationId));
    }
    function acceptResult(result) {
        if (!result.captureId) {
            error = workspaceBackend.lastError || qsTr("The comparison capture could not be verified.");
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
    function finish(replacement) {
        if (!replacement.id) {
            error = workspaceBackend.lastError || qsTr("The measured correction could not be applied.");
            return;
        }
        measurementSelected(replacement.id);
        close();
        const nextPoint = replacement.points.find(function(p) { return p.pointId === editor.point.pointId; });
        if (nextPoint)
            calibrationRequested(nextPoint);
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
    Timer { interval: 1000; repeat: true; running: editor.visible; onTriggered: { editor.nowMs = Date.now(); editor.sync(); } }
    Connections {
        target: editor.remoteHost
        function onWorkspaceCommandFinished(id, response) {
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
    function signedDb(value) {
        return (value >= 0 ? "+" : "\u2212") + Math.abs(value).toFixed(2);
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
                    radius: 11
                    color: stepItem.current || stepItem.done ? Design.Theme.accent : "transparent"
                    border.color: stepItem.current || stepItem.done ? Design.Theme.accent : Design.Theme.border
                    Design.Label {
                        anchors.centerIn: parent
                        text: stepItem.done ? "\u2713" : String(stepItem.index + 1)
                        font.pixelSize: 12
                        font.bold: true
                        color: stepItem.current || stepItem.done ? (Design.Theme.dark ? "#152540" : "#FFFFFF") : Design.Theme.secondary
                    }
                }
                Design.Label {
                    Layout.fillWidth: true
                    text: stepItem.modelData
                    elide: Text.ElideRight
                    font.bold: stepItem.current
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
    Design.Label {
        Layout.fillWidth: true
        visible: !editor.target && !editor.activeCapture
        wrapMode: Text.WordWrap
        text: editor.measurementCapture ?
            qsTr("Move the microphone to the target location. Keep the test signal and all gains unchanged.") :
            qsTr("Place the microphone at its monitoring location and play broadband pink noise through the system, clearly above the background noise.")
    }
    Design.Card {
        visible: !editor.target && !editor.activeCapture && (!!editor.measurementCapture || !!editor.generator && !editor.remoteHost)
        Design.SettingRow {
            visible: !!editor.measurementCapture
            label: qsTr("Target location")
            Design.TextField {
                id: targetName
                objectName: "locationCorrectionTarget"
                implicitWidth: 220
                visible: !!editor.measurementCapture && !editor.target
                enabled: !editor.busy
                placeholderText: qsTr("e.g. Front of audience")
            }
        }
        Design.SettingRow {
            visible: !!editor.generator && !editor.remoteHost && !editor.measurementCapture
            label: qsTr("Use the built-in signal generator")
            value: internalNoise.checked ? qsTr("Select pink noise and start it yourself. It never starts automatically.") : ""
            Design.Switch {
                id: internalNoise
                objectName: "locationUseGenerator"
                visible: !!editor.generator && !editor.remoteHost && !editor.target
                enabled: !editor.measurementCapture && !editor.busy
                Accessible.name: qsTr("Use the built-in signal generator")
            }
        }
    }
    Loader {
        Layout.fillWidth: true
        Layout.preferredHeight: active ? 240 : 0
        active: internalNoise.checked && !editor.target
        enabled: !editor.measurementCapture && !editor.busy
        visible: active && !editor.activeCapture
        source: active ? "../GeneratorProperties.qml" : ""
        onLoaded: item.currentGenerator = editor.generator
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
            font.bold: true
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
        text: qsTr("Applying starts a fresh preparation. Then stop the test noise and repeat the calibration check.")
    }
    Design.Label {
        Layout.fillWidth: true
        visible: text.length > 0
        wrapMode: Text.WordWrap
        color: Design.Theme.danger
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
            text: qsTr("Measure Again")
            visible: !!editor.error || !!editor.target
            enabled: !editor.busy
            onClicked: { editor.target = null; editor.operationId = ""; editor.error = ""; editor.inspected = false; }
        },
        Design.Button {
            objectName: "startLocationCheck"
            highlighted: true
            visible: !editor.target && !editor.activeCapture
            text: qsTr("Measure")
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
