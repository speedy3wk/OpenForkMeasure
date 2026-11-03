pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Dialog {
    id: dialog

    readonly property string captureState: {
        if (!connected)
            return qsTr("Connection lost - recording state unknown");
        if (secondsSinceUpdate >= 5 && recording && recording.state === "recording")
            return qsTr("Waiting for updated levels - last values shown");
        if (!recording)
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
        default:
            return qsTr("Unknown recording state");
        }
    }
    readonly property bool connected: !!worker && worker.connectionState === "ready"
    readonly property bool current: connected && !!recording && recording.state === "recording" && secondsSinceUpdate < 5
    readonly property bool finished: !!recording && (recording.state === "stopped" || recording.state === "incomplete" || recording.state === "failed" || recording.state === "interrupted")
    property var frozenRequest: ({})
    readonly property bool monitoring: !!session && session.state !== "preparing"
    readonly property var recording: worker && session && worker.recording.sessionId === session.id ? worker.recording : null
    property var scales: ({})
    property int secondsSinceUpdate: 0
    property var session: null
    readonly property var shortLeqChoices: [1, 5, 10, 15, 30, 60, 120]
    property var worker: null
    readonly property var profileAssessment: monitoring && session && session.profile.kind === "audience" && recording ? measurementWorkspace.assessRecording(session.id, recording.points, current) : ({})

    signal reportRequested(string sessionId)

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
        return point ? String(point.pascalsPerFullScale) : calibration ? String(calibration.pascalsPerFullScale) : "";
    }
    function halfHourSummary(point) {
        const windows = point.halfHourLeqA || [];
        if (!windows.length)
            return qsTr("30-minute LAeq(A): no complete clock-aligned interval yet");
        return windows.map(function (window) {
            const value = window.leqADb === null || window.leqADb === undefined ? qsTr("not assessable") : db(window.leqADb, "A");
            const warning = window.status === "at-or-above-threshold" ? qsTr(" / at-or-above 99 dB threshold") : window.status === "below-threshold" ? qsTr(" / below 99 dB") : qsTr(" / incomplete");
            return window.startLocal + " - " + window.endLocal + ": " + value + warning;
        }).join("\n");
    }
    function openFor(session) {
        dialog.session = session;
        scales = {};
        frozenRequest = session.state === "recording-requested" || session.state === "recorded" ? measurementWorkspace.recordingRequest(session.id) : {};
        confirmation.checked = false;
        diagnostics.checked = false;
        secondsSinceUpdate = 0;
        const selectedWindow = Number(frozenRequest.shortLeqWindowMinutes || 1);
        const selectedIndex = shortLeqChoices.indexOf(selectedWindow);
        shortLeqWindow.currentIndex = selectedIndex >= 0 ? selectedIndex : 0;
        open();
        scroll.contentItem.contentY = 0;
        if (worker && worker.connectionState === "ready" && (session.state === "recording-requested" || session.state === "recorded"))
            worker.watchRecording(session.id);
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
        color: dialog.Material.backgroundColor
        radius: dialog.monitoring ? 0 : 12
    }
    footer: Pane {
        padding: 12

        background: Rectangle {
            color: dialog.Material.theme === Material.Dark ? "#22242A" : "#F4F6FA"
        }

        ColumnLayout {
            spacing: 6
            width: parent.width

            Label {
                Accessible.role: Accessible.AlertMessage
                Layout.fillWidth: true
                color: Material.color(Material.Red)
                text: measurementWorkspace.lastError || (dialog.worker ? dialog.worker.lastError : "") || (dialog.recording ? dialog.recording.error || "" : "")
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
                    visible: dialog.monitoring && !dialog.connected

                    onClicked: dialog.worker.connectToWorker(true)
                }
                ActionButton {
                    id: startAction

                    Layout.fillWidth: true
                    enabled: dialog.connected && dialog.worker.status.sessionRecordingAvailable === true && confirmation.checked && dialog.session && dialog.session.points.length > 0 && dialog.session.points.every(function (point) {
                        return Number.isFinite(dialog.scales[point.id]) && dialog.scales[point.id] > 0;
                    })
                    highlighted: true
                    objectName: "startSessionRecording"
                    text: qsTr("Start recording")
                    visible: !dialog.monitoring

                    onClicked: {
                        const request = measurementWorkspace.prepareRecording(dialog.session.id, dialog.scales, true, dialog.shortLeqChoices[shortLeqWindow.currentIndex]);
                        if (request.sessionId) {
                            dialog.frozenRequest = request;
                            dialog.session = Object.assign({}, dialog.session, {
                                state: "recording-requested"
                            });
                            dialog.worker.startRecording(request);
                        }
                    }
                }
                ActionButton {
                    Layout.fillWidth: true
                    enabled: dialog.connected && !!dialog.recording && dialog.recording.state === "recording"
                    highlighted: true
                    objectName: "stopSessionRecording"
                    text: qsTr("Stop recording")
                    visible: dialog.monitoring && !dialog.finished

                    onClicked: stopConfirmation.open()
                }
                ActionButton {
                    Layout.fillWidth: true
                    enabled: dialog.connected && !!dialog.recording && (dialog.recording.state === "stopped" || dialog.recording.state === "incomplete")
                    highlighted: true
                    objectName: "importRecordedSession"
                    text: dialog.session && dialog.session.state === "recorded" ? qsTr("Checks & protocol") : qsTr("Review recording")
                    visible: dialog.finished

                    onClicked: {
                        if (dialog.session.state === "recorded") {
                            dialog.close();
                        } else if (measurementWorkspace.importRecordedSession(dialog.session.id, dialog.recording.directory)) {
                            dialog.session = Object.assign({}, dialog.session, {
                                state: "recorded"
                            });
                        }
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
            color: dialog.Material.theme === Material.Dark ? "#22242A" : "#F4F6FA"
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
                color: dialog.current ? dialog.Material.accentColor : dialog.Material.foreground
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
    })

    Timer {
        interval: 1000
        repeat: true
        running: dialog.visible && dialog.monitoring

        onTriggered: dialog.secondsSinceUpdate += 1
    }
    Connections {
        function onRecordingChanged() {
            dialog.secondsSinceUpdate = 0;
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
                    font.bold: true
                    objectName: "recordingWarning"
                    text: qsTr("Technical measurement record - not a compliance assessment. Pre- and post-checks are documented separately and are not automatically accepted.")
                    wrapMode: Text.Wrap
                }
                Label {
                    Layout.fillWidth: true
                    opacity: 0.78
                    text: qsTr("Shows live A/C/Z levels, equivalent levels and C-weighted peak estimates. The recording stores level data, not audio.")
                    wrapMode: Text.Wrap
                }
                Label {
                    Layout.fillWidth: true
                    opacity: 0.78
                    text: qsTr("Use exponential Fast/Slow in the Measurement source settings. Enter the microphone chain's pressure sensitivity below; a calibrator's reference level is not a sensitivity value.")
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
                    visible: !dialog.connected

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
                            font.bold: true
                            text: point.modelData.snapshot.name + "\n" + qsTr("Pre-check: %1 | Post-check: %2").arg(point.modelData.preCheckStatus).arg(point.modelData.postCheckStatus)
                            wrapMode: Text.WrapAnywhere
                        }
                        TextField {
                            Accessible.name: placeholderText
                            Layout.fillWidth: true
                            enabled: dialog.session.state === "preparing"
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
                    ComboBox {
                        id: shortLeqWindow

                        Accessible.name: qsTr("Short-term LAeq(A) window")
                        model: [qsTr("1 minute"), qsTr("5 minutes"), qsTr("10 minutes"), qsTr("15 minutes"), qsTr("30 minutes"), qsTr("60 minutes"), qsTr("120 minutes")]
                        objectName: "shortLeqWindow"
                    }
                }
                CheckBox {
                    id: confirmation

                    Layout.fillWidth: true
                    objectName: "confirmRecording"
                    text: qsTr("I have checked the pressure sensitivity. Starting will lock this preparation and its pre-check history.")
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
                model: dialog.monitoring && dialog.recording ? dialog.recording.points.length : 0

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
                text: qsTr("Archive reviewed. Missing pre- or post-checks remain missing; the report is not a compliance certificate.")
                visible: dialog.monitoring && dialog.session && dialog.session.state === "recorded"
                wrapMode: Text.WordWrap
            }
            Switch {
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

                    onClicked: dialog.worker.watchRecording(dialog.session.id)
                }
                ActionButton {
                    enabled: dialog.worker && dialog.worker.connectionState === "ready"
                    objectName: "retrySessionRecording"
                    text: qsTr("Send frozen start request again")
                    visible: dialog.session && dialog.session.state === "recording-requested" && !dialog.recording

                    onClicked: {
                        const request = measurementWorkspace.recordingRequest(dialog.session.id);
                        if (request.sessionId)
                            dialog.worker.startRecording(request);
                    }
                }
                Label {
                    Layout.fillWidth: true
                    text: dialog.recording ? qsTr("State: %1\nArchive: %2\n%3").arg(dialog.recording.state).arg(dialog.recording.directory).arg(dialog.recording.error || "") : qsTr("Waiting for capture confirmation. A start request alone does not confirm that recording has begun.")
                    wrapMode: Text.WrapAnywhere
                }
                Repeater {
                    model: dialog.recording ? dialog.recording.points : []

                    delegate: Label {
                        required property var modelData

                        Layout.fillWidth: true
                        objectName: "recordingPointLevels"
                        text: qsTr("Point %1\nCommitted frames: %2 / dropped input frames: %3\nTechnical input complete: %4 (not calibration acceptance)\nSample rate: %5 Hz / pressure factor: %6 Pa/full scale").arg(modelData.id).arg(modelData.committedFrames).arg(modelData.droppedFrames).arg(modelData.inputComplete).arg(modelData.sampleRate).arg(modelData.pascalsPerFullScale) + "\n" + qsTr("Committed Z levels, reference 20 uPa:\nLeq: %1 / sampled peak: %2\nFast: %3 / Slow: %4\nFast maximum: %5 / Slow maximum: %6\nInvalid samples: %7 / clipped samples: %8").arg(dialog.db(modelData.leqZDb)).arg(dialog.db(modelData.sampledPeakZDb)).arg(dialog.db(modelData.fastZDb)).arg(dialog.db(modelData.slowZDb)).arg(dialog.db(modelData.fastMaximumZDb)).arg(dialog.db(modelData.slowMaximumZDb)).arg(modelData.invalidSamples).arg(modelData.clippedSamples) + "\n" + qsTr("Short-term LAeq(A), %1 min: %2\nC-weighted peak: sampled %3 / parabolic estimate %4 (%5)\n%6").arg(modelData.shortLeqWindowMinutes || dialog.frozenRequest.shortLeqWindowMinutes || 1).arg(dialog.db(modelData.shortLeqADb, "A")).arg(dialog.db(modelData.lcpeakSampledEstimateDb, "C")).arg(dialog.db(modelData.lcpeakInterpolatedEstimateDb, "C")).arg(modelData.lcpeakThresholdExceeded === true ? qsTr("at-or-above 135 dB threshold") : modelData.lcpeakThresholdExceeded === false ? qsTr("below 135 dB threshold") : qsTr("threshold not assessable")).arg(dialog.halfHourSummary(modelData)) + dialog.weightedLevels(modelData, "A") + dialog.weightedLevels(modelData, "C")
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

        onAccepted: dialog.worker.stopRecording(dialog.session.id)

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

    component ActionButton: Button {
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
