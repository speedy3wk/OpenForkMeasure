import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "Design" as Design

Item {
    id: remoteProperties
    property var generatorCommandHost: null
    property string generatorCommandId: ""
    property string generatorField: ""
    property var generatorValue: null
    property bool generatorAcknowledged: false
    property string generatorMessage: ""

    function checkGeneratorResult() {
        if (!generatorAcknowledged || !generatorCommandHost)
            return;
        const generator = generatorCommandHost.workspaceSnapshot.generator || {};
        const actual = generator[generatorField];
        if (actual === generatorValue ||
                (typeof actual === "number" && typeof generatorValue === "number" &&
                 Math.abs(actual - generatorValue) < 0.001)) {
            generatorTimeout.stop();
            generatorCommandId = "";
            generatorMessage = qsTr("Generator state confirmed.");
        }
    }

    Timer {
        id: generatorTimeout
        interval: 10000
        onTriggered: {
            remoteProperties.generatorCommandId = "";
            remoteProperties.generatorMessage = qsTr("Generator result unknown; check the host state before retrying.");
        }
    }
    Connections {
        target: remoteProperties.generatorCommandHost
        function onWorkspaceSnapshotChanged() { remoteProperties.checkGeneratorResult(); }
        function onWorkspaceCommandFinished(id, response) {
            if (id !== remoteProperties.generatorCommandId)
                return;
            if (response.state !== "pending" && response.state !== "completed") {
                generatorTimeout.stop();
                remoteProperties.generatorCommandId = "";
                remoteProperties.generatorMessage = response.error || qsTr("Generator command failed.");
                return;
            }
            remoteProperties.generatorAcknowledged = true;
            remoteProperties.checkGeneratorResult();
        }
    }
    Dialog {
        id: generatorConfirmation
        property var targetHost: null
        title: qsTr("Change remote generator?")
        modal: true
        standardButtons: Dialog.Yes | Dialog.No
        Label { text: qsTr("This changes the sound output on the selected host."); wrapMode: Text.Wrap }
        onAccepted: {
            if (!targetHost || targetHost !== remoteClient.selectedHost) {
                remoteProperties.generatorMessage = qsTr("Host changed; generator command was not sent.");
                return;
            }
            remoteProperties.generatorAcknowledged = false;
            remoteProperties.generatorCommandHost = targetHost;
            remoteProperties.generatorCommandId = remoteProperties.generatorCommandHost.workspaceCommand(
                "setGenerator", {field: remoteProperties.generatorField,
                                 value: remoteProperties.generatorValue, confirmed: true});
            if (remoteProperties.generatorCommandId) {
                remoteProperties.generatorMessage = qsTr("Waiting for generator state…");
                generatorTimeout.restart();
            } else {
                remoteProperties.generatorMessage = qsTr("Generator command could not be sent.");
            }
        }
    }
    ScrollView {
        id: remoteScroll
        anchors.fill: parent
        clip: true
        contentWidth: availableWidth
    ColumnLayout {
        width: remoteScroll.availableWidth
        spacing: 8

        RowLayout {
            Design.Button {
                text: remoteServer.active ? qsTr("Stop server") : qsTr("Start server")
                onClicked: remoteServer.active = !remoteServer.active
            }
            Design.Label {
                Layout.fillWidth: true
                text: remoteServer.active ? qsTr("Encrypted server active") : qsTr("Server offline")
            }
        }
        Design.Label {
            Layout.fillWidth: true
            text: remoteServer.lastError
            visible: text.length > 0
            wrapMode: Text.Wrap
        }
        Design.Label {
            Layout.fillWidth: true
            visible: remoteServer.active
            text: qsTr("Share this pairing code privately with observers. Restarting the server revokes it.")
            wrapMode: Text.Wrap
        }
        TextArea {
            Layout.fillWidth: true
            visible: remoteServer.active
            readOnly: true
            selectByMouse: true
            wrapMode: Text.WrapAnywhere
            text: remoteServer.pairingCode
        }
        Design.Switch {
            objectName: "remoteControlGrant"
            text: qsTr("Allow paired peers to control Measurements")
            enabled: remoteServer.active
            checked: remoteServer.controlEnabled
            onToggled: remoteServer.controlEnabled = checked
        }
        Design.Switch {
            objectName: "remoteGeneratorGrant"
            text: qsTr("Additionally allow generator control")
            enabled: remoteServer.active && remoteServer.controlEnabled
            checked: remoteServer.generatorEnable
            onToggled: remoteServer.generatorEnable = checked
        }
        Design.Label {
            Layout.fillWidth: true
            text: qsTr("Grants apply to every paired peer. Remote deletion is never allowed.")
            wrapMode: Text.Wrap
        }
        RowLayout {
            Design.Button {
                text: remoteClient.active ? qsTr("Stop discovery") : qsTr("Discover hosts")
                onClicked: remoteClient.active = !remoteClient.active
            }
            Design.Label {
                Layout.fillWidth: true
                text: remoteClient.discoveredHosts.length ? qsTr("Discovered: %1").arg(remoteClient.discoveredHosts) : qsTr("No host discovered yet")
            }
        }
        RowLayout {
            TextField {
                id: hostField
                Layout.fillWidth: true
                placeholderText: qsTr("Host or IP address")
            }
            TextField {
                id: portField
                Layout.preferredWidth: 90
                text: "49007"
                validator: IntValidator { bottom: 1; top: 65535 }
                Accessible.name: qsTr("Port")
            }
        }
        RowLayout {
            TextField {
                id: codeField
                Layout.fillWidth: true
                placeholderText: qsTr("Pairing code")
                echoMode: TextInput.Password
            }
            Design.Button {
                text: qsTr("Connect")
                onClicked: {
                    remoteClient.addHost(hostField.text, Number(portField.text), codeField.text);
                    codeField.clear();
                }
            }
        }
        Design.Label {
            Layout.fillWidth: true
            visible: remoteClient.lastError.length > 0
            text: remoteClient.lastError
            wrapMode: Text.Wrap
        }
        Repeater {
            model: remoteClient.hosts
            delegate: RowLayout {
                required property var modelData
                objectName: "remoteHostRow"
                Layout.fillWidth: true
                Design.Button {
                    text: remoteClient.selectedHost === modelData ? qsTr("Selected") : qsTr("Select")
                    onClicked: remoteClient.selectHost(modelData)
                }
                Design.Label {
                    Layout.fillWidth: true
                    text: modelData.peerHost + ":" + modelData.peerPort + " · " + modelData.connectionState
                          + (modelData.lastError ? " — " + modelData.lastError : "")
                    wrapMode: Text.Wrap
                }
                Design.Button {
                    text: qsTr("Disconnect")
                    onClicked: remoteClient.removeHost(modelData)
                }
            }
        }
        RowLayout {
            readonly property var host: remoteClient.selectedHost
            readonly property var generator: host && host.workspaceSnapshot.generator || ({})
            visible: !!host && generator.controlEnabled === true
            enabled: visible && host.connectionState === "connected" && !remoteProperties.generatorCommandId
            Design.Button {
                text: parent.generator.enabled ? qsTr("Stop remote generator") : qsTr("Start remote generator")
                onClicked: {
                    remoteProperties.generatorField = "enabled";
                    remoteProperties.generatorValue = !parent.generator.enabled;
                    generatorConfirmation.targetHost = parent.host;
                    generatorConfirmation.open();
                }
            }
            TextField {
                id: remoteGeneratorGain
                Layout.preferredWidth: 75
                text: parent.generator.gain === undefined ? "" : parent.generator.gain
                validator: DoubleValidator { bottom: -90; top: 0 }
                Accessible.name: qsTr("Generator gain in dB")
            }
            Design.Button {
                text: qsTr("Set gain")
                enabled: remoteGeneratorGain.acceptableInput
                onClicked: {
                    remoteProperties.generatorField = "gain";
                    remoteProperties.generatorValue = Number(remoteGeneratorGain.text);
                    generatorConfirmation.targetHost = parent.host;
                    generatorConfirmation.open();
                }
            }
        }
        Design.Label {
            Layout.fillWidth: true
            visible: remoteProperties.generatorMessage.length > 0
            text: remoteProperties.generatorMessage
            wrapMode: Text.Wrap
        }
        Item { Layout.fillHeight: true }
    }
    }
}
