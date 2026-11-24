/**
 *  OSM
 *  Copyright (C) 2018  Pavel Smokotnin

 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.

 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.

 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
import QtQuick
import QtCore
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtQuick.Window
import QtQuick.Dialogs
import OpenForkMeasure

import OpenForkMeasure.Analysis as Analysis
import OpenForkMeasure.Elements as Elements
import OpenForkMeasure.Measurements as Measurements
import OpenForkMeasure.Design as Design

ApplicationWindow {
    id:applicationWindow

    property alias propertiesBar: bottomtab
    property alias charts: charts
    property alias message : message
    property alias dialog : dialog
    property alias sideMenu: sideMenu
    property string backgroundColor: Design.Theme.background
    property string accentColor: Design.Theme.accent
    readonly property url homeFolder: StandardPaths.standardLocations(StandardPaths.HomeLocation)[0]
    property bool layoutPersistenceReady: false
    property var measurementsWindows: []
    property var analysisWindows: []
    property bool measurementsMode: false
    function openMeasurementPreparation() {
        measurementsView.page = "summary";
    }
    readonly property bool unconfirmedRecording: MeasurementWorkspace.measurements.some(function(measurement: var): bool {
        const recording = MeasurementWorker.recordings[measurement.id];
        return measurement.state === "recording-requested" && (!recording || recording.fresh !== true);
    })
    readonly property bool recordingNeedsAttention: MeasurementWorkspace.measurements.some(function(measurement: var): bool {
        const recording = MeasurementWorker.recordings[measurement.id];
        return recording && recording.state === "persistence-error";
    })
    readonly property string workerState: MeasurementWorker.connectionState
    readonly property int activeCheckCount: MeasurementWorker.activeCheckCount
    readonly property int activeRecordingCount: MeasurementWorker.activeRecordingCount
    readonly property bool recordingStateUnknown: applicationWindow.unconfirmedRecording ||
        (!MeasurementWorker.statusFresh && MeasurementWorker.recordingMayBeActive)
    readonly property string workerStateText: {
        if (applicationWindow.recordingNeedsAttention)
            return qsTr("Recording needs attention");
        if (applicationWindow.unconfirmedRecording)
            return qsTr("Recording state unknown");
        if (applicationWindow.recordingStateUnknown)
            return qsTr("Capture state unknown");
        switch (applicationWindow.workerState) {
        case "ready":
            if (!MeasurementWorker.statusFresh)
                return qsTr("Worker status updating…");
            if (MeasurementWorker.recordingMayBeActive && MeasurementWorker.status.activeMeasurements === 0)
                return qsTr("Capture pending…");
            if (applicationWindow.activeRecordingCount === 1)
                return qsTr("1 recording active");
            if (applicationWindow.activeRecordingCount > 1)
                return qsTr("%1 recordings active").arg(applicationWindow.activeRecordingCount);
            if (applicationWindow.activeCheckCount > 0)
                return qsTr("Check active");
            if (MeasurementWorker.status.state === "recording")
                return qsTr("Capture active");
            if (MeasurementWorker.status.state === "observing")
                return qsTr("Live input active");
            return qsTr("Worker idle");
        case "connecting":
        case "authenticating":
            return qsTr("Worker connecting…");
        case "reconnecting":
            return qsTr("Worker reconnecting…");
        case "error":
            return qsTr("Worker unavailable");
        default:
            return qsTr("Worker disconnected");
        }
    }
    readonly property string workerStateKind: applicationWindow.recordingNeedsAttention ? "error" :
        applicationWindow.recordingStateUnknown ? "busy" :
        applicationWindow.workerState === "ready" ?
            (!MeasurementWorker.statusFresh ||
             (MeasurementWorker.recordingMayBeActive && MeasurementWorker.status.activeMeasurements === 0) ? "busy" :
             MeasurementWorker.status.state === "idle" ? "idle" : "ready") :
        applicationWindow.workerState === "error" ? "error" :
        applicationWindow.workerState === "disconnected" ? "idle" : "busy"

    visible: true
    flags: Qt.Window
    title: "OpenForkMeasure"
    Component.onCompleted: {
        // Windows of a previous run that did not close cleanly leave their charts behind.
        ApplicationSettings.removeTree("analysisWindows");
        if (ApplicationAppearance.visibility === Appearance.FullScreen) {
            return ;
        }

        var mainwindowSettings = ApplicationSettings.getGroup("mainwindow");

        // First start: most of the screen, so charts and the properties bar both fit.
        width   = mainwindowSettings.value("width", Math.max(minimumWidth, Math.min(1600, Math.round(Screen.desktopAvailableWidth * 0.8))));
        height  = mainwindowSettings.value("height", Math.max(minimumHeight, Math.min(1000, Math.round(Screen.desktopAvailableHeight * 0.8))));
        x       = mainwindowSettings.value("x", (Screen.width  - width)  / 2);
        y       = mainwindowSettings.value("y", (Screen.height - height) / 2);

        applicationWindow.onWidthChanged.connect(function() {ApplicationSettings.setValue("mainwindow/width", width)});
        applicationWindow.onHeightChanged.connect(function() {ApplicationSettings.setValue("mainwindow/height", height)});
        applicationWindow.onXChanged.connect(function() {ApplicationSettings.setValue("mainwindow/x", x)});
        applicationWindow.onYChanged.connect(function() {ApplicationSettings.setValue("mainwindow/y", y)});

        Qt.callLater(function() {
            righttab.SplitView.preferredWidth = ApplicationSettings.value("layout/sidebar/width", righttab.defaultWidth);
            righttab.collapsed = String(ApplicationSettings.value("layout/sidebar/collapsed", false)) === "true";
            bottomtab.SplitView.preferredHeight = ApplicationSettings.value("layout/properties/height", 180);
            bottomtab.collapsed = String(ApplicationSettings.value("layout/properties/collapsed", false)) === "true";
            layoutPersistenceReady = true;
        });
    }
    minimumWidth: 768
    minimumHeight: 540
    visibility: ApplicationAppearance.visibility
    color: Design.Theme.background
    Material.theme: ApplicationAppearance.darkMode ? Material.Dark : Material.Light
    Material.background: Design.Theme.background
    Material.foreground: Design.Theme.foreground
    Material.primary: Design.Theme.surface
    Material.accent: Design.Theme.accent
    palette.windowText: Design.Theme.foreground
    palette.text: Design.Theme.foreground
    palette.buttonText: Design.Theme.foreground
    palette.window: Design.Theme.surface
    palette.button: Design.Theme.surface
    palette.base: Design.Theme.background
    palette.mid: Design.Theme.border
    palette.highlight: Design.Theme.accent

    Rectangle {
        color: Design.Theme.background
        height: applicationWindow.height
        anchors.fill: parent
        z: -1
    }

    property bool askBeforeClose : true
    property bool exitPending: false
    onClosing: function (close: var): void {
        if (applicationWindow.exitPending) {
            close.accepted = false;
            return;
        }
        if (!applicationWindow.askBeforeClose) {
            return;
        }
        if (MeasurementWorker.recordingMayBeActive || applicationWindow.unconfirmedRecording ||
            applicationWindow.recordingNeedsAttention) {
            close.accepted = false;
            recordingExitDialog.open();
            return;
        }
        if (!charts.preparePreset()) {
            close.accepted = false;
            return;
        }
        if (!ApplicationSettings.flush()) {
            close.accepted = false;
            message.showError(qsTr("The current analysis view could not be saved."));
            return;
        }

        dialog.title = qsTr("Close OpenForkMeasure?")
        dialog.accepted.connect(applicationWindow.closeAccepted);
        dialog.rejected.connect(applicationWindow.closeRejected);
        close.accepted = false;
        dialog.open();
    }
    function closeAccepted(): void {
        applicationWindow.closeRejected();
        AutoSaver.stop();
        if (!AutoSaver.save() || !ApplicationSettings.flush()) {
            AutoSaver.start();
            message.showError(qsTr("The analysis sources or settings could not be saved."));
            return;
        }
        applicationWindow.exitPending = true;
        MeasurementWorker.prepareForAppExit();
    }
    function closeRejected(): void {
        dialog.accepted.disconnect(applicationWindow.closeAccepted);
        dialog.rejected.disconnect(applicationWindow.closeRejected);
    }
    Connections {
        target: MeasurementWorker
        function onExitPreparationFinished(success: bool, error: string): void {
            if (!applicationWindow.exitPending)
                return;
            applicationWindow.exitPending = false;
            if (!success) {
                AutoSaver.start();
                message.showError(error);
                return;
            }
            applicationWindow.askBeforeClose = false;
            const windows = applicationWindow.measurementsWindows.concat(applicationWindow.analysisWindows);
            for (let i = 0; i < windows.length; ++i)
                windows[i].close();
            applicationWindow.close();
        }
    }

    MainMenuDrawer {
        id:sideMenu
        actions: appActions
        width: righttab.width
        height: applicationWindow.height
        interactive: ApplicationAppearance.showMenuBar ? false : true
    }
    AppActions {
        id: appActions
        mainWindow: applicationWindow
        measurementsMode: applicationWindow.measurementsMode
        propertiesBar: bottomtab
        confirmDialog: dialog
        analysisCharts: charts
        measurementsView: measurementsView
        projectOpenDialog: openDialog
        projectSaveDialog: saveDialog
        importFileDialog: importDialog
        shortcutEditor: shortcutsPopup
        aboutPopup: aboutpopup
        onModeToggleRequested: applicationWindow.measurementsMode = !applicationWindow.measurementsMode
        onLayoutResetRequested: {
            if (applicationWindow.measurementsMode)
                measurementsView.requestLayoutReset();
            else
                righttab.requestLayoutReset();
        }
        onMeasurementsWindowRequested: function(jobId) {
            applicationWindow.openMeasurementsWindow(jobId, "");
        }
        onAnalysisWindowRequested: applicationWindow.openAnalysisWindow(charts)
    }
    MainMenuBar {
        id: topMenu;
        actions: appActions
        projectOpenDialog: openDialog
        projectSaveDialog: saveDialog
    }

    Component {
        id: measurementsWindowComponent
        Measurements.MeasurementsWindow {
            id: measurementsWindow
            onNewMeasurementsWindowRequested: function(jobId, measurementId) {
                applicationWindow.openMeasurementsWindow(jobId, measurementId);
            }
            onNewRemoteMeasurementsWindowRequested: function(host, measurementId) {
                applicationWindow.openRemoteMeasurementsWindow(host, measurementId);
            }
            onWindowClosing: {
                applicationWindow.measurementsWindows = applicationWindow.measurementsWindows.filter(
                    function(window) { return window !== measurementsWindow; });
            }
        }
    }

    Component {
        id: analysisWindow
        Analysis.AnalysisWindow {
            id: analysisView
            onNewAnalysisWindowRequested: applicationWindow.openAnalysisWindow(analysisView.charts)
            onWindowClosing: {
                applicationWindow.analysisWindows = applicationWindow.analysisWindows.filter(
                    function(window) { return window !== analysisView; });
            }
        }
    }

    // The new window starts like the given charts, whose settings are saved first so the copy is complete.
    function openAnalysisWindow(source) {
        if (!source.preparePreset())
            return;
        const window = analysisWindow.createObject(applicationWindow, {
            scope: "analysisWindows/w" + Date.now().toString(36) + Math.floor(Math.random() * 1e9).toString(36),
            templateLayout: source.viewState
        });
        if (!window) {
            console.error("Could not create the analysis window");
            return;
        }
        analysisWindows = analysisWindows.concat([window]);
        window.show();
        window.raise();
        window.requestActivate();
    }

    function openMeasurementsWindow(jobId, measurementId) {
        const window = measurementsWindowComponent.createObject(applicationWindow, {
            selectedJobId: jobId || "",
            selectedMeasurementId: measurementId || "",
            sidebarWidth: measurementsView.sidebarWidth,
            sidebarCollapsed: measurementsView.sidebarCollapsed
        });
        if (!window) {
            console.error("Could not create the measurements window");
            return;
        }
        measurementsWindows = measurementsWindows.concat([window]);
        window.show();
        window.raise();
        window.requestActivate();
    }

    function openRemoteMeasurementsWindow(host, measurementId) {
        const window = measurementsWindowComponent.createObject(applicationWindow, {
            remoteHostContext: host,
            remoteMeasurementId: measurementId,
            sidebarWidth: measurementsView.sidebarWidth,
            sidebarCollapsed: measurementsView.sidebarCollapsed
        });
        if (!window)
            return;
        measurementsWindows = measurementsWindows.concat([window]);
        window.show();
        window.raise();
        window.requestActivate();
    }

    menuBar: (ApplicationAppearance.showMenuBar ? topMenu : null)

    header: Design.Pane {
        padding: 8
        implicitHeight: 52
        background: Rectangle { color: Design.Theme.surface; border.color: Design.Theme.border }
        RowLayout {
            anchors.fill: parent
            anchors.margins: 8
            Design.Label { text: "OpenForkMeasure"; font.weight: Font.DemiBold; color: Design.Theme.secondary }
            Item { Layout.fillWidth: true }
            Design.ToolButton {
                objectName: "analysisMode"
                text: qsTr("Analysis")
                checkable: true
                checked: !applicationWindow.measurementsMode
                onClicked: applicationWindow.measurementsMode = false
            }
            Design.ToolButton {
                objectName: "measurementsMode"
                text: qsTr("Measurements")
                checkable: true
                checked: applicationWindow.measurementsMode
                onClicked: applicationWindow.measurementsMode = true
            }
            Item { Layout.fillWidth: true }
            Design.ToolButton {
                objectName: "audioEngineStatus"
                text: applicationWindow.workerStateText
                Accessible.name: applicationWindow.workerStateText
                Accessible.description: qsTr("Open Measurements")
                contentItem: Design.StatusIndicator {
                    objectName: "workerStatusIndicator"
                    status: applicationWindow.workerStateKind
                    text: applicationWindow.workerStateText
                    detail: MeasurementWorker.lastError
                }
                onClicked: {
                    applicationWindow.measurementsMode = true;
                    measurementsView.page = "overview";
                }
            }
        }
    }

    SplitView {
        visible: !applicationWindow.measurementsMode
        anchors.fill: parent
        orientation: Qt.Horizontal
        handle: Elements.ResizeHandle {
            vertical: true
        }

        SplitView {
            id: workspaceSplit
            orientation: Qt.Vertical
            SplitView.fillWidth: true
            SplitView.minimumWidth: 480
            handle: Elements.ResizeHandle {}

            Analysis.Charts {
                id: charts
                propertiesBar: bottomtab
                SplitView.fillHeight: true
                SplitView.minimumHeight: 300
            }

            Elements.PropertiesBar {
                id: bottomtab
                SplitView.minimumHeight: collapsed ? collapsedHeight : 140
                SplitView.preferredHeight: 180
                SplitView.maximumHeight: collapsed ? collapsedHeight : Math.max(180, workspaceSplit.height * 0.55)
                onHeightChanged: if (layoutPersistenceReady) propertiesSaveTimer.restart()
                onCollapsedChanged: if (layoutPersistenceReady) ApplicationSettings.setValue("layout/properties/collapsed", collapsed)
            }
        }

        Analysis.SideBar {
            id: righttab
            objectName: "analysisSidebar"
            propertiesBar: bottomtab
            analysisCharts: charts
            navigationMenu: sideMenu
            aboutPopup: aboutpopup
            confirmDialog: dialog
            analysisActive: !applicationWindow.measurementsMode
            SplitView.minimumWidth: collapsed ? collapsedWidth : 200
            SplitView.preferredWidth: defaultWidth
            SplitView.maximumWidth: collapsed ? collapsedWidth : Math.min(440, applicationWindow.width * 0.45)
            onWidthChanged: if (layoutPersistenceReady) sidebarSaveTimer.restart()
            onCollapsedChanged: if (layoutPersistenceReady) ApplicationSettings.setValue("layout/sidebar/collapsed", collapsed)
        }
    }

    Measurements.MeasurementsView {
        id: measurementsView
        sidebarWidth: ApplicationSettings.value("layout/measurements/sidebarWidth", 230)
        onSidebarWidthChanged: measurementSidebarSaveTimer.restart()
        sidebarCollapsed: String(ApplicationSettings.value("layout/measurements/sidebarCollapsed", false)) === "true"
        onSidebarCollapsedChanged: ApplicationSettings.setValue("layout/measurements/sidebarCollapsed", sidebarCollapsed)
        anchors.fill: parent
        visible: applicationWindow.measurementsMode
        onNewMeasurementsWindowRequested: function(jobId, measurementId) {
            applicationWindow.openMeasurementsWindow(jobId, measurementId);
        }
        onNewRemoteMeasurementsWindowRequested: function(host, measurementId) {
            applicationWindow.openRemoteMeasurementsWindow(host, measurementId);
        }
    }

    Timer {
        id: measurementSidebarSaveTimer
        interval: 200
        onTriggered: ApplicationSettings.setValue("layout/measurements/sidebarWidth", measurementsView.sidebarWidth)
    }

    Timer {
        id: propertiesSaveTimer
        interval: 200
        onTriggered: ApplicationSettings.setValue("layout/properties/height",
                                                  bottomtab.collapsed ? bottomtab.expandedHeight : bottomtab.height)
    }

    Timer {
        id: sidebarSaveTimer
        interval: 200
        onTriggered: ApplicationSettings.setValue("layout/sidebar/width",
                                                  righttab.collapsed ? righttab.expandedWidth : righttab.width)
    }

    About {
        id: aboutpopup
        x: 100
        y: 100
        width: applicationWindow.width - 200
        height: applicationWindow.height - 200
        // visible: ApplicationAppearance.showAboutOnStartup
        visible: false
    }

    Updater {
        id: update
    }

    Message {
        id: message

        Connections {
            target: Notifier
            function onNewMessage(title, text) {
                message.showError(title + "<br/>" + text);
            }
            function onErrorReported(text) {
                message.showError(text);
            }
        }
    }

    ModalDialog {
        id: dialog
    }
    Dialog {
        id: exitPreparationDialog
        objectName: "exitPreparationDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 320)
        modal: true
        closePolicy: Popup.NoAutoClose
        visible: applicationWindow.exitPending
        title: qsTr("Closing…")
        contentItem: Label { text: qsTr("Checking worker status…") }
    }
    Dialog {
        id: recordingExitDialog
        objectName: "recordingExitDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 560)
        modal: true
        title: applicationWindow.recordingNeedsAttention ? qsTr("Recording needs attention") :
                                                          qsTr("Capture is active or unconfirmed")
        contentItem: ColumnLayout {
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: applicationWindow.recordingNeedsAttention ?
                    qsTr("Resolve the archive error in Measurements before quitting. Once storage is available, use Stop to retry saving.") :
                    qsTr("Stop recordings or checks before quitting, or keep the application minimized. A lost connection does not confirm that capture stopped. If the worker cannot be reached, you can still quit; an unfinished recording is then not confirmed.")
            }
            Button {
                text: qsTr("Keep application minimized")
                onClicked: {
                    recordingExitDialog.close();
                    applicationWindow.showMinimized();
                }
            }
            Design.Button {
                objectName: "quitWithoutConfirmation"
                visible: !applicationWindow.recordingNeedsAttention && MeasurementWorker.connectionState !== "ready"
                text: qsTr("Quit anyway")
                onClicked: {
                    recordingExitDialog.close();
                    applicationWindow.askBeforeClose = false;
                    const windows = applicationWindow.measurementsWindows.concat(applicationWindow.analysisWindows);
                    for (let i = 0; i < windows.length; ++i)
                        windows[i].close();
                    applicationWindow.close();
                }
            }
            Design.Button {
                id: returnFromCaptureExitButton
                objectName: "returnFromCaptureExit"
                readonly property bool goToMeasurements: applicationWindow.recordingNeedsAttention ||
                    applicationWindow.unconfirmedRecording || applicationWindow.activeRecordingCount > 0
                text: returnFromCaptureExitButton.goToMeasurements ? qsTr("Return to measurements") : qsTr("Return")
                onClicked: {
                    if (returnFromCaptureExitButton.goToMeasurements) {
                        applicationWindow.measurementsMode = true;
                        measurementsView.page = "overview";
                    }
                    recordingExitDialog.close();
                }
            }
        }
    }

    Shortcuts {
        id:shortcutsPopup
        anchors.centerIn: parent
    }

    FileDialog {
        id: saveDialog
        fileMode: FileDialog.SaveFile
        title: qsTr("Please choose a file's name")
        currentFolder: applicationWindow.homeFolder
        defaultSuffix: "ofm"
        nameFilters: ["OpenForkMeasure (*.ofm)"]
        onAccepted: Sources.save(saveDialog.selectedFile);
    }

    FileDialog {
        id: openDialog
        fileMode: FileDialog.OpenFile
        title: qsTr("Please choose a file's name")
        currentFolder: applicationWindow.homeFolder
        defaultSuffix: "ofm"
        nameFilters: [
            "OpenForkMeasure & Open Sound Meter (*.ofm *.osm)",
            "OpenForkMeasure (*.ofm)",
            "Open Sound Meter (*.osm)"
        ]
        onAccepted: function(): void {
            bottomtab.clear();
            if (!Sources.load(openDialog.selectedFile)) {
                message.showError(qsTr("could not open the file"));
            }
        }
    }

    FileDialog {
        id: importDialog
        fileMode: FileDialog.OpenFile
        title: qsTr("Please choose a file's name")
        currentFolder: applicationWindow.homeFolder
        defaultSuffix: "txt"
        nameFilters: [
            "txt transfer data file (*.txt *.cal)",
            "csv transfer data file (*.csv)",
            "txt impulse data file (*.txt)",
            "csv impulse data file (*.csv)",
            "wav impulse data file (*.wav)",
            "frd transfer data file (*.frd)",
            "Open Sound Meter (*.osm *.ofm)"
        ]
        onAccepted: function(): void {
            bottomtab.clear();
            if (!Sources.import(importDialog.selectedFile, importDialog.selectedNameFilter.index)) {
                message.showError(qsTr("could not open the file"));
            }
        }
    }
}
