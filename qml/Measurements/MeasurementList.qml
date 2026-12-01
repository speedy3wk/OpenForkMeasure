pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import OpenForkMeasure
import OpenForkMeasure as Core
import OpenForkMeasure.Checks as Checks
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Elements as Elements

Item {
    id: pane
    objectName: "measurementList"
    property var job: null
    required property WorkspaceProxy backend
    readonly property WorkspaceProxy measurementWorkspace: backend
    property string pendingRequestId: ""
    property string pendingAction: ""
    property string selectedMeasurementId: ""
    signal measurementSelected(string measurementId)
    signal liveRequested(string measurementId)
    signal stopRequested(string measurementId)
    // Whether the shown measurement can be stopped now; the dashboard knows the recording's state.
    property bool stopAvailable: false
    // Point cards fold their details away, like the measurement cards in the sidebar.
    // The workspace replaces the measurement list on every update, so the choice is
    // kept here, keyed by point id.
    property var expandedPointIds: []
    property var collapsedPointIds: []
    signal historyRequested(string measurementId)
    signal contextWarning(string warning)
    // Ids of the inputs that exist; null while unknown (remote), which flags nothing.
    property var availableSourceIds: null
    signal chooseInputRequested(string jobPointId)
    function setPointExpanded(pointId: string, expanded: bool): void {
        const without = function(ids: var): var {
            return ids.filter(function(id: string): bool { return id !== pointId; });
        };
        pane.expandedPointIds = expanded ? without(pane.expandedPointIds).concat([pointId]) : without(pane.expandedPointIds);
        pane.collapsedPointIds = expanded ? without(pane.collapsedPointIds) : without(pane.collapsedPointIds).concat([pointId]);
    }
    // A point being prepared shows its details; a finished one folds them away until asked.
    function pointExpanded(pointId: string, preparing: bool): bool {
        return pane.expandedPointIds.indexOf(pointId) >= 0 ||
            (preparing && pane.collapsedPointIds.indexOf(pointId) < 0);
    }
    function prepareNew() {
        let count = 0;
        const previous = [];
        if (pane.job) {
            const list = pane.measurementWorkspace.measurements;
            for (let i = 0; i < list.length; ++i) {
                if (list[i].jobId === pane.job.id) {
                    ++count;
                    previous.push(list[i]);
                }
            }
        }
        measurementName.text = pane.job ? qsTr("Measurement %1").arg(count + 1) : "";
        if (!operatorName.text && previous.length)
            operatorName.text = previous[previous.length - 1].operatorName;
        prepareDialog.open();
    }
    // Every command returns a request id; only the reply carrying that id is
    // handled here, so a second pane issuing the same operation is unaffected.
    function runCommand(action: string, args: var): void {
        if (pendingRequestId)
            return;
        pendingAction = action;
        pendingRequestId = backend.call(action, args);
    }
    function resetContext(): void {
        pane.pendingRequestId = "";
        pane.pendingAction = "";
        prepareDialog.close();
        cancelDialog.close();
        gainConfirmation.close();
        recordingDialog.close();
    }
    onBackendChanged: resetContext()
    Connections {
        target: pane.backend
        function onRemoteHostChanged(): void { pane.resetContext(); }
        function onCommandFinished(requestId: string, operation: string, state: string,
                                   error: string, result: var): void {
            if (requestId !== pane.pendingRequestId)
                return;
            pane.pendingRequestId = "";
            if (StateHelpers.command(state) !== Core.CommandState.Completed)
                return;
            if (pane.pendingAction === "prepareMeasurement") {
                const measurementId = (result || {}).measurementId;
                prepareDialog.close();
                if (measurementId)
                    pane.measurementSelected(measurementId);
            } else if (pane.pendingAction === "cancelPreparation") {
                cancelDialog.close();
            } else if (pane.pendingAction === "applyCapturedGain" && gainConfirmation.point) {
                capturedDialog.point = gainConfirmation.point;
                capturedDialog.finishAdjustment(result || {});
            }
        }
    }
    readonly property var measurements: {
        const result = [];
        if (!pane.job)
            return result;
        const list = pane.measurementWorkspace.measurements;
        for (let i = 0; i < list.length; ++i) {
            const m = list[i];
            if (m.jobId === pane.job.id && m.id === pane.selectedMeasurementId)
                result.push(m);
        }
        return result;
    }
    implicitHeight: content.implicitHeight
    implicitWidth: content.implicitWidth
    function setUpRecording(measurement: Measurement): void {
        if (measurement && measurement.state === Core.MeasurementState.Preparing)
            recordingDialog.openFor(measurement);
    }
    function assessmentStatus(status: string): string {
        switch (status) {
        case "under-limit":
            return qsTr("Below limits in the recorded data");
        case "warning":
            return qsTr("Warning level reached");
        case "over-limit":
            return qsTr("Limit exceeded in the recorded data");
        case "not-assessable":
            return qsTr("Assessment unavailable");
        default:
            return status;
        }
    }
    // Reason and next step for an unavailable assessment.
    function assessmentDetail(assessment, recordingEvidence) {
        if (!assessment || assessment.status !== "not-assessable")
            return "";
        const points = assessment.points || [];
        const recordedPoints = (recordingEvidence || {}).points || [];
        const clipped = points.some(function(point) { return point.lowerBound === true; }) ||
            recordedPoints.some(function(point) { return Number(point.clippedSamples) > 0; });
        const incompleteWindow = points.some(function(point) {
            return (point.rules || []).some(function(rule) {
                return (rule.metric === "clock30mA" || rule.metric === "clock30mC") &&
                    rule.window && rule.window.complete === false;
            });
        });
        if (clipped) {
            const details = [qsTr("The input clipped; compliance cannot be confirmed.")];
            if (recordedPoints.some(function(point) {
                    return point.inputComplete === false || Number(point.missingSamples) > 0 ||
                        Number(point.invalidSamples) > 0;
                }))
                details.push(qsTr("Some input data is missing or invalid."));
            if (incompleteWindow)
                details.push(qsTr("The current 30-minute interval is incomplete."));
            details.push(qsTr("Next: reduce the input gain, calibrate again and repeat the measurement."));
            return details.join(" ");
        }
        let reason = "";
        for (const point of points) {
            reason = reason || point.reason || "";
            for (const rule of point.rules || [])
                reason = reason || (rule.status === "not-assessable" ? rule.reason || "" : "");
        }
        reason = reason || assessment.reason || qsTr("Some required values are unavailable.");
        const next = incompleteWindow ?
            qsTr("Next: record a complete clock-aligned 30-minute window to assess this limit.") :
            qsTr("Next: check the input and measurement chain, then record again.");
        return reason + " " + next;
    }
    RecordingTimes { id: recordingTimes }
    function countOf(value: var): real {
        return Number(value || 0);
    }
    // Problems of the recorded input; empty when the input is complete and clean.
    function dataQualityProblems(point: var): list<string> {
        const problems = [];
        if (point.inputComplete === false)
            problems.push(qsTr("input incomplete"));
        if (countOf(point.missingSamples) > 0)
            problems.push(qsTr("%L1 missing samples").arg(countOf(point.missingSamples)));
        if (countOf(point.invalidSamples) > 0)
            problems.push(qsTr("%L1 invalid samples").arg(countOf(point.invalidSamples)));
        if (countOf(point.clippedSamples) > 0)
            problems.push(qsTr("%L1 clipped samples").arg(countOf(point.clippedSamples)));
        if (countOf(point.uncertainIntervals) > 0)
            problems.push(qsTr("%L1 intervals with uncertain timing").arg(countOf(point.uncertainIntervals)));
        if (countOf(point.droppedFrames) > 0)
            problems.push(qsTr("%L1 dropped frames").arg(countOf(point.droppedFrames)));
        return problems;
    }
    function windowCoverage(point: var): string {
        const windows = point.halfHourLeqA || [];
        if (!windows.length)
            return qsTr("No clock-aligned 30-minute windows");
        const complete = windows.filter(function(window: var): bool { return window.complete === true; }).length;
        return qsTr("%1 complete · %2 partial").arg(complete).arg(windows.length - complete);
    }
    // From this deviation on the clock is flagged; windows stay complete up to 1000 ppm.
    readonly property real driftWarningPpm: 200
    function inputClock(point: var): var {
        return ((point.profileLevels || {}).inputClock) || null;
    }
    function driftWarning(point: var): bool {
        const clock = inputClock(point);
        return !!clock && clock.available === true && Math.abs(Number(clock.driftPpm)) > driftWarningPpm;
    }
    function driftText(point: var): string {
        const clock = inputClock(point);
        if (!clock)
            return qsTr("Not recorded for this measurement");
        if (clock.available !== true)
            return qsTr("Not determined (needs at least 5 minutes of continuous timing)");
        const ppm = Number(clock.driftPpm);
        const perHour = ppm * 3600e-6;
        return qsTr("%1 ppm · %2 s per hour · effective %3 Hz")
            .arg((ppm >= 0 ? "+" : "") + ppm.toFixed(1))
            .arg((perHour >= 0 ? "+" : "") + perHour.toFixed(2))
            .arg(Number(clock.effectiveSampleRate).toLocaleString(Qt.locale(), 'f', 1)) +
            (driftWarning(point) ? qsTr(" · unusually large") : "");
    }
    // The frozen recording evidence of one point; empty while the measurement is not recorded.
    function recordedPoint(measurement: Measurement, id: string): recordingPoint {
        if (!measurement)
            return ({});
        const points = measurement.recordingEvidence.points;
        for (let i = 0; i < points.length; ++i) {
            if (points[i].id === id)
                return points[i];
        }
        return ({});
    }
    function formatTime(iso) {
        const date = new Date(iso);
        return isNaN(date.getTime()) ? "" : date.toLocaleString(Qt.locale(), Locale.ShortFormat);
    }
    function levelText(value) {
        if (value === "-inf")
            return "-inf";
        return typeof value === "number" && Number.isFinite(value) ? value.toFixed(1) : qsTr("unavailable");
    }
    function latestCheck(point, phase) {
        const checks = point.checks || [];
        for (let i = checks.length - 1; i >= 0; --i) {
            const check = checks[i];
            const observation = check.observation || {};
            if (observation.phase !== phase || check.outdated)
                continue;
            if (!observation.levelsAvailable)
                return qsTr("Captured check · reading unavailable");
            return qsTr("Captured check · %1 dB · deviation %2 dB%3")
                .arg(levelText(observation.evidence.leqDb))
                .arg(levelText(observation.evidence.deviationDb))
                .arg(observation.inputComplete ? "" : qsTr(" · incomplete"));
        }
        return "";
    }
    // Locally the calibration belongs to the source and applies wherever the unchanged source is used;
    // a remote controller documents a check for this measurement point.
    function calibrate(point: var): void {
        if (pane.backend.remote)
            capturedDialog.openFor(point, "pre");
        else
            capturedDialog.openForSource(String(point.snapshot.sourceId), String(point.snapshot.name));
    }
    // Latest valid captured pre-check whose deviation is large enough to justify a gain change.
    function gainCorrectionCheck(point: measurementPoint): fieldCheck {
        const checks = point.checks || [];
        for (let i = checks.length - 1; i >= 0; --i) {
            const check = checks[i];
            const o = check.observation || {};
            const hasSuggestion = o.hasSuggestedGain === undefined ?
                o.suggestedGainDb !== undefined : o.hasSuggestedGain;
            if (!check.outdated && o.phase === "pre" && o.inputComplete &&
                o.levelsAvailable && o.stabilityAvailable && hasSuggestion &&
                Math.abs(o.evidence ? o.evidence.deviationDb : 0) >= 0.1)
                return check;
        }
        return ({});
    }
    function locationSummary(point: measurementPoint): string {
        const location = point.snapshot.chain.audienceLocation || {};
        if (location.enabled !== true)
            return location.enabled === false ? qsTr("Correction not applied") : qsTr("No location correction");
        return qsTr("Applied correction · %1 → %2")
            .arg(location.measurementLocation || "").arg(location.referenceLocation || "");
    }
    function measurementStateText(state: int): string {
        switch (state) {
        case Core.MeasurementState.Preparing: return qsTr("Preparation - not recording");
        case Core.MeasurementState.Cancelled: return qsTr("Cancelled");
        case Core.MeasurementState.Recorded: return qsTr("Recording imported - archive checked");
        case Core.MeasurementState.RecordingRequested: return qsTr("Start requested - waiting for capture");
        default: return qsTr("Unknown measurement state");
        }
    }
    function recordingStateText(measurement: Measurement): string {
        if (measurement.state !== Core.MeasurementState.RecordingRequested)
            return measurementStateText(measurement.state);
        if (backend.workerState !== Core.ConnectionState.Ready)
            return qsTr("Recording state unknown - reconnect audio capture");
        const recording = backend.recordings.forMeasurement(measurement.id);
        if (!recording.valid)
            return qsTr("Start requested - open live measurement to check capture");
        switch (recording.state) {
        case Core.RecordingState.Starting: return qsTr("Starting recording");
        case Core.RecordingState.Recording: return qsTr("Recording");
        case Core.RecordingState.Stopped: return qsTr("Stopped - review recording");
        case Core.RecordingState.Incomplete: return qsTr("Incomplete - review recording");
        case Core.RecordingState.Failed: return qsTr("Recording failed");
        case Core.RecordingState.Interrupted: return qsTr("Interrupted - review recording");
        default: return qsTr("Unknown recording state");
        }
    }


    ColumnLayout {
        id: content
        anchors.fill: parent
        spacing: 16
        Repeater {
            model: pane.measurements
            delegate: ColumnLayout {
                id: measurementFrame
                required property Measurement modelData
                readonly property bool preparing: modelData.state === Core.MeasurementState.Preparing
                readonly property bool recorded: modelData.state === Core.MeasurementState.Recorded
                Layout.fillWidth: true
                spacing: 12
                Design.Card {
                    verticalPadding: 14
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 16
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 4
                            RowLayout {
                                spacing: 8
                                Rectangle {
                                    implicitWidth: 8
                                    implicitHeight: 8
                                    radius: Design.Theme.radiusSmall
                                    color: measurementFrame.preparing ? Design.Theme.warning :
                                        measurementFrame.recorded ? Design.Theme.positive :
                                        measurementFrame.modelData.state === Core.MeasurementState.Cancelled ?
                                            Design.Theme.secondary : Design.Theme.danger
                                }
                                Design.Label {
                                    Layout.fillWidth: true
                                    text: pane.recordingStateText(measurementFrame.modelData)
                                    font.weight: Font.DemiBold
                                    wrapMode: Text.WordWrap
                                }
                            }
                            Design.Label {
                                objectName: "preparedMeasurementProfile"
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                text: qsTr("%1 · revision %2").arg(measurementFrame.modelData.profile.name)
                                    .arg(measurementFrame.modelData.profile.revision) +
                                    (measurementFrame.modelData.profile.templateId ?
                                        qsTr(" · template version %1").arg(measurementFrame.modelData.profile.templateRevision) : "")
                                color: Design.Theme.secondary
                            }
                            Design.Label {
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                text: qsTr("%1 · prepared %2").arg(measurementFrame.modelData.operatorName)
                                    .arg(pane.formatTime(measurementFrame.modelData.createdUtc))
                                color: Design.Theme.secondary
                            }
                            // The recording spans every point of the measurement, so it is stated once here.
                            Design.Label {
                                objectName: "measurementRecordedSpan"
                                Layout.fillWidth: true
                                visible: measurementFrame.recorded
                                wrapMode: Text.WordWrap
                                color: Design.Theme.secondary
                                text: measurementFrame.recorded ? qsTr("Recorded %1").arg(recordingTimes.span(
                                    measurementFrame.modelData.recordingEvidence.startedUtc,
                                    measurementFrame.modelData.recordingEvidence.endedUtc)) : ""
                            }
                            Design.Label {
                                objectName: "measurementAssessment"
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                visible: measurementFrame.recorded
                                text: pane.assessmentStatus(measurementFrame.modelData.profileAssessment.status)
                            }
                            Design.Label {
                                objectName: "measurementAssessmentDetail"
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                visible: measurementFrame.recorded && text.length > 0
                                color: Design.Theme.secondary
                                text: measurementFrame.recorded ? pane.assessmentDetail(
                                    measurementFrame.modelData.profileAssessment, measurementFrame.modelData.recordingEvidence) : ""
                            }
                        }
                        ColumnLayout {
                            Layout.alignment: Qt.AlignTop
                            spacing: 8
                            Design.Button {
                                objectName: "measurementRecording"
                                Layout.fillWidth: true
                                highlighted: true
                                text: measurementFrame.preparing ? qsTr("Set Up Recording…") :
                                    measurementFrame.recorded ? qsTr("Open History") : qsTr("Open Live")
                                enabled: measurementFrame.modelData.state !== Core.MeasurementState.Cancelled
                                onClicked: {
                                    if (measurementFrame.preparing)
                                        recordingDialog.openFor(measurementFrame.modelData);
                                    else if (measurementFrame.recorded)
                                        pane.historyRequested(measurementFrame.modelData.id);
                                    else
                                        pane.liveRequested(measurementFrame.modelData.id);
                                }
                            }
                            Design.Button {
                                objectName: "measurementStopRecording"
                                Layout.fillWidth: true
                                text: qsTr("Stop Recording…")
                                destructive: true
                                visible: measurementFrame.modelData.state === Core.MeasurementState.RecordingRequested
                                enabled: pane.stopAvailable
                                onClicked: pane.stopRequested(measurementFrame.modelData.id)
                            }
                        }
                    }
                }
                Design.SectionHeader {
                    Layout.topMargin: 8
                    text: qsTr("Measurement points")
                }
                Repeater {
                    model: measurementFrame.modelData.points
                    delegate: Design.Card {
                        id: measurementPoint
                        objectName: "measurementPointCard"
                        required property measurementPoint modelData
                        readonly property fieldCheck gainCheck: {
                            const method = pane ? pane.gainCorrectionCheck : null;
                            return typeof method === "function" ? method.call(pane, modelData) : ({});
                        }
                        readonly property bool preparing: measurementFrame?.preparing ?? false
                        readonly property bool recorded: measurementFrame?.recorded ?? false
                        // Only a preparation records from its input; a recorded or cancelled point keeps its frozen snapshot.
                        readonly property bool inputUnavailable: preparing && !!pane && pane.availableSourceIds !== null &&
                            pane.availableSourceIds.indexOf(String(modelData.snapshot.sourceId).replace(/[{}]/g, "")) < 0
                        readonly property bool expanded: {
                            const method = pane ? pane.pointExpanded : null;
                            return typeof method === "function" ?
                                method.call(pane, String(modelData.id), preparing) : false;
                        }
                        readonly property recordingPoint recordedPoint: {
                            if (!measurementFrame || !pane)
                                return ({});
                            return pane.recordedPoint(measurementFrame.modelData, String(modelData.id));
                        }
                        readonly property list<string> qualityProblems: {
                            return pane ? pane.dataQualityProblems(recordedPoint) : [];
                        }
                        verticalPadding: 8
                        RowLayout {
                            Layout.fillWidth: true
                            Layout.topMargin: 6
                            Layout.bottomMargin: 4
                            spacing: 4
                            Design.Disclosure {
                                objectName: "measurementPointDisclosure"
                                checked: measurementPoint.expanded
                                Accessible.name: measurementPoint.expanded ?
                                    qsTr("Hide point details") : qsTr("Show point details")
                                onClicked: pane.setPointExpanded(String(measurementPoint.modelData.id),
                                    !measurementPoint.expanded)
                            }
                            Design.Label {
                                Layout.fillWidth: true
                                text: measurementPoint.modelData.snapshot.name
                                font.weight: Font.DemiBold
                                wrapMode: Text.WordWrap
                            }
                            Design.Label {
                                objectName: "measurementPointInputUnavailable"
                                visible: measurementPoint.inputUnavailable
                                text: qsTr("Input unavailable. Choose a new one.")
                                font.pointSize: Design.Theme.fontSizeCaption
                                color: Design.Theme.danger
                            }
                            Design.Button {
                                objectName: "measurementPointChooseInput"
                                visible: measurementPoint.inputUnavailable
                                text: qsTr("Choose input…")
                                font.pointSize: Design.Theme.fontSizeCaption
                                implicitWidth: implicitContentWidth + leftPadding + rightPadding
                                implicitHeight: Design.Theme.controlHeightSmall
                                leftPadding: 8
                                rightPadding: 8
                                topPadding: 2
                                bottomPadding: 2
                                onClicked: pane.chooseInputRequested(String(measurementPoint.modelData.jobPointId))
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            visible: measurementPoint.expanded
                            spacing: 0
                            Design.Divider {}
                            Design.SettingRow {
                                id: preCalibrationRow
                                readonly property bool calibrated: calibration.calibrated
                                readonly property string captured: {
                                    const method = pane ? pane.latestCheck : null;
                                    return typeof method === "function" ?
                                        method.call(pane, measurementPoint.modelData, "pre") : "";
                                }
                                label: qsTr("Calibration")
                                value: measurementPoint.preparing ?
                                    (preCalibrationRow.calibrated ? (preCalibrationRow.captured || calibration.summary) : "") :
                                    (preCalibrationRow.captured || (calibration.calibrated ? qsTr("Pre-check documented") :
                                        qsTr("No pre-check documented")))
                                Checks.CalibrationState {
                                    id: calibration
                                    calibrationState: String(measurementPoint.modelData.calibrationState || "")
                                    preCheckStatus: String(measurementPoint.modelData.preCheckStatus || "")
                                    calibrationChanges: String(measurementPoint.modelData.calibrationChanges || "")
                                    calibrationUtc: String(measurementPoint.modelData.calibrationUtc || "")
                                    quickAlignment: measurementPoint.modelData.quickAlignment === true
                                }
                                Design.Button {
                                    objectName: "applyAcousticGain"
                                    text: qsTr("Apply Gain…")
                                    visible: measurementPoint.preparing && measurementPoint.gainCheck.id.length > 0
                                    onClicked: {
                                        gainConfirmation.point = measurementPoint.modelData;
                                        gainConfirmation.checkId = measurementPoint.gainCheck.id;
                                        gainConfirmation.proposedGainDb = measurementPoint.gainCheck.observation.suggestedGainDb;
                                        gainConfirmation.open();
                                    }
                                }
                                Design.Label {
                                    objectName: "preCheckMissing"
                                    visible: measurementPoint.preparing && !preCalibrationRow.calibrated
                                    text: calibration.summary
                                    wrapMode: Text.WordWrap
                                    color: Design.Theme.danger
                                }
                                Design.Button {
                                    objectName: "capturedPreCheck"
                                    text: calibration.calibrated ? qsTr("Check Again…") : qsTr("Calibrate…")
                                    visible: measurementPoint.preparing
                                    enabled: pane.measurementWorkspace.ready && !capturedDialog.busy && !locationDialog.busy
                                    onClicked: {
                                        locationDialog.close();
                                        pane.calibrate(measurementPoint.modelData);
                                    }
                                }
                            }
                            Elements.RangeWarning {
                                Layout.bottomMargin: 8
                                range: measurementPoint.preparing ? measurementPoint.modelData.measurementRange : null
                            }
                            Design.Divider { visible: measurementPoint.recorded }
                            Design.SettingRow {
                                visible: measurementPoint.recorded
                                label: qsTr("Post-check")
                                value: {
                                    const method = pane ? pane.latestCheck : null;
                                    const text = typeof method === "function" ?
                                        method.call(pane, measurementPoint.modelData, "post") : "";
                                    return text || qsTr("No post-check documented");
                                }
                                Design.Button {
                                    objectName: "capturedPostCheck"
                                    text: qsTr("Check…")
                                    enabled: pane.measurementWorkspace.ready && !capturedDialog.busy && !locationDialog.busy
                                    onClicked: {
                                        locationDialog.close();
                                        capturedDialog.openFor(measurementPoint.modelData, "post");
                                    }
                                }
                            }
                            // The recorded facts of this point; the recording's own span is stated once
                            // on the measurement card, because it covers every point.
                            Design.Divider { visible: measurementPoint.recorded }
                            Design.SettingRow {
                                visible: measurementPoint.recorded
                                label: qsTr("Input")
                                valueObjectName: "recordingInput"
                                value: qsTr("%1 kHz").arg(Number(measurementPoint.recordedPoint.sampleRate) / 1000)
                            }
                            Design.Divider { visible: measurementPoint.recorded }
                            Design.SettingRow {
                                visible: measurementPoint.recorded
                                label: qsTr("Data quality")
                                valueObjectName: "recordingDataQuality"
                                value: measurementPoint.qualityProblems.length ? measurementPoint.qualityProblems.join(" · ") :
                                    qsTr("Complete input · no gaps, invalid or clipped samples")
                                valueColor: measurementPoint.qualityProblems.length ? Design.Theme.warning : Design.Theme.secondary
                            }
                            Design.Divider { visible: measurementPoint.recorded }
                            Design.SettingRow {
                                visible: measurementPoint.recorded
                                label: qsTr("30-minute windows")
                                valueObjectName: "recordingWindows"
                                value: {
                                    const method = pane ? pane.windowCoverage : null;
                                    return typeof method === "function" ?
                                        method.call(pane, measurementPoint.recordedPoint) : "";
                                }
                            }
                            Design.Divider { visible: measurementPoint.recorded }
                            Design.SettingRow {
                                visible: measurementPoint.recorded
                                label: qsTr("Input clock against system clock")
                                valueObjectName: "recordingInputClock"
                                value: {
                                    const method = pane ? pane.driftText : null;
                                    return typeof method === "function" ?
                                        method.call(pane, measurementPoint.recordedPoint) : "";
                                }
                                valueColor: {
                                    const method = pane ? pane.driftWarning : null;
                                    return typeof method === "function" &&
                                        method.call(pane, measurementPoint.recordedPoint) ?
                                            Design.Theme.warning : Design.Theme.secondary;
                                }
                            }
                            Design.Divider {}
                            Design.SettingRow {
                                label: qsTr("Location correction")
                                value: {
                                    const method = pane ? pane.locationSummary : null;
                                    return typeof method === "function" ?
                                        method.call(pane, measurementPoint.modelData) : "";
                                }
                                valueObjectName: "measurementPointLocationStatus"
                                Design.Switch {
                                    objectName: "useLocationCorrection"
                                    visible: (measurementPoint.modelData.snapshot.chain.audienceLocation || {}).enabled !== undefined
                                    checked: (measurementPoint.modelData.snapshot.chain.audienceLocation || {}).enabled === true
                                    enabled: measurementPoint.preparing && !capturedDialog.busy && !locationDialog.busy
                                    Accessible.name: qsTr("Apply location correction")
                                    onClicked: pane.runCommand("setLocationEnabled",
                                        {measurementPointId: measurementPoint.modelData.id, enabled: checked})
                                }
                                Design.Button {
                                    objectName: "determineLocationCorrection"
                                    text: qsTr("Determine…")
                                    visible: measurementPoint.preparing
                                    enabled: pane.measurementWorkspace.ready && !capturedDialog.busy && !locationDialog.busy
                                    onClicked: {
                                        capturedDialog.close();
                                        locationDialog.openFor(measurementPoint.modelData);
                                    }
                                }
                            }
                            Design.Divider {}
                            RowLayout {
                                Layout.fillWidth: true
                                Layout.topMargin: 2
                                Layout.bottomMargin: 2
                                Design.Disclosure {
                                    id: checkHistory
                                    text: qsTr("Equipment & history")
                                }
                                Item { Layout.fillWidth: true }
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                Layout.leftMargin: 18
                                Layout.bottomMargin: 8
                                visible: checkHistory.checked
                                spacing: 8
                                Design.Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    text: qsTr("Microphone: %1\nInterface: %2\nCalibrator: %3")
                                        .arg(measurementPoint.modelData.snapshot.chain.microphone)
                                        .arg(measurementPoint.modelData.snapshot.chain.interface)
                                        .arg(measurementPoint.modelData.snapshot.chain.calibrator)
                                    color: Design.Theme.secondary
                                }
                                Repeater {
                                    model: measurementPoint.modelData.checks
                                    delegate: ColumnLayout {
                                        id: checkRecord
                                        required property fieldCheck modelData
                                        readonly property fieldCheckObservation observation: modelData.observation
                                        Layout.fillWidth: true
                                        spacing: 4
                                        Design.Divider {}
                                        Design.Label {
                                            Layout.fillWidth: true
                                            text: (checkRecord.observation.phase === "post" ? qsTr("Post-check") : qsTr("Pre-check")) + " · " +
                                                pane.formatTime(checkRecord.observation.observedUtc)
                                            font.weight: Font.DemiBold
                                            wrapMode: Text.WordWrap
                                        }
                                        Design.Label {
                                            Layout.fillWidth: true
                                            wrapMode: Text.WrapAnywhere
                                            color: Design.Theme.secondary
                                            text: qsTr("Reference %1 dB · reading %2 dB · deviation %3 dB · stability %4 dB\n%5 s · %6 samples · clipped %7 · invalid %8\nOperator: %9 · protocol: %10\nInput: %11\nDigest: %12")
                                                    .arg(checkRecord.observation.evidence.referenceDb)
                                                    .arg(checkRecord.observation.levelsAvailable ? Number(checkRecord.observation.evidence.leqDb).toFixed(2) : qsTr("unavailable"))
                                                    .arg(checkRecord.observation.levelsAvailable ? Number(checkRecord.observation.evidence.deviationDb).toFixed(2) : qsTr("unavailable"))
                                                    .arg(checkRecord.observation.stabilityAvailable ? Number(checkRecord.observation.evidence.stabilityRangeDb).toFixed(2) : qsTr("unavailable"))
                                                    .arg(checkRecord.observation.durationSeconds)
                                                    .arg(checkRecord.observation.evidence.sampleCount)
                                                    .arg(checkRecord.observation.evidence.clippedSampleCount)
                                                    .arg(checkRecord.observation.evidence.invalidSampleCount)
                                                    .arg(checkRecord.observation.operatorName)
                                                    .arg(checkRecord.observation.evidenceReference)
                                                    .arg(checkRecord.observation.inputComplete ? qsTr("complete (observation, not a pass/fail result)") : qsTr("incomplete"))
                                                    .arg(checkRecord.observation.capturedDigest)
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    Layout.topMargin: 4
                    Design.Button {
                        objectName: "prepareReport"
                        text: qsTr("Export Report…")
                        enabled: pane.backend.ready &&
                            measurementFrame.modelData.state !== Core.MeasurementState.RecordingRequested
                        onClicked: reportDialog.openReport(measurementFrame.modelData.id, measurementFrame.recorded)
                    }
                    Item { Layout.fillWidth: true }
                    Design.Button {
                        text: qsTr("Cancel Measurement…")
                        destructive: true
                        visible: measurementFrame.preparing
                        enabled: pane.measurementWorkspace.ready
                        onClicked: {
                            cancelDialog.measurementId = measurementFrame.modelData.id;
                            cancelDialog.open();
                        }
                    }
                }
            }
        }
    }

    Design.Dialog {
        id: calibrationSheet
        objectName: "calibrationSheet"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent.width - 32, 580)
        height: Math.min(parent.height - 32, capturedDialog.implicitHeight)
        modal: true
        padding: 0
        closePolicy: Popup.NoAutoClose
        background: Rectangle { color: "transparent"; radius: Design.Theme.radiusXLarge }
        Overlay.modal: Rectangle { color: Design.Theme.scrim }
        contentItem: Checks.CapturedCheck {
            id: capturedDialog
            backend: pane.backend
            maximumHeight: Math.max(160, Math.min(680, calibrationSheet.parent.height - 32))
            onOpened: calibrationSheet.open()
            onClosed: {
                calibrationSheet.close();
                recordingDialog.refreshPreparation();
            }
            onContextWarning: function(warning: string): void { pane.contextWarning(warning); }
        }
    }

    Design.Dialog {
        id: locationSheet
        objectName: "locationCorrectionSheet"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent.width - 32, 580)
        height: Math.min(parent.height - 32, locationDialog.implicitHeight)
        modal: true
        padding: 0
        closePolicy: Popup.NoAutoClose
        background: Rectangle { color: "transparent"; radius: Design.Theme.radiusXLarge }
        Overlay.modal: Rectangle { color: Design.Theme.scrim }
        contentItem: Checks.LocationCheck {
            id: locationDialog
            backend: pane.backend
            maximumHeight: Math.max(160, Math.min(680, locationSheet.parent.height - 32))
            onOpened: locationSheet.open()
            onClosed: locationSheet.close()
            onContextWarning: function(warning: string): void { pane.contextWarning(warning); }
        }
    }

    Design.Sheet {
        id: gainConfirmation
        objectName: "acousticGainConfirmation"
        property measurementPoint point: ({})
        property string checkId: ""
        property real proposedGainDb: 0
        title: qsTr("Apply gain correction?")
        preferredWidth: 460
        Design.Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("The input gain of this measurement changes by %1 dB. Earlier calibration checks become outdated, so the calibration is checked again before recording.")
                .arg(gainConfirmation.proposedGainDb.toFixed(2))
        }
        actions: [
            Design.Button { text: qsTr("Cancel"); onClicked: gainConfirmation.close() },
            Design.Button {
                objectName: "confirmAcousticGain"
                text: qsTr("Apply and Recheck")
                highlighted: true
                enabled: !pane.pendingRequestId && !capturedDialog.busy && !locationDialog.busy
                onClicked: {
                    if (pane.backend.remote) {
                        pane.runCommand("applyCapturedGain", {measurementPointId: gainConfirmation.point.id,
                            checkId: gainConfirmation.checkId, confirmed: true});
                        gainConfirmation.close();
                        return;
                    }
                    const measurement = pane.backend.applyCapturedGain(
                        gainConfirmation.point.id, gainConfirmation.checkId, true);
                    if (measurement.id) {
                        gainConfirmation.close();
                        capturedDialog.point = gainConfirmation.point;
                        capturedDialog.finishAdjustment(measurement);
                    }
                }
            }
        ]
    }
    ExportSheet {
        id: reportDialog
        backend: pane.backend
    }
    Recording {
        id: recordingDialog
        backend: pane.backend
        onRecordingStarted: function(measurementId) {
            recordingDialog.close();
            pane.liveRequested(measurementId);
        }
        onCalibrationRequested: function(point: var): void { pane.calibrate(point); }
    }

    Design.Sheet {
        id: prepareDialog
        objectName: "prepareDialog"
        title: qsTr("New measurement")
        subtitle: !pane.job ? "" : (pane.job.points || []).length === 1 ?
            qsTr("Uses the profile and the measurement point of “%1”. Calibration is done per measurement; recording starts later.").arg(pane.job.name) :
            qsTr("Uses the profile and the %1 measurement points of “%2”. Calibration is done per measurement; recording starts later.").arg((pane.job.points || []).length).arg(pane.job.name)
        preferredWidth: 480
        // A dialog starts without the error of an earlier action.
        onAboutToShow: pane.measurementWorkspace.clearError()
        onOpened: {
            measurementName.forceActiveFocus();
            measurementName.selectAll();
        }
        Design.SectionHeader { text: qsTr("Name") }
        Design.TextField {
            id: measurementName
            objectName: "measurementName"
            placeholderText: qsTr("Measurement name")
            Accessible.name: placeholderText
            Layout.fillWidth: true
            maximumLength: 200
        }
        Design.SectionHeader { text: qsTr("Operator") }
        Design.TextField {
            id: operatorName
            objectName: "operatorName"
            placeholderText: qsTr("Name or initials")
            Accessible.name: qsTr("Operator identification")
            Layout.fillWidth: true
            maximumLength: 200
            onAccepted: confirmPreparation.clicked()
        }
        Design.Label {
            text: pane.measurementWorkspace.lastError
            visible: text.length > 0
            color: Design.Theme.danger
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
        }
        actions: [
            Design.Button {
                text: qsTr("Cancel")
                onClicked: prepareDialog.close()
            },
            Design.Button {
                id: confirmPreparation
                objectName: "confirmPreparation"
                text: qsTr("Create")
                highlighted: true
                enabled: !pane.pendingRequestId && !!pane.job && measurementName.text.trim().length > 0 && operatorName.text.trim().length > 0
                onClicked: {
                    if (!enabled)
                        return;
                    if (pane.backend.remote) {
                        pane.runCommand("prepareMeasurement", {jobId: pane.job.id, name: measurementName.text,
                                                          operatorName: operatorName.text});
                        return;
                    }
                    if (pane.backend.prepareMeasurement(pane.job.id, measurementName.text, operatorName.text)) {
                        pane.measurementSelected(pane.measurementWorkspace.measurements[pane.measurementWorkspace.measurements.length - 1].id);
                        measurementName.clear();
                        prepareDialog.close();
                    }
                }
            }
        ]
    }

    Design.Sheet {
        id: cancelDialog
        objectName: "cancelPreparationDialog"
        property string measurementId: ""
        title: qsTr("Cancel this measurement?")
        subtitle: qsTr("The measurement stays in the list as cancelled, together with its checks. Nothing is deleted.")
        preferredWidth: 460
        onAboutToShow: pane.measurementWorkspace.clearError()
        onOpened: cancellationReason.forceActiveFocus()
        Design.SectionHeader { text: qsTr("Reason (optional)") }
        Design.TextField {
            id: cancellationReason
            placeholderText: qsTr("e.g. Show cancelled")
            Accessible.name: qsTr("Reason")
            Layout.fillWidth: true
            maximumLength: 1000
        }
        Design.Label {
            text: pane.measurementWorkspace.lastError
            visible: text.length > 0
            color: Design.Theme.danger
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
        }
        actions: [
            Design.Button {
                text: qsTr("Keep")
                onClicked: cancelDialog.close()
            },
            Design.Button {
                text: qsTr("Cancel Measurement")
                highlighted: true
                destructive: true
                onClicked: {
                    if (pane.backend.remote) {
                        pane.runCommand("cancelPreparation", {measurementId: cancelDialog.measurementId, reason: cancellationReason.text});
                        return;
                    }
                    if (pane.backend.cancelPreparation(cancelDialog.measurementId, cancellationReason.text)) {
                        cancellationReason.clear();
                        cancelDialog.close();
                    }
                }
            }
        ]
    }
}
