pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import "../Design" as Design

Dialog {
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
    readonly property bool current: fresh && recording.state === "recording"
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
    readonly property var profileAssessment: monitoring && session && session.profile.kind === "audience" && recording && recording.points ? remoteHost ? recording.assessment || ({}) : measurementWorkspace.assessRecording(session.id, recording.points, current) : ({})

    signal reportRequested(string sessionId)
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
        if (remoteStarting && fresh && recording.state === "recording") {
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
    function durationText() {
        if (!recording || !recording.points || !recording.points.length)
            return "--:--:--";
        const durations = recording.points.map(function (point) {
            return Number(point.committedFrames) / Number(point.sampleRate);
        });
        const seconds = Math.floor(Math.min.apply(null, durations));
        if (!Number.isFinite(seconds) || seconds < 0)
            return "--:--:--";
        return String(Math.floor(seconds / 3600)).padStart(2, "0") + ":" + String(Math.floor(seconds / 60) % 60).padStart(2, "0") + ":" + String(seconds % 60).padStart(2, "0");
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
        scroll.contentItem.contentY = 0;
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

    anchors.centerIn: parent
    closePolicy: monitoring ? Popup.NoAutoClose : Popup.CloseOnEscape
    dim: !monitoring
    height: monitoring ? parent.height : Math.min(parent.height - 48, 700)
    modal: !monitoring
    objectName: "recordingDialog"
    padding: monitoring ? 16 : 20
    parent: Overlay.overlay
    title: monitoring ? qsTr("Live measurement") : qsTr("Recording setup")
    width: monitoring ? parent.width : Math.min(parent.width - 48, 620)

    background: Rectangle {
        color: Design.Theme.background
        radius: dialog.monitoring ? 0 : 12
    }
    footer: Pane {
        padding: 12

        background: Rectangle {
            color: Design.Theme.surface
        }

        ColumnLayout {
            spacing: 6
            width: parent.width

            Label {
                Accessible.role: Accessible.AlertMessage
                Layout.fillWidth: true
                color: Design.Theme.danger
                text: dialog.archiveError || measurementWorkspace.lastError || (dialog.recording ? dialog.recording.lastError || dialog.recording.error || "" : dialog.worker ? dialog.worker.lastError : "") || dialog.remoteRecordingCommand.message || ""
                visible: text.length > 0
                wrapMode: Text.WordWrap
            }
            GridLayout {
                Layout.fillWidth: true
                columns: dialog.availableWidth >= 620 ? 3 : 1

                ActionButton {
                    Layout.fillWidth: true
                    enabled: dialog.worker && (dialog.worker.connectionState === "disconnected" || dialog.worker.connectionState === "error")
                    text: qsTr("Reconnect audio capture")
                    visible: !dialog.remoteHost && dialog.monitoring && !dialog.connected

                    onClicked: dialog.worker.connectToWorker(true)
                }
                ActionButton {
                    id: startAction

                    Layout.fillWidth: true
                    enabled: !dialog.remoteCommandId && !dialog.remoteStarting && dialog.remoteRecordingCommand.busy !== true && dialog.connected && dialog.worker.status.sessionRecordingAvailable === true && confirmation.checked && (!eventAudio.checked || dialog.eventAudioSupported && dialog.hasEventTrigger && eventBudget.acceptableInput) && shortLeqWindow.currentIndex >= 0 && shortLeqWindow.currentIndex < dialog.shortLeqChoices.length && dialog.session && dialog.session.points.length > 0 && dialog.session.points.every(function (point) {
                        return Number.isFinite(dialog.scales[point.id]) && dialog.scales[point.id] > 0;
                    })
                    highlighted: true
                    objectName: "startSessionRecording"
                    text: qsTr("Start recording")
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
                ActionButton {
                    Layout.fillWidth: true
                    enabled: dialog.fresh && !!dialog.recording &&
                             (!dialog.remoteHost || dialog.remoteRecordingCommand.busy !== true &&
                              !["session-start", "session-stop"].includes(dialog.recording.pendingCommand)) &&
                             (dialog.recording.state === "starting" || dialog.recording.state === "recording" || dialog.recording.state === "persistence-error")
                    highlighted: true
                    objectName: "stopSessionRecording"
                    text: qsTr("Stop recording")
                    visible: dialog.monitoring && !dialog.finished

                    onClicked: stopConfirmation.open()
                }
                ActionButton {
                    Layout.fillWidth: true
                    enabled: dialog.fresh && !!dialog.recording && (dialog.recording.state === "stopped" || dialog.recording.state === "incomplete")
                    highlighted: true
                    objectName: "importRecordedSession"
                    text: dialog.session && dialog.session.state === "recorded" ? qsTr("Checks & protocol") : dialog.archiveError ? qsTr("Retry archive verification") : qsTr("Review recording")
                    visible: dialog.finished

                    onClicked: {
                        if (dialog.session.state === "recorded") {
                            dialog.close();
                        } else
                            dialog.reviewArchive();
                    }
                }
                ActionButton {
                    Layout.fillWidth: true
                    objectName: "liveRecordingReport"
                    text: qsTr("Export protocol")
                    visible: dialog.monitoring && dialog.session && dialog.session.state === "recorded"

                    onClicked: dialog.reportRequested(dialog.session.id)
                }
                ActionButton {
                    Layout.fillWidth: true
                    objectName: "closeRecordingView"
                    text: dialog.monitoring && !dialog.finished ? qsTr("Back (keep recording)") : qsTr("Close")

                    onClicked: dialog.close()
                }
            }
        }
    }
    header: Pane {
        padding: 16

        background: Rectangle {
            color: Design.Theme.surface
        }

        ColumnLayout {
            spacing: 6
            width: parent.width

            Label {
                Layout.fillWidth: true
                font.bold: true
                font.pixelSize: 22
                text: dialog.monitoring && dialog.session ? dialog.session.name : dialog.title
                wrapMode: Text.WordWrap
            }
            Label {
                Accessible.role: Accessible.AlertMessage
                Layout.fillWidth: true
                color: dialog.current ? Design.Theme.accent : Design.Theme.foreground
                font.bold: true
                objectName: "sessionRecordingStatus"
                text: dialog.captureState
                visible: dialog.monitoring
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                objectName: "recordingElapsed"
                text: qsTr("Recorded duration: %1").arg(dialog.durationText())
                visible: dialog.monitoring
                wrapMode: Text.WordWrap
            }
        }
    }

    onMonitoringChanged: Qt.callLater(function () {
        scroll.contentItem.contentY = 0;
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
    ScrollView {
        id: scroll

        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        anchors.fill: parent
        clip: true
        contentWidth: availableWidth
        objectName: "recordingScroll"

        ColumnLayout {
            spacing: 14
            width: scroll.availableWidth

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 14
                visible: !dialog.monitoring

                Label {
                    Layout.fillWidth: true
                    font.bold: true
                    text: dialog.session ? dialog.session.profile.name : ""
                    wrapMode: Text.WordWrap
                }
                Repeater {
                    model: dialog.session ? dialog.session.profile.instructions || [] : []
                    delegate: Label {
                        required property string modelData
                        Layout.fillWidth: true
                        text: modelData
                        wrapMode: Text.WordWrap
                    }
                }

                Label {
                    Layout.fillWidth: true
                    opacity: 0.78
                    text: qsTr("Shows live A/C/Z levels, equivalent levels and C-weighted peak estimates. Level data is recorded; event audio is optional.")
                    wrapMode: Text.Wrap
                }
                Label {
                    Layout.fillWidth: true
                    opacity: 0.78
                    text: qsTr("Use exponential Fast/Slow in the Measurement source settings. The pressure factor is taken from the retained acoustic calibration or derived from the prepared source gain. Verify its provenance below; a calibrator's reference level is not a sensitivity value.")
                    wrapMode: Text.Wrap
                }
                Label {
                    Layout.fillWidth: true
                    font.bold: true
                    font.pixelSize: 16
                    text: qsTr("Recording setup")
                }
                ActionButton {
                    enabled: dialog.worker && (dialog.worker.connectionState === "disconnected" || dialog.worker.connectionState === "error")
                    text: qsTr("Connect audio capture")
                    visible: !dialog.remoteHost && !dialog.connected

                    onClicked: dialog.worker.connectToWorker(true)
                }
                Repeater {
                    model: dialog.session ? dialog.session.points : []

                    delegate: ColumnLayout {
                        id: point

                        required property var modelData
                        readonly property var calibration: modelData.snapshot.chain.acousticCalibration || null
                        readonly property var suggestion: dialog.scaleSuggestions[modelData.id] || ({})

                        Layout.fillWidth: true

                        Label {
                            Layout.fillWidth: true
                            font.bold: true
                            text: point.modelData.snapshot.name + "\n" + qsTr("Pre-check: %1 | Post-check: %2").arg(point.modelData.preCheckStatus).arg(point.modelData.postCheckStatus)
                            wrapMode: Text.WrapAnywhere
                        }
                        Design.Label {
                            Layout.fillWidth: true
                            wrapMode: Text.WrapAnywhere
                            text: qsTr("Source: %1 / input channel: %2 / prepared gain: %3 dB")
                                .arg(point.modelData.snapshot.sourceId || qsTr("not documented"))
                                .arg(point.modelData.snapshot.chain.sourceSnapshot.dataChanel === undefined ? qsTr("not documented") : point.modelData.snapshot.chain.sourceSnapshot.dataChanel)
                                .arg(point.modelData.snapshot.chain.sourceSnapshot.gain === undefined ? qsTr("not documented") : point.modelData.snapshot.chain.sourceSnapshot.gain)
                        }
                        Design.Label {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: point.calibration ?
                                qsTr("Retained acoustic factor from check %1. After applying gain, a new preparation and a repeated captured pre-check are mandatory; this factor must not be corrected again.").arg(point.calibration.checkId || qsTr("not documented")) :
                                point.suggestion.provenance === "source-gain" ?
                                    qsTr("Factor derived from the prepared source gain (%1 dB). Verify the microphone-chain sensitivity; use the manual fallback only if a different verified factor is required.").arg(point.suggestion.gainDb) :
                                    qsTr("No pressure factor is available. Use the manual fallback to enter a verified microphone-chain sensitivity in Pa/full scale; no factor is assumed.")
                        }
                        Design.CheckBox {
                            id: manualFactor
                            Layout.fillWidth: true
                            visible: !point.calibration
                            enabled: dialog.session && dialog.session.state === "preparing"
                            text: qsTr("Enter a verified factor manually")
                            contentItem: Design.Label {
                                text: manualFactor.text
                                wrapMode: Text.Wrap
                                leftPadding: manualFactor.indicator.width + manualFactor.spacing
                            }
                        }
                        Design.TextField {
                            Accessible.name: placeholderText
                            Layout.fillWidth: true
                            enabled: dialog.session.state === "preparing"
                            readOnly: !!point.calibration || !manualFactor.checked
                            objectName: "recordingPressureScale"
                            placeholderText: qsTr("Pa / full scale (decimal point)")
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
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: dialog.session && dialog.session.state === "preparing"

                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Short-term LAeq(A)")
                    }
                    Design.ComboBox {
                        id: shortLeqWindow

                        Accessible.name: qsTr("Short-term LAeq(A) window")
                        model: dialog.shortLeqChoices.map(function(minutes) {
                            return minutes === 1 ? qsTr("1 minute") : qsTr("%1 minutes").arg(minutes);
                        })
                        objectName: "shortLeqWindow"
                    }
                }
                Design.Label {
                    Layout.fillWidth: true
                    visible: !!dialog.session && dialog.session.state === "preparing" && dialog.shortLeqChoices.length === 0
                    text: qsTr("Short-term measurement windows are unavailable. Reconnect the measurement host before recording.")
                    color: Design.Theme.danger
                    wrapMode: Text.WordWrap
                }
                Design.CheckBox {
                    id: eventAudio
                    objectName: "enableEventAudio"
                    Layout.fillWidth: true
                    visible: dialog.session && dialog.session.state === "preparing"
                    enabled: dialog.eventAudioSupported && dialog.hasEventTrigger
                    text: qsTr("Save audio around supported limit events")
                    contentItem: Label {
                        text: eventAudio.text
                        font: eventAudio.font
                        leftPadding: eventAudio.indicator.width + eventAudio.spacing
                        wrapMode: Text.Wrap
                    }
                }
                Design.Label {
                    Layout.fillWidth: true
                    visible: dialog.session && dialog.session.state === "preparing"
                    text: !dialog.eventAudioSupported ? qsTr("The measurement host does not support event-audio recording.") :
                        !dialog.hasEventTrigger ? qsTr("Choose a profile with a supported event threshold to enable audio clips.") :
                        qsTr("Optional context only: 10 s before and after a trigger, up to 60 s per clip. Audio does not establish a cause.")
                    color: Design.Theme.secondary
                    wrapMode: Text.WordWrap
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: eventAudio.checked && dialog.session && dialog.session.state === "preparing"
                    Design.Label {
                        text: qsTr("Audio budget (MiB)")
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                    }
                    Design.TextField {
                        id: eventBudget
                        objectName: "eventAudioBudgetMiB"
                        Layout.preferredWidth: 120
                        text: "1024"
                        Accessible.name: qsTr("Event audio budget in MiB")
                        validator: IntValidator { bottom: 1; top: 1048576 }
                        inputMethodHints: Qt.ImhDigitsOnly
                    }
                }
                Design.CheckBox {
                    id: confirmation

                    Layout.fillWidth: true
                    objectName: "confirmRecording"
                    text: qsTr("I have checked the source, Fast/Slow setting and pressure factor. Starting will lock this preparation and its pre-check history.")
                    visible: dialog.session && dialog.session.state === "preparing"

                    contentItem: Label {
                        font: confirmation.font
                        leftPadding: confirmation.indicator.width + confirmation.spacing
                        text: confirmation.text
                        wrapMode: Text.Wrap
                    }
                }
            }
            Label {
                Layout.fillWidth: true
                text: dialog.finished ? qsTr("Final recorded values. Review the archive, document the post-check, then export the protocol.") : qsTr("Levels are not live until capture is confirmed. A lost connection does not confirm that recording has stopped.")
                visible: dialog.monitoring && !dialog.current
                wrapMode: Text.WordWrap
            }
            Repeater {
                model: dialog.monitoring && dialog.recording && dialog.recording.points ? dialog.recording.points.length : 0

                delegate: LiveLevels {
                    required property int index

                    Layout.fillWidth: true
                    current: dialog.current
                    objectName: "recordingLiveLevels"
                    point: dialog.recording && dialog.recording.points[index] ? dialog.recording.points[index] : ({})
                    pointName: dialog.pointName(point.id || "")
                    profileRules: {
                        const points = dialog.profileAssessment.points || [];
                        const result = points.find(function (p) {
                            return p.id === point.id;
                        });
                        return result ? result.rules : [];
                    }
                    windowMinutes: dialog.frozenRequest.shortLeqWindowMinutes || 1
                }
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Archive verified. Next: switch on the documented calibrator, record and save the post-check in the measurement history, then export the protocol. Missing checks remain visible.")
                visible: dialog.monitoring && dialog.session && dialog.session.state === "recorded"
                wrapMode: Text.WordWrap
            }
            Design.Switch {
                id: diagnostics

                objectName: "recordingDiagnostics"
                text: qsTr("Technical details")
                visible: dialog.monitoring
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 12
                visible: dialog.monitoring && diagnostics.checked

                ActionButton {
                    enabled: dialog.worker && dialog.worker.connectionState === "ready"
                    objectName: "refreshSessionRecording"
                    text: qsTr("Refresh recording state")
                    visible: dialog.session && (dialog.session.state === "recording-requested" || dialog.session.state === "recorded")

                    onClicked: {
                        dialog.worker.observeRecording(dialog.session.id, dialog.observerId);
                    }
                }
                ActionButton {
                    enabled: dialog.worker && dialog.worker.connectionState === "ready"
                    objectName: "retrySessionRecording"
                    text: qsTr("Send frozen start request again")
                    visible: !dialog.remoteHost && dialog.session && dialog.session.state === "recording-requested" &&
                        (!dialog.recording || !dialog.recording.state && !dialog.recording.pendingCommand)

                    onClicked: {
                        const request = measurementWorkspace.recordingRequest(dialog.session.id);
                        if (request.sessionId && dialog.worker.startRecording(request))
                            dialog.recordingStarted(request.sessionId);
                    }
                }
                Label {
                    Layout.fillWidth: true
                    text: dialog.recording ? qsTr("State: %1\nArchive: %2\n%3").arg(dialog.recording.state).arg(dialog.recording.directory).arg(dialog.recording.error || "") : qsTr("Waiting for capture confirmation. A start request alone does not confirm that recording has begun.")
                    wrapMode: Text.WrapAnywhere
                }
                Repeater {
                    model: dialog.recording && dialog.recording.points ? dialog.recording.points : []

                    delegate: Label {
                        required property var modelData

                        Layout.fillWidth: true
                        objectName: "recordingPointLevels"
                        text: qsTr("Point %1\nCommitted frames: %2 / dropped input frames: %3\nTechnical input complete: %4 (not calibration acceptance)\nSample rate: %5 Hz / pressure factor: %6 Pa/full scale").arg(modelData.id).arg(modelData.committedFrames).arg(modelData.droppedFrames).arg(modelData.inputComplete).arg(modelData.sampleRate).arg(modelData.pascalsPerFullScale) + "\n" + qsTr("Committed Z levels, reference 20 uPa:\nLeq: %1 / sampled peak: %2\nFast: %3 / Slow: %4\nFast maximum: %5 / Slow maximum: %6\nInvalid samples: %7 / clipped samples: %8").arg(dialog.db(modelData.leqZDb)).arg(dialog.db(modelData.sampledPeakZDb)).arg(dialog.db(modelData.fastZDb)).arg(dialog.db(modelData.slowZDb)).arg(dialog.db(modelData.fastMaximumZDb)).arg(dialog.db(modelData.slowMaximumZDb)).arg(modelData.invalidSamples).arg(modelData.clippedSamples) + "\n" + qsTr("Short-term LAeq(A), %1 min: %2\nC-weighted peak: sampled %3 / parabolic estimate %4\n%5").arg(modelData.shortLeqWindowMinutes || dialog.frozenRequest.shortLeqWindowMinutes || 1).arg(dialog.db(modelData.shortLeqADb, "A")).arg(dialog.db(modelData.lcpeakSampledEstimateDb, "C")).arg(dialog.db(modelData.lcpeakInterpolatedEstimateDb, "C")).arg(dialog.halfHourSummary(modelData)) + dialog.weightedLevels(modelData, "A") + dialog.weightedLevels(modelData, "C")
                        wrapMode: Text.WrapAnywhere
                    }
                }
                Label {
                    Layout.fillWidth: true
                    opacity: 0.74
                    text: qsTr("The archive stores measured levels, not audio. A/C/Z levels are calculated before source gain is applied again; clipping counts refer to raw input samples. Older Z-only archives show A/C as unavailable. Closing this dialog does not stop a recording.")
                    wrapMode: Text.Wrap
                }
            }
        }
    }
    Dialog {
        id: stopConfirmation

        anchors.centerIn: parent
        height: Math.min(parent.height - 48, 360)
        modal: true
        objectName: "recordingStopConfirmation"
        parent: Overlay.overlay
        standardButtons: Dialog.Cancel | Dialog.Ok
        title: qsTr("Stop this measurement?")
        width: Math.min(parent.width - 48, 480)

        onAccepted: {
            if (dialog.remoteHost)
                dialog.remoteCommand("stopRecording", {sessionId: dialog.session.id, confirmed: true});
            else
                dialog.worker.stopRecording(dialog.session.id);
        }

        ScrollView {
            id: stopScroll

            anchors.fill: parent
            clip: true
            contentWidth: availableWidth

            Label {
                text: qsTr("The remaining level data will be saved and this recording will end. You can then review it, document the post-check and export the protocol. To record again, create a new measurement.")
                width: stopScroll.availableWidth
                wrapMode: Text.Wrap
            }
        }
    }

    component ActionButton: Design.Button {
        id: action

        Layout.fillWidth: true
        Layout.maximumWidth: scroll.availableWidth
        Layout.minimumWidth: 0

        contentItem: Label {
            font: action.font
            horizontalAlignment: Text.AlignHCenter
            text: action.text
            wrapMode: Text.Wrap
        }
    }
}
