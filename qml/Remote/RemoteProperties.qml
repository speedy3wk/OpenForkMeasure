pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic as Basic
import QtQuick.Layouts
import OpenForkMeasure.Design as Design
import OpenForkMeasure
import OpenForkMeasure as Core

Item {
    id: remoteProperties

    property var generatorCommandHost: null
    property string generatorCommandId: ""
    property string generatorField: ""
    property var generatorValue: null
    property bool generatorAcknowledged: false
    property string generatorMessage: ""

    function generatorFieldValue(generator: var, field: string): var {
        switch (field) {
        case "enabled":
            return generator.enabled;
        case "gain":
            return generator.gain;
        case "type":
            return generator.type;
        case "frequency":
            return generator.frequency;
        case "duration":
            return generator.duration;
        case "evenPolarity":
            return generator.evenPolarity;
        case "deviceId":
            return generator.deviceId;
        case "channels":
            return generator.channels;
        case "sweep":
            return {
                start: generator.startFrequency,
                end: generator.endFrequency
            };
        }
        return undefined;
    }

    function checkGeneratorResult() {
        if (!generatorAcknowledged || !generatorCommandHost)
            return;
        const generator = generatorCommandHost.workspaceSnapshot.generator || {};
        const actual = generatorFieldValue(generator, generatorField);
        if ((generatorField === "channels" && Array.isArray(actual) && actual.slice().sort().join(",") === generatorValue.slice().sort().join(",")) || (generatorField === "sweep" && generator.startFrequency === generatorValue.start && generator.endFrequency === generatorValue.end) || actual === generatorValue || (typeof actual === "number" && typeof generatorValue === "number" && Math.abs(actual - generatorValue) < 0.001)) {
            generatorTimeout.stop();
            generatorCommandId = "";
            generatorMessage = qsTr("Generator state confirmed.");
        }
    }

    function confirmGenerator(field, value, host) {
        generatorField = field;
        generatorValue = value;
        generatorConfirmation.targetHost = host;
        generatorConfirmation.open();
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
        function onWorkspaceSnapshotChanged() {
            remoteProperties.checkGeneratorResult();
        }

        function onWorkspaceCommandFinished(id, response) {
            if (id !== remoteProperties.generatorCommandId)
                return;
            if (["pending", "completed"].indexOf(response.state) < 0) {
                generatorTimeout.stop();
                remoteProperties.generatorCommandId = "";
                remoteProperties.generatorMessage = response.error || qsTr("Generator command failed.");
                return;
            }
            remoteProperties.generatorAcknowledged = true;
            remoteProperties.checkGeneratorResult();
        }

        target: remoteProperties.generatorCommandHost
    }

    Design.Dialog {
        id: generatorConfirmation

        property var targetHost: null

        title: qsTr("Change remote generator?")
        modal: true
        standardButtons: Basic.Dialog.Yes | Basic.Dialog.No

        onAccepted: {
            if (!targetHost || targetHost !== RemoteClient.selectedHost) {
                remoteProperties.generatorMessage = qsTr("Host changed; generator command was not sent.");
                return;
            }
            remoteProperties.generatorAcknowledged = false;
            remoteProperties.generatorCommandHost = targetHost;
            remoteProperties.generatorCommandId = remoteProperties.generatorCommandHost.workspaceCommand("setGenerator", {
                field: remoteProperties.generatorField,
                value: remoteProperties.generatorValue,
                confirmed: true
            });
            if (remoteProperties.generatorCommandId) {
                remoteProperties.generatorMessage = qsTr("Waiting for generator state…");
                generatorTimeout.restart();
            } else {
                remoteProperties.generatorMessage = qsTr("Generator command could not be sent.");
            }
        }

        Design.Label {
            text: qsTr("This changes the sound output on the selected host.")
            wrapMode: Text.Wrap
        }
    }

    Design.Dialog {
        id: revokeConfirmation

        title: qsTr("Revoke all pairings?")
        modal: true
        standardButtons: Basic.Dialog.Yes | Basic.Dialog.Cancel

        onAccepted: RemoteServer.revokePairings()

        Design.Label {
            text: qsTr("All paired peers must pair again. Recordings continue on this host.")
            wrapMode: Text.Wrap
        }
    }

    Design.Dialog {
        id: forgetConfirmation

        property var targetHost: null

        title: qsTr("Forget this pairing?")
        modal: true
        standardButtons: Basic.Dialog.Yes | Basic.Dialog.Cancel

        onAccepted: RemoteClient.removeHost(targetHost)

        Design.Label {
            text: qsTr("This removes the saved credentials on this device. To revoke access for all peers, revoke pairings on the server.")
            wrapMode: Text.Wrap
        }
    }

    Design.ScrollView {
        id: remoteScroll

        anchors.fill: parent
        clip: true
        contentWidth: availableWidth

        ColumnLayout {
            width: remoteScroll.availableWidth
            spacing: 8

            Design.SectionHeader {
                text: qsTr("This host")
            }

            Design.Card {
                Design.SettingRow {
                    label: qsTr("Remote server")
                    value: RemoteServer.active ? qsTr("Listening on port %1").arg(RemoteServer.port) : qsTr("Stopped")

                    Design.StatusIndicator {
                        status: RemoteServer.active ? "ready" : "idle"
                        text: RemoteServer.active ? qsTr("Active") : qsTr("Offline")
                        detail: RemoteServer.lastError
                    }

                    Design.Button {
                        objectName: "remoteServerToggle"
                        highlighted: !RemoteServer.active
                        text: RemoteServer.active ? qsTr("Stop") : qsTr("Start")

                        onClicked: RemoteServer.active = !RemoteServer.active
                    }
                }

                Design.Divider {
                }

                Design.SettingRow {
                    label: qsTr("Port")
                    value: RemoteServer.active ? qsTr("Stop the server to change the port.") : qsTr("TCP port for paired peers and discovery.")

                    Design.SpinBox {
                        id: serverPort

                        objectName: "remoteServerPort"
                        from: 1
                        to: 65535
                        editable: true
                        enabled: !RemoteServer.active
                        value: RemoteServer.port
                        locale: Qt.locale("C")
                        inputMethodHints: Qt.ImhDigitsOnly
                        Layout.preferredWidth: 130
                        Accessible.name: qsTr("Remote server port")

                        onValueModified: RemoteServer.port = serverPort.value
                    }
                }

                Design.Divider {
                    visible: RemoteServer.lastError.length > 0
                }

                Design.Label {
                    Layout.fillWidth: true
                    Layout.margins: Design.Theme.spacingMedium
                    visible: RemoteServer.lastError.length > 0
                    text: RemoteServer.lastError
                    color: Design.Theme.danger
                    wrapMode: Text.Wrap
                }
            }

            Design.SectionHeader {
                visible: RemoteServer.active
                text: qsTr("Pairing")
            }

            Design.Card {
                visible: RemoteServer.active

                Design.Label {
                    Layout.fillWidth: true
                    Layout.margins: Design.Theme.spacingMedium
                    text: qsTr("Share this pairing code privately. Pairings remain valid until revoked here.")
                    color: Design.Theme.secondary
                    wrapMode: Text.Wrap
                }

                RowLayout {
                    Layout.fillWidth: true
                    Layout.margins: Design.Theme.spacingMedium

                    Design.TextArea {
                        id: pairingCode

                        padding: 8
                        color: Design.Theme.foreground
                        Layout.fillWidth: true
                        readOnly: true
                        selectByMouse: true
                        wrapMode: Text.WrapAnywhere
                        text: RemoteServer.pairingCode
                        Accessible.name: qsTr("Pairing code")

                        background: Rectangle {
                            radius: Design.Theme.radiusMedium
                            color: Design.Theme.background
                            border.color: pairingCode.activeFocus ? Design.Theme.accent : Design.Theme.border
                        }
                    }

                    Design.Button {
                        text: qsTr("Copy")
                        enabled: pairingCode.text.length > 0

                        onClicked: {
                            pairingCode.selectAll();
                            pairingCode.copy();
                            pairingCode.deselect();
                        }
                    }
                }

                Design.Divider {
                }

                Design.SettingRow {
                    label: qsTr("Revoke pairings")
                    value: qsTr("Every paired peer must pair again.")

                    Design.Button {
                        objectName: "revokeRemotePairings"
                        destructive: true
                        text: qsTr("Revoke all")

                        onClicked: revokeConfirmation.open()
                    }
                }
            }

            Design.SectionHeader {
                visible: RemoteServer.active
                text: qsTr("Grants")
            }

            Design.Card {
                visible: RemoteServer.active

                Design.SettingRow {
                    label: qsTr("Measurement control")
                    value: qsTr("Paired peers may start and stop recordings and change sources.")

                    Design.Switch {
                        objectName: "remoteControlGrant"
                        enabled: RemoteServer.active
                        checked: RemoteServer.controlEnabled

                        onToggled: RemoteServer.controlEnabled = checked
                    }
                }

                Design.Divider {
                }

                Design.SettingRow {
                    label: qsTr("Generator control")
                    value: qsTr("Additionally allow peers to change the generator.")

                    Design.Switch {
                        objectName: "remoteGeneratorGrant"
                        enabled: RemoteServer.active && RemoteServer.controlEnabled
                        checked: RemoteServer.generatorEnable

                        onToggled: RemoteServer.generatorEnable = checked
                    }
                }

                Design.Divider {
                }

                Design.Label {
                    Layout.fillWidth: true
                    Layout.margins: Design.Theme.spacingMedium
                    text: qsTr("Grants apply to every paired peer. Remote deletion is never allowed.")
                    color: Design.Theme.secondary
                    wrapMode: Text.Wrap
                }
            }

            Design.SectionHeader {
                text: qsTr("Connect to a host")
            }

            RowLayout {
                Design.Button {
                    text: RemoteClient.active ? qsTr("Stop discovery") : qsTr("Discover hosts")

                    onClicked: RemoteClient.active = !RemoteClient.active
                }

                Design.Label {
                    Layout.fillWidth: true
                    text: RemoteClient.discoveredHosts.length ? qsTr("Discovered: %1").arg(RemoteClient.discoveredHosts) : qsTr("No host discovered yet")
                }

                Design.Button {
                    visible: RemoteClient.discoveredHosts.length > 0
                    text: qsTr("Use discovered host")

                    onClicked: {
                        const endpoint = RemoteClient.discoveredHosts;
                        const separator = endpoint.lastIndexOf(":");
                        if (separator <= 0)
                            return;
                        hostField.text = endpoint.substring(0, separator);
                        portField.text = endpoint.substring(separator + 1);
                        manualHost.checked = true;
                    }
                }
            }

            Design.Disclosure {
                id: manualHost

                text: qsTr("Other host…")
                checked: RemoteClient.discoveredHosts.length === 0
            }

            RowLayout {
                visible: manualHost.checked

                Design.TextField {
                    id: hostField

                    Layout.fillWidth: true
                    placeholderText: qsTr("Host or IP address")
                    Accessible.name: qsTr("Host or IP address")
                }

                Design.TextField {
                    id: portField

                    Layout.preferredWidth: 90
                    text: "49007"
                    Accessible.name: qsTr("Port")

                    validator: IntValidator {
                        bottom: 1
                        top: 65535
                    }
                }
            }

            RowLayout {
                Design.TextField {
                    id: codeField

                    Layout.fillWidth: true
                    placeholderText: qsTr("Pairing code")
                    echoMode: TextInput.Password
                }

                Design.Button {
                    text: qsTr("Connect")

                    onClicked: {
                        RemoteClient.addHost(hostField.text, Number(portField.text), codeField.text);
                        codeField.clear();
                    }
                }
            }

            Design.Label {
                Layout.fillWidth: true
                visible: RemoteClient.lastError.length > 0
                text: RemoteClient.lastError
                wrapMode: Text.Wrap
            }

            Repeater {
                model: RemoteClient.hosts

                delegate: RowLayout {
                    id: hostRow

                    required property var modelData

                    objectName: "remoteHostRow"
                    Layout.fillWidth: true

                    Design.Button {
                        text: RemoteClient.selectedHost === hostRow.modelData ? qsTr("Selected") : qsTr("Select")

                        onClicked: RemoteClient.selectHost(hostRow.modelData)
                    }

                    Design.Label {
                        Layout.fillWidth: true
                        text: hostRow.modelData.peerHost + ":" + hostRow.modelData.peerPort + " · " + hostRow.modelData.connectionState + (hostRow.modelData.lastError ? " — " + hostRow.modelData.lastError : "")
                        wrapMode: Text.Wrap
                    }

                    Design.Button {
                        text: hostRow.modelData.active ? qsTr("Disconnect") : qsTr("Reconnect")

                        onClicked: hostRow.modelData.active ? RemoteClient.disconnectHost(hostRow.modelData) : RemoteClient.reconnectHost(hostRow.modelData)
                    }

                    Design.Button {
                        text: qsTr("Forget")

                        onClicked: {
                            forgetConfirmation.targetHost = hostRow.modelData;
                            forgetConfirmation.open();
                        }
                    }
                }
            }

            RowLayout {
                readonly property var host: RemoteClient.selectedHost
                readonly property generatorSnapshot generator: host ? host.workspaceSnapshot.generator : ({})

                visible: host !== null && generator.available
                enabled: visible && generator.controlEnabled === true && host.connectionState === Core.ConnectionState.Connected && !remoteProperties.generatorCommandId

                Design.Button {
                    objectName: "remoteGeneratorToggle"
                    text: parent.generator.enabled ? qsTr("Stop remote generator") : qsTr("Start remote generator")

                    onClicked: {
                        remoteProperties.generatorField = "enabled";
                        remoteProperties.generatorValue = !parent.generator.enabled;
                        generatorConfirmation.targetHost = parent.host;
                        generatorConfirmation.open();
                    }
                }

                Design.DoubleSpinBox {
                    id: remoteGeneratorGain

                    compact: false
                    Layout.preferredWidth: 130
                    from: -140
                    to: 0
                    step: 0.1
                    decimals: 1
                    units: " dB"
                    value: parent.generator.gain === undefined ? 0 : parent.generator.gain
                    Accessible.name: qsTr("Generator gain in dB")

                    onValueModified: function (newValue: real) {
                        remoteGeneratorGain.value = newValue;
                    }
                }

                Design.Button {
                    text: qsTr("Set gain")

                    onClicked: remoteProperties.confirmGenerator("gain", remoteGeneratorGain.value, parent.host)
                }
            }

            RowLayout {
                id: outputRouting

                readonly property var host: RemoteClient.selectedHost
                readonly property generatorSnapshot generator: host ? host.workspaceSnapshot.generator : ({})
                readonly property var devices: generator.devices
                readonly property generatorDevice currentDevice: {
                    for (let i = 0; i < devices.length; ++i) {
                        if (devices[i].id === outputRouting.generator.deviceId)
                            return devices[i];
                    }
                    return ({});
                }

                function channelSelected(index: int): bool {
                    for (let i = 0; i < generator.channels.length; ++i) {
                        if (generator.channels[i] === index)
                            return true;
                    }
                    return false;
                }

                visible: host !== null && generator.available
                enabled: visible && generator.controlEnabled === true && host.connectionState === Core.ConnectionState.Connected && !remoteProperties.generatorCommandId

                Design.ComboBox {
                    id: outputDevice

                    objectName: "remoteGeneratorDevice"
                    Layout.fillWidth: true
                    model: outputRouting.devices
                    textRole: "name"
                    currentIndex: {
                        for (let i = 0; i < outputRouting.devices.length; ++i) {
                            if (outputRouting.devices[i].id === outputRouting.generator.deviceId)
                                return i;
                        }
                        return -1;
                    }
                    Accessible.name: qsTr("Host output device")
                }

                Design.Button {
                    objectName: "remoteGeneratorSetDevice"
                    text: qsTr("Set host output")
                    enabled: outputDevice.currentIndex >= 0

                    onClicked: remoteProperties.confirmGenerator("deviceId", outputRouting.devices[outputDevice.currentIndex].id, outputRouting.host)
                }
            }

            Flow {
                id: outputChannels

                Layout.fillWidth: true
                spacing: 8
                visible: outputRouting.visible && outputRouting.currentDevice.id.length > 0
                enabled: outputRouting.enabled

                Repeater {
                    id: outputChannelRepeater

                    model: outputRouting.currentDevice.channels

                    delegate: Design.CheckBox {
                        id: channel

                        required property int index
                        required property string modelData

                        text: channel.modelData
                        checked: outputRouting.channelSelected(channel.index)
                    }
                }

                Design.Button {
                    objectName: "remoteGeneratorSetChannels"
                    text: qsTr("Set output channels")

                    onClicked: {
                        const selected = [];
                        for (let i = 0; i < outputChannelRepeater.count; ++i)
                            if ((outputChannelRepeater.itemAt(i) as Design.CheckBox).checked)
                                selected.push(i);
                        remoteProperties.confirmGenerator("channels", selected, outputRouting.host);
                    }
                }
            }

            RowLayout {
                readonly property var host: RemoteClient.selectedHost
                readonly property generatorSnapshot generator: host ? host.workspaceSnapshot.generator : ({})

                visible: host !== null && generator.available
                enabled: visible && generator.controlEnabled === true && host.connectionState === Core.ConnectionState.Connected && !remoteProperties.generatorCommandId

                Design.ComboBox {
                    id: remoteGeneratorType

                    Layout.fillWidth: true
                    model: parent.generator.types || []
                    currentIndex: parent.generator.type === undefined ? -1 : parent.generator.type
                    Accessible.name: qsTr("Remote generator signal")
                }

                Design.Button {
                    text: qsTr("Set signal")
                    enabled: remoteGeneratorType.currentIndex >= 0

                    onClicked: remoteProperties.confirmGenerator("type", remoteGeneratorType.currentIndex, parent.host)
                }

                Design.Button {
                    text: parent.generator.evenPolarity ? qsTr("Reverse polarity") : qsTr("Even polarity")

                    onClicked: remoteProperties.confirmGenerator("evenPolarity", !parent.generator.evenPolarity, parent.host)
                }
            }

            RowLayout {
                readonly property var host: RemoteClient.selectedHost
                readonly property generatorSnapshot generator: host ? host.workspaceSnapshot.generator : ({})

                visible: host !== null && generator.available
                enabled: visible && generator.controlEnabled === true && host.connectionState === Core.ConnectionState.Connected && !remoteProperties.generatorCommandId

                Design.SpinBox {
                    id: remoteFrequency

                    from: 0
                    to: 192000
                    value: parent.generator.frequency === undefined ? 0 : parent.generator.frequency
                    Layout.preferredWidth: 150
                    editable: true
                    inputMethodHints: Qt.ImhDigitsOnly
                    Accessible.name: qsTr("Remote generator frequency in hertz")
                }

                Design.Button {
                    text: qsTr("Set frequency")

                    onClicked: remoteProperties.confirmGenerator("frequency", remoteFrequency.value, parent.host)
                }
            }

            RowLayout {
                readonly property var host: RemoteClient.selectedHost
                readonly property generatorSnapshot generator: host ? host.workspaceSnapshot.generator : ({})

                visible: host !== null && generator.available
                enabled: visible && generator.controlEnabled === true && host.connectionState === Core.ConnectionState.Connected && !remoteProperties.generatorCommandId

                Design.SpinBox {
                    id: remoteSweepStart

                    from: 20
                    to: 19999
                    value: parent.generator.startFrequency === undefined ? 20 : parent.generator.startFrequency
                    Layout.fillWidth: true
                    editable: true
                    inputMethodHints: Qt.ImhDigitsOnly
                    Accessible.name: qsTr("Sweep start frequency in hertz")
                }

                Design.SpinBox {
                    id: remoteSweepEnd

                    from: 21
                    to: 20000
                    value: parent.generator.endFrequency === undefined ? 20000 : parent.generator.endFrequency
                    Layout.fillWidth: true
                    editable: true
                    inputMethodHints: Qt.ImhDigitsOnly
                    Accessible.name: qsTr("Sweep end frequency in hertz")
                }

                Design.Button {
                    text: qsTr("Set sweep")
                    enabled: remoteSweepStart.value < remoteSweepEnd.value

                    onClicked: remoteProperties.confirmGenerator("sweep", {
                        start: remoteSweepStart.value,
                        end: remoteSweepEnd.value
                    }, parent.host)
                }
            }

            RowLayout {
                readonly property var host: RemoteClient.selectedHost
                readonly property generatorSnapshot generator: host ? host.workspaceSnapshot.generator : ({})

                visible: host !== null && generator.available
                enabled: visible && generator.controlEnabled === true && host.connectionState === Core.ConnectionState.Connected && !remoteProperties.generatorCommandId

                Design.DoubleSpinBox {
                    id: remoteSweepDuration

                    compact: false
                    from: 0.5
                    to: 60
                    value: parent.generator.duration === undefined ? 0.5 : parent.generator.duration
                    step: 0.5
                    decimals: 1
                    units: " s"
                    Layout.preferredWidth: 130
                    Accessible.name: qsTr("Sweep duration in seconds")

                    onValueModified: function (newValue: real) {
                        remoteSweepDuration.value = newValue;
                    }
                }

                Design.Button {
                    text: qsTr("Set duration")

                    onClicked: remoteProperties.confirmGenerator("duration", remoteSweepDuration.value, parent.host)
                }
            }

            Design.Label {
                Layout.fillWidth: true
                visible: remoteProperties.generatorMessage.length > 0
                text: remoteProperties.generatorMessage
                wrapMode: Text.Wrap
            }

            Item {
                Layout.fillHeight: true
            }
        }
    }
}
