pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import OpenForkMeasure
import OpenForkMeasure as Core
import OpenForkMeasure.Checks as Checks
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Elements as Elements

// Recording setup. Once started, the measurement continues in Live; this sheet only remains open
// while the start has not been confirmed, so the frozen request can be sent again.
Design.Sheet {
    id: dialog

    readonly property string captureState: {
        if (!connected)
            return qsTr("Connection lost - recording state unknown");
        if (!fresh && recording.valid && recording.state === Core.RecordingState.Recording)
            return qsTr("Waiting for updated levels - last values shown");
        if (!recording.valid || !recording.state)
            return qsTr("Waiting for capture confirmation");
        switch (recording.state) {
        case Core.RecordingState.Starting:
            return qsTr("Starting recording");
        case Core.RecordingState.Recording:
            return qsTr("Recording");
        case Core.RecordingState.Stopped:
            return qsTr("Recording stopped");
        case Core.RecordingState.Incomplete:
            return qsTr("Recording incomplete");
        case Core.RecordingState.Failed:
            return qsTr("Recording failed");
        case Core.RecordingState.Interrupted:
            return qsTr("Recording interrupted");
        case Core.RecordingState.PersistenceError:
            return qsTr("Recording archive error - stop and review required");
        default:
            return qsTr("Unknown recording state");
        }
    }
    readonly property bool connected: backend.workerState === Core.ConnectionState.Ready
    readonly property bool local: !backend.remote
    readonly property bool localConnectionLost: local && !connected && !monitoring
    readonly property bool localMonitoringDisconnected: local && monitoring && !connected
    readonly property bool hasMeasurement: measurement !== null
    readonly property bool fresh: connected && recording.valid && recording.fresh === true && secondsSinceUpdate < 5
    readonly property bool finished: recording.valid && StateHelpers.recordingEnded(recording.state)
    property var frozenRequest: ({})
    readonly property int measurementState: stateOverride !== Core.MeasurementState.Unknown ?
        stateOverride : measurement ? StateHelpers.measurement(measurement.state) :
            Core.MeasurementState.Unknown
    readonly property bool monitoring: !!measurement &&
        measurementState !== Core.MeasurementState.Preparing
    readonly property Core.recording recording: measurement ?
        backend.recordings.forMeasurement(measurement.id) : ({})
    readonly property string observerId: "recording-dialog-" + Date.now() + "-" + Math.random()
    property string observedMeasurementId: ""
    property bool archiveInspected: false
    property string archiveError: ""
    property string lastMeasurementUpdate: ""
    property var scales: ({})
    property var scaleSuggestions: ({})
    property int secondsSinceUpdate: 0
    property var measurement: null
    property int stateOverride: Core.MeasurementState.Unknown
    readonly property bool eventAudioSupported: backend.eventAudioRecordingAvailable
    readonly property bool hasEventTrigger: {
        if (!measurement || !measurementWorkspace)
            return false;
        const rules = measurement.profile.assessmentRules || [];
        const catalog = measurementWorkspace.metricCatalog || [];
        for (let i = 0; i < rules.length; ++i) {
            for (let j = 0; j < catalog.length; ++j) {
                if (catalog[j].id === rules[i].metric && catalog[j].eventTriggerAvailable === true)
                    return true;
            }
        }
        return false;
    }
    required property WorkspaceProxy backend
    readonly property WorkspaceProxy measurementWorkspace: backend
    property string pendingRequestId: ""
    property string pendingAction: ""
    property bool remoteStarting: false
    readonly property Core.recordingCommand remoteRecordingCommand: backend.remote && measurement ?
        backend.recordingCommands.forMeasurement(measurement.id) : ({})

    signal recordingStarted(string measurementId)
    signal calibrationRequested(var point)
    function runCommand(action: string, args: var): void {
        if (pendingRequestId)
            return;
        archiveError = "";
        pendingAction = action;
        pendingRequestId = backend.call(action, args);
    }
    Connections {
        target: dialog.backend
        // A gain change, also from the manual factor, re-syncs the preparation and its frozen factor.
        function onMeasurementsChanged(): void {
            if (dialog.measurement && dialog.measurementState === Core.MeasurementState.Preparing)
                dialog.refreshPreparation();
        }
        function onRemoteHostChanged(): void {
            dialog.observedMeasurementId = "";
            Qt.callLater(dialog.syncObservation);
        }
        function onLocalWorkerChanged(): void {
            dialog.observedMeasurementId = "";
            Qt.callLater(dialog.syncObservation);
        }
        function onCommandFinished(requestId: string, operation: string, state: string,
                                   error: string, result: var): void {
            if (requestId !== dialog.pendingRequestId)
                return;
            dialog.pendingRequestId = "";
            if (dialog.pendingAction === "prepareRecording" && StateHelpers.command(state) === Core.CommandState.Completed) {
                dialog.frozenRequest = result || {};
                dialog.stateOverride = Core.MeasurementState.RecordingRequested;
                dialog.runCommand("startRecording", {measurementId: dialog.measurement.id, confirmed: true});
            } else if (dialog.pendingAction === "startRecording" && StateHelpers.command(state) === Core.CommandState.Pending) {
                dialog.remoteStarting = true;
                dialog.archiveError = qsTr("Waiting for worker confirmation.");
                dialog.updateRecording();
            } else if (dialog.pendingAction === "stopRecording" && StateHelpers.command(state) === Core.CommandState.Pending) {
                dialog.archiveError = qsTr("Waiting for worker confirmation.");
            } else if (StateHelpers.command(state) !== Core.CommandState.Completed) {
                dialog.remoteStarting = false;
                dialog.archiveError = error || qsTr("Remote result unknown; check the worker before retrying.");
            } else if (dialog.pendingAction === "importRecordedMeasurement") {
                dialog.archiveError = "";
                dialog.stateOverride = Core.MeasurementState.Recorded;
            }
        }
    }

    function syncObservation() {
        const id = visible && monitoring && measurement ? measurement.id : "";
        if (observedMeasurementId && observedMeasurementId !== id) {
            backend.releaseRecording(observedMeasurementId, observerId);
            observedMeasurementId = "";
        }
        if (id && !observedMeasurementId) {
            observedMeasurementId = id;
            backend.observeRecording(id, observerId);
        }
    }
    function reviewArchive() {
        if (!fresh || !recording.valid || !measurement ||
            !StateHelpers.recordingReviewable(recording.state) ||
            measurementState === Core.MeasurementState.Recorded)
            return;
        archiveInspected = true;
        if (backend.remote) {
            runCommand("importRecordedMeasurement", {measurementId: measurement.id});
            return;
        }
        // The archive is read off the UI thread; the result arrives in onRecordingImportFinished.
        if (!MeasurementWorkspace.importRecordedMeasurementAsync(measurement.id, recording.directory))
            archiveError = MeasurementWorkspace.lastError || qsTr("Archive verification failed. Retry reviewing this recording.");
    }
    readonly property bool verifying: !!measurement && MeasurementWorkspace.recordingImports.indexOf(measurement.id) >= 0
    Connections {
        target: MeasurementWorkspace
        function onRecordingImportFinished(measurementId: string, ok: bool, error: string): void {
            if (!dialog.measurement || dialog.measurement.id !== measurementId)
                return;
            if (ok) {
                dialog.archiveError = "";
                dialog.stateOverride = Core.MeasurementState.Recorded;
            } else {
                dialog.archiveError = error || qsTr("Archive verification failed. Retry reviewing this recording.");
            }
        }
    }
    function updateRecording() {
        if (!recording.valid)
            return;
        const stamp = recording.lastUpdateUtc || "";
        if (backend.remote) {
            const age = backend.recordingAgeMs(measurement.id);
            secondsSinceUpdate = age < 0 ? 5 : Math.floor(age / 1000);
        } else if (stamp !== lastMeasurementUpdate) {
            const age = stamp ? (Date.now() - Date.parse(stamp)) / 1000 : 5;
            secondsSinceUpdate = Number.isFinite(age) ? Math.max(0, Math.floor(age)) : 5;
        }
        lastMeasurementUpdate = stamp;
        if ((remoteStarting || !backend.remote && visible && monitoring) && fresh &&
            recording.state === Core.RecordingState.Recording) {
            remoteStarting = false;
            archiveError = "";
            recordingStarted(measurement.id);
        } else if (remoteStarting && fresh &&
                   (recording.state === Core.RecordingState.Failed ||
                    recording.state === Core.RecordingState.Interrupted)) {
            remoteStarting = false;
            archiveError = recording.lastError || recording.error || qsTr("Recording did not start.");
        }
        if (visible && !archiveInspected)
            reviewArchive();
    }

    function db(value, curve = "Z") {
        if (value === null || value === undefined)
            return qsTr("unavailable");
        return value === "-inf" ? qsTr("silence (-inf)") :
            Formatter.number(Number(value), 2) + " dB(" + curve + ")";
    }
    function frozenScale(id) {
        const point = frozenRequest.points ? frozenRequest.points.find(function (p) {
            return p.id === id;
        }) : null;
        let prepared = null;
        if (measurement) {
            for (let i = 0; i < measurement.points.length; ++i) {
                if (measurement.points[i].id === id) {
                    prepared = measurement.points[i];
                    break;
                }
            }
        }
        const calibration = prepared && prepared.snapshot.chain.acousticCalibration.available ?
            prepared.snapshot.chain.acousticCalibration : null;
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
    // Rereads the preparation after a calibration; the gain and with it the pressure factor may have changed.
    function refreshPreparation(): void {
        if (!visible || !measurement || monitoring)
            return;
        let current = null;
        const list = measurementWorkspace.measurements;
        for (let i = 0; i < list.length; ++i) {
            if (list[i].id === dialog.measurement.id) {
                current = list[i];
                break;
            }
        }
        if (current)
            loadScales(current);
    }
    function loadScales(measurement: var): void {
        dialog.measurement = measurement;
        const suggestions = {};
        if (!backend.remote && measurementState === Core.MeasurementState.Preparing) {
            for (let i = 0; i < measurement.points.length; ++i) {
                const point = measurement.points[i];
                suggestions[point.id] = measurementWorkspace.recordingScaleSuggestion(point.id);
            }
        }
        scaleSuggestions = suggestions;
        const initialScales = {};
        for (let i = 0; i < measurement.points.length; ++i) {
            const point = measurement.points[i];
            const value = Number(dialog.frozenScale(point.id));
            initialScales[point.id] = Number.isFinite(value) && value > 0 ? value : 0;
        }
        scales = initialScales;
    }
    function openFor(measurement) {
        const requestedId = measurement && measurement.id ? measurement.id : "";
        if (requestedId) {
            let typedMeasurement = null;
            for (let i = 0; i < backend.measurements.length; ++i) {
                if (backend.measurements[i].id === requestedId) {
                    typedMeasurement = backend.measurements[i];
                    break;
                }
            }
            if (typedMeasurement)
                measurement = typedMeasurement;
        }
        if (!measurement || !measurement.points)
            return;
        stateOverride = Core.MeasurementState.Unknown;
        frozenRequest = !backend.remote &&
            (measurement.state === Core.MeasurementState.RecordingRequested ||
             measurement.state === Core.MeasurementState.Recorded) ?
            measurementWorkspace.recordingRequest(measurement.id) : {};
        loadScales(measurement);
        confirmation.checked = false;
        eventAudio.checked = false;
        eventBudget.currentIndex = 1;
        diagnostics.checked = false;
        secondsSinceUpdate = 5;
        lastMeasurementUpdate = "";
        archiveInspected = false;
        archiveError = "";
        open();
        scrollToTop();
        syncObservation();
        updateRecording();
    }
    function weightedLevels(point, curve) {
        const peak = qsTr(" / sampled peak: %1").arg(db(point.level("sampledPeak" + curve + "Db"), curve));
        return qsTr("\nCommitted %1 levels:\nLeq: %2%3\nFast: %4 / Slow: %5\nFast maximum: %6 / Slow maximum: %7")
            .arg(curve, db(point.level("leq" + curve + "Db"), curve), peak,
                db(point.level("fast" + curve + "Db"), curve),
                db(point.level("slow" + curve + "Db"), curve),
                db(point.level("fastMaximum" + curve + "Db"), curve),
                db(point.level("slowMaximum" + curve + "Db"), curve));
    }

    // Sound pressure level that a full-scale signal represents for a pressure
    // factor, so the assumption behind an uncalibrated factor stays visible.
    function maxSplAtFullScale(pascalsPerFullScale) {
        const reference = 20e-6;
        return pascalsPerFullScale > 0 ? 20 * Math.log10(pascalsPerFullScale / reference) : NaN;
    }

    objectName: "recordingDialog"
    scrollObjectName: "recordingScroll"
    preferredWidth: 580
    title: monitoring ? qsTr("Starting recording") : qsTr("Start recording")
    subtitle: measurement ? qsTr("%1 · %2").arg(measurement.name, measurement.profile.name) : ""

    onMonitoringChanged: Qt.callLater(function () {
        dialog.scrollToTop();
        dialog.syncObservation();
        dialog.updateRecording();
    })
    onVisibleChanged: {
        syncObservation();
        updateRecording();
    }
    onMeasurementChanged: syncObservation()
    onBackendChanged: syncObservation()
    Component.onDestruction: {
        if (observedMeasurementId)
            backend.releaseRecording(observedMeasurementId, observerId);
    }

    Timer {
        interval: 1000
        repeat: true
        running: dialog.visible && dialog.monitoring

        onTriggered: {
            if (dialog.backend.remote)
                dialog.updateRecording();
            else
                dialog.secondsSinceUpdate += 1;
        }
    }
    Connections {
        function onRecordingsChanged() {
            dialog.updateRecording();
        }

        target: dialog.backend
    }

    Design.Card {
        visible: dialog.localConnectionLost
        Design.SettingRow {
            label: qsTr("Audio capture not connected")
            value: qsTr("Connect it to record levels.")
            Design.Button {
                text: qsTr("Connect")
                enabled: dialog.backend.workerState === Core.ConnectionState.Disconnected || dialog.backend.workerState === Core.ConnectionState.Error
                onClicked: dialog.backend.connectWorker()
            }
        }
    }

    // Setup
    Design.SectionHeader {
        visible: !dialog.monitoring
        text: qsTr("Measurement points")
    }
    Repeater {
        model: dialog.measurement && !dialog.monitoring ? dialog.measurement.points : []

        delegate: Design.Card {
            id: point

            required property var modelData
            readonly property var calibration: modelData.snapshot.chain.acousticCalibration || null
            readonly property var suggestion: dialog.scaleSuggestions[modelData.id] || ({})
            readonly property var source: modelData.snapshot.chain.sourceSnapshot || ({})
            readonly property var location: modelData.snapshot.chain.audienceLocation || ({})

            Design.SettingRow {
                label: point.modelData.snapshot.name
                valueObjectName: "recordingInputDescription"
                value: [!point.source.hasDataChanel ? "" : dialog.backend.inputChannelName(point.source),
                    point.source.hasGain ? qsTr("Gain %1 dB").arg(Formatter.number(point.source.gain, 1)) : ""]
                    .filter(function(part: string): bool { return part.length > 0; }).join(" · ")
            }
            Elements.RangeWarning {
                Layout.bottomMargin: 6
                range: point.modelData.measurementRange
            }
            Design.Divider {}
            Design.SettingRow {
                id: calibrationRow
                readonly property var pointData: point.modelData
                readonly property bool current: calibrationInfo.calibrated
                label: qsTr("Calibration")
                value: calibrationRow.current ? qsTr("Documented") : ""
                valueObjectName: "recordingCalibrationStatus"
                Checks.CalibrationState {
                    id: calibrationInfo
                    calibrationState: String(calibrationRow.pointData.calibrationState || "")
                    preCheckStatus: String(calibrationRow.pointData.preCheckStatus || "")
                    calibrationChanges: String(calibrationRow.pointData.calibrationChanges || "")
                    calibrationUtc: String(calibrationRow.pointData.calibrationUtc || "")
                    quickAlignment: calibrationRow.pointData.quickAlignment === true
                }
                Design.Label {
                    visible: !calibrationRow.current
                    text: calibrationInfo.summary
                    wrapMode: Text.WordWrap
                    color: Design.Theme.danger
                }
                Design.Button {
                    objectName: "recordingCalibrate"
                    visible: !calibrationRow.current
                    text: qsTr("Calibrate…")
                    enabled: !!dialog.measurement &&
                        dialog.measurementState === Core.MeasurementState.Preparing
                    onClicked: dialog.calibrationRequested(point.modelData)
                }
            }
            Design.Divider {}
            Design.SettingRow {
                label: qsTr("Location correction")
                valueObjectName: "recordingLocationCorrection"
                value: point.location.enabled === true && point.location.method === "transfer" ?
                    qsTr("%1 → %2").arg(point.location.measurementLocation || "")
                        .arg(point.location.referenceLocation || "") : qsTr("None")
            }
            Design.Divider {}
            Design.SettingRow {
                label: qsTr("Pressure factor")
                valueObjectName: "recordingPressureScaleSummary"
                value: {
                    const scale = Number(dialog.scales[point.modelData.id]);
                    if (!(scale > 0))
                        return qsTr("Not available. Set a finite source gain.");
                    const spl = dialog.maxSplAtFullScale(scale);
                    const factor = Number.isFinite(spl) ?
                        qsTr("%1 Pa/FS · max SPL %2 dB @ full scale").arg(scale.toPrecision(4))
                            .arg(Formatter.number(spl, 1)) :
                        qsTr("%1 Pa/FS").arg(scale.toPrecision(4));
                    const suggestion = Number(point.suggestion.pascalsPerFullScale);
                    return point.calibration ? qsTr("%1 · from the calibration check").arg(factor) :
                        calibrationRow.current && suggestion > 0 && Math.abs(scale - suggestion) <= suggestion * 1e-12 ?
                            qsTr("%1 · source gain, checked by the pre-check").arg(factor) :
                        qsTr("%1 · not calibrated").arg(factor);
                }
            }
            Design.Disclosure {
                id: manualFactor
                Layout.bottomMargin: 6
                visible: dialog.local && !point.calibration
                enabled: !!dialog.measurement &&
                    dialog.measurementState === Core.MeasurementState.Preparing
                text: qsTr("Set factor manually")
            }
            Design.SettingRow {
                id: manualFactorRow
                property string error: ""
                visible: manualFactor.visible && manualFactor.checked
                label: qsTr("Pascals at full scale")

                // The factor is the source gain; there is no second, recording-only value.
                function apply(): void {
                    const shared = Sources.getByUUid(point.modelData.snapshot.sourceId);
                    const source = shared ? shared.data : null;
                    if (!source || typeof source.applyPressureScale !== "function") {
                        manualFactorRow.error = qsTr("The prepared source is not available.");
                        return;
                    }
                    manualFactorRow.error = source.applyPressureScale(Number(manualFactorField.text)) ? "" :
                        (source.configurationError || qsTr("The source rejected the factor."));
                }

                Design.TextField {
                    id: manualFactorField
                    Accessible.name: qsTr("Pressure factor in pascals per full scale")
                    implicitWidth: 160
                    enabled: manualFactor.enabled
                    objectName: "recordingPressureScale"
                    placeholderText: qsTr("e.g. 2.0")
                    text: {
                        const scale = Number(dialog.scales[point.modelData.id]);
                        return scale > 0 ? String(Number(scale.toPrecision(6))) : "";
                    }

                    validator: DoubleValidator {
                        bottom: 0
                        locale: "C"
                        notation: DoubleValidator.ScientificNotation
                    }
                }
                Design.Label {
                    text: qsTr("Pa/FS")
                    color: Design.Theme.secondary
                }
                Design.Button {
                    objectName: "recordingApplyPressureScale"
                    text: qsTr("Apply to Source")
                    enabled: manualFactor.enabled && manualFactorField.acceptableInput &&
                        Number(manualFactorField.text) > 0
                    onClicked: manualFactorRow.apply()
                }
            }
            Design.Label {
                Layout.fillWidth: true
                Layout.bottomMargin: 6
                visible: manualFactorRow.visible
                objectName: "recordingPressureScaleNote"
                text: manualFactorRow.error.length ? manualFactorRow.error :
                    qsTr("Sets the source gain everywhere, as in Analysis. Pre-checks made with the old gain become outdated.")
                color: manualFactorRow.error.length ? Design.Theme.danger : Design.Theme.secondary
                wrapMode: Text.WordWrap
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
            Design.ComboBox {
                id: eventBudget
                objectName: "eventAudioBudgetMiB"
                implicitWidth: 150
                model: [qsTr("256 MiB"), qsTr("1 GiB"), qsTr("4 GiB"), qsTr("16 GiB")]
                currentIndex: 1
                Accessible.name: qsTr("Event audio budget in MiB")
                readonly property var budgetMiB: [256, 1024, 4096, 16384]
            }
        }
    }
    Design.Disclosure {
        id: notes
        visible: !dialog.monitoring
        text: qsTr("Notes on this profile")
    }
    ColumnLayout {
        Layout.fillWidth: true
        Layout.leftMargin: 18
        visible: notes.visible && notes.checked
        spacing: 6
        Repeater {
            model: dialog.measurement ? dialog.measurement.profile.instructions || [] : []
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
        text: qsTr("I have reviewed this setup. Starting locks it.")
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
            Design.BusyIndicator {
                objectName: "recordingStartIndicator"
                diameter: 24
                running: dialog.connected && !dialog.finished && !dialog.recording.lastError
            }
        }
    }
    Design.Label {
        objectName: "recordingVerifying"
        Layout.fillWidth: true
        visible: dialog.verifying
        wrapMode: Text.WordWrap
        color: Design.Theme.secondary
        text: qsTr("Verifying the recording archive… long recordings take a while.")
    }
    Design.Label {
        Accessible.role: Accessible.AlertMessage
        Layout.fillWidth: true
        color: Design.Theme.danger
        text: dialog.archiveError || (dialog.recording.valid ? dialog.recording.lastError || dialog.recording.error || "" : "") || measurementWorkspace.lastError || dialog.remoteRecordingCommand.message || ""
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
            enabled: dialog.backend.workerState === Core.ConnectionState.Ready
            objectName: "refreshMeasurementRecording"
            text: qsTr("Refresh Status")
            visible: dialog.measurement &&
                (dialog.measurementState === Core.MeasurementState.RecordingRequested ||
                 dialog.measurementState === Core.MeasurementState.Recorded)

            onClicked: dialog.backend.observeRecording(dialog.measurement.id, dialog.observerId)
        }
        Design.Label {
            Layout.fillWidth: true
            color: Design.Theme.secondary
            font.pointSize: Design.Theme.fontSizeBody
            text: dialog.recording.valid ? qsTr("State: %1\nArchive: %2\n%3")
                .arg(dialog.recording.state, dialog.recording.directory, dialog.recording.error || "") :
                qsTr("Waiting for capture confirmation. A start request alone does not confirm that recording has begun.")
            wrapMode: Text.WrapAnywhere
        }
        Repeater {
            model: dialog.recording.valid ? dialog.recording.points : []

            delegate: Design.Label {
                required property recordingPoint modelData

                Layout.fillWidth: true
                color: Design.Theme.secondary
                font.pointSize: Design.Theme.fontSizeBody
                objectName: "recordingPointLevels"
                text: qsTr("%1\nCommitted frames: %2 / dropped input frames: %3\nTechnical input complete: %4 (not calibration acceptance)\nSample rate: %5 Hz / pressure factor: %6 Pa/full scale\nCommitted Z levels, reference 20 uPa:\nLeq: %7 / sampled peak: %8\nFast: %9 / Slow: %10\nFast maximum: %11 / Slow maximum: %12\nInvalid samples: %13 / clipped samples: %14\nC-weighted peak: sampled %15 / LCpeak %16\n%17%18%19")
                    .arg(dialog.measurement ? dialog.measurement.pointName(modelData.id) : modelData.id)
                    .arg(modelData.committedFrames)
                    .arg(modelData.droppedFrames)
                    .arg(modelData.inputComplete)
                    .arg(modelData.sampleRate)
                    .arg(modelData.pascalsPerFullScale)
                    .arg(dialog.db(modelData.leqZDb))
                    .arg(dialog.db(modelData.sampledPeakZDb))
                    .arg(dialog.db(modelData.fastZDb))
                    .arg(dialog.db(modelData.slowZDb))
                    .arg(dialog.db(modelData.fastMaximumZDb))
                    .arg(dialog.db(modelData.slowMaximumZDb))
                    .arg(modelData.invalidSamples)
                    .arg(modelData.clippedSamples)
                    .arg(dialog.db(modelData.lcpeakSampledEstimateDb, "C"))
                    .arg(dialog.db(modelData.lcpeakInterpolatedEstimateDb, "C"))
                    .arg(dialog.halfHourSummary(modelData))
                    .arg(dialog.weightedLevels(modelData, "A"))
                    .arg(dialog.weightedLevels(modelData, "C"))
                wrapMode: Text.WrapAnywhere
            }
        }
        Design.Label {
            Layout.fillWidth: true
            color: Design.Theme.secondary
            font.pointSize: Design.Theme.fontSizeBody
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
            visible: dialog.localMonitoringDisconnected
            enabled: dialog.backend.workerState === Core.ConnectionState.Disconnected || dialog.backend.workerState === Core.ConnectionState.Error
            onClicked: dialog.backend.connectWorker()
        },
        Design.Button {
            objectName: "retryMeasurementRecording"
            highlighted: true
            text: qsTr("Try Again")
            enabled: dialog.backend.workerState === Core.ConnectionState.Ready
            visible: dialog.local && dialog.hasMeasurement &&
                    dialog.measurementState === Core.MeasurementState.RecordingRequested &&
                (!dialog.recording.valid || (!dialog.recording.pendingCommand &&
                    (!dialog.recording.state ||
                     dialog.recording.state === Core.RecordingState.Failed)))

            onClicked: dialog.backend.startRecording(dialog.measurement.id)
        },
        Design.Button {

            enabled: {
                if (dialog.pendingRequestId || dialog.remoteStarting || dialog.remoteRecordingCommand.busy === true ||
                    !dialog.connected || !dialog.backend.workerStatus.measurementRecordingAvailable || !confirmation.checked ||
                    (eventAudio.checked && (!dialog.eventAudioSupported || !dialog.hasEventTrigger || eventBudget.currentIndex < 0)) ||
                    !dialog.measurement || dialog.measurement.points.length <= 0)
                    return false;
                if (dialog.backend.remote)
                    return true;
                for (let i = 0; i < dialog.measurement.points.length; ++i) {
                    const id = dialog.measurement.points[i].id;
                    if (!Number.isFinite(dialog.scales[id]) || dialog.scales[id] <= 0)
                        return false;
                }
                return true;
            }
            highlighted: true
            objectName: "startMeasurementRecording"
            text: qsTr("Start Recording")
            visible: !dialog.monitoring

            onClicked: {
                if (dialog.backend.remote) {
                    dialog.runCommand("prepareRecording", {measurementId: dialog.measurement.id,
                        confirmedUnvalidated: true,
                        eventAudioEnabled: eventAudio.checked,
                        eventAudioBudgetBytes: eventAudio.checked ? eventBudget.budgetMiB[eventBudget.currentIndex] * 1048576 : 1073741824});
                    return;
                }
                const request = measurementWorkspace.prepareRecording(dialog.measurement.id, true,
                    eventAudio.checked,
                    eventAudio.checked ? eventBudget.budgetMiB[eventBudget.currentIndex] * 1048576 : 1073741824);
                if (request.measurementId) {
                    dialog.frozenRequest = request;
                    // Queue the start first: observing the measurement polls the worker, which would
                    // reject a measurement it has not been told to start yet.
                    dialog.backend.startRecordingRequest(request);
                    dialog.stateOverride = Core.MeasurementState.RecordingRequested;
                }
            }
        }
    ]
}
