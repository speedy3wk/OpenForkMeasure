pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Dialog {
    id: dialog
    objectName: "recordingDialog"
    property var worker: null
    property var session: null
    property var scales: ({})
    property var frozenRequest: ({})
    readonly property var shortLeqChoices: [1, 5, 10, 15, 30, 60, 120]
    readonly property var recording: worker && session && worker.recording.sessionId === session.id ? worker.recording : null
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    width: Math.min(parent.width - 48, 620)
    height: Math.min(parent.height - 48, 700)
    title: qsTr("Record individual measurement")
    background: Rectangle { color: dialog.Material.background; radius: 12 }

    function openFor(session) {
        dialog.session = session;
        scales = {};
        frozenRequest = session.state === "recording-requested" || session.state === "recorded" ? measurementWorkspace.recordingRequest(session.id) : {};
        confirmation.checked = false;
        const selectedWindow = Number(frozenRequest.shortLeqWindowMinutes || 1);
        const selectedIndex = shortLeqChoices.indexOf(selectedWindow);
        shortLeqWindow.currentIndex = selectedIndex >= 0 ? selectedIndex : 0;
        open();
        if (worker && worker.connectionState === "ready" && (session.state === "recording-requested" || session.state === "recorded"))
            worker.watchRecording(session.id);
    }
    function frozenScale(id) {
        const point = frozenRequest.points ? frozenRequest.points.find(function(p) { return p.id === id; }) : null;
        const prepared = session ? session.points.find(function(p) { return p.id === id; }) : null;
        const calibration = prepared ? prepared.snapshot.chain.acousticCalibration : null;
        return point ? String(point.pascalsPerFullScale) : calibration ? String(calibration.pascalsPerFullScale) : "";
    }
    function db(value, curve = "Z") {
        if (value === null || value === undefined)
            return qsTr("unavailable");
        return value === "-inf" ? qsTr("silence (-inf)") : Number(value).toFixed(2) + " dB(" + curve + ")";
    }
    function weightedLevels(point, curve) {
        const peak = qsTr(" / sampled peak: %1").arg(db(point["sampledPeak" + curve + "Db"], curve));
        return qsTr("\nCommitted %1 levels:\nLeq: %2%3\nFast: %4 / Slow: %5\nFast maximum: %6 / Slow maximum: %7")
            .arg(curve).arg(db(point["leq" + curve + "Db"], curve))
            .arg(peak).arg(db(point["fast" + curve + "Db"], curve))
            .arg(db(point["slow" + curve + "Db"], curve))
            .arg(db(point["fastMaximum" + curve + "Db"], curve))
            .arg(db(point["slowMaximum" + curve + "Db"], curve));
    }
    function halfHourSummary(point) {
        const windows = point.halfHourLeqA || [];
        if (!windows.length)
            return qsTr("30-minute LAeq(A): no complete clock-aligned interval yet");
        return windows.map(function(window) {
            const value = window.leqADb === null || window.leqADb === undefined
                ? qsTr("not assessable") : db(window.leqADb, "A");
            const warning = window.status === "at-or-above-threshold"
                ? qsTr(" / at-or-above 99 dB threshold")
                : window.status === "below-threshold" ? qsTr(" / below 99 dB") : qsTr(" / incomplete");
            return window.startLocal + " - " + window.endLocal + ": " + value + warning;
        }).join("\n");
    }
    component ActionButton: Button {
        id: action
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        Layout.maximumWidth: scroll.availableWidth
        contentItem: Label {
            text: action.text
            font: action.font
            wrapMode: Text.Wrap
            horizontalAlignment: Text.AlignHCenter
        }
    }

    ScrollView {
        id: scroll
        objectName: "recordingScroll"
        anchors.fill: parent
        clip: true
        contentWidth: availableWidth
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        ColumnLayout {
            width: scroll.availableWidth
            spacing: 10
            Label {
                objectName: "recordingWarning"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("UNVALIDATED: A/C/Z energy, exponential Fast/Slow, sampled peaks and a parabolic peak estimate. No audio or instrument-class certification. Pre/post checks are not automatically accepted.")
                font.bold: true
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("DIN/LevelCheck aids (unvalidated): synchronized 30-minute LAeq(A), 99 dB threshold; interpolated C-weighted peak estimate, 135 dB threshold. No alarm or compliance claim.")
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("Before preparation, select exponential Fast/Slow in the existing Measurement options. A guided acoustic gain adjustment supplies the retained Pa/full-scale factor automatically; repeat its control check first. Otherwise enter independently established sensitivity, not the OSM gain/offset or a calibrator's dB reference. Raw samples are not gain-corrected twice.")
            }
            ActionButton {
                text: qsTr("Connect / start companion")
                enabled: dialog.worker && (dialog.worker.connectionState === "disconnected" || dialog.worker.connectionState === "error")
                onClicked: dialog.worker.connectToWorker(true)
            }
            Repeater {
                model: dialog.session ? dialog.session.points : []
                delegate: ColumnLayout {
                    id: point
                    required property var modelData
                    Layout.fillWidth: true
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.WrapAnywhere
                        text: point.modelData.snapshot.name + "\n" + qsTr("Pre-check: %1 / post-check: %2")
                            .arg(point.modelData.preCheckStatus).arg(point.modelData.postCheckStatus)
                    }
                    TextField {
                        objectName: "recordingPressureScale"
                        Layout.fillWidth: true
                        enabled: dialog.session.state === "preparing"
                        text: dialog.frozenScale(point.modelData.id)
                        placeholderText: qsTr("Pa / full scale (decimal point)")
                        Accessible.name: placeholderText
                        validator: DoubleValidator { bottom: 0; locale: "C"; notation: DoubleValidator.ScientificNotation }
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
                    text: qsTr("Short-term LAeq(A)")
                    Layout.fillWidth: true
                }
                ComboBox {
                    id: shortLeqWindow
                    objectName: "shortLeqWindow"
                    model: [qsTr("1 minute"), qsTr("5 minutes"), qsTr("10 minutes"), qsTr("15 minutes"),
                            qsTr("30 minutes"), qsTr("60 minutes"), qsTr("120 minutes")]
                    Accessible.name: qsTr("Short-term LAeq(A) window")
                }
            }
            CheckBox {
                id: confirmation
                objectName: "confirmRecording"
                Layout.fillWidth: true
                visible: dialog.session && dialog.session.state === "preparing"
                text: qsTr("I confirm these pressure factors and this unvalidated measurement. Requesting recording permanently freezes this preparation and its pre-check history.")
                contentItem: Label {
                    text: confirmation.text
                    font: confirmation.font
                    wrapMode: Text.Wrap
                    leftPadding: confirmation.indicator.width + confirmation.spacing
                }
            }
            ActionButton {
                id: startAction
                objectName: "startSessionRecording"
                text: qsTr("Start unvalidated recording")
                visible: dialog.session && dialog.session.state === "preparing"
                enabled: dialog.worker && dialog.worker.connectionState === "ready" &&
                    dialog.worker.status.sessionRecordingAvailable === true && confirmation.checked &&
                    dialog.session && dialog.session.points.every(function(point) {
                        return Number.isFinite(dialog.scales[point.id]) && dialog.scales[point.id] > 0;
                    })
                onClicked: {
                    const request = measurementWorkspace.prepareRecording(dialog.session.id, dialog.scales, true,
                        dialog.shortLeqChoices[shortLeqWindow.currentIndex]);
                    if (request.sessionId) {
                        dialog.frozenRequest = request;
                        dialog.session = Object.assign({}, dialog.session, {state: "recording-requested"});
                        dialog.worker.startRecording(request);
                    }
                }
            }
            ActionButton {
                objectName: "refreshSessionRecording"
                text: qsTr("Refresh recording state")
                visible: dialog.session && (dialog.session.state === "recording-requested" || dialog.session.state === "recorded")
                enabled: dialog.worker && dialog.worker.connectionState === "ready"
                onClicked: dialog.worker.watchRecording(dialog.session.id)
            }
            ActionButton {
                objectName: "retrySessionRecording"
                text: qsTr("Send frozen start request again")
                visible: dialog.session && dialog.session.state === "recording-requested" && !dialog.recording
                enabled: dialog.worker && dialog.worker.connectionState === "ready"
                onClicked: {
                    const request = measurementWorkspace.recordingRequest(dialog.session.id);
                    if (request.sessionId)
                        dialog.worker.startRecording(request);
                }
            }
            Label {
                objectName: "sessionRecordingStatus"
                Layout.fillWidth: true
                wrapMode: Text.WrapAnywhere
                text: dialog.recording ? qsTr("State: %1 / unvalidated\nArchive: %2\n%3")
                    .arg(dialog.recording.state).arg(dialog.recording.directory).arg(dialog.recording.error || "") :
                    qsTr("No confirmed worker recording state. A requested start is not proof of acquisition.")
            }
            ActionButton {
                objectName: "importRecordedSession"
                text: qsTr("Verify archives for post-checks and evidence report")
                enabled: !!dialog.recording && (dialog.recording.state === "stopped" || dialog.recording.state === "incomplete")
                onClicked: {
                    if (measurementWorkspace.importRecordedSession(dialog.session.id, dialog.recording.directory))
                        dialog.session = Object.assign({}, dialog.session, {state: "recorded"});
                }
            }
            Repeater {
                model: dialog.recording ? dialog.recording.points : []
                delegate: Label {
                    objectName: "recordingPointLevels"
                    required property var modelData
                    Layout.fillWidth: true
                    wrapMode: Text.WrapAnywhere
                    text: qsTr("Point %1\nCommitted frames: %2 / dropped input frames: %3\nTechnical input complete: %4 (not calibration acceptance)\nSample rate: %5 Hz / pressure factor: %6 Pa/full scale")
                        .arg(modelData.id).arg(modelData.committedFrames).arg(modelData.droppedFrames)
                        .arg(modelData.inputComplete).arg(modelData.sampleRate).arg(modelData.pascalsPerFullScale) +
                        "\n" + qsTr("Committed Z levels, reference 20 uPa:\nLeq: %1 / sampled peak: %2\nFast: %3 / Slow: %4\nFast maximum: %5 / Slow maximum: %6\nInvalid samples: %7 / clipped samples: %8")
                            .arg(dialog.db(modelData.leqZDb)).arg(dialog.db(modelData.sampledPeakZDb))
                            .arg(dialog.db(modelData.fastZDb)).arg(dialog.db(modelData.slowZDb))
                            .arg(dialog.db(modelData.fastMaximumZDb)).arg(dialog.db(modelData.slowMaximumZDb))
                            .arg(modelData.invalidSamples).arg(modelData.clippedSamples) +
                        "\n" + qsTr("Short-term LAeq(A), %1 min: %2\nC-weighted peak: sampled %3 / parabolic estimate %4 (%5)\n%6")
                            .arg(modelData.shortLeqWindowMinutes || dialog.frozenRequest.shortLeqWindowMinutes || 1)
                            .arg(dialog.db(modelData.shortLeqADb, "A"))
                            .arg(dialog.db(modelData.lcpeakSampledEstimateDb, "C"))
                            .arg(dialog.db(modelData.lcpeakInterpolatedEstimateDb, "C"))
                            .arg(modelData.lcpeakThresholdExceeded === true ? qsTr("at-or-above 135 dB threshold") :
                                modelData.lcpeakThresholdExceeded === false ? qsTr("below 135 dB threshold") :
                                qsTr("threshold not assessable"))
                            .arg(dialog.halfHourSummary(modelData)) +
                        dialog.weightedLevels(modelData, "A") + dialog.weightedLevels(modelData, "C")
                }
            }
            ActionButton {
                objectName: "stopSessionRecording"
                text: qsTr("Stop recording and retain evidence")
                enabled: dialog.worker && dialog.worker.connectionState === "ready" &&
                    dialog.recording && dialog.recording.state === "recording"
                onClicked: stopConfirmation.open()
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("Original Z energy and A/C energy from the existing OSM filters are recorded before source gain and FFT calibration, not audio. Clipping counters refer to the raw ADC samples, not filter overshoot. Old Z-only archives show A/C as unavailable. Closing this dialog does not stop recording; stop explicitly before quitting. Worker loss never silently resumes a session.")
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WrapAnywhere
                color: Material.color(Material.Red)
                text: measurementWorkspace.lastError || (dialog.worker ? dialog.worker.lastError : "")
            }
            ActionButton { text: qsTr("Close"); onClicked: dialog.close() }
        }
    }
    Dialog {
        id: stopConfirmation
        objectName: "recordingStopConfirmation"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 480)
        height: Math.min(parent.height - 48, 360)
        modal: true
        title: qsTr("Stop this measurement?")
        standardButtons: Dialog.Cancel | Dialog.Ok
        ScrollView {
            id: stopScroll
            anchors.fill: parent
            clip: true
            contentWidth: availableWidth
            Label {
                width: stopScroll.availableWidth
                wrapMode: Text.Wrap
                text: qsTr("Queued samples will be drained and the original archives closed. A new measurement needs a new preparation. No post-check is invented.")
            }
        }
        onAccepted: dialog.worker.stopRecording(dialog.session.id)
    }
}
