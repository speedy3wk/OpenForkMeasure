pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

Frame {
    id: companion
    required property var worker
    readonly property string stateText: {
        switch (worker.connectionState) {
        case "disconnected": return qsTr("Disconnected");
        case "connecting": return qsTr("Connecting");
        case "authenticating": return qsTr("Authenticating");
        case "ready": return worker.status.activeSessions > 0 ?
                                qsTr("Connected / %1 recording sessions").arg(worker.status.activeSessions) :
                            worker.status.activeDevices > 0 ?
                                qsTr("Connected / %1 input devices").arg(worker.status.activeDevices) :
                                qsTr("Connected / idle");
        case "reconnecting": return qsTr("Connection lost / reconnecting");
        case "error": return qsTr("Connection error");
        default: return qsTr("Unknown state");
        }
    }

    ColumnLayout {
        width: parent.width
        spacing: 6
        Label {
            Layout.fillWidth: true
            text: qsTr("Measurement companion: %1").arg(companion.stateText)
            font.bold: true
            wrapMode: Text.WordWrap
            objectName: "companionStatus"
        }
        Label {
            Layout.fillWidth: true
            text: qsTr("Desktop OSM inputs and recording sessions share native capture in this process. Disconnecting this status view or closing a measurement window does not stop recording. Stop sessions explicitly before quitting.")
            wrapMode: Text.WordWrap
        }
        Flow {
            Layout.fillWidth: true
            spacing: 8
            Button {
                objectName: "connectCompanion"
                text: qsTr("Connect / start companion")
                enabled: companion.worker.launchSupported &&
                         (companion.worker.connectionState === "disconnected" ||
                          companion.worker.connectionState === "error")
                onClicked: companion.worker.connectToWorker(true)
            }
            Button {
                objectName: "disconnectCompanion"
                text: qsTr("Disconnect UI")
                enabled: companion.worker.connectionState !== "disconnected" &&
                         companion.worker.connectionState !== "error"
                onClicked: companion.worker.disconnectFromWorker()
            }
            Button {
                objectName: "stopCompanion"
                text: qsTr("Stop idle companion")
                enabled: companion.worker.connectionState === "ready" && companion.worker.status.activeDevices === 0
                onClicked: stopDialog.open()
            }
        }
        Label {
            visible: !companion.worker.launchSupported
            text: qsTr("Starting a measurement companion process is not supported on this platform.")
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        Label {
            Layout.fillWidth: true
            visible: companion.worker.lastUpdateUtc.length > 0
            text: qsTr("Last status response: %1\nWorker: %2")
                .arg(companion.worker.lastUpdateUtc)
                .arg(companion.worker.status.instanceId || "")
            wrapMode: Text.WrapAnywhere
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
        title: qsTr("Stop idle companion?")
        modal: true
        onAccepted: companion.worker.shutdownIdleWorker()
        ColumnLayout {
            width: parent.width
            Label {
                Layout.fillWidth: true
                text: qsTr("This stops the shared idle companion for every window. The UI will remain open. Active audio input subscriptions prevent shutdown.")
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
                    text: qsTr("Stop idle companion")
                    enabled: companion.worker.connectionState === "ready" && companion.worker.status.activeDevices === 0
                    onClicked: stopDialog.accept()
                }
            }
        }
    }
}
