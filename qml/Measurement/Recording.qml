pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as Basic
import QtQuick.Layouts
import "../Design" as Design

// Recording setup. Once started, the measurement continues in Live; this sheet only remains open
// while the start has not been confirmed, so the frozen request can be sent again.
Sheet {
    id: dialog

    readonly property string captureState: {
        if (!connected)
            return qsTr("Connection lost - recording state unknown");
        if (!fresh && recording && recording.state === "recording")
            return qsTr("Waiting for updated levels - last values shown");
        if (!recording || !recording.state)
            return qsTr("Waiting for capture confirmation");
        switch (recording.state) {
        case "starting":
            return qsTr("Starting recording");
        case "recording":
            return qsTr("Recording");
        case "stopped":
            return qsTr("Recording stopped");
        case "incomplete":
            return qsTr("Recording incomplete");
        case "failed":
            return qsTr("Recording failed");
        case "interrupted":
            return qsTr("Recording interrupted");
        case "persistence-error":
            return qsTr("Recording archive error - stop and review required");
        default:
            return qsTr("Unknown recording state");
        }
    }
    readonly property bool connected: !!worker && worker.connectionState === "ready"
    readonly property bool fresh: connected && !!recording && recording.fresh === true && secondsSinceUpdate < 5
    readonly property bool finished: !!recording && (recording.state === "stopped" || recording.state === "incomplete" || recording.state === "failed" || recording.state === "interrupted")
    property var frozenRequest: ({})
    readonly property bool monitoring: !!session && session.state !== "preparing"
    readonly property var recording: {
        const snapshots = worker ? worker.recordings : {};
        return session && snapshots[session.id] ? worker.recordingFor(session.id) : null;
    }
    readonly property string observerId: "recording-dialog-" + Date.now() + "-" + Math.random()
    property string observedSessionId: ""
    property var observedWorker: null
    property bool archiveInspected: false
    property string archiveError: ""
    property string lastSessionUpdate: ""
    property var scales: ({})
    property var scaleSuggestions: ({})
    property int secondsSinceUpdate: 0
    property var session: null
    readonly property var shortLeqChoices: {
        const catalog = measurementWorkspace.metricCatalog || [];
        const metric = catalog.find(function(entry) { return entry.id === "shortLeqADb"; });
        return metric ? metric.windowOptionsMinutes || [] : [];
    }
    readonly property bool eventAudioSupported: !remoteHost ||
        remoteHost.workspaceSnapshot.eventAudioRecordingAvailable === true
    readonly property bool hasEventTrigger: !!session && (session.profile.assessmentRules || []).some(function(rule) {
        return (measurementWorkspace.metricCatalog || []).some(function(metric) {
            return metric.id === rule.metric && metric.eventTriggerAvailable === true;
        });
    })
    property var worker: null
    property var remoteHost: null
    property var workspaceBackend: emptyWorkspace
    readonly property var measurementWorkspace: workspaceBackend
    QtObject { id: emptyWorkspace; property string lastError: ""; property var metricCatalog: [] }
    property string remoteCommandId: ""
    property string remoteAction: ""
    property bool remoteStarting: false
    readonly property var remoteRecordingCommand: remoteHost && session ?
        (remoteHost.recordingCommands || {})[session.id] || ({}) : ({})

    signal recordingStarted(string sessionId)
    function remoteCommand(action, args) {
        if (!remoteHost || remoteCommandId)
            return;
        archiveError = "";
        remoteAction = action;
        remoteCommandId = remoteHost.workspaceCommand(action, args);
        if (!remoteCommandId)
            archiveError = qsTr("Remote control is unavailable.");
    }
    Connections {
        target: dialog.remoteHost
        function onWorkspaceCommandFinished(id, response) {
            if (id !== dialog.remoteCommandId)
                return;
            dialog.remoteCommandId = "";
            if (dialog.remoteAction === "prepareRecording" && response.state === "completed") {
                dialog.frozenRequest = response.result || {};
                dialog.session = Object.assign({}, dialog.session, {state: "recording-requested"});
                dialog.remoteCommand("startRecording", {sessionId: dialog.session.id, confirmed: true});
            } else if (dialog.remoteAction === "startRecording" && response.state === "pending") {
                dialog.remoteStarting = true;
                dialog.archiveError = qsTr("Waiting for worker confirmation.");
                dialog.updateRecording();
            } else if (dialog.remoteAction === "stopRecording" && response.state === "pending") {
                dialog.archiveError = qsTr("Waiting for worker confirmation.");
            } else if (response.state !== "completed") {
                dialog.remoteStarting = false;
                dialog.archiveError = response.error || qsTr("Remote result unknown; check the worker before retrying.");
            } else if (dialog.remoteAction === "importRecordedSession") {
                dialog.archiveError = "";
                dialog.session = Object.assign({}, dialog.session, {state: "recorded"});
            }
        }
    }

    function syncObservation() {
        const id = visible && monitoring && session ? session.id : "";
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
    function reviewArchive() {
        if (!fresh || !recording || !session ||
            (recording.state !== "stopped" && recording.state !== "incomplete") || session.state === "recorded")
            return;
        archiveInspected = true;
        if (remoteHost) {
            remoteCommand("importRecordedSession", {sessionId: session.id});
            return;
        }
        if (measurementWorkspace.importRecordedSession(session.id, recording.directory)) {
            archiveError = "";
            session = Object.assign({}, session, { state: "recorded" });
        } else {
            archiveError = measurementWorkspace.lastError || qsTr("Archive verification failed. Retry reviewing this recording.");
        }
    }
    function updateRecording() {
        if (!recording)
            return;
        const stamp = recording.lastUpdateUtc || "";
        if (remoteHost) {
            const age = remoteHost.recordingStatusAgeMs(session.id);
            secondsSinceUpdate = age < 0 ? 5 : Math.floor(age / 1000);
        } else if (stamp !== lastSessionUpdate) {
            const age = stamp ? (Date.now() - Date.parse(stamp)) / 1000 : 5;
            secondsSinceUpdate = Number.isFinite(age) ? Math.max(0, Math.floor(age)) : 5;
        }
        lastSessionUpdate = stamp;
        if ((remoteStarting || !remoteHost && visible && monitoring) && fresh && recording.state === "recording") {
            remoteStarting = false;
            archiveError = "";
            recordingStarted(session.id);
        } else if (remoteStarting && fresh &&
                   (recording.state === "failed" || recording.state === "interrupted")) {
            remoteStarting = false;
            archiveError = recording.lastError || recording.error || qsTr("Recording did not start.");
        }
        if (visible && !archiveInspected)
            reviewArchive();
    }

    function db(value, curve = "Z") {
        if (value === null || value === undefined)
            return qsTr("unavailable");
        return value === "-inf" ? qsTr("silence (-inf)") : Number(value).toFixed(2) + " dB(" + curve + ")";
    }
    function frozenScale(id) {
        const point = frozenRequest.points ? frozenRequest.points.find(function (p) {
            return p.id === id;
        }) : null;
        const prepared = session ? session.points.find(function (p) {
            return p.id === id;
        }) : null;
        const calibration = prepared ? prepared.snapshot.chain.acousticCalibration : null;
        const suggestion = scaleSuggestions[id];
        return point ? String(point.pascalsPerFullScale) : calibration ? String(calibration.pascalsPerFullScale) :
            suggestion && suggestion.pascalsPerFullScale ? String(suggestion.pascalsPerFullScale) : "";
    }
    function halfHourSummary(point) {
        const windows = point.halfHourLeqA || [];
        if (!windows.length)
            return qsTr("30-minute LAeq(A): no complete clock-aligned interval yet");
        return windows.map(function (window) {
            const value = window.leqADb === null || window.leqADb === undefined ? qsTr("not assessable") : db(window.leqADb, "A");
            const coverage = window.complete === true ? qsTr(" / complete interval") : qsTr(" / incomplete");
            return window.startLocal + " - " + window.endLocal + ": " + value + coverage;
        }).join("\n");
    }
    function openFor(session) {
        dialog.session = session;
        frozenRequest = !remoteHost && (session.state === "recording-requested" || session.state === "recorded") ? measurementWorkspace.recordingRequest(session.id) : {};
        const suggestions = {};
        if (!remoteHost && session.state === "preparing") {
            session.points.forEach(function(point) {
                suggestions[point.id] = measurementWorkspace.recordingScaleSuggestion(point.id);
            });
        }
        scaleSuggestions = suggestions;
        const initialScales = {};
        session.points.forEach(function(point) {
            const value = Number(dialog.frozenScale(point.id));
            initialScales[point.id] = Number.isFinite(value) && value > 0 ? value : 0;
        });
        scales = initialScales;
        confirmation.checked = false;
        eventAudio.checked = false;
        eventBudget.text = "1024";
        diagnostics.checked = false;
        secondsSinceUpdate = 5;
        lastSessionUpdate = "";
        archiveInspected = false;
        archiveError = "";
        const selectedWindow = Number(frozenRequest.shortLeqWindowMinutes || 1);
        const selectedIndex = shortLeqChoices.indexOf(selectedWindow);
        shortLeqWindow.currentIndex = selectedIndex >= 0 ? selectedIndex : 0;
        open();
        scrollToTop();
        syncObservation();
        updateRecording();
    }
    function pointName(id) {
        const point = session ? session.points.find(function (p) {
            return p.id === id;
        }) : null;
        return point ? point.snapshot.name : id;
    }
    function weightedLevels(point, curve) {
        const peak = qsTr(" / sampled peak: %1").arg(db(point["sampledPeak" + curve + "Db"], curve));
        return qsTr("\nCommitted %1 levels:\nLeq: %2%3\nFast: %4 / Slow: %5\nFast maximum: %6 / Slow maximum: %7").arg(curve).arg(db(point["leq" + curve + "Db"], curve)).arg(peak).arg(db(point["fast" + curve + "Db"], curve)).arg(db(point["slow" + curve + "Db"], curve)).arg(db(point["fastMaximum" + curve + "Db"], curve)).arg(db(point["slowMaximum" + curve + "Db"], curve));
    }

    function signedDb(value) {
        const number = Number(value);
        return Number.isFinite(number) ? (number > 0 ? "+" : "") + number.toFixed(1) : "--";
    }
    function checkStatus(status) {
        return status === "missing" ? qsTr("not documented") : qsTr("documented");
    }

    objectName: "recordingDialog"
    scrollObjectName: "recordingScroll"
    preferredWidth: 580
    title: monitoring ? qsTr("Starting recording") : qsTr("Start recording")
    subtitle: session ? qsTr("%1 · %2").arg(session.name).arg(session.profile.name) : ""

    onMonitoringChanged: Qt.callLater(function () {
        dialog.scrollToTop();
        dialog.syncObservation();
        dialog.updateRecording();
    })
    onVisibleChanged: {
        syncObservation();
        updateRecording();
    }
    onSessionChanged: syncObservation()
    onWorkerChanged: syncObservation()
    Component.onDestruction: {
        if (observedWorker && observedSessionId)
            observedWorker.releaseRecording(observedSessionId, observerId);
    }

    Timer {
        interval: 1000
        repeat: true
        running: dialog.visible && dialog.monitoring

        onTriggered: {
            if (dialog.remoteHost)
                dialog.updateRecording();
            else
                dialog.secondsSinceUpdate += 1;
        }
    }
    Connections {
        function onRecordingsChanged() {
            dialog.updateRecording();
        }

        target: dialog.worker
    }

    Design.Card {
        visible: !dialog.remoteHost && !dialog.connected && !dialog.monitoring
        Design.SettingRow {
            label: qsTr("Audio capture not connected")
            value: qsTr("Connect it to record levels.")
            Design.Button {
                text: qsTr("Connect")
                enabled: !!dialog.worker && (dialog.worker.connectionState === "disconnected" || dialog.worker.connectionState === "error")
                onClicked: dialog.worker.connectToWorker(true)
            }
        }
    }

    // Setup
    Design.SectionHeader {
        visible: !dialog.monitoring
        text: qsTr("Measurement points")
    }
    Repeater {
        model: dialog.session && !dialog.monitoring ? dialog.session.points : []

        delegate: Design.Card {
            id: point

            required property var modelData
            readonly property var calibration: modelData.snapshot.chain.acousticCalibration || null
            readonly property var suggestion: dialog.scaleSuggestions[modelData.id] || ({})
            readonly property var source: modelData.snapshot.chain.sourceSnapshot || ({})
            readonly property var location: modelData.snapshot.chain.audienceLocation || ({})

            Design.SettingRow {
                label: point.modelData.snapshot.name
                value: [qsTr("Calibration %1").arg(dialog.checkStatus(point.modelData.preCheckStatus)),
                    point.source.dataChanel === undefined ? "" : measurementWorkspace.inputChannelName(point.source),
                    typeof point.source.gain === "number" ? qsTr("Gain %1 dB").arg(point.source.gain.toFixed(1)) : ""]
                    .filter(function(part) { return part.length > 0; }).join(" · ")
            }
            RangeWarning {
                Layout.bottomMargin: 6
                range: point.modelData.measurementRange
            }
            Design.Divider {}
            Design.SettingRow {
                label: qsTr("Location correction")
                valueObjectName: "recordingLocationCorrection"
                value: point.location.enabled === true ?
                    qsTr("A %1 dB · C %2 dB").arg(dialog.signedDb(point.location.correctionADb))
                        .arg(dialog.signedDb(point.location.correctionCDb)) : qsTr("None")
            }
            Design.Divider {}
            Design.SettingRow {
                label: qsTr("Pressure factor")
                valueObjectName: "recordingPressureScaleSummary"
                value: {
                    const scale = Number(dialog.scales[point.modelData.id]);
                    const factor = scale > 0 ? qsTr("%1 Pa/FS").arg(scale.toPrecision(4)) : "";
                    return point.calibration ? qsTr("%1 · from the calibration check").arg(factor) :
                        point.suggestion.provenance === "source-gain" && !manualFactor.checked ?
                            qsTr("%1 · derived from the input gain. Verify the microphone sensitivity.").arg(factor) :
                        factor.length ? factor : qsTr("Not available. Enter a verified sensitivity.");
                }
            }
            Design.Disclosure {
                id: manualFactor
                Layout.bottomMargin: 6
                visible: !point.calibration
                enabled: dialog.session && dialog.session.state === "preparing"
                text: qsTr("Enter factor manually")
            }
            Design.SettingRow {
                visible: manualFactor.visible && manualFactor.checked
                label: qsTr("Pascals at full scale")
                Design.TextField {
                    Accessible.name: qsTr("Pressure factor in pascals per full scale")
                    implicitWidth: 160
                    enabled: dialog.session.state === "preparing"
                    readOnly: !!point.calibration
                    objectName: "recordingPressureScale"
                    placeholderText: qsTr("e.g. 2.0")
                    text: dialog.frozenScale(point.modelData.id)

                    validator: DoubleValidator {
                        bottom: 0
                        locale: "C"
                        notation: DoubleValidator.ScientificNotation
                    }

                    onTextChanged: {
                        const values = Object.assign({}, dialog.scales);
                        values[point.modelData.id] = acceptableInput && text.trim().length ? Number(text) : 0;
                        dialog.scales = values;
                    }
                }
                Design.Label {
                    text: qsTr("Pa/FS")
                    color: Design.Theme.secondary
                }
            }
        }
    }
    Design.SectionHeader {
        visible: !dialog.monitoring
        text: qsTr("Options")
    }
    Design.Card {
        visible: !dialog.monitoring
        Design.SettingRow {
            label: qsTr("Short-term LAeq")
            value: dialog.shortLeqChoices.length === 0 ?
                qsTr("Unavailable. Reconnect the measurement host before recording.") : ""
            Design.ComboBox {
                id: shortLeqWindow

                Accessible.name: qsTr("Short-term LAeq(A) window")
                implicitWidth: 150
                model: dialog.shortLeqChoices.map(function(minutes) {
                    return minutes === 1 ? qsTr("1 minute") : qsTr("%1 minutes").arg(minutes);
                })
                objectName: "shortLeqWindow"
            }
        }
        Design.Divider {}
        Design.SettingRow {
            label: qsTr("Event audio")
            value: !dialog.eventAudioSupported ? qsTr("Not supported by the measurement host.") :
                !dialog.hasEventTrigger ? qsTr("Needs a profile with an event threshold.") :
                qsTr("Saves 10 s before and after a limit event as context.")
            Design.Switch {
                id: eventAudio
                objectName: "enableEventAudio"
                enabled: dialog.eventAudioSupported && dialog.hasEventTrigger
                Accessible.name: qsTr("Save audio around limit events")
            }
        }
        Design.Divider { visible: eventAudio.checked }
        Design.SettingRow {
            visible: eventAudio.checked
            label: qsTr("Audio budget")
            Design.TextField {
                id: eventBudget
                objectName: "eventAudioBudgetMiB"
                implicitWidth: 100
                text: "1024"
                Accessible.name: qsTr("Event audio budget in MiB")
                validator: IntValidator { bottom: 1; top: 1048576 }
                inputMethodHints: Qt.ImhDigitsOnly
            }
            Design.Label {
                text: qsTr("MiB")
                color: Design.Theme.secondary
            }
        }
    }
    Design.Disclosure {
        id: notes
        visible: !dialog.monitoring
        text: qsTr("Notes on this procedure")
    }
    ColumnLayout {
        Layout.fillWidth: true
        Layout.leftMargin: 18
        visible: notes.visible && notes.checked
        spacing: 6
        Repeater {
            model: dialog.session ? dialog.session.profile.instructions || [] : []
            delegate: Design.Label {
                required property string modelData
                Layout.fillWidth: true
                text: modelData
                wrapMode: Text.WordWrap
            }
        }
        Design.Label {
            Layout.fillWidth: true
            color: Design.Theme.secondary
            text: qsTr("A, C and Z levels, equivalent levels and C-weighted peaks are recorded; audio only around events, if enabled. Fast/Slow follow the source settings. A calibrator's reference level is not a sensitivity value.")
            wrapMode: Text.WordWrap
        }
    }
    Design.CheckBox {
        id: confirmation

        Layout.fillWidth: true
        objectName: "confirmRecording"
        text: qsTr("Source, Fast/Slow and pressure factors are checked. Starting locks this setup.")
        visible: !dialog.monitoring

        contentItem: Design.Label {
            leftPadding: confirmation.indicator.width + confirmation.spacing
            text: confirmation.text
            wrapMode: Text.WordWrap
        }
    }

    // Start not yet confirmed
    Design.Card {
        visible: dialog.monitoring
        Design.SettingRow {
            label: dialog.captureState
            value: dialog.finished ? qsTr("Open the measurement from the list to review it.") :
                qsTr("The setup is locked. Recording begins when the audio capture confirms the start; then Live opens.")
            Basic.BusyIndicator {
                implicitWidth: 28
                implicitHeight: 28
                running: visible
                visible: dialog.connected && !dialog.finished && !(dialog.recording && dialog.recording.lastError)
            }
        }
    }
    Design.Label {
        Accessible.role: Accessible.AlertMessage
        Layout.fillWidth: true
        color: Design.Theme.danger
        text: dialog.archiveError || measurementWorkspace.lastError || (dialog.recording ? dialog.recording.lastError || dialog.recording.error || "" : dialog.worker ? dialog.worker.lastError : "") || dialog.remoteRecordingCommand.message || ""
        visible: text.length > 0
        wrapMode: Text.WordWrap
    }
    Design.Disclosure {
        id: diagnostics

        objectName: "recordingDiagnostics"
        text: qsTr("Technical details")
        visible: dialog.monitoring
    }
    ColumnLayout {
        Layout.fillWidth: true
        Layout.leftMargin: 18
        spacing: 10
        visible: dialog.monitoring && diagnostics.checked

        Design.Button {
            enabled: dialog.worker && dialog.worker.connectionState === "ready"
            objectName: "refreshSessionRecording"
            text: qsTr("Refresh Status")
            visible: dialog.session && (dialog.session.state === "recording-requested" || dialog.session.state === "recorded")

            onClicked: dialog.worker.observeRecording(dialog.session.id, dialog.observerId)
        }
        Design.Label {
            Layout.fillWidth: true
            color: Design.Theme.secondary
            font.pixelSize: 12
            text: dialog.recording ? qsTr("State: %1\nArchive: %2\n%3").arg(dialog.recording.state).arg(dialog.recording.directory).arg(dialog.recording.error || "") : qsTr("Waiting for capture confirmation. A start request alone does not confirm that recording has begun.")
            wrapMode: Text.WrapAnywhere
        }
        Repeater {
            model: dialog.recording && dialog.recording.points ? dialog.recording.points : []

            delegate: Design.Label {
                required property var modelData

                Layout.fillWidth: true
                color: Design.Theme.secondary
                font.pixelSize: 12
                objectName: "recordingPointLevels"
                text: qsTr("%1\nCommitted frames: %2 / dropped input frames: %3\nTechnical input complete: %4 (not calibration acceptance)\nSample rate: %5 Hz / pressure factor: %6 Pa/full scale").arg(dialog.pointName(modelData.id)).arg(modelData.committedFrames).arg(modelData.droppedFrames).arg(modelData.inputComplete).arg(modelData.sampleRate).arg(modelData.pascalsPerFullScale) + "\n" + qsTr("Committed Z levels, reference 20 uPa:\nLeq: %1 / sampled peak: %2\nFast: %3 / Slow: %4\nFast maximum: %5 / Slow maximum: %6\nInvalid samples: %7 / clipped samples: %8").arg(dialog.db(modelData.leqZDb)).arg(dialog.db(modelData.sampledPeakZDb)).arg(dialog.db(modelData.fastZDb)).arg(dialog.db(modelData.slowZDb)).arg(dialog.db(modelData.fastMaximumZDb)).arg(dialog.db(modelData.slowMaximumZDb)).arg(modelData.invalidSamples).arg(modelData.clippedSamples) + "\n" + qsTr("Short-term LAeq(A), %1 min: %2\nC-weighted peak: sampled %3 / parabolic estimate %4\n%5").arg(modelData.shortLeqWindowMinutes || dialog.frozenRequest.shortLeqWindowMinutes || 1).arg(dialog.db(modelData.shortLeqADb, "A")).arg(dialog.db(modelData.lcpeakSampledEstimateDb, "C")).arg(dialog.db(modelData.lcpeakInterpolatedEstimateDb, "C")).arg(dialog.halfHourSummary(modelData)) + dialog.weightedLevels(modelData, "A") + dialog.weightedLevels(modelData, "C")
                wrapMode: Text.WrapAnywhere
            }
        }
        Design.Label {
            Layout.fillWidth: true
            color: Design.Theme.secondary
            font.pixelSize: 12
            text: qsTr("The archive stores measured levels; audio only around events, if enabled. A/C/Z levels are calculated before source gain is applied again; clipping counts refer to raw input samples. Closing this sheet does not stop a recording.")
            wrapMode: Text.WordWrap
        }
    }

    actions: [
        Design.Button {
            objectName: "closeRecordingView"
            text: dialog.monitoring ? qsTr("Close") : qsTr("Cancel")
            onClicked: dialog.close()
        },
        Design.Button {
            text: qsTr("Reconnect")
            visible: !dialog.remoteHost && dialog.monitoring && !dialog.connected
            enabled: !!dialog.worker && (dialog.worker.connectionState === "disconnected" || dialog.worker.connectionState === "error")
            onClicked: dialog.worker.connectToWorker(true)
        },
        Design.Button {
            objectName: "retrySessionRecording"
            highlighted: true
            text: qsTr("Try Again")
            enabled: !!dialog.worker && dialog.worker.connectionState === "ready"
            visible: !dialog.remoteHost && !!dialog.session && dialog.session.state === "recording-requested" &&
                (!dialog.recording || !dialog.recording.state && !dialog.recording.pendingCommand)

            onClicked: {
                const request = measurementWorkspace.recordingRequest(dialog.session.id);
                if (request.sessionId && dialog.worker.startRecording(request))
                    dialog.recordingStarted(request.sessionId);
            }
        },
        Design.Button {

            enabled: !dialog.remoteCommandId && !dialog.remoteStarting && dialog.remoteRecordingCommand.busy !== true && dialog.connected && dialog.worker.status.sessionRecordingAvailable === true && confirmation.checked && (!eventAudio.checked || dialog.eventAudioSupported && dialog.hasEventTrigger && eventBudget.acceptableInput) && shortLeqWindow.currentIndex >= 0 && shortLeqWindow.currentIndex < dialog.shortLeqChoices.length && dialog.session && dialog.session.points.length > 0 && dialog.session.points.every(function (point) {
                return Number.isFinite(dialog.scales[point.id]) && dialog.scales[point.id] > 0;
            })
            highlighted: true
            objectName: "startSessionRecording"
            text: qsTr("Start Recording")
            visible: !dialog.monitoring

            onClicked: {
                if (dialog.remoteHost) {
                    dialog.remoteCommand("prepareRecording", {sessionId: dialog.session.id,
                        pressureScales: dialog.scales, confirmedUnvalidated: true,
                        shortLeqWindowMinutes: dialog.shortLeqChoices[shortLeqWindow.currentIndex],
                        eventAudioEnabled: eventAudio.checked,
                        eventAudioBudgetBytes: eventAudio.checked ? Number(eventBudget.text) * 1048576 : 1073741824});
                    return;
                }
                const request = measurementWorkspace.prepareRecording(dialog.session.id, dialog.scales, true,
                    dialog.shortLeqChoices[shortLeqWindow.currentIndex], eventAudio.checked,
                    eventAudio.checked ? Number(eventBudget.text) * 1048576 : 1073741824);
                if (request.sessionId) {
                    dialog.frozenRequest = request;
                    dialog.session = Object.assign({}, dialog.session, {
                        state: "recording-requested"
                    });
                    if (dialog.worker.startRecording(request))
                        dialog.recordingStarted(request.sessionId);
                }
            }
        }
    ]
}
