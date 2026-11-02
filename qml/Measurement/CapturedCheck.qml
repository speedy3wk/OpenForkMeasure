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
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    width: Math.min(parent.width - 48, 620)
    height: Math.min(parent.height - 48, 740)
    title: qsTr("Document captured pre-check")
    background: Rectangle {
        color: dialog.Material.background
        radius: 12
    }

    function openFor(point) {
        dialog.point = point;
        preview = null;
        archivePath.clear();
        operatorName.clear();
        protocol.clear();
        observedUtc.text = new Date().toISOString();
        confirmation.checked = false;
        open();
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
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("Inspect an existing capture archive for this exact session, point and source configuration. This does not start recording or adjust gain. A failed acoustic observation can be documented, but never becomes a passed check.")
            }
            TextField {
                id: archivePath
                objectName: "capturedArchivePath"
                Layout.fillWidth: true
                placeholderText: qsTr("Local capture archive directory")
                Accessible.name: placeholderText
                onTextChanged: {
                    dialog.preview = null;
                    confirmation.checked = false;
                }
            }
            Button {
                objectName: "inspectCapturedCheck"
                text: qsTr("Inspect archive")
                enabled: archivePath.text.trim().length > 0
                onClicked: {
                    const result = measurementWorkspace.inspectCapturedPreCheck(dialog.point.id, archivePath.text);
                    dialog.preview = result.digest ? result : null;
                    confirmation.checked = false;
                }
            }
            Label {
                objectName: "capturedPreview"
                Layout.fillWidth: true
                wrapMode: Text.WrapAnywhere
                text: dialog.preview ? qsTr("Captured Z observation / unassessed\nReference: %1 dB / reading: %2 dB\nDeviation: %3 dB / stability: %4 dB\nDuration: %5 s / samples: %6\nInput coverage: %7\nDigest: %8")
                    .arg(dialog.preview.evidence.referenceDb)
                    .arg(dialog.preview.levelsAvailable ? Number(dialog.preview.evidence.leqDb).toFixed(3) : qsTr("unavailable"))
                    .arg(dialog.preview.levelsAvailable ? Number(dialog.preview.evidence.deviationDb).toFixed(3) : qsTr("unavailable"))
                    .arg(dialog.preview.stabilityAvailable ? Number(dialog.preview.evidence.stabilityRangeDb).toFixed(3) : qsTr("unavailable"))
                    .arg(dialog.preview.durationSeconds).arg(dialog.preview.evidence.sampleCount)
                    .arg(dialog.preview.inputComplete ? qsTr("complete (not acoustic acceptance)") : qsTr("incomplete"))
                    .arg(dialog.preview.digest) : qsTr("No verified archive selected.")
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: dialog.point ? qsTr("Documented calibrator: %1").arg(dialog.point.snapshot.chain.calibrator) : ""
            }
            TextField {
                id: operatorName
                objectName: "capturedOperator"
                Layout.fillWidth: true
                placeholderText: qsTr("Operator identification")
                Accessible.name: placeholderText
                maximumLength: 200
            }
            TextField {
                id: observedUtc
                objectName: "capturedObservedUtc"
                Layout.fillWidth: true
                placeholderText: qsTr("Actual observation start (ISO 8601 with UTC offset)")
                Accessible.name: placeholderText
                maximumLength: 40
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("The start time is your declaration, not a verified native clock timestamp. The full check interval must be after preparation and already elapsed.")
            }
            TextField {
                id: protocol
                objectName: "capturedProtocol"
                Layout.fillWidth: true
                placeholderText: qsTr("Calibrator certificate / protocol reference")
                Accessible.name: placeholderText
                maximumLength: 1000
            }
            CheckBox {
                id: confirmation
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
                text: measurementWorkspace.lastError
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
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    objectName: "saveCapturedCheck"
                    text: qsTr("Document unassessed check")
                    contentItem: Label {
                        text: saveAction.text
                        font: saveAction.font
                        wrapMode: Text.Wrap
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                    enabled: !!dialog.preview && confirmation.checked && operatorName.text.trim().length > 0 && protocol.text.trim().length > 0 && observedUtc.text.trim().length > 0
                    onClicked: {
                        if (measurementWorkspace.recordCapturedPreCheck(dialog.point.id, archivePath.text, dialog.preview.digest, {
                            operatorName: operatorName.text,
                            observedUtc: observedUtc.text,
                            calibrator: dialog.point.snapshot.chain.calibrator,
                            evidenceReference: protocol.text,
                            confirmedForThisMeasurement: confirmation.checked
                        }))
                            dialog.close();
                    }
                }
            }
        }
    }
}
