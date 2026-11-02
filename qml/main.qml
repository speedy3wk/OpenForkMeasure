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
import QtQuick 2.7
import QtCore
import QtQuick.Controls 2.15
import QtQuick.Controls.Material 2.1
import QtQuick.Layouts 1.1
import QtQuick.Window 2.2
import QtQuick.Dialogs
import SourceModel 1.0
import OpenForkMeasure 1.0

import "menu" as Menu
import "elements" as Elements
import "Measurement" as SoundLevel

ApplicationWindow {
    id:applicationWindow

    property alias properiesbar: bottomtab
    property alias charts: charts
    property alias dataSourceList : righttab
    property alias message : message
    property alias dialog : dialog
    property alias sideMenu: sideMenu
    property string backgroundColor: Material.backgroundColor
    property string accentColor: Material.accent
    property string foregroundColor: Material.foreground
    readonly property bool narrowWindow: width < 1024
    readonly property url homeFolder: StandardPaths.standardLocations(StandardPaths.HomeLocation)[0]
    property bool layoutPersistenceReady: false
    property var soundLevelWindows: []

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
    color: applicationAppearance.darkMode ? Material.backgroundColor : "#FFFFFF"
    Material.theme: applicationAppearance.darkMode ? Material.Dark : Material.Light
    Material.accent: Material.Indigo

    Rectangle {
        color: applicationAppearance.darkMode ? Material.backgroundColor : "#ECECEC"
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

        dialog.title = qsTr("Close OpenForkMeasure?")
        dialog.accepted.connect(closeAccepted);
        dialog.rejected.connect(closeRejected);
        close.accepted = false;
        dialog.open();
    }
    function closeAccepted() {
        askBeforeClose = false;
        autoSaver.stop();
        autoSaver.save();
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
    Menu.Top {
        id: topMenu;
    }

    Component {
        id: soundLevelWindow
        SoundLevel.Workspace {
            id: soundLevelView
            onNewWindowRequested: function(jobId) {
                applicationWindow.openSoundLevelWorkspace(jobId);
            }
            onWindowClosing: {
                applicationWindow.soundLevelWindows = applicationWindow.soundLevelWindows.filter(
                    function(window) { return window !== soundLevelView; });
            }
        }
    }

    function openSoundLevelWorkspace(jobId) {
        const window = soundLevelWindow.createObject(applicationWindow, {
            selectedJobId: jobId || ""
        });
        if (!window) {
            console.error("Could not create the sound-level workspace window");
            return;
        }
        soundLevelWindows.push(window);
        window.show();
        window.raise();
        window.requestActivate();
    }

    menuBar: (applicationAppearance.showMenuBar ? topMenu : null)

    SplitView {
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
                text: qsTr("Closing a window does not stop the measurement worker. Stop sessions explicitly in Sound level & protocol before quitting, or keep the application minimized. A lost connection is not confirmation that recording stopped.")
            }
            Button {
                text: qsTr("Keep application minimized")
                onClicked: {
                    recordingExitDialog.close();
                    applicationWindow.showMinimized();
                }
            }
            Button { text: qsTr("Return and stop measurements"); onClicked: recordingExitDialog.close() }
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
