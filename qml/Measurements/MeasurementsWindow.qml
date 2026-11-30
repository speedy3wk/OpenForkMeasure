pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Menu as Menu
import OpenForkMeasure

ApplicationWindow {
    id: window
    property alias selectedJobId: measurementsView.selectedJobId
    property alias selectedMeasurementId: measurementsView.selectedMeasurementId
    property alias selectedJob: measurementsView.selectedJob
    property alias page: measurementsView.page
    property alias sidebarWidth: measurementsView.sidebarWidth
    property alias sidebarCollapsed: measurementsView.sidebarCollapsed
    property alias remoteHostContext: measurementsView.remoteHostContext
    property alias remoteMeasurementId: measurementsView.remoteMeasurementId
    signal newMeasurementsWindowRequested(string jobId, string measurementId)
    signal newRemoteMeasurementsWindowRequested(var host, string measurementId)
    signal windowClosing
    width: 1100
    height: 760
    minimumWidth: 600
    minimumHeight: 540
    visible: false
    color: Design.Theme.background
    Material.theme: Design.Theme.dark ? Material.Dark : Material.Light
    Material.background: Design.Theme.background
    Material.foreground: Design.Theme.foreground
    Material.accent: Design.Theme.accent
    title: measurementsView.remoteMeasurementId && measurementsView.remoteHostContext ? measurementsView.remoteHostContext.peerHost + ":" + measurementsView.remoteHostContext.peerPort + " · " + qsTr("Measurements") :
           measurementsView.selectedMeasurement ? (measurementsView.selectedMeasurement.displayName || measurementsView.selectedMeasurement.name) + " · " + qsTr("Measurements") : qsTr("Measurements")
    function selectFirstJob() { measurementsView.selectFirstJob(); }
    function selectMeasurement(id: string): void { measurementsView.selectMeasurement(id); }
    onClosing: {
        windowClosing();
        Qt.callLater(function(): void { if (window) window.destroy(); });
    }
    MeasurementsView {
        id: measurementsView
        anchors.fill: parent
        onNewMeasurementsWindowRequested: function(jobId, measurementId) { window.newMeasurementsWindowRequested(jobId, measurementId); }
        onNewRemoteMeasurementsWindowRequested: function(host, measurementId) { window.newRemoteMeasurementsWindowRequested(host, measurementId); }
    }
    // Secondary windows have no menu bar, so the commands that act on this window are bound here.
    Menu.ActionShortcut {
        actionId: "measurements.recording"
        enabled: measurementsView.recordingActionAvailable
        onActivated: measurementsView.triggerRecordingAction()
    }
    Menu.ActionShortcut {
        actionId: "measurements.newWindow"
        onActivated: window.newMeasurementsWindowRequested(measurementsView.selectedJobId, "")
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
