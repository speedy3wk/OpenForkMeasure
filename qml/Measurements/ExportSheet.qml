pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import QtQuick.Dialogs as NativeDialogs
import QtQuick.Controls.Basic as Basic
import OpenForkMeasure.Design as Design
import OpenForkMeasure

Design.Sheet {
    id: dialog
    objectName: "exportSheet"
    // "report": the report with an optional bundle of all event clips; "events": only the selected clips.
    property string mode: "report"
    property string measurementId: ""
    property url destination: ""
    property var exportResult: null
    property bool recorded: false
    required property WorkspaceProxy backend
    property string pendingRequestId: ""
    property string remoteError: ""
    property bool contextChanged: false
    // The clips an export carries: the chosen events, or every exportable clip of the recording.
    property var selectedClips: []
    property var allClips: []
    property int selectedClipCount: 0
    property int eventClipCount: 0
    property string eventClipError: ""
    closePolicy: exporting ? Basic.Popup.NoAutoClose : Basic.Popup.CloseOnEscape
    readonly property bool eventsMode: mode === "events"
    readonly property bool audioChoiceAvailable: !eventsMode && recorded && !backend.remote &&
        (eventClipCount > 0 || eventClipError.length > 0)
    readonly property bool carriesAudio: eventsMode || (audioChoiceAvailable && includeAudio.checked)
        readonly property string destinationPath: {
        const text = destination.toString();
        return text.startsWith("file://") ? decodeURIComponent(text.substring(7)) : text;
    }
    readonly property bool exporting: pendingRequestId.length > 0
    readonly property string reportLanguage: language.currentIndex >= 0 ? String(language.currentValue) : ""
    // The selector appears only when the backend offers a choice.
    readonly property bool layoutChoiceAvailable: !eventsMode && backend.reportLayouts.length > 1
    readonly property string reportLayoutId: layoutChoice.currentIndex >= 0 ? String(layoutChoice.currentValue) : "default"
    property url folderUrl
    property url pdfUrl
    property string reportId: ""
    property string snapshotSha256: ""
    property int pageCount: 0
    property int exportedClipCount: 0
    property bool eventAudioIncluded: false
    readonly property string folderName: lastSegment(folderUrl)
    readonly property string pdfName: lastSegment(pdfUrl)
    readonly property url openUrl: eventsMode ? folderUrl : pdfUrl
    preferredWidth: 560
    scrollObjectName: "measurementReportScroll"
    title: eventsMode ? qsTr("Export Event Audio") : qsTr("Export Measurement Report")
    subtitle: eventsMode ? qsTr("Verified event clips with a SHA-256 manifest") :
        qsTr("PDF with matching JSON data and a SHA-256 manifest")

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
        pdfUrl = result.pdf ? result.pdf : "";
        reportId = result.reportId ? result.reportId : "";
        snapshotSha256 = result.snapshotSha256 ? result.snapshotSha256 : "";
        pageCount = result.pages ? result.pages : 0;
        exportedClipCount = result.clipCount ? result.clipCount : 0;
        eventAudioIncluded = result.eventAudioIncluded === true;
        exportResult = result;
    }

    function reset(id: string, nextMode: string, recordedMeasurement: bool): void {
        mode = nextMode;
        measurementId = id;
        recorded = recordedMeasurement;
        selectedClips = [];
        selectedClipCount = 0;
        allClips = [];
        eventClipCount = 0;
        eventClipError = "";
        includeAudio.checked = false;
        pendingRequestId = "";
        contextChanged = false;
        layoutChoice.currentIndex = 0;
        remoteError = "";
        exportResult = null;
        destination = "";
        openError.visible = false;
    }

    function show(): void {
        open();
        scrollToTop();
    }

    // The report of a prepared (not recorded) or recorded measurement; recorded ones can carry all event clips.
    function openReport(id: string, recordedMeasurement: bool): void {
        reset(id, "report", recordedMeasurement);
        if (recordedMeasurement && !backend.remote) {
            const available = backend.exportableEventClips(id);
            allClips = available.clips;
            eventClipCount = available.count;
            eventClipError = available.error;
        }
        show();
    }

    // Only the chosen event clips of a recorded measurement, without a report.
    function openEvents(id: string, clips: var): void {
        reset(id, "events", true);
        selectedClips = clips.slice();
        selectedClipCount = selectedClips.length;
        show();
    }

    Connections {
        target: dialog.backend
        function onRemoteHostChanged(): void {
            if (!dialog.visible)
                return;
            dialog.contextChanged = true;
            dialog.remoteError = qsTr("The measurement host changed. Close this export and open it again for the selected host.");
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
        text: dialog.eventsMode ?
            qsTr("Contains the selected event clips with their metadata and a SHA-256 manifest; no report is created. Each clip is verified before it is copied.") :
            dialog.carriesAudio ?
            qsTr("Contains the recorded levels, check history and all event clips. Each clip is verified before it is copied.") :
            dialog.recorded ?
            qsTr("Contains the recorded levels, check history and archive references. Audio is not included.") :
            qsTr("Contains the preparation and its check history; no levels have been recorded. Missing information is listed in the report.")
    }
    Design.Card {
        Design.SettingRow {
            visible: !dialog.eventsMode
            label: qsTr("Language")
            Design.ComboBox {
                id: language
                objectName: "measurementReportLanguage"
                Layout.preferredWidth: 150
                model: dialog.backend.reportLanguages
                textRole: "name"
                valueRole: "code"
                Accessible.name: qsTr("Report language")
                // The last language chosen, else the one of the system, else English.
                Component.onCompleted: {
                    const remembered = indexOfValue(String(ApplicationSettings.value("export/reportLanguage", "")));
                    const system = indexOfValue(Qt.locale().name.split("_")[0]);
                    currentIndex = remembered >= 0 ? remembered : system >= 0 ? system : Math.max(0, indexOfValue("en"));
                }
                onActivated: ApplicationSettings.setValue("export/reportLanguage", String(currentValue))
            }
        }
        Design.Divider { visible: dialog.layoutChoiceAvailable }
        Design.SettingRow {
            visible: dialog.layoutChoiceAvailable
            label: qsTr("Layout")
            Design.ComboBox {
                id: layoutChoice
                objectName: "measurementReportLayout"
                Layout.preferredWidth: 150
                model: dialog.backend.reportLayouts
                textRole: "name"
                valueRole: "id"
                Accessible.name: qsTr("Report layout")
            }
        }
        Design.Divider { visible: !dialog.eventsMode }
        Design.SettingRow {
            label: qsTr("Event clips")
            visible: dialog.eventsMode
            value: qsTr("%n selected event clip(s)", "", dialog.selectedClipCount)
        }
        Design.Divider { visible: dialog.eventsMode }
        Design.SettingRow {
            label: qsTr("Save to")
            value: dialog.destinationPath || qsTr("No folder chosen")
            Design.Button {
                text: qsTr("Choose…")
                enabled: !dialog.exporting
                onClicked: folderPicker.open()
            }
        }
        Design.Divider { visible: dialog.audioChoiceAvailable }
        Design.SettingRow {
            visible: dialog.audioChoiceAvailable
            label: qsTr("Event audio")
            value: qsTr("Include all event audio (%n event clip(s))", "", dialog.eventClipCount)
            Design.Switch {
                id: includeAudio
                objectName: "includeAllEventAudio"
                enabled: !dialog.exporting && !dialog.exportResult && dialog.eventClipError.length === 0
                Accessible.name: qsTr("Include all event audio")
            }
        }
    }
    Design.Label {
        Layout.fillWidth: true
        visible: dialog.audioChoiceAvailable && dialog.eventClipError.length > 0
        text: dialog.eventClipError
        color: Design.Theme.danger
        wrapMode: Text.WordWrap
        Accessible.role: Accessible.AlertMessage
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
            value: dialog.carriesAudio ? qsTr("Verifying and exporting event clips…") :
                qsTr("The report is written in the background.")
            Design.BusyIndicator {
                objectName: "measurementReportExportingIndicator"
                diameter: 24
                running: dialog.exporting
            }
        }
    }
    Design.Card {
        visible: dialog.exportResult !== null
        verticalPadding: 10
        Design.Label {
            objectName: "measurementReportResult"
            Layout.fillWidth: true
            font.weight: Font.DemiBold
            text: dialog.eventsMode ? qsTr("Event audio exported") : qsTr("Report exported")
        }
        Design.Label {
            objectName: "measurementReportFileName"
            Layout.fillWidth: true
            wrapMode: Text.WrapAnywhere
            text: dialog.eventsMode ? dialog.folderName : dialog.pdfName
        }
        Design.Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Design.Theme.secondary
            text: !dialog.exportResult ? "" : dialog.eventsMode ?
                qsTr("%n event clip(s) · %1", "", dialog.exportedClipCount)
                    .arg(dialog.destinationPath) :
                dialog.backend.remote ? qsTr("The original report from the measurement computer was saved.") :
                dialog.eventAudioIncluded ?
                    qsTr("%1 · %n event clip(s) · %2", "", dialog.exportedClipCount)
                        .arg(dialog.pageCount === 1 ? qsTr("1 page") : qsTr("%1 pages").arg(dialog.pageCount))
                        .arg(dialog.destinationPath) :
                    qsTr("%1 · %2")
                        .arg(dialog.pageCount === 1 ? qsTr("1 page") : qsTr("%1 pages").arg(dialog.pageCount))
                        .arg(dialog.destinationPath)
        }
        Design.Disclosure {
            id: resultDetails
            visible: !dialog.eventsMode
            text: qsTr("Details")
        }
        Design.Label {
            Layout.fillWidth: true
            Layout.bottomMargin: 4
            visible: resultDetails.checked && dialog.exportResult !== null && dialog.eventsMode === false
            wrapMode: Text.WrapAnywhere
            color: Design.Theme.secondary
            font.pointSize: Design.Theme.fontSizeBody
            text: !dialog.exportResult ? "" : dialog.backend.remote ? qsTr("Folder: %1").arg(dialog.folderName) :
                qsTr("Report ID: %1\nFolder: %2\nSnapshot SHA-256: %3").arg(dialog.reportId)
                    .arg(dialog.folderName).arg(dialog.snapshotSha256)
        }
    }
    Design.Label {
        id: openError
        Layout.fillWidth: true
        visible: false
        text: dialog.eventsMode ? qsTr("The export folder could not be opened. Open %1 in the chosen directory.").arg(dialog.folderName) :
            qsTr("The PDF viewer could not be opened. Open %1 in the exported folder.").arg(dialog.pdfName)
        wrapMode: Text.WordWrap
        color: Design.Theme.danger
    }
    actions: [
        Design.Button {
            objectName: "exportCancel"
            text: dialog.exportResult ? qsTr("Done") : qsTr("Cancel")
            // A local export cannot be cancelled; a remote one stops waiting for the host.
            enabled: !dialog.exporting || dialog.backend.remote
            onClicked: {
                if (dialog.exporting)
                    dialog.backend.cancelExport(dialog.pendingRequestId);
                else
                    dialog.close();
            }
        },
        Design.Button {
            objectName: "openExportedResult"
            visible: dialog.exportResult !== null
            highlighted: true
            text: dialog.eventsMode ? qsTr("Open Folder") : qsTr("Open PDF")
            onClicked: {
                if (!Qt.openUrlExternally(dialog.openUrl))
                    openError.visible = true;
            }
        },
        Design.Button {
            objectName: "exportStart"
            visible: !dialog.exportResult
            highlighted: true
            text: dialog.eventsMode ? qsTr("Export Event Audio") : qsTr("Export Report")
            enabled: !dialog.contextChanged && !dialog.exportResult && !dialog.exporting &&
                dialog.destination.toString().length > 0 && (!dialog.eventsMode || dialog.selectedClipCount > 0)
            onClicked: {
                dialog.remoteError = "";
                dialog.pendingRequestId = dialog.eventsMode ?
                    dialog.backend.exportEventAudio(dialog.measurementId, dialog.destination, dialog.selectedClips) :
                    dialog.backend.exportReport(dialog.measurementId, dialog.destination,
                        dialog.reportLanguage, dialog.recorded,
                        dialog.carriesAudio ? dialog.allClips : [], dialog.reportLayoutId);
            }
        }
    ]
}
