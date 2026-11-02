pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtQuick.Dialogs as NativeDialogs

Dialog {
    id: dialog
    objectName: "preparationReportDialog"
    property string sessionId: ""
    property url destination: ""
    property var exportResult: null
    property bool recorded: false
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    width: Math.min(parent.width - 48, 620)
    height: Math.min(parent.height - 48, 540)
    title: recorded ? qsTr("Export recording evidence") : qsTr("Export preparation evidence")
    background: Rectangle {
        color: dialog.Material.background
        radius: 12
    }

    function openFor(id, recordedSession) {
        sessionId = id;
        recorded = recordedSession === true;
        exportResult = null;
        destination = "";
        acknowledged.checked = false;
        openError.visible = false;
        open();
        scroll.contentItem.contentY = 0;
    }

    NativeDialogs.FolderDialog {
        id: folderPicker
        title: qsTr("Choose an export directory")
        onAccepted: {
            dialog.destination = selectedFolder;
            dialog.exportResult = null;
            openError.visible = false;
        }
    }

    ScrollView {
        id: scroll
        objectName: "preparationReportScroll"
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
                text: dialog.recorded ?
                    qsTr("Export frozen recorded Z evidence, check history and archive-chain references as PDF, matching JSON and SHA-256 manifest. Original archives/audio are not copied. Archive verification describes the import time, not ongoing file monitoring.") :
                    qsTr("Export an immutable preparation snapshot: PDF, matching JSON and a SHA-256 manifest in a new directory. All retained pre-check revisions and missing data are included. Original capture chunks/audio are not copied.")
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: dialog.recorded ?
                    qsTr("DRAFT / UNVALIDATED: recorded evidence is not a normative assessment, accepted pre/post check, drift decision or compliance certificate. Missing checks stay missing.") :
                    qsTr("DRAFT / UNVALIDATED: this is not a completed measurement report, accepted calibration check, reviewer approval or compliance certificate. No measurement time series or post-check is available.")
                font.bold: true
            }
            ComboBox {
                id: language
                objectName: "preparationReportLanguage"
                Layout.fillWidth: true
                model: ["Deutsch", "English"]
                Accessible.name: qsTr("Report language")
            }
            Button {
                id: chooseDirectoryAction
                Layout.maximumWidth: scroll.availableWidth
                text: qsTr("Choose export directory")
                contentItem: Label {
                    text: chooseDirectoryAction.text
                    font: chooseDirectoryAction.font
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                onClicked: folderPicker.open()
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WrapAnywhere
                text: dialog.destination.toString() || qsTr("No directory selected.")
            }
            CheckBox {
                id: acknowledged
                objectName: "confirmPreparationReport"
                Layout.fillWidth: true
                text: dialog.recorded ?
                    qsTr("I understand this exports unvalidated recorded evidence, not a compliance assessment or reviewer approval.") :
                    qsTr("I understand this exports preparation evidence only, not a completed measurement or compliance assessment.")
                contentItem: Label {
                    text: acknowledged.text
                    font: acknowledged.font
                    wrapMode: Text.WordWrap
                    leftPadding: acknowledged.indicator.width + acknowledged.spacing
                    verticalAlignment: Text.AlignVCenter
                }
            }
            Label {
                Layout.fillWidth: true
                visible: !dialog.exportResult && measurementWorkspace.lastError.length > 0
                text: measurementWorkspace.lastError
                color: Material.color(Material.Red)
                wrapMode: Text.WordWrap
            }
            Label {
                objectName: "preparationReportResult"
                Layout.fillWidth: true
                visible: !!dialog.exportResult
                wrapMode: Text.WrapAnywhere
                text: dialog.exportResult ? qsTr("Exported %1 pages.\nReport: %2\nDirectory: %3\nSnapshot SHA-256: %4")
                    .arg(dialog.exportResult.pages).arg(dialog.exportResult.reportId)
                    .arg(dialog.exportResult.directory).arg(dialog.exportResult.snapshotSha256) : ""
            }
            Button {
                objectName: "openPreparationPdf"
                Layout.maximumWidth: scroll.availableWidth
                visible: !!dialog.exportResult
                text: qsTr("Open PDF")
                onClicked: {
                    if (!Qt.openUrlExternally(dialog.exportResult.pdf))
                        openError.visible = true;
                }
            }
            Label {
                id: openError
                Layout.fillWidth: true
                visible: false
                text: qsTr("The PDF viewer could not be opened. Open report.pdf in the exported directory.")
                wrapMode: Text.WordWrap
                color: Material.color(Material.Red)
            }
            Button {
                id: exportAction
                objectName: "exportPreparationReport"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.maximumWidth: scroll.availableWidth
                text: qsTr("Export draft PDF + JSON")
                contentItem: Label {
                    text: exportAction.text
                    font: exportAction.font
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                enabled: !dialog.exportResult && acknowledged.checked && dialog.destination.toString().length > 0
                onClicked: {
                    const exported = dialog.recorded ?
                        measurementWorkspace.exportRecordedReport(dialog.sessionId, dialog.destination, language.currentIndex === 0 ? "de" : "en") :
                        measurementWorkspace.exportPreparationReport(dialog.sessionId, dialog.destination, language.currentIndex === 0 ? "de" : "en");
                    dialog.exportResult = exported.reportId ? exported : null;
                }
            }
            Button {
                text: qsTr("Close")
                onClicked: dialog.close()
            }
        }
    }
}
