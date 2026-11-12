pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Menu as Menu
import OpenForkMeasure

ApplicationWindow {
    id: window
    property alias selectedJobId: workspace.selectedJobId
    property alias selectedSessionId: workspace.selectedSessionId
    property alias selectedJob: workspace.selectedJob
    property alias page: workspace.page
    property alias focusMode: workspace.focusMode
    property alias sidebarWidth: workspace.sidebarWidth
    property alias remoteHostContext: workspace.remoteHostContext
    property alias remoteSessionId: workspace.remoteSessionId
    signal newWindowRequested(string jobId, string sessionId)
    signal newRemoteWindowRequested(var host, string sessionId)
    signal windowClosing
    width: 1100
    height: 760
    minimumWidth: 600
    minimumHeight: 540
    visible: false
    color: Design.Theme.background
    font.family: Qt.application.font.family
    Material.theme: Design.Theme.dark ? Material.Dark : Material.Light
    Material.background: Design.Theme.background
    Material.foreground: Design.Theme.foreground
    Material.accent: Design.Theme.accent
    title: workspace.remoteSessionId && workspace.remoteHostContext ? workspace.remoteHostContext.peerHost + ":" + workspace.remoteHostContext.peerPort + " · " + qsTr("Measurements") :
           workspace.selectedSession ? (workspace.selectedSession.displayName || workspace.selectedSession.name) + " · " + qsTr("Measurements") : qsTr("Measurements")
    function selectFirstJob() { workspace.selectFirstJob(); }
    function selectSession(id) { workspace.selectSession(id); }
    onClosing: {
        windowClosing();
        Qt.callLater(function() { window.destroy(); });
    }
    WorkspacePane {
        id: workspace
        anchors.fill: parent
        onNewWindowRequested: function(jobId, sessionId) { window.newWindowRequested(jobId, sessionId); }
        onNewRemoteWindowRequested: function(host, sessionId) { window.newRemoteWindowRequested(host, sessionId); }
    }
    // Secondary windows have no menu bar, so the commands that act on this window are bound here.
    Menu.ActionShortcut {
        actionId: "measurements.recording"
        enabled: workspace.recordingActionAvailable
        onActivated: workspace.triggerRecordingAction()
    }
    Menu.ActionShortcut {
        actionId: "measurements.newWindow"
        onActivated: window.newWindowRequested(workspace.selectedJobId, "")
    }
    Menu.ActionShortcut {
        actionId: "view.toggleAppearance"
        onActivated: ApplicationAppearance.darkMode = !ApplicationAppearance.darkMode
    }
    Menu.ActionShortcut {
        actionId: "view.fullScreen"
        enabled: Qt.platform.os !== "ios" && Qt.platform.os !== "android"
        onActivated: window.visibility === Window.FullScreen ? window.showNormal() : window.showFullScreen()
    }
}
