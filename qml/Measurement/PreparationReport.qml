pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtQuick.Dialogs as NativeDialogs
import "../Design" as Design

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
    padding: 20
    width: Math.min(parent.width - 48, 620)
    height: Math.min(parent.height - 48, 540)
    title: recorded ? qsTr("Export recording evidence") : qsTr("Export preparation evidence")
    background: Rectangle {
        color: Design.Theme.background
        radius: 12
    }

    function openFor(id, recordedSession) {
        sessionId = id;
        recorded = recordedSession === true;
        exportResult = null;
        destination = "";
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
                    qsTr("Export the recorded levels, check history and archive references as a PDF, matching JSON file and SHA-256 manifest. Audio is not included.") :
                    qsTr("Export this preparation and its check history as a PDF, matching JSON file and SHA-256 manifest. Missing information is shown in the report. Audio is not included.")
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("Export options")
                font.bold: true
                font.pixelSize: 16
            }
            Design.ComboBox {
                id: language
                objectName: "preparationReportLanguage"
                Layout.fillWidth: true
                model: ["Deutsch", "English"]
                Accessible.name: qsTr("Report language")
            }
            Design.Button {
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
            Label {
                Layout.fillWidth: true
                visible: !dialog.exportResult && measurementWorkspace.lastError.length > 0
                text: measurementWorkspace.lastError
                color: Design.Theme.danger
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
            Design.Button {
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
                color: Design.Theme.danger
            }
            Design.Button {
                id: exportAction
                objectName: "exportPreparationReport"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.maximumWidth: scroll.availableWidth
                text: qsTr("Export PDF + JSON")
                contentItem: Label {
                    text: exportAction.text
                    font: exportAction.font
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                enabled: !dialog.exportResult && dialog.destination.toString().length > 0
                onClicked: {
                    const exported = dialog.recorded ?
                        measurementWorkspace.exportRecordedReport(dialog.sessionId, dialog.destination, language.currentIndex === 0 ? "de" : "en") :
                        measurementWorkspace.exportPreparationReport(dialog.sessionId, dialog.destination, language.currentIndex === 0 ? "de" : "en");
                    dialog.exportResult = exported.reportId ? exported : null;
                }
            }
            Design.Button {
                text: qsTr("Close")
                onClicked: dialog.close()
            }
        }
    }
}
