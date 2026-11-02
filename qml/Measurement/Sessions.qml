pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Item {
    id: pane
    property var job: null
    property var worker: null
    readonly property var sessions: measurementWorkspace.sessions.filter(function (session) {
        return pane.job && session.jobId === pane.job.id;
    })
    implicitHeight: content.implicitHeight
    implicitWidth: content.implicitWidth
    function assessmentText(result) {
        let text = qsTr("Profile comparison: %1\n%2").arg(result.status).arg(result.reason || "") +
            "\n" + (result.scope || "") + "\n" + (result.lex8hScope || "") +
            "\n" + qsTr("Profile revision: %1\nSource: %2").arg(result.profile.revision).arg(result.profile.source);
        for (const point of result.points || []) {
            text += "\n" + qsTr("Point %1: %2").arg(point.id).arg(point.status);
            text += "\nLAE: " + (point.metrics.laeDb === null ? qsTr("unavailable") : point.metrics.laeDb) +
                " dB(A)\nLEX,8h: " + (point.metrics.lex8hDb === null ? qsTr("unavailable") : point.metrics.lex8hDb) + " dB(A)";
            for (const rule of point.rules || [])
                text += "\n" + rule.metric + ": " + (rule.observedDb === null ? qsTr("unavailable") : rule.observedDb) +
                    " / " + rule.limitDb + " dB: " + (rule.referenceStatus || rule.status);
            if (point.reason)
                text += "\n" + point.reason;
        }
        return text;
    }

    ColumnLayout {
        id: content
        anchors.fill: parent
        spacing: 12

        RowLayout {
            Layout.fillWidth: true
            Label {
                text: qsTr("Individual measurements")
                font.bold: true
                Layout.fillWidth: true
            }
            Button {
                objectName: "prepareMeasurement"
                text: qsTr("Prepare measurement")
                enabled: measurementWorkspace.ready && pane.job && pane.job.state === "draft"
                onClicked: prepareDialog.open()
            }
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("Each preparation has its own chain snapshots and check history. Recording requests freeze their pre-check history; worker status confirms actual acquisition. External observations are manually documented, not accepted calibration.")
        }
        Repeater {
            model: pane.sessions
            delegate: Frame {
                id: sessionFrame
                required property var modelData
                Layout.fillWidth: true
                ColumnLayout {
                    width: parent.width
                    Label {
                        text: sessionFrame.modelData.name
                        font.bold: true
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        text: (sessionFrame.modelData.state === "preparing" ? qsTr("Preparing / not recording") :
                            sessionFrame.modelData.state === "cancelled" ? qsTr("Cancelled / not recording") :
                            sessionFrame.modelData.state === "recorded" ? qsTr("Recording evidence verified / unvalidated") :
                            qsTr("Recording requested / check worker state")) + " / " + qsTr("Unvalidated") + "\n" +
                            qsTr("Operator: %1\nCreated: %2\nSession: %3").arg(sessionFrame.modelData.operatorName).arg(sessionFrame.modelData.createdUtc).arg(sessionFrame.modelData.id)
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        visible: sessionFrame.modelData.state === "recorded"
                        text: pane.assessmentText(sessionFrame.modelData.profileAssessment)
                    }
                    Repeater {
                        model: sessionFrame.modelData.points
                        delegate: Frame {
                            id: sessionPoint
                            required property var modelData
                            Layout.fillWidth: true
                            ColumnLayout {
                                width: parent.width
                                Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    text: sessionPoint.modelData.snapshot.name
                                    font.bold: true
                                }
                                Label {
                                    Layout.fillWidth: true
                                    wrapMode: Text.WordWrap
                                    text: qsTr("Pre-check: %1\nPost-check: %2\nMicrophone: %3\nInterface: %4\nCalibrator: %5")
                                        .arg(sessionPoint.modelData.preCheckStatus === "missing" ? qsTr("missing") : qsTr("observation documented, unassessed"))
                                        .arg(sessionPoint.modelData.postCheckStatus === "missing" ? qsTr("missing") : qsTr("observation documented, unassessed"))
                                        .arg(sessionPoint.modelData.snapshot.chain.microphone).arg(sessionPoint.modelData.snapshot.chain.interface).arg(sessionPoint.modelData.snapshot.chain.calibrator)
                                }
                                Button {
                                    id: capturedPreAction
                                    objectName: "capturedPreCheck"
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    text: qsTr("Guided acoustic pre-check / import capture")
                                    contentItem: Label {
                                        text: capturedPreAction.text
                                        font: capturedPreAction.font
                                        wrapMode: Text.Wrap
                                        horizontalAlignment: Text.AlignHCenter
                                    }
                                    enabled: measurementWorkspace.ready && sessionFrame.modelData.state === "preparing"
                                    onClicked: capturedDialog.openFor(sessionPoint.modelData)
                                }
                                Button {
                                    id: capturedPostAction
                                    objectName: "capturedPostCheck"
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    text: qsTr("Guided acoustic post-check / import capture")
                                    contentItem: Label {
                                        text: capturedPostAction.text
                                        font: capturedPostAction.font
                                        wrapMode: Text.Wrap
                                        horizontalAlignment: Text.AlignHCenter
                                    }
                                    enabled: measurementWorkspace.ready && sessionFrame.modelData.state === "recorded"
                                    onClicked: capturedDialog.openFor(sessionPoint.modelData, "post")
                                }
                                Button {
                                    objectName: "externalPreCheck"
                                    text: qsTr("Document external pre-check")
                                    enabled: measurementWorkspace.ready && sessionFrame.modelData.state === "preparing"
                                    onClicked: checkDialog.openFor(sessionPoint.modelData, null)
                                }
                                Button {
                                    id: postCheckAction
                                    objectName: "externalPostCheck"
                                    Layout.fillWidth: true
                                    Layout.minimumWidth: 0
                                    text: qsTr("Document external post-check")
                                    contentItem: Label {
                                        text: postCheckAction.text
                                        font: postCheckAction.font
                                        wrapMode: Text.Wrap
                                        horizontalAlignment: Text.AlignHCenter
                                    }
                                    enabled: measurementWorkspace.ready && sessionFrame.modelData.state === "recorded"
                                    onClicked: checkDialog.openFor(sessionPoint.modelData, null, "post")
                                }
                                Repeater {
                                    model: sessionPoint.modelData.checks
                                    delegate: ColumnLayout {
                                        id: checkRecord
                                        required property var modelData
                                        readonly property bool superseded: sessionPoint.modelData.checks.some(function (check) {
                                            return check.supersedesId === checkRecord.modelData.id;
                                        })
                                        Layout.fillWidth: true
                                        Button {
                                            id: gainAction
                                            objectName: "applyAcousticGain"
                                            Layout.fillWidth: true
                                            Layout.minimumWidth: 0
                                            text: qsTr("Apply measured gain and repeat pre-check")
                                            visible: checkRecord.modelData.observation.kind === "captured-observation" &&
                                                checkRecord.modelData.observation.phase === "pre" &&
                                                checkRecord.modelData.observation.inputComplete &&
                                                checkRecord.modelData.observation.levelsAvailable &&
                                                checkRecord.modelData.observation.stabilityAvailable &&
                                                checkRecord.modelData.observation.suggestedGainDb !== undefined
                                            enabled: sessionFrame.modelData.state === "preparing"
                                            contentItem: Label {
                                                text: gainAction.text
                                                font: gainAction.font
                                                wrapMode: Text.Wrap
                                                horizontalAlignment: Text.AlignHCenter
                                            }
                                            onClicked: {
                                                gainConfirmation.point = sessionPoint.modelData;
                                                gainConfirmation.checkId = checkRecord.modelData.id;
                                                gainConfirmation.proposedGainDb = checkRecord.modelData.observation.suggestedGainDb;
                                                gainConfirmation.open();
                                            }
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            wrapMode: Text.WrapAnywhere
                                            text: (checkRecord.modelData.observation.phase === "post" ? qsTr("Post-check") : qsTr("Pre-check")) + "\n" +
                                                (checkRecord.modelData.observation.kind === "captured-observation" ?
                                                qsTr("Captured Z observation / unassessed\nObserved (operator-declared): %1\nReference: %2 dB / reading: %3 dB\nDeviation: %4 dB / stability: %5 dB\nDuration: %6 s / samples: %7\nClipped samples: %8 / invalid samples: %9\nOperator: %10\nProtocol: %11\nInput coverage: %12\nDigest: %13\nCheck ID: %14")
                                                    .arg(checkRecord.modelData.observation.observedUtc)
                                                    .arg(checkRecord.modelData.observation.evidence.referenceDb)
                                                    .arg(checkRecord.modelData.observation.levelsAvailable ? Number(checkRecord.modelData.observation.evidence.leqDb).toFixed(3) : qsTr("unavailable"))
                                                    .arg(checkRecord.modelData.observation.levelsAvailable ? Number(checkRecord.modelData.observation.evidence.deviationDb).toFixed(3) : qsTr("unavailable"))
                                                    .arg(checkRecord.modelData.observation.stabilityAvailable ? Number(checkRecord.modelData.observation.evidence.stabilityRangeDb).toFixed(3) : qsTr("unavailable"))
                                                    .arg(checkRecord.modelData.observation.durationSeconds)
                                                    .arg(checkRecord.modelData.observation.evidence.sampleCount)
                                                    .arg(checkRecord.modelData.observation.evidence.clippedSampleCount)
                                                    .arg(checkRecord.modelData.observation.evidence.invalidSampleCount)
                                                    .arg(checkRecord.modelData.observation.operatorName)
                                                    .arg(checkRecord.modelData.observation.evidenceReference)
                                                    .arg(checkRecord.modelData.observation.inputComplete ? qsTr("complete, not acceptance") : qsTr("incomplete"))
                                                    .arg(checkRecord.modelData.observation.capturedDigest)
                                                    .arg(checkRecord.modelData.id) :
                                                qsTr("External observation / unassessed%1\nObserved: %2\nReference: %3 dB / reading: %4 dB\nDeviation: %5 dB / stability: %6 dB\nFrequency: %7 Hz / duration: %8 s\nOperator: %9\nProtocol: %10\nCheck ID: %11")
                                                    .arg(checkRecord.superseded ? qsTr(" / superseded") : "")
                                                    .arg(checkRecord.modelData.observation.observedUtc)
                                                    .arg(checkRecord.modelData.observation.referenceDb)
                                                    .arg(checkRecord.modelData.observation.measuredDb)
                                                    .arg(Number(checkRecord.modelData.observation.deviationDb).toFixed(3))
                                                    .arg(checkRecord.modelData.observation.stabilityDb)
                                                    .arg(checkRecord.modelData.observation.frequencyHz)
                                                    .arg(checkRecord.modelData.observation.durationSeconds)
                                                    .arg(checkRecord.modelData.observation.operatorName)
                                                    .arg(checkRecord.modelData.observation.evidenceReference)
                                                    .arg(checkRecord.modelData.id))
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            visible: !!checkRecord.modelData.supersedesId
                                            text: qsTr("Corrects: %1\nReason: %2").arg(checkRecord.modelData.supersedesId || "").arg(checkRecord.modelData.reason)
                                            wrapMode: Text.WrapAnywhere
                                        }
                                        Button {
                                            text: qsTr("Append correction")
                                            visible: checkRecord.modelData.observation.kind === "external-observation"
                                            enabled: measurementWorkspace.ready && !checkRecord.superseded &&
                                                (checkRecord.modelData.observation.phase === "post" ?
                                                    sessionFrame.modelData.state === "recorded" : sessionFrame.modelData.state === "preparing")
                                            onClicked: checkDialog.openFor(sessionPoint.modelData, checkRecord.modelData)
                                        }
                                    }
                                }
                            }
                        }
                    }
                    Button {
                        objectName: "sessionRecording"
                        text: qsTr("Recording / status")
                        enabled: pane.worker && sessionFrame.modelData.state !== "cancelled"
                        onClicked: recordingDialog.openFor(sessionFrame.modelData)
                    }
                    Button {
                        objectName: "prepareReport"
                        text: sessionFrame.modelData.state === "recorded" ? qsTr("Export recording evidence") : qsTr("Export preparation evidence")
                        enabled: measurementWorkspace.ready && sessionFrame.modelData.state !== "recording-requested"
                        onClicked: reportDialog.openFor(sessionFrame.modelData.id, sessionFrame.modelData.state === "recorded")
                    }
                    Button {
                        text: qsTr("Cancel preparation")
                        enabled: measurementWorkspace.ready && sessionFrame.modelData.state === "preparing"
                        onClicked: {
                            cancelDialog.sessionId = sessionFrame.modelData.id;
                            cancelDialog.open();
                        }
                    }
                }
            }
        }
    }

    CapturedCheck {
        id: capturedDialog
        worker: pane.worker
    }

    Dialog {
        id: gainConfirmation
        objectName: "acousticGainConfirmation"
        property var point: null
        property string checkId: ""
        property real proposedGainDb: 0
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 560)
        height: Math.min(parent.height - 48, 480)
        modal: true
        title: qsTr("Explicit acoustic gain adjustment")
        standardButtons: Dialog.Ok | Dialog.Cancel
        background: Rectangle { color: gainConfirmation.Material.background; radius: 12 }
        ScrollView {
            id: gainScroll
            anchors.fill: parent
            clip: true
            contentWidth: availableWidth
            Label {
                width: gainScroll.availableWidth
                wrapMode: Text.WordWrap
                text: qsTr("Proposed OSM gain: %1 dB.\nApply this observed correction to the existing OSM measurement gain? The reference offset and frequency calibration file are unchanged. The original preparation and observation are retained; a replacement preparation requires new pre-checks for every point. The recorder inherits the matching pressure factor without applying gain twice. This is not acoustic acceptance or certification.").arg(gainConfirmation.proposedGainDb.toFixed(3))
            }
        }
        onAccepted: {
            const replacement = measurementWorkspace.applyCapturedGain(point.id, checkId, true);
            if (replacement.id) {
                const nextPoint = replacement.points.find(function(p) { return p.pointId === gainConfirmation.point.pointId; });
                if (nextPoint)
                    capturedDialog.openFor(nextPoint);
            }
        }
    }
    PreparationReport {
        id: reportDialog
    }
    Recording {
        id: recordingDialog
        worker: pane.worker
    }

    Dialog {
        id: prepareDialog
        objectName: "prepareDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(parent.width - 48, 540)
        title: qsTr("Prepare an individual measurement")
        ColumnLayout {
            width: parent.width
            Label {
                text: qsTr("The current job profile and point configurations will be copied, but no earlier calibration checks. This does not start recording.")
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            TextField {
                id: measurementName
                objectName: "measurementName"
                placeholderText: qsTr("Measurement name")
                Accessible.name: placeholderText
                Layout.fillWidth: true
                maximumLength: 200
            }
            TextField {
                id: operatorName
                objectName: "operatorName"
                placeholderText: qsTr("Operator identification")
                Accessible.name: placeholderText
                Layout.fillWidth: true
                maximumLength: 200
            }
            Label {
                text: measurementWorkspace.lastError
                color: Material.color(Material.Red)
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button {
                    text: qsTr("Cancel")
                    onClicked: prepareDialog.close()
                }
                Button {
                    objectName: "confirmPreparation"
                    text: qsTr("Prepare")
                    enabled: !!pane.job && measurementName.text.trim().length > 0 && operatorName.text.trim().length > 0
                    onClicked: {
                        if (measurementWorkspace.prepareSession(pane.job.id, measurementName.text, operatorName.text)) {
                            measurementName.clear();
                            prepareDialog.close();
                        }
                    }
                }
            }
        }
    }

    Dialog {
        id: cancelDialog
        property string sessionId: ""
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(parent.width - 48, 540)
        title: qsTr("Cancel measurement preparation")
        ColumnLayout {
            width: parent.width
            Label {
                text: qsTr("The preparation and all observations remain in the journal. Nothing is deleted.")
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
            }
            TextField {
                id: cancellationReason
                placeholderText: qsTr("Reason")
                Accessible.name: placeholderText
                Layout.fillWidth: true
                maximumLength: 1000
            }
            Label {
                text: measurementWorkspace.lastError
                color: Material.color(Material.Red)
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button {
                    text: qsTr("Keep preparation")
                    onClicked: cancelDialog.close()
                }
                Button {
                    text: qsTr("Cancel preparation")
                    enabled: cancellationReason.text.trim().length > 0
                    onClicked: {
                        if (measurementWorkspace.cancelPreparation(cancelDialog.sessionId, cancellationReason.text)) {
                            cancellationReason.clear();
                            cancelDialog.close();
                        }
                    }
                }
            }
        }
    }

    Dialog {
        id: checkDialog
        objectName: "checkDialog"
        property var point: null
        property string supersedesId: ""
        property string phase: "pre"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(parent.width - 48, 580)
        height: Math.min(parent.height - 48, 740)
        title: supersedesId ? qsTr("Correct external observation") :
            phase === "post" ? qsTr("Document external post-check") : qsTr("Document external pre-check")

        function openFor(point, earlier, selectedPhase) {
            checkDialog.point = point;
            phase = earlier ? earlier.observation.phase : selectedPhase || "pre";
            supersedesId = earlier ? earlier.id : "";
            const observation = earlier ? earlier.observation : null;
            checkOperator.text = observation ? observation.operatorName : "";
            observedUtc.text = observation ? observation.observedUtc : new Date().toISOString();
            reference.text = observation ? String(observation.referenceDb) : "94";
            reading.text = observation ? String(observation.measuredDb) : "";
            frequency.text = observation ? String(observation.frequencyHz) : "1000";
            duration.text = observation ? String(observation.durationSeconds) : "";
            stability.text = observation ? String(observation.stabilityDb) : "";
            evidence.text = observation ? observation.evidenceReference : "";
            correctionReason.clear();
            open();
        }

        ScrollView {
            id: checkScroll
            anchors.fill: parent
            clip: true
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            ColumnLayout {
                width: checkScroll.availableWidth
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: checkDialog.phase === "post" ?
                        qsTr("Only transcribe a post-check actually performed after this recording ended. It remains an unassessed external observation, not accepted drift, calibration or adjustment. Numeric entries use a decimal point.") :
                        qsTr("Only transcribe a check actually performed for this measurement, after its preparation. This is an external observation, not a software-captured calibration, adjustment or pass result. Numeric entries use a decimal point.")
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: checkDialog.point ? qsTr("Calibrator: %1").arg(checkDialog.point.snapshot.chain.calibrator) : ""
                }
                TextField {
                    id: checkOperator
                    objectName: "checkOperator"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Operator identification")
                    Accessible.name: placeholderText
                    maximumLength: 200
                }
                TextField {
                    id: observedUtc
                    objectName: "observedUtc"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Observation start (ISO 8601 with UTC offset)")
                    Accessible.name: placeholderText
                    maximumLength: 40
                }
                TextField {
                    id: reference
                    objectName: "referenceDb"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Reference level (dB SPL)")
                    Accessible.name: placeholderText
                    validator: DoubleValidator {
                        bottom: 0
                        top: 200
                        locale: "en_US"
                    }
                }
                TextField {
                    id: reading
                    objectName: "measuredDb"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Observed level (dB SPL)")
                    Accessible.name: placeholderText
                    validator: DoubleValidator {
                        bottom: 0
                        top: 200
                        locale: "en_US"
                    }
                }
                TextField {
                    id: frequency
                    objectName: "frequencyHz"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Frequency (Hz)")
                    Accessible.name: placeholderText
                    validator: DoubleValidator {
                        bottom: 0.000001
                        top: 100000
                        locale: "en_US"
                    }
                }
                TextField {
                    id: duration
                    objectName: "durationSeconds"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Observation duration (s)")
                    Accessible.name: placeholderText
                    validator: DoubleValidator {
                        bottom: 0.000001
                        locale: "en_US"
                    }
                }
                TextField {
                    id: stability
                    objectName: "stabilityDb"
                    Layout.fillWidth: true
                    placeholderText: qsTr("Observed level range / stability (dB)")
                    Accessible.name: placeholderText
                    validator: DoubleValidator {
                        bottom: 0
                        locale: "en_US"
                    }
                }
                TextField {
                    id: evidence
                    objectName: "evidenceReference"
                    Layout.fillWidth: true
                    placeholderText: qsTr("External instrument protocol / evidence reference")
                    Accessible.name: placeholderText
                    maximumLength: 1000
                }
                TextField {
                    id: correctionReason
                    visible: !!checkDialog.supersedesId
                    Layout.fillWidth: true
                    placeholderText: qsTr("Correction reason (original is retained)")
                    Accessible.name: placeholderText
                    maximumLength: 1000
                }
                Label {
                    Layout.fillWidth: true
                    text: measurementWorkspace.lastError
                    color: Material.color(Material.Red)
                    wrapMode: Text.WordWrap
                }
                RowLayout {
                    Layout.alignment: Qt.AlignRight
                    Button {
                        text: qsTr("Cancel")
                        onClicked: checkDialog.close()
                    }
                    Button {
                        objectName: "saveExternalCheck"
                        text: qsTr("Save unassessed observation")
                        enabled: checkOperator.text.trim().length > 0 && observedUtc.text.trim().length > 0 && reference.acceptableInput && reading.acceptableInput && frequency.acceptableInput && duration.acceptableInput && stability.acceptableInput && evidence.text.trim().length > 0 && (!checkDialog.supersedesId || correctionReason.text.trim().length > 0)
                        onClicked: {
                            const observation = {
                                operatorName: checkOperator.text,
                                observedUtc: observedUtc.text,
                                calibrator: checkDialog.point.snapshot.chain.calibrator,
                                referenceDb: Number(reference.text),
                                measuredDb: Number(reading.text),
                                frequencyHz: Number(frequency.text),
                                durationSeconds: Number(duration.text),
                                stabilityDb: Number(stability.text),
                                evidenceReference: evidence.text,
                                supersedesId: checkDialog.supersedesId,
                                reason: correctionReason.text
                            };
                            const saved = checkDialog.phase === "post" ?
                                measurementWorkspace.recordExternalPostCheck(checkDialog.point.id, observation) :
                                measurementWorkspace.recordExternalPreCheck(checkDialog.point.id, observation);
                            if (saved)
                                checkDialog.close();
                        }
                    }
                }
            }
        }
    }
}
