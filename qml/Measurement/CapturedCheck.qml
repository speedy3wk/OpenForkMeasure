pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Dialog {
    id: dialog
    objectName: "capturedCheckDialog"
    property var point: null
    property var preview: null
    property var worker: null
    property string phase: "pre"
    property string operationId: ""
    property bool captureInspected: false
    readonly property var capture: worker && operationId && worker.recording.sessionId === operationId ? worker.recording : null
    readonly property var liveCheck: capture && capture.points.length ? capture.points[0].fieldCheck : null
    readonly property bool captureActive: operationId !== "" &&
        (!capture ? worker && !worker.lastError : capture.state === "starting" || capture.state === "recording")
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    padding: 20
    width: Math.min(parent.width - 48, 620)
    height: Math.min(parent.height - 48, 740)
    title: phase === "post" ? qsTr("Guided acoustic post-check") : qsTr("Guided acoustic pre-check")
    closePolicy: captureActive ? Popup.NoAutoClose : Popup.CloseOnEscape
    background: Rectangle {
        color: dialog.Material.background
        radius: 12
    }

    function openFor(point, phase = "pre") {
        dialog.point = point;
        dialog.phase = phase;
        operationId = "";
        captureInspected = false;
        preview = null;
        archivePath.clear();
        operatorName.clear();
        protocol.clear();
        observedUtc.text = new Date().toISOString();
        confirmation.checked = false;
        importArchive.checked = false;
        scroll.contentItem.contentY = 0;
        open();
    }

    Connections {
        target: dialog.worker
        function onRecordingChanged() {
            const updated = dialog.worker.recording;
            if (!dialog.operationId || updated.sessionId !== dialog.operationId)
                return;
            if (!dialog.captureInspected && (updated.state === "stopped" || updated.state === "incomplete")) {
                dialog.captureInspected = true;
                archivePath.text = updated.directory + "/" + dialog.point.id;
                observedUtc.text = updated.startedUtc;
                dialog.inspect();
            }
        }
    }

    function inspect() {
        const result = phase === "post"
            ? measurementWorkspace.inspectCapturedPostCheck(point.id, archivePath.text)
            : measurementWorkspace.inspectCapturedPreCheck(point.id, archivePath.text);
        preview = result.digest ? result : null;
        confirmation.checked = false;
        if (preview) {
            Qt.callLater(function() {
                scroll.contentItem.contentY = Math.max(0, Math.min(resultPreview.y,
                    scroll.contentItem.contentHeight - scroll.contentItem.height));
            });
        }
    }

    component ActionButton: Button {
        id: action
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        contentItem: Label {
            text: action.text
            font: action.font
            wrapMode: Text.Wrap
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
    }

    ScrollView {
        id: scroll
        objectName: "capturedCheckScroll"
        anchors.fill: parent
        clip: true
        contentWidth: availableWidth
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        ColumnLayout {
            width: scroll.availableWidth
            spacing: 12
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                visible: !dialog.preview && !dialog.captureActive
                text: dialog.phase === "pre" ?
                    qsTr("1. Fit the documented calibrator to the microphone and switch it on.\n2. Check its reference level and frequency below, then start the automatic capture.\n3. Review the measured level and stability, then save. If adjustment is needed, use Apply gain and repeat pre-check in the measurement history.") :
                    qsTr("1. After recording, fit the same calibrator to the microphone and switch it on.\n2. Keep the measurement gain unchanged and start the automatic capture.\n3. Review and save the result to document the final check. A post-check never changes gain.")
            }
            ActionButton {
                text: qsTr("Connect audio capture")
                visible: dialog.worker && dialog.worker.connectionState !== "ready"
                enabled: dialog.worker && (dialog.worker.connectionState === "disconnected" || dialog.worker.connectionState === "error")
                onClicked: dialog.worker.connectToWorker(true)
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("Calibrator settings")
                font.bold: true
                font.pixelSize: 16
                visible: !dialog.captureActive && !dialog.preview
            }
            TextField {
                id: referenceDb
                objectName: "acousticReferenceDb"
                Layout.fillWidth: true
                text: "94"
                placeholderText: qsTr("Calibrator reference (dB SPL)")
                Accessible.name: placeholderText
                enabled: !dialog.captureActive
                visible: !dialog.captureActive && !dialog.preview
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("Nominal calibrator frequency (Hz, not measured here)")
                visible: !dialog.captureActive && !dialog.preview
            }
            TextField {
                id: frequencyHz
                objectName: "acousticFrequencyHz"
                Layout.fillWidth: true
                text: "1000"
                placeholderText: qsTr("Nominal calibrator frequency (Hz, not measured here)")
                Accessible.name: placeholderText
                enabled: !dialog.captureActive
                visible: !dialog.captureActive && !dialog.preview
            }
            SpinBox {
                id: duration
                objectName: "acousticDuration"
                from: 3
                to: 300
                value: 5
                Accessible.name: qsTr("Capture duration in seconds (3-300)")
                enabled: !dialog.captureActive
                visible: !dialog.captureActive && !dialog.preview
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("Capture duration: %1 seconds; stability uses complete one-second windows, not an automatic acceptance threshold.").arg(duration.value)
                visible: !dialog.captureActive && !dialog.preview
            }
            ActionButton {
                objectName: "startAcousticCheck"
                text: qsTr("Start automatic %1-second check").arg(duration.value)
                visible: !dialog.captureActive && !dialog.preview
                enabled: dialog.worker && dialog.worker.connectionState === "ready" && !dialog.captureActive
                onClicked: {
                    const request = measurementWorkspace.prepareAcousticCheck(dialog.point.id, dialog.phase,
                        Number(referenceDb.text), Number(frequencyHz.text), duration.value);
                    if (request.sessionId && dialog.worker.startRecording(request)) {
                        dialog.captureInspected = false;
                        dialog.operationId = request.sessionId;
                        dialog.preview = null;
                        confirmation.checked = false;
                    }
                }
            }
            Label {
                objectName: "acousticCaptureStatus"
                Layout.fillWidth: true
                wrapMode: Text.WrapAnywhere
                text: {
                    if (!dialog.capture)
                        return "";
                    let status = qsTr("Capture: %1\nStarted: %2\n%3")
                        .arg(dialog.capture.state).arg(dialog.capture.startedUtc).arg(dialog.capture.error || "");
                    if (dialog.liveCheck)
                        status += qsTr("\nCaptured: %1 s\nZ level: %2 dB / stability range: %3 dB")
                            .arg(Number(dialog.liveCheck.durationSeconds).toFixed(1))
                            .arg(dialog.liveCheck.levelsAvailable ? Number(dialog.liveCheck.leqDb).toFixed(2) : qsTr("unavailable"))
                            .arg(dialog.liveCheck.stabilityAvailable ? Number(dialog.liveCheck.stabilityRangeDb).toFixed(2) : qsTr("unavailable"));
                    return status;
                }
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Saved capture")
                font.bold: true
                font.pixelSize: 16
                visible: !dialog.captureActive
            }
            ActionButton {
                text: qsTr("New capture / change reference")
                visible: !!dialog.preview && !dialog.captureActive
                onClicked: {
                    dialog.preview = null;
                    dialog.operationId = "";
                    confirmation.checked = false;
                }
            }
            ActionButton {
                text: qsTr("Reconnect / check capture state")
                visible: dialog.operationId !== ""
                enabled: dialog.worker && dialog.worker.connectionState === "ready"
                onClicked: dialog.worker.watchRecording(dialog.operationId)
            }
            ActionButton {
                objectName: "stopAcousticCheck"
                text: qsTr("Stop capture")
                visible: dialog.captureActive
                enabled: dialog.worker && dialog.worker.connectionState === "ready"
                onClicked: dialog.worker.stopRecording(dialog.operationId)
            }
            CheckBox {
                id: importArchive
                objectName: "importAcousticArchive"
                Layout.fillWidth: true
                visible: !dialog.captureActive && !dialog.preview
                text: qsTr("Import an existing check archive instead")
                contentItem: Label {
                    text: importArchive.text
                    wrapMode: Text.WordWrap
                    leftPadding: importArchive.indicator.width + importArchive.spacing
                    verticalAlignment: Text.AlignVCenter
                }
            }
            TextField {
                id: archivePath
                objectName: "capturedArchivePath"
                Layout.fillWidth: true
                placeholderText: qsTr("Capture archive folder")
                Accessible.name: placeholderText
                enabled: !dialog.captureActive
                visible: importArchive.checked && !dialog.captureActive && !dialog.preview
                onTextChanged: {
                    dialog.preview = null;
                    confirmation.checked = false;
                }
            }
            ActionButton {
                objectName: "inspectCapturedCheck"
                visible: importArchive.checked && !dialog.captureActive && !dialog.preview
                text: qsTr("Inspect archive")
                enabled: !dialog.captureActive && archivePath.text.trim().length > 0
                onClicked: dialog.inspect()
            }
            Label {
                id: resultPreview
                visible: !!dialog.preview
                objectName: "capturedPreview"
                Layout.fillWidth: true
                padding: 12
                wrapMode: Text.WrapAnywhere
                background: Rectangle {
                    color: dialog.Material.theme === Material.Dark ? "#22242A" : "#F4F6FA"
                    radius: 8
                    border.color: dialog.Material.theme === Material.Dark ? "#373A43" : "#E0E4EB"
                }
                text: dialog.preview ? qsTr("Captured Z level - not assessed\nReference: %1 dB / reading: %2 dB\nDeviation: %3 dB / stability: %4 dB\nDuration: %5 s / samples: %6\nInput coverage: %7\nDigest: %8")
                    .arg(dialog.preview.evidence.referenceDb)
                    .arg(dialog.preview.levelsAvailable ? Number(dialog.preview.evidence.leqDb).toFixed(3) : qsTr("unavailable"))
                    .arg(dialog.preview.levelsAvailable ? Number(dialog.preview.evidence.deviationDb).toFixed(3) : qsTr("unavailable"))
                    .arg(dialog.preview.stabilityAvailable ? Number(dialog.preview.evidence.stabilityRangeDb).toFixed(3) : qsTr("unavailable"))
                    .arg(dialog.preview.durationSeconds).arg(dialog.preview.evidence.sampleCount)
                    .arg(dialog.preview.inputComplete ? qsTr("complete (not a pass/fail result)") : qsTr("incomplete"))
                    .arg(dialog.preview.digest) : qsTr("No verified archive selected.")
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: dialog.point ? qsTr("Documented calibrator: %1").arg(dialog.point.snapshot.chain.calibrator) : ""
            }
            TextField {
                id: operatorName
                visible: !!dialog.preview
                objectName: "capturedOperator"
                Layout.fillWidth: true
                placeholderText: qsTr("Operator identification")
                Accessible.name: placeholderText
                maximumLength: 200
            }
            TextField {
                id: observedUtc
                visible: !!dialog.preview
                objectName: "capturedObservedUtc"
                Layout.fillWidth: true
                placeholderText: qsTr("Actual observation start (ISO 8601 with UTC offset)")
                Accessible.name: placeholderText
                maximumLength: 40
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                visible: !!dialog.preview
                text: qsTr("The start time is your declaration, not a verified native clock timestamp. The full check interval must be after preparation and already elapsed.")
            }
            TextField {
                id: protocol
                visible: !!dialog.preview
                objectName: "capturedProtocol"
                Layout.fillWidth: true
                placeholderText: qsTr("Calibrator certificate / protocol reference")
                Accessible.name: placeholderText
                maximumLength: 1000
            }
            CheckBox {
                id: confirmation
                visible: !!dialog.preview
                objectName: "confirmCapturedMeasurement"
                Layout.fillWidth: true
                text: qsTr("I performed this acoustic check for this measurement using the documented chain and calibrator.")
                contentItem: Label {
                    text: confirmation.text
                    wrapMode: Text.WordWrap
                    leftPadding: confirmation.indicator.width + confirmation.spacing
                    verticalAlignment: Text.AlignVCenter
                }
            }
            Label {
                Layout.fillWidth: true
                text: measurementWorkspace.lastError + (dialog.worker && dialog.worker.lastError ? "\n" + dialog.worker.lastError : "")
                color: Material.color(Material.Red)
                wrapMode: Text.WordWrap
            }
            GridLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.maximumWidth: scroll.availableWidth
                columns: dialog.width < 480 ? 1 : 2
                Button {
                    id: cancelAction
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: qsTr("Cancel")
                    enabled: !dialog.captureActive
                    contentItem: Label {
                        text: cancelAction.text
                        font: cancelAction.font
                        wrapMode: Text.Wrap
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                    onClicked: dialog.close()
                }
                Button {
                    id: saveAction
                    visible: !!dialog.preview
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    objectName: "saveCapturedCheck"
                    text: qsTr("Save check record")
                    contentItem: Label {
                        text: saveAction.text
                        font: saveAction.font
                        wrapMode: Text.Wrap
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                    enabled: !!dialog.preview && confirmation.checked && operatorName.text.trim().length > 0 && protocol.text.trim().length > 0 && observedUtc.text.trim().length > 0
                    onClicked: {
                        const documentation = {
                            operatorName: operatorName.text,
                            observedUtc: observedUtc.text,
                            calibrator: dialog.point.snapshot.chain.calibrator,
                            evidenceReference: protocol.text,
                            confirmedForThisMeasurement: confirmation.checked
                        };
                        const saved = dialog.phase === "post"
                            ? measurementWorkspace.recordCapturedPostCheck(dialog.point.id, archivePath.text, dialog.preview.digest, documentation)
                            : measurementWorkspace.recordCapturedPreCheck(dialog.point.id, archivePath.text, dialog.preview.digest, documentation);
                        if (saved)
                            dialog.close();
                    }
                }
            }
        }
    }
}
