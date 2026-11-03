pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Frame {
    id: companion
    required property var worker
    padding: 16
    background: Rectangle {
        color: companion.Material.theme === Material.Dark ? "#22242A" : "#F4F6FA"
        radius: 10
        border.color: companion.Material.theme === Material.Dark ? "#373A43" : "#E0E4EB"
    }
    readonly property string stateText: {
        switch (worker.connectionState) {
        case "disconnected": return qsTr("Not connected");
        case "connecting": return qsTr("Connecting");
        case "authenticating": return qsTr("Connecting");
        case "ready": return worker.status.activeSessions > 0 ?
                                qsTr("Recording - %1 active").arg(worker.status.activeSessions) :
                            worker.status.activeDevices > 0 ?
                                qsTr("Ready - %1 input devices").arg(worker.status.activeDevices) :
                                qsTr("Ready - idle");
        case "reconnecting": return qsTr("Reconnecting");
        case "error": return qsTr("Connection error");
        default: return qsTr("Unavailable");
        }
    }

    ColumnLayout {
        width: parent.width
        spacing: 10
        Label {
            Layout.fillWidth: true
            text: qsTr("Audio capture - %1").arg(companion.stateText)
            font.bold: true
            font.pixelSize: 15
            wrapMode: Text.WordWrap
            objectName: "companionStatus"
        }
        Label {
            Layout.fillWidth: true
            text: qsTr("Connect to record from the selected Measurement input. Closing this window does not stop an active recording; stop it from the recording controls.")
            wrapMode: Text.WordWrap
            opacity: 0.76
        }
        Flow {
            Layout.fillWidth: true
            spacing: 6
            Button {
                objectName: "connectCompanion"
                text: qsTr("Connect audio capture")
                enabled: companion.worker.launchSupported &&
                         (companion.worker.connectionState === "disconnected" ||
                          companion.worker.connectionState === "error")
                onClicked: companion.worker.connectToWorker(true)
            }
            Button {
                objectName: "disconnectCompanion"
                text: qsTr("Disconnect")
                enabled: companion.worker.connectionState !== "disconnected" &&
                         companion.worker.connectionState !== "error"
                onClicked: companion.worker.disconnectFromWorker()
            }
            Button {
                objectName: "stopCompanion"
                text: qsTr("Stop idle capture")
                enabled: companion.worker.connectionState === "ready" && companion.worker.status.activeDevices === 0
                onClicked: stopDialog.open()
            }
        }
        Label {
            Layout.fillWidth: true
            visible: !companion.worker.launchSupported
            text: qsTr("Audio capture is not available on this platform.")
            wrapMode: Text.WordWrap
        }
        Label {
            Layout.fillWidth: true
            visible: companion.worker.lastError.length > 0
            text: companion.worker.lastError
            color: Material.color(Material.Red)
            wrapMode: Text.WrapAnywhere
            Accessible.role: Accessible.AlertMessage
        }
    }

    Dialog {
        id: stopDialog
        objectName: "stopCompanionDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(460, parent ? parent.width - 32 : 460)
        title: qsTr("Stop audio capture?")
        modal: true
        padding: 20
        onAccepted: companion.worker.shutdownIdleWorker()
        ColumnLayout {
            width: parent.width
            Label {
                Layout.fillWidth: true
                text: qsTr("This disconnects audio capture for all measurement windows. You can connect again at any time. Active recordings must be stopped first.")
                wrapMode: Text.WordWrap
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button {
                    text: qsTr("Cancel")
                    onClicked: stopDialog.reject()
                }
                Button {
                    objectName: "confirmStopCompanion"
                    text: qsTr("Stop audio capture")
                    enabled: companion.worker.connectionState === "ready" && companion.worker.status.activeDevices === 0
                    onClicked: stopDialog.accept()
                }
            }
        }
    }
}
