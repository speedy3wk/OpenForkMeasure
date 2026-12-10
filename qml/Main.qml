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
pragma ComponentBehavior: Bound
import QtQuick
import QtCore
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Window
import QtQuick.Dialogs
import OpenForkMeasure
import OpenForkMeasure as Core

import OpenForkMeasure.Analysis as Analysis
import OpenForkMeasure.Elements as Elements
import OpenForkMeasure.Measurements as Measurements
import OpenForkMeasure.Design as Design

Design.AppWindow {
    id: applicationWindow

    property alias propertiesBar: analysisView.propertiesBar
    property alias charts: analysisView.charts
    property alias message: message
    property alias dialog: closeConfirmation
    property alias sideMenu: sideMenu
    property string backgroundColor: Design.Theme.background
    property string accentColor: Design.Theme.accent
    readonly property url homeFolder: StandardPaths.standardLocations(StandardPaths.HomeLocation)[0]
    property bool layoutPersistenceReady: false
    property var measurementsWindows: []
    property var analysisWindows: []
    property bool measurementsMode: false
    readonly property bool unconfirmedRecording: {
        const recordings = Worker.recordings;
        return localHost.measurements.some(function (measurement: var): bool {
            const recording = recordings.forMeasurement(measurement.id);
            return measurement.state === Core.MeasurementState.RecordingRequested && (!recording.valid || recording.fresh !== true);
        });
    }
    readonly property bool recordingNeedsAttention: {
        const recordings = Worker.recordings;
        return localHost.measurements.some(function (measurement: var): bool {
            const recording = recordings.forMeasurement(measurement.id);
            return recording.valid && recording.state === Core.RecordingState.PersistenceError;
        });
    }
    readonly property int workerState: Worker.connectionState
    readonly property int activeCheckCount: Worker.activeCheckCount
    readonly property int activeRecordingCount: Worker.activeRecordingCount
    readonly property bool recordingStateUnknown: applicationWindow.unconfirmedRecording || (!Worker.statusFresh && Worker.recordingMayBeActive)
    readonly property string workerStateText: {
        if (applicationWindow.recordingNeedsAttention)
            return qsTr("Recording needs attention");
        if (applicationWindow.unconfirmedRecording)
            return qsTr("Recording state unknown");
        if (applicationWindow.recordingStateUnknown)
            return qsTr("Capture state unknown");
        switch (applicationWindow.workerState) {
        case Core.ConnectionState.Ready:
            if (!Worker.statusFresh)
                return qsTr("Worker status updating…");
            if (Worker.recordingMayBeActive && Worker.status.activeMeasurements === 0)
                return qsTr("Capture pending…");
            if (applicationWindow.activeRecordingCount === 1)
                return qsTr("1 recording active");
            if (applicationWindow.activeRecordingCount > 1)
                return qsTr("%1 recordings active").arg(applicationWindow.activeRecordingCount);
            if (applicationWindow.activeCheckCount > 0)
                return qsTr("Check active");
            if (Worker.status.state === Core.WorkerStatusState.Recording)
                return qsTr("Capture active");
            if (Worker.status.state === Core.WorkerStatusState.Observing)
                return qsTr("Live input active");
            return qsTr("Worker idle");
        case Core.ConnectionState.Connecting:
        case Core.ConnectionState.Authenticating:
            return qsTr("Worker connecting…");
        case Core.ConnectionState.Reconnecting:
            return qsTr("Worker reconnecting…");
        case Core.ConnectionState.Error:
            return qsTr("Worker unavailable");
        default:
            return qsTr("Worker disconnected");
        }
    }
    readonly property string workerStateKind: applicationWindow.recordingNeedsAttention ? "error" : applicationWindow.recordingStateUnknown ? "busy" : applicationWindow.workerState === Core.ConnectionState.Ready ? (!Worker.statusFresh || (Worker.recordingMayBeActive && Worker.status.activeMeasurements === 0) ? "busy" : Worker.status.state === Core.WorkerStatusState.Idle ? "idle" : "ready") : applicationWindow.workerState === Core.ConnectionState.Error ? "error" : applicationWindow.workerState === Core.ConnectionState.Disconnected ? "idle" : "busy"
    property bool askBeforeClose: true
    property bool exitPending: false
    readonly property Host localHost: LocalHost

    function openMeasurementPreparation() {
        measurementsView.page = Measurements.MeasurementsView.Summary;
    }

    function closeAccepted(): void {
        AutoSaver.stop();
        if (!AutoSaver.save() || !ApplicationSettings.flush()) {
            AutoSaver.start();
            message.showError(qsTr("The analysis sources or settings could not be saved."));
            return;
        }
        applicationWindow.exitPending = true;
        Worker.prepareForAppExit();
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

    visible: true
    flags: Qt.Window
    title: "OpenForkMeasure"
    minimumWidth: 768
    minimumHeight: 540
    visibility: ApplicationAppearance.visibility
    menuBar: (ApplicationAppearance.showMenuBar ? topMenu : null)

    header: Design.Pane {
        id: appHeader

        property real windowControlsLeftInset: 0
        property real windowControlsRightInset: 0

        function refreshWindowControlsInsets(): void {
            appHeader.windowControlsLeftInset = ApplicationAppearance.headerLeftInset(applicationWindow, appHeader.height > 0 ? appHeader.height : 52);
            appHeader.windowControlsRightInset = ApplicationAppearance.headerRightInset(applicationWindow, appHeader.height > 0 ? appHeader.height : 52);
        }

        objectName: "mainHeader"
        topPadding: Design.Theme.spacingMedium + SafeArea.margins.top
        bottomPadding: Design.Theme.spacingMedium
        leftPadding: Design.Theme.spacingMedium + Math.max(SafeArea.margins.left, appHeader.windowControlsLeftInset)
        rightPadding: Design.Theme.spacingMedium + Math.max(SafeArea.margins.right, appHeader.windowControlsRightInset)
        implicitHeight: Math.max(52, appHeader.implicitContentHeight + appHeader.topPadding + appHeader.bottomPadding)

        background: Rectangle {
            color: Design.Theme.surface
            border.color: Design.Theme.border
        }
        contentItem: RowLayout {
            spacing: Design.Theme.spacingSmall

            Design.ToolButton {
                id: navigationMenuButton

                objectName: "navigationMenuButton"
                font.family: Design.Theme.iconFontFamily
                font.pointSize: Design.Theme.fontSizeGlyph
                text: "\uf0C9"
                Accessible.name: qsTr("Menu")
                visible: !ApplicationAppearance.showMenuBar

                onClicked: sideMenu.open()
            }

            Design.Label {
                text: "OpenForkMeasure"
                font.weight: Font.DemiBold
                color: Design.Theme.secondary
            }

            Item {
                Layout.fillWidth: true
            }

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

            Item {
                Layout.fillWidth: true
            }

            Design.ToolButton {
                objectName: "audioEngineStatus"
                text: applicationWindow.workerStateText
                Accessible.name: applicationWindow.workerStateText
                Accessible.description: qsTr("Open Measurements")

                contentItem: Design.StatusIndicator {
                    objectName: "workerStatusIndicator"
                    status: applicationWindow.workerStateKind
                    text: applicationWindow.workerStateText
                    detail: Worker.lastError
                }

                onClicked: {
                    applicationWindow.measurementsMode = true;
                    measurementsView.page = Measurements.MeasurementsView.Overview;
                }
            }
        }

        Component.onCompleted: Qt.callLater(appHeader.refreshWindowControlsInsets)
        onWidthChanged: Qt.callLater(appHeader.refreshWindowControlsInsets)
        onHeightChanged: Qt.callLater(appHeader.refreshWindowControlsInsets)

        Connections {
            function onVisibilityChanged(): void {
                Qt.callLater(appHeader.refreshWindowControlsInsets);
            }

            function onActiveChanged(): void {
                Qt.callLater(appHeader.refreshWindowControlsInsets);
            }

            target: applicationWindow
        }
    }

    // One-time cleanup and persisted-window restoration happen after Settings is available.
    Component.onCompleted: {
        // Windows of a previous run that did not close cleanly leave their charts behind.
        ApplicationSettings.removeTree("analysisWindows");

        Qt.callLater(function () {
            analysisView.sidebarPreferredWidth = ApplicationSettings.value("layout/sidebar/width", analysisView.sidebar.defaultWidth);
            analysisView.sidebarCollapsed = String(ApplicationSettings.value("layout/sidebar/collapsed", false)) === "true";
            analysisView.propertiesPreferredHeight = ApplicationSettings.value("layout/properties/height", 180);
            analysisView.propertiesCollapsed = String(ApplicationSettings.value("layout/properties/collapsed", false)) === "true";
            layoutPersistenceReady = true;
        });

        if (ApplicationAppearance.visibility === Appearance.FullScreen) {
            return;
        }

        var mainwindowSettings = ApplicationSettings.getGroup("mainwindow");

        // First start: most of the screen, so charts and the properties bar both fit.
        width = mainwindowSettings.value("width", Math.max(minimumWidth, Math.min(1600, Math.round(Screen.desktopAvailableWidth * 0.8))));
        height = mainwindowSettings.value("height", Math.max(minimumHeight, Math.min(1000, Math.round(Screen.desktopAvailableHeight * 0.8))));
        x = mainwindowSettings.value("x", (Screen.width - width) / 2);
        y = mainwindowSettings.value("y", (Screen.height - height) / 2);

        applicationWindow.onWidthChanged.connect(function () {
            ApplicationSettings.setValue("mainwindow/width", width);
        });
        applicationWindow.onHeightChanged.connect(function () {
            ApplicationSettings.setValue("mainwindow/height", height);
        });
        applicationWindow.onXChanged.connect(function () {
            ApplicationSettings.setValue("mainwindow/x", x);
        });
        applicationWindow.onYChanged.connect(function () {
            ApplicationSettings.setValue("mainwindow/y", y);
        });
    }
    onClosing: function (close: var): void {
        if (applicationWindow.exitPending) {
            close.accepted = false;
            return;
        }
        if (!applicationWindow.askBeforeClose) {
            return;
        }
        if (Worker.recordingMayBeActive || applicationWindow.unconfirmedRecording || applicationWindow.recordingNeedsAttention) {
            close.accepted = false;
            recordingExitDialog.open();
            return;
        }
        if (!analysisView.charts.preparePreset()) {
            close.accepted = false;
            return;
        }
        if (!ApplicationSettings.flush()) {
            close.accepted = false;
            message.showError(qsTr("The current analysis view could not be saved."));
            return;
        }

        close.accepted = false;
        closeConfirmation.open();
    }

    Binding {
        target: Design.Theme
        property: "dark"
        value: ApplicationAppearance.darkMode
    }

    Rectangle {
        color: Design.Theme.background
        height: applicationWindow.height
        anchors.fill: parent
        z: -1
    }

    Connections {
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

        target: Worker
    }

    MainMenuDrawer {
        id: sideMenu

        actions: appActions
        width: Math.min(260, applicationWindow.width * 0.85)
        height: applicationWindow.height
        interactive: ApplicationAppearance.showMenuBar ? false : true
    }

    AppActions {
        id: appActions

        mainWindow: applicationWindow
        measurementsMode: applicationWindow.measurementsMode
        propertiesBar: analysisView.propertiesBar
        analysisCharts: analysisView.charts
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
                analysisView.sidebar.requestLayoutReset();
        }
        onMeasurementsWindowRequested: function (jobId) {
            applicationWindow.openMeasurementsWindow(jobId, "");
        }
        onAnalysisWindowRequested: applicationWindow.openAnalysisWindow(analysisView.charts)
    }

    MainMenuBar {
        id: topMenu

        actions: appActions
        projectOpenDialog: openDialog
        projectSaveDialog: saveDialog
    }

    Component {
        id: measurementsWindowComponent

        Measurements.MeasurementsWindow {
            id: measurementsWindow

            onNewMeasurementsWindowRequested: function (jobId, measurementId) {
                applicationWindow.openMeasurementsWindow(jobId, measurementId);
            }
            onNewRemoteMeasurementsWindowRequested: function (host, measurementId) {
                applicationWindow.openRemoteMeasurementsWindow(host, measurementId);
            }
            onWindowClosing: {
                applicationWindow.measurementsWindows = applicationWindow.measurementsWindows.filter(function (window) {
                    return window !== measurementsWindow;
                });
            }
        }
    }

    Component {
        id: analysisWindow

        Analysis.AnalysisWindow {
            id: analysisView

            onNewAnalysisWindowRequested: applicationWindow.openAnalysisWindow(analysisView.charts)
            onWindowClosing: {
                applicationWindow.analysisWindows = applicationWindow.analysisWindows.filter(function (window) {
                    return window !== analysisView;
                });
            }
        }
    }

    Analysis.AnalysisView {
        id: analysisView

        anchors.fill: parent
        visible: !applicationWindow.measurementsMode
        navigationMenu: sideMenu
        aboutPopup: aboutpopup
        analysisActive: !applicationWindow.measurementsMode

        // The sizes are loaded in Component.onCompleted; the timers save what
        // the user drags afterwards.
        onSidebarWidthChanged: if (layoutPersistenceReady)
            sidebarSaveTimer.restart()
        onSidebarCollapsedChanged: if (layoutPersistenceReady)
            ApplicationSettings.setValue("layout/sidebar/collapsed", sidebarCollapsed)
        onPropertiesHeightChanged: if (layoutPersistenceReady)
            propertiesSaveTimer.restart()
        onPropertiesCollapsedChanged: if (layoutPersistenceReady)
            ApplicationSettings.setValue("layout/properties/collapsed", propertiesCollapsed)
    }

    Measurements.MeasurementsView {
        id: measurementsView

        sidebarWidth: ApplicationSettings.value("layout/measurements/sidebarWidth", 230)
        sidebarCollapsed: String(ApplicationSettings.value("layout/measurements/sidebarCollapsed", false)) === "true"
        anchors.fill: parent
        visible: applicationWindow.measurementsMode

        onSidebarWidthChanged: measurementSidebarSaveTimer.restart()
        onSidebarCollapsedChanged: ApplicationSettings.setValue("layout/measurements/sidebarCollapsed", sidebarCollapsed)
        onNewMeasurementsWindowRequested: function (jobId, measurementId) {
            applicationWindow.openMeasurementsWindow(jobId, measurementId);
        }
        onNewRemoteMeasurementsWindowRequested: function (host, measurementId) {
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

        onTriggered: ApplicationSettings.setValue("layout/properties/height", analysisView.propertiesHeight)
    }

    Timer {
        id: sidebarSaveTimer

        interval: 200

        onTriggered: ApplicationSettings.setValue("layout/sidebar/width", analysisView.sidebarWidth)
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
            function onNewMessage(title, text) {
                message.showError(title + "<br/>" + text);
            }

            function onErrorReported(text) {
                message.showError(text);
            }

            target: Notifier
        }
    }

    Design.Dialog {
        id: exitPreparationDialog

        objectName: "exitPreparationDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 320)
        modal: true
        closePolicy: Popup.NoAutoClose
        visible: applicationWindow.exitPending
        title: qsTr("Closing…")

        contentItem: Label {
            text: qsTr("Checking worker status…")
        }
    }

    Design.Dialog {
        id: recordingExitDialog

        objectName: "recordingExitDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 560)
        modal: true
        title: applicationWindow.recordingNeedsAttention ? qsTr("Recording needs attention") : qsTr("Capture is active or unconfirmed")

        contentItem: ColumnLayout {
            Design.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: applicationWindow.recordingNeedsAttention ? qsTr("Resolve the archive error in Measurements before quitting. Once storage is available, use Stop to retry saving.") : qsTr("Stop recordings or checks before quitting, or keep the application minimized. A lost connection does not confirm that capture stopped. If the worker cannot be reached, you can still quit; an unfinished recording is then not confirmed.")
            }

            Design.Button {
                text: qsTr("Keep application minimized")

                onClicked: {
                    recordingExitDialog.close();
                    applicationWindow.showMinimized();
                }
            }

            Design.Button {
                objectName: "quitWithoutConfirmation"
                visible: applicationWindow.recordingNeedsAttention === false && Worker.connectionState !== Core.ConnectionState.Ready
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

                readonly property bool goToMeasurements: applicationWindow.recordingNeedsAttention || applicationWindow.unconfirmedRecording || applicationWindow.activeRecordingCount > 0

                objectName: "returnFromCaptureExit"
                text: returnFromCaptureExitButton.goToMeasurements ? qsTr("Return to measurements") : qsTr("Return")

                onClicked: {
                    if (returnFromCaptureExitButton.goToMeasurements) {
                        applicationWindow.measurementsMode = true;
                        measurementsView.page = Measurements.MeasurementsView.Overview;
                    }
                    recordingExitDialog.close();
                }
            }
        }
    }

    Shortcuts {
        id: shortcutsPopup

        anchors.centerIn: parent
    }

    Elements.SourceExportDialog {
        id: saveDialog

        currentFolder: applicationWindow.homeFolder
        defaultSuffix: "ofm"
        nameFilters: ["OpenForkMeasure (*.ofm)"]

        onAccepted: Sources.save(saveDialog.selectedFile)
    }

    Elements.SourceExportDialog {
        id: openDialog

        fileMode: FileDialog.OpenFile
        currentFolder: applicationWindow.homeFolder
        defaultSuffix: "ofm"
        nameFilters: ["OpenForkMeasure & Open Sound Meter (*.ofm *.osm)", "OpenForkMeasure (*.ofm)", "Open Sound Meter (*.osm)"]

        onAccepted: function (): void {
            analysisView.propertiesBar.clear();
            if (!Sources.load(openDialog.selectedFile)) {
                message.showError(qsTr("could not open the file"));
            }
        }
    }

    Elements.SourceExportDialog {
        id: importDialog

        fileMode: FileDialog.OpenFile
        currentFolder: applicationWindow.homeFolder
        defaultSuffix: "txt"
        nameFilters: ["txt transfer data file (*.txt *.cal)", "csv transfer data file (*.csv)", "txt impulse data file (*.txt)", "csv impulse data file (*.csv)", "wav impulse data file (*.wav)", "frd transfer data file (*.frd)", "Open Sound Meter (*.osm *.ofm)"]

        onAccepted: function (): void {
            analysisView.propertiesBar.clear();
            if (!Sources.import(importDialog.selectedFile, importDialog.selectedNameFilter.index)) {
                message.showError(qsTr("could not open the file"));
            }
        }
    }

    Design.ConfirmationDialog {
        id: closeConfirmation

        objectName: "closeAppConfirmation"
        title: qsTr("Close OpenForkMeasure?")
        message: qsTr("The analysis sources and settings are saved before the worker stops capture.")
        confirmText: qsTr("Close")

        onAccepted: applicationWindow.closeAccepted()
    }
}
