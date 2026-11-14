pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs as NativeDialogs
import OpenForkMeasure.Design as Design
import OpenForkMeasure

Sheet {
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
    readonly property string destinationPath: {
        const text = destination.toString();
        return text.startsWith("file://") ? decodeURIComponent(text.substring(7)) : text;
    }
    readonly property bool exporting: !!remoteRequestId || !!audioExportRequestId
    preferredWidth: 560
    scrollObjectName: "preparationReportScroll"
    title: recorded ? qsTr("Export Recording Report") : qsTr("Export Preparation Report")
    subtitle: qsTr("PDF with matching JSON data and a SHA-256 manifest")

    // Reading a property of a QVariantMap return value inline crashes qmlcachegen 6.12.
    function acceptExport(result: var) {
        exportResult = result.reportId ? result : null;
    }

    function openFor(id: string, recordedSession: var, backend: var, clips: var): void {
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
        scrollToTop();
    }

    Connections {
        target: dialog.remoteBackend
        ignoreUnknownSignals: true
        function onReportExportFinished(id: string, directory: string, error: string): void {
            if (id !== dialog.remoteRequestId)
                return;
            dialog.remoteRequestId = "";
            dialog.remoteError = error;
            if (!error)
                dialog.exportResult = {directory: directory, pdf: directory.toString() + "/report.pdf"};
        }
    }
    Connections {
        target: MeasurementWorkspace
        enabled: !dialog.remoteBackend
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
            qsTr("Contains this preparation and its check history. Missing information is listed in the report.")
    }
    Design.Card {
        Design.SettingRow {
            label: qsTr("Language")
            Design.ComboBox {
                id: language
                objectName: "preparationReportLanguage"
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
                visible: dialog.recorded && !dialog.remoteBackend && dialog.selectedClips.length > 0
                enabled: !dialog.exporting && !dialog.exportResult
                Accessible.name: qsTr("Include selected event clips")
            }
        }
    }
    Design.Label {
        Layout.fillWidth: true
        visible: !dialog.exportResult && (dialog.remoteError.length > 0 ||
                 (!dialog.remoteBackend && MeasurementWorkspace.lastError.length > 0))
        text: dialog.remoteError || (!dialog.remoteBackend ? MeasurementWorkspace.lastError : "")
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
            objectName: "preparationReportResult"
            Layout.fillWidth: true
            font.weight: Font.DemiBold
            text: qsTr("Report exported")
        }
        Design.Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Design.Theme.secondary
            text: !dialog.exportResult ? "" : dialog.remoteBackend ? qsTr("The original report from the measurement computer was saved.") :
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
            text: !dialog.exportResult ? "" : dialog.remoteBackend ? qsTr("Folder: %1").arg(dialog.exportResult.directory) :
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
            objectName: "exportPreparationReport"
            visible: !dialog.exportResult
            highlighted: true
            text: qsTr("Export")
            enabled: !dialog.exportResult && !dialog.exporting && dialog.destination.toString().length > 0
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
                    dialog.audioExportRequestId = MeasurementWorkspace.exportRecordedReportWithEventAudioAsync(
                        dialog.sessionId, dialog.destination, language.currentIndex === 0 ? "de" : "en",
                        dialog.selectedClips);
                    if (!dialog.audioExportRequestId)
                        dialog.remoteError = MeasurementWorkspace.lastError;
                    return;
                }
                const reportLanguage = language.currentIndex === 0 ? "de" : "en";
                let exported;
                if (dialog.recorded)
                    exported = MeasurementWorkspace.exportRecordedReport(dialog.sessionId, dialog.destination, reportLanguage);
                else
                    exported = MeasurementWorkspace.exportPreparationReport(dialog.sessionId, dialog.destination, reportLanguage);
                dialog.acceptExport(exported);
            }
        }
    ]
}
