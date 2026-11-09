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
    property real maximumHeight: 460
    busy: activeCapture || !!remoteCommandId
    height: implicitHeight
    implicitHeight: Math.min(fields.implicitHeight + 32, maximumHeight)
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
    ScrollView {
        id: scroll
        anchors.fill: parent
        contentWidth: availableWidth
        contentHeight: fields.implicitHeight
        clip: true
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        ColumnLayout {
            id: fields
            width: scroll.availableWidth
            spacing: 10
            Design.Label { text: qsTr("Determine location correction"); font.bold: true; font.pixelSize: 17; Layout.fillWidth: true; wrapMode: Text.WordWrap }
            Design.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: editor.target ? qsTr("3. Review the measured correction") : editor.measurementCapture ?
                    qsTr("2. Move the microphone to the target. Keep the PA signal and all gains unchanged.") :
                    qsTr("1. Place the microphone at its monitoring location. Run broadband pink noise through the PA, clearly above background noise.")
            }
            Design.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                visible: !editor.target
                text: qsTr("Both positions use a 20-second A/C energy measurement. Noise is never started automatically.")
            }
            Design.TextField {
                id: targetName
                objectName: "locationCorrectionTarget"
                Layout.fillWidth: true
                visible: !!editor.measurementCapture && !editor.target
                enabled: !editor.busy
                placeholderText: qsTr("Target location, e.g. front of audience")
            }
            Design.CheckBox {
                id: internalNoise
                objectName: "locationUseGenerator"
                Layout.fillWidth: true
                visible: !!editor.generator && !editor.remoteHost && !editor.target
                enabled: !editor.measurementCapture && !editor.busy
                text: qsTr("Use the existing signal generator")
            }
            Loader {
                Layout.fillWidth: true
                Layout.preferredHeight: active ? 240 : 0
                active: internalNoise.checked && !editor.target
                enabled: !editor.measurementCapture && !editor.busy
                source: active ? "../GeneratorProperties.qml" : ""
                onLoaded: item.currentGenerator = editor.generator
            }
            Design.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                visible: internalNoise.checked
                text: qsTr("Select pink noise and start it explicitly in the generator. Keep its settings and PA gains unchanged until applying the correction.")
            }
            Design.CheckBox {
                id: unchanged
                objectName: "locationSignalUnchanged"
                Layout.fillWidth: true
                visible: !editor.target && !editor.activeCapture
                text: editor.measurementCapture ? qsTr("Same test signal and unchanged PA / input gains") :
                    qsTr("Broadband test noise is running above background noise")
                contentItem: Design.Label { text: unchanged.text; wrapMode: Text.WordWrap; leftPadding: unchanged.indicator.width + unchanged.spacing }
            }
            Design.Button {
                objectName: "startLocationCheck"
                Layout.fillWidth: true
                visible: !editor.target && !editor.activeCapture
                text: editor.measurementCapture ? qsTr("Measure target location") : qsTr("Measure monitoring location")
                enabled: editor.worker && editor.worker.connectionState === "ready" && !editor.busy &&
                    unchanged.checked && editor.guidedAvailable && (!editor.measurementCapture || !!targetName.text.trim())
                onClicked: editor.start()
            }
            ProgressBar {
                Layout.fillWidth: true
                visible: editor.activeCapture
                indeterminate: !editor.capture || !editor.capture.points || !editor.capture.points.length
                value: editor.capture && editor.capture.points && editor.capture.points.length ?
                    Number(editor.capture.points[0].committedFrames) / Number(editor.capture.points[0].sampleRate) / 20 : 0
            }
            Design.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                visible: editor.activeCapture
                text: editor.remoteRecordingCommand.busy === true ? editor.remoteRecordingCommand.message :
                    editor.fresh ? qsTr("Measuring…") : qsTr("Waiting for confirmed capture state…")
            }
            Design.Button {
                objectName: "stopLocationCheck"
                text: qsTr("Stop this comparison")
                visible: editor.activeCapture
                enabled: editor.fresh && !editor.remoteCommandId && editor.remoteRecordingCommand.busy !== true
                onClicked: editor.remoteHost ? editor.remoteCommand("stopRecording", {sessionId: editor.operationId, confirmed: true}) : editor.worker.stopRecording(editor.operationId)
            }
            Design.Label {
                objectName: "measuredLocationOffsets"
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                visible: !!editor.target
                text: editor.target ? qsTr("A: %1 dB · C: %2 dB\nMonitoring location → %3")
                    .arg((editor.target.leqADb - editor.measurementCapture.leqADb).toFixed(2))
                    .arg((editor.target.leqCDb - editor.measurementCapture.leqCDb).toFixed(2)).arg(editor.target.locationName) : ""
            }
            Design.CheckBox {
                id: returned
                objectName: "microphoneReturnedToMonitoringLocation"
                Layout.fillWidth: true
                visible: !!editor.target
                text: qsTr("Microphone is back at its monitoring location")
                contentItem: Design.Label { text: returned.text; wrapMode: Text.WordWrap; leftPadding: returned.indicator.width + returned.spacing }
            }
            Design.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                visible: !!editor.target
                text: qsTr("Applying creates a fresh preparation. Afterwards stop the test noise, fit the calibrator and repeat the calibration check.")
            }
            Design.Label { Layout.fillWidth: true; wrapMode: Text.WordWrap; color: Design.Theme.danger; text: editor.error || (editor.capture ? editor.capture.lastError || editor.capture.error || "" : "") }
            Design.Label { Layout.fillWidth: true; wrapMode: Text.WordWrap; visible: !editor.guidedAvailable; text: qsTr("Update the host to use guided location comparison.") }
            Design.Button { text: qsTr("Connect audio capture"); visible: !editor.remoteHost && editor.worker && editor.worker.connectionState !== "ready"; onClicked: editor.worker.connectToWorker(true) }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Design.Button { text: qsTr("Close"); Layout.fillWidth: true; Layout.minimumWidth: 0; enabled: !editor.busy; onClicked: editor.close() }
                Design.Button {
                    objectName: "applyMeasuredLocation"
                    text: qsTr("Apply measured correction")
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    visible: !!editor.target
                    enabled: !editor.busy && !!editor.target && returned.checked
                    onClicked: editor.remoteHost ? editor.remoteCommand("applyLocation", {
                        pointId: editor.point.id, baselineId: editor.measurementCapture.captureId, targetId: editor.target.captureId, confirmed: true}) :
                        editor.finish(editor.workspaceBackend.applyCapturedLocation(editor.point.id,
                            editor.measurementCapture.captureId, editor.target.captureId, true))
                }
            }
            Design.Button {
                text: qsTr("Repeat this position")
                visible: !!editor.error || !!editor.target
                enabled: !editor.busy
                onClicked: { editor.target = null; editor.operationId = ""; editor.error = ""; editor.inspected = false; }
            }
        }
    }
}
