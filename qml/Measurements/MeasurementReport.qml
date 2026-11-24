pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import QtQuick.Dialogs as NativeDialogs
import QtQuick.Controls.Basic as Basic
import OpenForkMeasure.Design as Design
import OpenForkMeasure

Design.Sheet {
    id: dialog
    objectName: "measurementReportDialog"
    property string measurementId: ""
    property url destination: ""
    property var exportResult: null
    property bool recorded: false
    required property WorkspaceProxy backend
    property string pendingRequestId: ""
    property string remoteError: ""
    property bool contextChanged: false
    property var selectedClips: []
    closePolicy: exporting ? Basic.Popup.NoAutoClose : Basic.Popup.CloseOnEscape
    readonly property string destinationPath: {
        const text = destination.toString();
        return text.startsWith("file://") ? decodeURIComponent(text.substring(7)) : text;
    }
    readonly property bool exporting: pendingRequestId.length > 0
    property url folderUrl
    property url pdfUrl
    property string reportId: ""
    property string snapshotSha256: ""
    property int pageCount: 0
    property bool eventAudioIncluded: false
    readonly property string folderName: lastSegment(folderUrl)
    readonly property string pdfName: lastSegment(pdfUrl)
    preferredWidth: 560
    scrollObjectName: "measurementReportScroll"
    title: qsTr("Export Measurement Report")
    subtitle: qsTr("PDF with matching JSON data and a SHA-256 manifest")

    function lastSegment(location: url): string {
        const text = location.toString();
        return decodeURIComponent(text.substring(text.lastIndexOf("/") + 1));
    }

    function acceptExport(result: var): void {
        const failure = result.error;
        const directory = result.directory;
        remoteError = failure ? failure : "";
        if (failure || !directory) {
            exportResult = null;
            return;
        }
        folderUrl = directory;
        pdfUrl = result.pdf;
        reportId = result.reportId ? result.reportId : "";
        snapshotSha256 = result.snapshotSha256 ? result.snapshotSha256 : "";
        pageCount = result.pages ? result.pages : 0;
        eventAudioIncluded = result.eventAudioIncluded === true;
        exportResult = result;
    }

    function openFor(id: string, recordedMeasurement: var, clips: var): void {
        measurementId = id;
        recorded = recordedMeasurement === true;
        selectedClips = !backend.remote && recorded && clips ? clips.slice() : [];
        includeAudio.checked = selectedClips.length > 0;
        pendingRequestId = "";
        contextChanged = false;
        remoteError = "";
        exportResult = null;
        destination = "";
        openError.visible = false;
        open();
        scrollToTop();
    }

    Connections {
        target: dialog.backend
        function onRemoteHostChanged(): void {
            if (!dialog.visible)
                return;
            dialog.contextChanged = true;
            dialog.remoteError = qsTr("The measurement host changed. Close this report and open it again for the selected host.");
            dialog.exportResult = null;
        }
        function onReportExportFinished(requestId: string, result: var): void {
            if (requestId !== dialog.pendingRequestId)
                return;
            dialog.pendingRequestId = "";
            dialog.acceptExport(result);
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

    Design.Label {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        color: Design.Theme.secondary
        text: dialog.recorded && includeAudio.checked ?
            qsTr("Contains the recorded levels, check history and the selected event clips. Each clip is verified before it is copied.") : dialog.recorded ?
            qsTr("Contains the recorded levels, check history and archive references. Audio is not included.") :
            qsTr("Contains the preparation and its check history; no levels have been recorded. Missing information is listed in the report.")
    }
    Design.Card {
        Design.SettingRow {
            label: qsTr("Language")
            Design.ComboBox {
                id: language
                objectName: "measurementReportLanguage"
                Layout.preferredWidth: 150
                model: ["Deutsch", "English"]
                Accessible.name: qsTr("Report language")
            }
        }
        Design.Divider {}
        Design.SettingRow {
            label: qsTr("Save to")
            value: dialog.destinationPath || qsTr("No folder chosen")
            Design.Button {
                text: qsTr("Choose…")
                enabled: !dialog.exporting
                onClicked: folderPicker.open()
            }
        }
        Design.Divider { visible: includeAudio.visible }
        Design.SettingRow {
            visible: includeAudio.visible
            label: qsTr("Event audio")
            value: qsTr("Include %1 selected clips").arg(dialog.selectedClips.length)
            Design.Switch {
                id: includeAudio
                objectName: "includeSelectedEventAudio"
                visible: dialog.recorded && !dialog.backend.remote && dialog.selectedClips.length > 0
                enabled: !dialog.exporting && !dialog.exportResult
                Accessible.name: qsTr("Include selected event clips")
            }
        }
    }
    Design.Label {
        Layout.fillWidth: true
        visible: !dialog.exportResult && dialog.remoteError.length > 0
        text: dialog.remoteError
        color: Design.Theme.danger
        wrapMode: Text.WordWrap
        Accessible.role: Accessible.AlertMessage
    }
    Design.Card {
        visible: dialog.exporting
        Design.SettingRow {
            objectName: "measurementReportExporting"
            label: qsTr("Exporting…")
            value: includeAudio.checked ? qsTr("Verifying and exporting selected clips…") :
                qsTr("The report is written in the background.")
            Basic.BusyIndicator {
                implicitWidth: 28
                implicitHeight: 28
                running: dialog.exporting
            }
        }
    }
    Design.Card {
        visible: !!dialog.exportResult
        verticalPadding: 10
        Design.Label {
            objectName: "measurementReportResult"
            Layout.fillWidth: true
            font.weight: Font.DemiBold
            text: qsTr("Report exported")
        }
        Design.Label {
            objectName: "measurementReportFileName"
            Layout.fillWidth: true
            wrapMode: Text.WrapAnywhere
            text: dialog.pdfName
        }
        Design.Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Design.Theme.secondary
            text: !dialog.exportResult ? "" : dialog.backend.remote ? qsTr("The original report from the measurement computer was saved.") :
                (dialog.pageCount === 1 ? qsTr("1 page") : qsTr("%1 pages").arg(dialog.pageCount)) +
                (dialog.eventAudioIncluded ? qsTr(" · event audio included") : "") + " · " + dialog.destinationPath
        }
        Design.Disclosure {
            id: resultDetails
            text: qsTr("Details")
        }
        Design.Label {
            Layout.fillWidth: true
            Layout.bottomMargin: 4
            visible: resultDetails.checked && !!dialog.exportResult
            wrapMode: Text.WrapAnywhere
            color: Design.Theme.secondary
            font.pixelSize: Design.Theme.fontSizeBody
            text: !dialog.exportResult ? "" : dialog.backend.remote ? qsTr("Folder: %1").arg(dialog.folderName) :
                qsTr("Report ID: %1\nFolder: %2\nSnapshot SHA-256: %3").arg(dialog.reportId)
                    .arg(dialog.folderName).arg(dialog.snapshotSha256)
        }
    }
    Design.Label {
        id: openError
        Layout.fillWidth: true
        visible: false
        text: qsTr("The PDF viewer could not be opened. Open %1 in the exported folder.").arg(dialog.pdfName)
        wrapMode: Text.WordWrap
        color: Design.Theme.danger
    }
    actions: [
        Design.Button {
            text: dialog.exportResult ? qsTr("Done") : qsTr("Cancel")
            enabled: !dialog.exporting
            onClicked: dialog.close()
        },
        Design.Button {
            objectName: "openPreparationPdf"
            visible: !!dialog.exportResult
            highlighted: true
            text: qsTr("Open PDF")
            onClicked: {
                if (!Qt.openUrlExternally(dialog.pdfUrl))
                    openError.visible = true;
            }
        },
        Design.Button {
            objectName: "exportMeasurementReport"
            visible: !dialog.exportResult
            highlighted: true
            text: qsTr("Export")
            enabled: !dialog.contextChanged && !dialog.exportResult && !dialog.exporting && dialog.destination.toString().length > 0
            onClicked: {
                dialog.remoteError = "";
                dialog.pendingRequestId = dialog.backend.exportReport(dialog.measurementId, dialog.destination,
                    language.currentIndex === 0 ? "de" : "en", dialog.recorded,
                    includeAudio.checked ? dialog.selectedClips : []);
            }
        }
    ]
}
