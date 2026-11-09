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
    property var remoteBackend: null
    property string remoteRequestId: ""
    property string remoteError: ""
    property string audioExportRequestId: ""
    property var selectedClips: []
    closePolicy: audioExportRequestId ? Popup.NoAutoClose : Popup.CloseOnEscape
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

    function openFor(id, recordedSession, backend, clips) {
        sessionId = id;
        recorded = recordedSession === true;
        remoteBackend = backend || null;
        selectedClips = !remoteBackend && recorded && clips ? clips.slice() : [];
        includeAudio.checked = selectedClips.length > 0;
        audioExportRequestId = "";
        remoteRequestId = "";
        remoteError = "";
        exportResult = null;
        destination = "";
        openError.visible = false;
        open();
        scroll.contentItem.contentY = 0;
    }

    Connections {
        target: dialog.remoteBackend
        ignoreUnknownSignals: true
        function onReportExportFinished(id, directory, error) {
            if (id !== dialog.remoteRequestId)
                return;
            dialog.remoteRequestId = "";
            dialog.remoteError = error;
            if (!error)
                dialog.exportResult = {directory: directory, pdf: directory.toString() + "/report.pdf"};
        }
    }
    Connections {
        target: !dialog.remoteBackend && typeof measurementWorkspace !== "undefined" ? measurementWorkspace : null
        ignoreUnknownSignals: true
        function onEventAudioExportFinished(id, result) {
            if (id !== dialog.audioExportRequestId)
                return;
            dialog.audioExportRequestId = "";
            if (result.error)
                dialog.remoteError = result.error;
            else if (result.reportId)
                dialog.exportResult = result;
            else
                dialog.remoteError = qsTr("The event-audio export did not return a report.");
        }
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
                text: dialog.recorded && includeAudio.checked ?
                    qsTr("Export the recording report and selected clips. Each clip is verified before it is copied.") : dialog.recorded ?
                    qsTr("Export the recorded levels, check history and archive references as a PDF, matching JSON file and SHA-256 manifest. Audio is not included.") :
                    qsTr("Export this preparation and its check history as a PDF, matching JSON file and SHA-256 manifest. Missing information is shown in the report. Audio is not included.")
            }
            Design.CheckBox {
                id: includeAudio
                objectName: "includeSelectedEventAudio"
                Layout.fillWidth: true
                visible: dialog.recorded && !dialog.remoteBackend && dialog.selectedClips.length > 0
                text: qsTr("Include %1 selected event clips").arg(dialog.selectedClips.length)
                contentItem: Label {
                    text: includeAudio.text
                    font: includeAudio.font
                    leftPadding: includeAudio.indicator.width + includeAudio.spacing
                    wrapMode: Text.Wrap
                }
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
                visible: !dialog.exportResult && (dialog.remoteError.length > 0 ||
                         (!dialog.remoteBackend && measurementWorkspace.lastError.length > 0))
                text: dialog.remoteError || (!dialog.remoteBackend ? measurementWorkspace.lastError : "")
                color: Design.Theme.danger
                wrapMode: Text.WordWrap
            }
            Label {
                Layout.fillWidth: true
                visible: !!dialog.audioExportRequestId
                text: qsTr("Verifying and exporting selected clips…")
                wrapMode: Text.WordWrap
            }
            Label {
                objectName: "preparationReportResult"
                Layout.fillWidth: true
                visible: !!dialog.exportResult
                wrapMode: Text.WrapAnywhere
                text: dialog.exportResult && dialog.remoteBackend ? qsTr("Original report saved to %1").arg(dialog.exportResult.directory) :
                    dialog.exportResult ? qsTr("Exported %1 pages.\nReport: %2\nDirectory: %3\nSnapshot SHA-256: %4")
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
                enabled: !dialog.exportResult && !dialog.remoteRequestId && !dialog.audioExportRequestId && dialog.destination.toString().length > 0
                onClicked: {
                    if (dialog.remoteBackend) {
                        dialog.remoteError = "";
                        dialog.remoteRequestId = dialog.remoteBackend.exportReport(dialog.sessionId, dialog.destination,
                            language.currentIndex === 0 ? "de" : "en", dialog.recorded);
                        if (!dialog.remoteRequestId)
                            dialog.remoteError = qsTr("The remote report request could not be started.");
                        return;
                    }
                    if (includeAudio.checked) {
                        dialog.remoteError = "";
                        dialog.audioExportRequestId = measurementWorkspace.exportRecordedReportWithEventAudioAsync(
                            dialog.sessionId, dialog.destination, language.currentIndex === 0 ? "de" : "en",
                            dialog.selectedClips);
                        if (!dialog.audioExportRequestId)
                            dialog.remoteError = measurementWorkspace.lastError;
                        return;
                    }
                    const exported = dialog.recorded ?
                        measurementWorkspace.exportRecordedReport(dialog.sessionId, dialog.destination, language.currentIndex === 0 ? "de" : "en") :
                        measurementWorkspace.exportPreparationReport(dialog.sessionId, dialog.destination, language.currentIndex === 0 ? "de" : "en");
                    dialog.exportResult = exported.reportId ? exported : null;
                }
            }
            Design.Button {
                text: qsTr("Close")
                enabled: !dialog.audioExportRequestId
                onClicked: dialog.close()
            }
        }
    }
}
