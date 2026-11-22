pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs as NativeDialogs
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
    property string audioExportRequestId: ""
    property bool contextChanged: false
    property var selectedClips: []
    closePolicy: audioExportRequestId ? Popup.NoAutoClose : Popup.CloseOnEscape
    readonly property string destinationPath: {
        const text = destination.toString();
        return text.startsWith("file://") ? decodeURIComponent(text.substring(7)) : text;
    }
    readonly property bool exporting: !!pendingRequestId || !!audioExportRequestId
    preferredWidth: 560
    scrollObjectName: "measurementReportScroll"
    title: qsTr("Export Measurement Report")
    subtitle: qsTr("PDF with matching JSON data and a SHA-256 manifest")

    // Reading a property of a QVariantMap return value inline crashes qmlcachegen 6.12.
    function acceptExport(result: var) {
        exportResult = result.reportId ? result : null;
    }

    function openFor(id: string, recordedMeasurement: var, clips: var): void {
        measurementId = id;
        recorded = recordedMeasurement === true;
        selectedClips = !backend.remote && recorded && clips ? clips.slice() : [];
        includeAudio.checked = selectedClips.length > 0;
        audioExportRequestId = "";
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
        function onReportExportFinished(requestId: string, directory: url, error: string): void {
            if (requestId !== dialog.pendingRequestId)
                return;
            dialog.pendingRequestId = "";
            dialog.remoteError = error;
            if (!error)
                dialog.exportResult = {directory: directory, pdf: directory.toString() + "/report.pdf"};
        }
    }
    Connections {
        target: dialog.backend
        ignoreUnknownSignals: true
        function onEventAudioExportFinished(id: string, result: var): void {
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
        visible: !dialog.exportResult && (dialog.remoteError.length > 0 ||
                 (!dialog.backend.remote && dialog.backend.lastError.length > 0))
        text: dialog.remoteError || (!dialog.backend.remote ? dialog.backend.lastError : "")
        color: Design.Theme.danger
        wrapMode: Text.WordWrap
        Accessible.role: Accessible.AlertMessage
    }
    Design.Label {
        Layout.fillWidth: true
        visible: dialog.exporting
        text: dialog.audioExportRequestId ? qsTr("Verifying and exporting selected clips…") : qsTr("Exporting…")
        color: Design.Theme.secondary
        wrapMode: Text.WordWrap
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
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Design.Theme.secondary
            text: !dialog.exportResult ? "" : dialog.backend.remote ? qsTr("The original report from the measurement computer was saved.") :
                (Number(dialog.exportResult.pages) === 1 ? qsTr("1 page") : qsTr("%1 pages").arg(dialog.exportResult.pages)) +
                (dialog.exportResult.eventAudioIncluded ? qsTr(" · event audio included") : "") + " · " + dialog.destinationPath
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
            text: !dialog.exportResult ? "" : dialog.backend.remote ? qsTr("Folder: %1").arg(dialog.exportResult.directory) :
                qsTr("Report ID: %1\nFolder: %2\nSnapshot SHA-256: %3").arg(dialog.exportResult.reportId)
                    .arg(dialog.exportResult.directory).arg(dialog.exportResult.snapshotSha256)
        }
    }
    Design.Label {
        id: openError
        Layout.fillWidth: true
        visible: false
        text: qsTr("The PDF viewer could not be opened. Open report.pdf in the exported folder.")
        wrapMode: Text.WordWrap
        color: Design.Theme.danger
    }
    actions: [
        Design.Button {
            text: dialog.exportResult ? qsTr("Done") : qsTr("Cancel")
            enabled: !dialog.audioExportRequestId
            onClicked: dialog.close()
        },
        Design.Button {
            objectName: "openPreparationPdf"
            visible: !!dialog.exportResult
            highlighted: true
            text: qsTr("Open PDF")
            onClicked: {
                if (!Qt.openUrlExternally(dialog.exportResult.pdf))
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
                if (dialog.backend.remote) {
                    dialog.remoteError = "";
                    dialog.pendingRequestId = dialog.backend.exportReport(dialog.measurementId, dialog.destination,
                        language.currentIndex === 0 ? "de" : "en", dialog.recorded);
                    return;
                }
                if (includeAudio.checked) {
                    dialog.remoteError = "";
                    dialog.audioExportRequestId = dialog.backend.exportRecordedReportWithEventAudioAsync(
                        dialog.measurementId, dialog.destination, language.currentIndex === 0 ? "de" : "en",
                        dialog.selectedClips);
                    return;
                }
                const reportLanguage = language.currentIndex === 0 ? "de" : "en";
                const exported = dialog.recorded ?
                    dialog.backend.exportRecordedReport(dialog.measurementId, dialog.destination, reportLanguage) :
                    dialog.backend.exportMeasurementReport(dialog.measurementId, dialog.destination, reportLanguage);
                dialog.acceptExport(exported);
            }
        }
    ]
}
