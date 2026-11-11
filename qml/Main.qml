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

import OpenForkMeasure.Menu as Menu
import OpenForkMeasure.Elements as Elements
import OpenForkMeasure.Measurement as SoundLevel
import OpenForkMeasure.Design as Design

ApplicationWindow {
    id:applicationWindow

    property alias properiesbar: bottomtab
    property alias charts: charts
    property alias dataSourceList : righttab
    property alias message : message
    property alias dialog : dialog
    property alias sideMenu: sideMenu
    property string backgroundColor: Design.Theme.background
    property string accentColor: Design.Theme.accent
    readonly property url homeFolder: StandardPaths.standardLocations(StandardPaths.HomeLocation)[0]
    property bool layoutPersistenceReady: false
    property var soundLevelWindows: []
    property bool measurementMode: false
    readonly property int activeRecordingCount: measurementWorkspace.sessions.filter(function(session) {
        const recording = measurementWorker.recordings[session.id];
        return recording && (recording.state === "recording" || recording.state === "starting" || recording.state === "persistence-error");
    }).length
    function openMeasurementPreparation() {
        measurementPane.page = "preparation";
    }
    readonly property bool unconfirmedRecording: measurementWorkspace.sessions.some(function(session) {
        const recording = measurementWorker.recordings[session.id];
        return session.state === "recording-requested" && (!recording || recording.fresh !== true);
    })

    visible: true
    flags: Qt.Window
    title: "OpenForkMeasure"
    Component.onCompleted: {
        if (applicationAppearance.visibility === Appearance.FullScreen) {
            return ;
        }

        var mainwindowSettings = applicationSettings.getGroup("mainwindow");

        width   = mainwindowSettings.value("width", minimumWidth);
        height  = mainwindowSettings.value("height", minimumHeight);
        x       = mainwindowSettings.value("x", (Screen.width  - width)  / 2);
        y       = mainwindowSettings.value("y", (Screen.height - height) / 2);

        applicationWindow.onWidthChanged.connect(function() {applicationSettings.setValue("mainwindow/width", width)});
        applicationWindow.onHeightChanged.connect(function() {applicationSettings.setValue("mainwindow/height", height)});
        applicationWindow.onXChanged.connect(function() {applicationSettings.setValue("mainwindow/x", x)});
        applicationWindow.onYChanged.connect(function() {applicationSettings.setValue("mainwindow/y", y)});

        Qt.callLater(function() {
            righttab.SplitView.preferredWidth = applicationSettings.value("layout/sidebar/width", 280);
            bottomtab.SplitView.preferredHeight = applicationSettings.value("layout/properties/height", 180);
            layoutPersistenceReady = true;
        });
    }
    minimumWidth: 768
    minimumHeight: 540
    visibility: applicationAppearance.visibility
    color: Design.Theme.background
    font.family: Qt.application.font.family
    Material.theme: applicationAppearance.darkMode ? Material.Dark : Material.Light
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
    onClosing: function (close) {
        if (!askBeforeClose) {
            return;
        }
        if (measurementWorker.recordingMayBeActive) {
            close.accepted = false;
            recordingExitDialog.open();
            return;
        }
        if (!charts.preparePreset()) {
            close.accepted = false;
            return;
        }
        if (!applicationSettings.flush()) {
            close.accepted = false;
            message.showError(qsTr("The current analysis view could not be saved."));
            return;
        }

        dialog.title = qsTr("Close OpenForkMeasure?")
        dialog.accepted.connect(closeAccepted);
        dialog.rejected.connect(closeRejected);
        close.accepted = false;
        dialog.open();
    }
    function closeAccepted() {
        autoSaver.stop();
        if (!autoSaver.save() || !applicationSettings.flush()) {
            autoSaver.start();
            closeRejected();
            message.showError(qsTr("The analysis sources or settings could not be saved."));
            return;
        }
        askBeforeClose = false;
        const windows = soundLevelWindows.slice();
        for (let i = 0; i < windows.length; ++i)
            windows[i].close();
        close();
    }
    function closeRejected() {
        dialog.accepted.disconnect(closeAccepted);
        dialog.rejected.disconnect(closeRejected);
    }

    Menu.Side {
        id:sideMenu
        interactive: applicationAppearance.showMenuBar ? false : true
    }
    AppActions {
        id: appActions
    }
    Menu.Top {
        id: topMenu;
    }

    Component {
        id: soundLevelWindow
        SoundLevel.Workspace {
            id: soundLevelView
            onNewWindowRequested: function(jobId, sessionId) {
                applicationWindow.openMeasurementWindow(jobId, sessionId);
            }
            onNewRemoteWindowRequested: function(host, sessionId) {
                applicationWindow.openRemoteMeasurementWindow(host, sessionId);
            }
            onWindowClosing: {
                applicationWindow.soundLevelWindows = applicationWindow.soundLevelWindows.filter(
                    function(window) { return window !== soundLevelView; });
            }
        }
    }

    function openSoundLevelWorkspace(jobId) {
        measurementMode = true;
        if (jobId)
            measurementPane.selectedJobId = jobId;
    }

    function openMeasurementWindow(jobId, sessionId) {
        const window = soundLevelWindow.createObject(applicationWindow, {
            selectedJobId: jobId || "",
            selectedSessionId: sessionId || "",
            sidebarWidth: measurementPane.sidebarWidth
        });
        if (!window) {
            console.error("Could not create the sound-level workspace window");
            return;
        }
        soundLevelWindows = soundLevelWindows.concat([window]);
        window.show();
        window.raise();
        window.requestActivate();
    }

    function openRemoteMeasurementWindow(host, sessionId) {
        const window = soundLevelWindow.createObject(applicationWindow, {
            remoteHostContext: host,
            remoteSessionId: sessionId,
            sidebarWidth: measurementPane.sidebarWidth
        });
        if (!window)
            return;
        soundLevelWindows = soundLevelWindows.concat([window]);
        window.show();
        window.raise();
        window.requestActivate();
    }

    menuBar: (applicationAppearance.showMenuBar ? topMenu : null)

    header: Design.Pane {
        padding: 8
        implicitHeight: 52
        background: Rectangle { color: Design.Theme.surface; border.color: Design.Theme.border }
        RowLayout {
            anchors.fill: parent
            anchors.margins: 8
            Design.Label { text: "OpenForkMeasure"; font.bold: true; color: Design.Theme.secondary }
            Item { Layout.fillWidth: true }
            Design.ToolButton {
                objectName: "analysisMode"
                text: qsTr("Analysis")
                checkable: true
                checked: !applicationWindow.measurementMode
                onClicked: applicationWindow.measurementMode = false
            }
            Design.ToolButton {
                objectName: "measurementsMode"
                text: qsTr("Measurements")
                checkable: true
                checked: applicationWindow.measurementMode
                onClicked: applicationWindow.measurementMode = true
            }
            Item { Layout.fillWidth: true }
            Design.ToolButton {
                objectName: "activeRecordings"
                text: applicationWindow.unconfirmedRecording || measurementWorker.connectionState !== "ready" && measurementWorker.recordingMayBeActive ?
                          qsTr("Recording state unknown") : applicationWindow.activeRecordingCount === 1 ? qsTr("1 active recording") :
                          qsTr("%1 active recordings").arg(applicationWindow.activeRecordingCount)
                onClicked: {
                    applicationWindow.measurementMode = true;
                    measurementPane.page = "overview";
                }
            }
        }
    }

    SplitView {
        visible: !applicationWindow.measurementMode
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

            Charts {
                id: charts
                SplitView.fillHeight: true
                SplitView.minimumHeight: 300
            }

            PropetiesBar {
                id: bottomtab
                SplitView.minimumHeight: 140
                SplitView.preferredHeight: 180
                SplitView.maximumHeight: Math.max(180, workspaceSplit.height * 0.55)
                onHeightChanged: if (layoutPersistenceReady) propertiesSaveTimer.restart()
            }
        }

        SideBar {
            id: righttab
            SplitView.minimumWidth: 240
            SplitView.preferredWidth: 280
            SplitView.maximumWidth: Math.min(440, applicationWindow.width * 0.45)
            onWidthChanged: if (layoutPersistenceReady) sidebarSaveTimer.restart()
        }
    }

    SoundLevel.WorkspacePane {
        id: measurementPane
        sidebarWidth: applicationSettings.value("layout/measurements/sidebarWidth", 230)
        onSidebarWidthChanged: measurementSidebarSaveTimer.restart()
        anchors.fill: parent
        visible: applicationWindow.measurementMode
        onNewWindowRequested: function(jobId, sessionId) {
            applicationWindow.openMeasurementWindow(jobId, sessionId);
        }
        onNewRemoteWindowRequested: function(host, sessionId) {
            applicationWindow.openRemoteMeasurementWindow(host, sessionId);
        }
    }

    Timer {
        id: measurementSidebarSaveTimer
        interval: 200
        onTriggered: applicationSettings.setValue("layout/measurements/sidebarWidth", measurementPane.sidebarWidth)
    }

    Timer {
        id: propertiesSaveTimer
        interval: 200
        onTriggered: applicationSettings.setValue("layout/properties/height", bottomtab.height)
    }

    Timer {
        id: sidebarSaveTimer
        interval: 200
        onTriggered: applicationSettings.setValue("layout/sidebar/width", righttab.width)
    }

    About {
        id: aboutpopup
        x: 100
        y: 100
        width: applicationWindow.width - 200
        height: applicationWindow.height - 200
        // visible: applicationAppearance.showAboutOnStartup
        visible: false
    }

    Updater {
        id: update
    }

    Message {
        id: message

        Connections {
            target: notifier
            function onNewMessage(title, text) {
                message.showError(title + "<br/>" + text);
            }
        }
    }

    ModalDialog {
        id: dialog
    }
    Dialog {
        id: recordingExitDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 560)
        modal: true
        title: qsTr("Recording is active or unconfirmed")
        contentItem: ColumnLayout {
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                text: qsTr("Stop recordings explicitly in Measurements before quitting, or keep the application minimized. A lost connection does not confirm that recording stopped.")
            }
            Button {
                text: qsTr("Keep application minimized")
                onClicked: {
                    recordingExitDialog.close();
                    applicationWindow.showMinimized();
                }
            }
            Design.Button {
                text: qsTr("Return to measurements")
                onClicked: {
                    applicationWindow.measurementMode = true;
                    measurementPane.page = "overview";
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
        defaultSuffix: "osm"
        nameFilters: ["OpenForkMeasure (*.osm)"]
        onAccepted: sourceList.save(saveDialog.selectedFile);
    }

    FileDialog {
        id: openDialog
        fileMode: FileDialog.OpenFile
        title: qsTr("Please choose a file's name")
        currentFolder: applicationWindow.homeFolder
        defaultSuffix: "osm"
        nameFilters: ["OpenForkMeasure (*.osm)"]
        onAccepted: function() {
            applicationWindow.properiesbar.clear();
            if (!sourceList.load(openDialog.selectedFile)) {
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
            "wav impulse data file (*.wav)"
        ]
        onAccepted: function() {
            applicationWindow.properiesbar.clear();
            if (!sourceList.import(importDialog.selectedFile, selectedNameFilter.index)) {
                message.showError(qsTr("could not open the file"));
            }
        }
    }
}
