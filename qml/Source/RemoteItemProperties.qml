import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import OpenForkMeasure.Design as Design
import OpenForkMeasure
import OpenForkMeasure as Core

Item {
    id: pane

    property sourceShared dataObject
    readonly property RemoteSourceItem item: pane.dataObject.data as RemoteSourceItem
    readonly property bool hasSelected: pane.selected !== null && pane.selected !== undefined
    readonly property bool selectedHasBand: hasSelected && pane.selected.band !== null && pane.selected.band !== undefined
    readonly property RemoteClient host: {
        if (!pane.item)
            return null;
        const hosts = RemoteClient.hosts;
        for (let i = 0; i < hosts.length; ++i) {
            if (hosts[i].serverId === pane.item.serverIdentity)
                return hosts[i];
        }
        return null;
    }
    readonly property WorkspaceSnapshot snapshot: pane.host?.workspaceSnapshot ?? null
    readonly property remoteSourceDescription source: {
        if (!pane.item || !pane.snapshot)
            return {};
        const sources = pane.snapshot.analysisSources;
        for (let i = 0; i < sources.length; ++i) {
            if (sources[i].uuid === pane.item.sourceIdentity)
                return sources[i];
        }
        return {};
    }
    readonly property bool hasSource: pane.source.uuid !== ""
    readonly property var sourceData: pane.hasSource ? pane.source.data() : ({})
    readonly property list<generatorDevice> inputDevices: pane.snapshot?.inputDevices ?? []
    readonly property generatorDevice inputDevice: {
        if (!pane.hasSource)
            return ({});
        for (let i = 0; i < inputDevices.length; ++i) {
            if (inputDevices[i].id === source.deviceId)
                return inputDevices[i];
        }
        return ({});
    }
    readonly property var sourceOptions: {
        if (!pane.hasSource)
            return [];
        const result = [
            {
                name: qsTr("None"),
                uuid: ""
            }
        ];
        const candidates = snapshot.analysisSources || [];
        for (let i = 0; i < candidates.length; ++i) {
            const candidate = candidates[i];
            if (candidate.uuid !== source.uuid && candidate.selectableInput !== false)
                result.push({
                    name: candidate.name,
                    uuid: candidate.uuid
                });
        }
        return result;
    }
    readonly property bool writable: pane.hasSource && pane.host?.connectionState === Core.ConnectionState.Connected && pane.snapshot?.controlEnabled === true && !pane.commandId
    property string commandId: ""
    property string message: ""
    property color selectedColor: Design.Theme.defaultSourceColor
    readonly property var controls: !pane.hasSource ? [] : [
        {
            key: "name",
            label: qsTr("Name"),
            type: "text"
        },
        {
            key: "color",
            label: qsTr("Color"),
            type: "color"
        },
        {
            key: "active",
            label: qsTr("Source active"),
            type: "bool"
        }
    ].concat(source.kind === "stored" ? [
        {
            key: "gain",
            label: qsTr("Gain (dB, -30…30)"),
            type: "number"
        },
        {
            key: "delay",
            label: qsTr("Delay (ms, -100…100)"),
            type: "number"
        },
        {
            key: "notes",
            label: qsTr("Notes"),
            type: "text"
        },
        {
            key: "polarity",
            label: qsTr("Invert polarity"),
            type: "bool"
        },
        {
            key: "inverse",
            label: qsTr("Invert magnitude"),
            type: "bool"
        },
        {
            key: "ignoreCoherence",
            label: qsTr("Ignore coherence"),
            type: "bool"
        }
    ] : source.kind === "filter" ? [
        {
            key: "type",
            label: qsTr("Filter type"),
            type: "choice",
            choices: source.types
        },
        {
            key: "mode",
            label: qsTr("Transform"),
            type: "choice",
            choices: source.modes
        },
        {
            key: "order",
            label: qsTr("Order"),
            type: "values",
            choices: source.orders
        },
        {
            key: "sampleRate",
            label: qsTr("Sample rate"),
            type: "values",
            choices: [44100, 48000, 96000, 192000]
        },
        {
            key: "cornerFrequency",
            label: qsTr("Frequency (Hz)"),
            type: "number"
        },
        {
            key: "gain",
            label: qsTr("Gain (dB)"),
            type: "number"
        },
        {
            key: "q",
            label: qsTr("Q"),
            type: "number"
        },
        {
            key: "delay",
            label: qsTr("Delay (ms)"),
            type: "number"
        },
        {
            key: "polarity",
            label: qsTr("Invert polarity"),
            type: "bool"
        },
        {
            key: "autoName",
            label: qsTr("Automatic name"),
            type: "bool"
        },
        {
            key: "store",
            label: qsTr("Store on host"),
            type: "action"
        }
    ] : source.kind === "union" ? [
        {
            key: "operation",
            label: qsTr("Operation"),
            type: "choice",
            choices: ["Summation", "Subtract", "Average", "Min", "Max", "Diff", "Apply"]
        },
        {
            key: "type",
            label: qsTr("Complex behavior"),
            type: "choice",
            choices: ["Vector", "Polar", "dB", "Power"]
        },
        {
            key: "count",
            label: qsTr("Source count (2…10)"),
            type: "number"
        },
        {
            key: "autoName",
            label: qsTr("Automatic name"),
            type: "bool"
        },
        {
            key: "input",
            label: qsTr("Input source and slot"),
            type: "unionInput"
        },
        {
            key: "store",
            label: qsTr("Store on host"),
            type: "action"
        }
    ] : source.kind === "windowing" ? [
        {
            key: "domain",
            label: qsTr("Domain"),
            type: "choice",
            choices: [qsTr("Time"), qsTr("Frequency")]
        },
        {
            key: "mode",
            label: qsTr("Transform"),
            type: "choice",
            choices: source.modes
        },
        {
            key: "window",
            label: qsTr("Window"),
            type: "choice",
            choices: source.windows
        },
        {
            key: "wide",
            label: qsTr("Width (ms)"),
            type: "number"
        },
        {
            key: "offset",
            label: qsTr("Offset (ms)"),
            type: "number"
        },
        {
            key: "minFrequency",
            label: qsTr("Minimum frequency (Hz)"),
            type: "number"
        },
        {
            key: "maxFrequency",
            label: qsTr("Maximum frequency (Hz)"),
            type: "number"
        },
        {
            key: "input",
            label: qsTr("Input source"),
            type: "source"
        },
        {
            key: "store",
            label: qsTr("Store on host"),
            type: "action"
        }
    ] : source.kind === "standard" ? [
        {
            key: "mode",
            label: qsTr("Standard"),
            type: "choice",
            choices: source.modes
        },
        {
            key: "transformMode",
            label: qsTr("Transform"),
            type: "choice",
            choices: source.transformModes
        },
        {
            key: "loudness",
            label: qsTr("Loudness (phon)"),
            type: "number"
        },
        {
            key: "sampleRate",
            label: qsTr("Sample rate"),
            type: "values",
            choices: [44100, 48000, 96000, 192000]
        }
    ] : source.kind === "equalizer" ? [
        {
            key: "mode",
            label: qsTr("Transform"),
            type: "choice",
            choices: source.modes
        },
        {
            key: "size",
            label: qsTr("Filter count (1…32)"),
            type: "number"
        },
        {
            key: "sampleRate",
            label: qsTr("Sample rate"),
            type: "values",
            choices: [44100, 48000, 96000, 192000]
        },
        {
            key: "active",
            label: qsTr("Band active"),
            type: "bool",
            band: true
        },
        {
            key: "name",
            label: qsTr("Band name"),
            type: "text",
            band: true
        },
        {
            key: "color",
            label: qsTr("Band color"),
            type: "color",
            band: true
        },
        {
            key: "autoName",
            label: qsTr("Band automatic name"),
            type: "bool",
            band: true
        },
        {
            key: "type",
            label: qsTr("Band filter type"),
            type: "choice",
            band: true,
            choicesKey: "types"
        },
        {
            key: "order",
            label: qsTr("Band order"),
            type: "values",
            band: true,
            choicesKey: "orders"
        },
        {
            key: "cornerFrequency",
            label: qsTr("Band frequency (Hz)"),
            type: "number",
            band: true
        },
        {
            key: "gain",
            label: qsTr("Band gain (dB)"),
            type: "number",
            band: true
        },
        {
            key: "q",
            label: qsTr("Band Q"),
            type: "number",
            band: true
        }
    ] : source.kind === "input" ? [
        {
            key: "polarity",
            label: qsTr("Invert polarity"),
            type: "bool"
        },
        {
            key: "gain",
            label: qsTr("Gain (dB, -90…90)"),
            type: "number"
        },
        {
            key: "offset",
            label: qsTr("Reference offset (dB, -90…90)"),
            type: "number"
        },
        {
            key: "delay",
            label: qsTr("Delay (samples, -96000…96000)"),
            type: "number"
        },
        {
            key: "average",
            label: qsTr("Average count (1…100)"),
            type: "number"
        },
        {
            key: "averageType",
            label: qsTr("Averaging"),
            type: "choice",
            choices: ["Off", "LPF", "FIFO"]
        },
        {
            key: "levelResponse",
            label: qsTr("Level response"),
            type: "choice",
            choices: [qsTr("Moving average"), qsTr("Exponential")]
        },
        {
            key: "filtersFrequency",
            label: qsTr("LPF frequency"),
            type: "choice",
            choices: ["0.25 Hz", "0.5 Hz", "1 Hz"]
        },
        {
            key: "mode",
            label: qsTr("Transform"),
            type: "choice",
            choices: source.modes
        },
        {
            key: "window",
            label: qsTr("Window"),
            type: "choice",
            choices: source.windows
        },
        {
            key: "inputFilter",
            label: qsTr("Input filter"),
            type: "choice",
            choices: source.inputFilters
        },
        {
            key: "deviceId",
            label: qsTr("Host input device"),
            type: "device"
        },
        {
            key: "dataChanel",
            label: qsTr("Measurement channel"),
            type: "channel"
        },
        {
            key: "referenceChanel",
            label: qsTr("Reference channel"),
            type: "channel"
        },
        {
            key: "calibration",
            label: qsTr("Apply host-loaded calibration"),
            type: "bool"
        },
        {
            key: "resetAverage",
            label: qsTr("Reset averaging"),
            type: "action"
        },
        {
            key: "autoGain",
            label: qsTr("Estimate gain for 94 dB"),
            type: "action",
            actionValue: 94 - 140
        },
        {
            key: "store",
            label: qsTr("Store on host"),
            type: "action"
        }
    ] : [])
    readonly property var selected: control.currentIndex >= 0 ? controls[control.currentIndex] : null
    readonly property var selectedData: selected && selected.band && pane.hasSource ? (sourceData.bands || [])[slot.currentIndex] || ({}) : sourceData
    readonly property var selectedChoices: selected && selected.choicesKey ? selectedData[selected.choicesKey] || [] : selected ? selected.choices || [] : []
    readonly property bool available: !!selected && !!selectedData && !(selected.key === "gain" && selectedData.gainAvailable === false) && !(selected.key === "q" && selectedData.qAvailable === false) && !(selectedData.limited && ["mode", "delay", "polarity"].indexOf(selected.key) >= 0) && !(source.kind === "union" && selected.key === "type" && source.operation === 6) && !(selected.band && (slot.currentIndex < 0 || !(sourceData.bands || []).length)) && !(selected.type === "unionInput" && slot.currentIndex < 0)
    readonly property var numericRange: {
        if (!selected || selected.type !== "number")
            return {
                min: 0,
                max: 1,
                step: 0.1,
                decimals: 2
            };
        const key = selected.key;
        if (key === "gain")
            return source.kind === "stored" ? {
                min: -30,
                max: 30,
                step: 0.1,
                decimals: 1
            } : {
                min: -90,
                max: 90,
                step: 0.1,
                decimals: 1
            };
        if (key === "delay")
            return source.kind === "input" ? {
                min: -96000,
                max: 96000,
                step: 1,
                decimals: 0
            } : {
                min: -100,
                max: 100,
                step: 0.1,
                decimals: 2
            };
        if (key === "offset")
            return source.kind === "windowing" ? {
                min: -2000,
                max: 2000,
                step: 0.1,
                decimals: 2
            } : {
                min: -90,
                max: 90,
                step: 0.1,
                decimals: 1
            };
        if (key === "cornerFrequency")
            return {
                min: 1,
                max: 96000,
                step: 1,
                decimals: 0
            };
        if (key === "q")
            return {
                min: 0.1,
                max: 20,
                step: 0.01,
                decimals: 2
            };
        if (key === "count")
            return {
                min: 2,
                max: 10,
                step: 1,
                decimals: 0
            };
        if (key === "wide")
            return {
                min: 0.1,
                max: 10000,
                step: 0.1,
                decimals: 1
            };
        if (key === "minFrequency")
            return {
                min: 0,
                max: Number(sourceData.maxFrequency || 96000),
                step: 1,
                decimals: 0
            };
        if (key === "maxFrequency")
            return {
                min: Number(sourceData.minFrequency || 0),
                max: 96000,
                step: 1,
                decimals: 0
            };
        if (key === "loudness")
            return {
                min: 20,
                max: 100,
                step: 0.1,
                decimals: 1
            };
        if (key === "size")
            return {
                min: 1,
                max: 32,
                step: 1,
                decimals: 0
            };
        if (key === "average")
            return {
                min: 1,
                max: 100,
                step: 1,
                decimals: 0
            };
        return {
            min: 0,
            max: 192000,
            step: 1,
            decimals: 0
        };
    }

    function syncValue(): void {
        if (!selected || !pane.hasSource)
            return;
        sourceValue.text = selectedData[selected.key] === undefined ? "" : String(selectedData[selected.key]);
        if (selected.type === "number")
            numberValue.value = Number(selectedData[selected.key] || 0);
        else if (selected.type === "color")
            pane.selectedColor = selectedData[selected.key] || Design.Theme.defaultSourceColor;
        if (selected.type === "device") {
            choices.currentIndex = -1;
            for (let i = 0; i < inputDevices.length; ++i) {
                if (inputDevices[i].id === source.deviceId) {
                    choices.currentIndex = i;
                    break;
                }
            }
        } else if (selected.type === "source" || selected.type === "unionInput") {
            const id = selected.type === "source" ? sourceData.input : (sourceData.inputs || [])[slot.currentIndex] || "";
            choices.currentIndex = sourceOptions.findIndex(function (option: var): bool {
                return option.uuid === id;
            });
        } else if (selected.type === "values")
            choices.currentIndex = selectedChoices.indexOf(selectedData[selected.key]);
        else if (selected.type === "bool")
            choices.currentIndex = selectedData[selected.key] ? 1 : 0;
        else
            choices.currentIndex = Number(selectedData[selected.key] || 0);
    }

    objectName: "remoteSourceProperties"

    onSelectedChanged: Qt.callLater(syncValue)
    onHostChanged: {
        commandId = "";
        message = "";
    }

    HostProxy {
        id: sourceProxy

        remoteHost: pane.host
    }

    ColorDialog {
        id: colorDialog

        title: qsTr("Choose source color")

        onAccepted: pane.selectedColor = selectedColor
    }

    Connections {
        function onCommandFinished(id: string, operation: string, state: string, error: string, result: var): void {
            if (id !== pane.commandId)
                return;
            pane.commandId = "";
            pane.message = state === "completed" ? qsTr("Host confirmed the change.") : error || qsTr("Result unknown; refresh the host before retrying.");
        }

        target: sourceProxy
    }

    Design.Dialog {
        id: confirmation

        property string field: ""
        property var requestedValue: null
        property int bandIndex: -1

        objectName: "remoteSourceConfirmation"
        modal: true
        title: qsTr("Change host source?")
        standardButtons: Dialog.Yes | Dialog.No

        onAccepted: {
            if (!pane.writable)
                return;
            const args = {
                sourceId: pane.item.sourceIdentity,
                field: field,
                value: requestedValue,
                confirmed: true
            };
            if (bandIndex >= 0)
                args.bandIndex = bandIndex;
            pane.commandId = sourceProxy.call("setSource", args);
            pane.message = pane.commandId ? qsTr("Waiting for host confirmation…") : qsTr("Host is unavailable.");
        }

        Design.Label {
            text: qsTr("Apply this change to the selected host source? Frozen preparations and active captures are protected.")
            wrapMode: Text.Wrap
            width: 360
        }
    }

    Design.ScrollView {
        anchors.fill: parent
        clip: true

        ColumnLayout {
            width: parent.width

            Design.Label {
                Layout.fillWidth: true
                text: pane.item ? pane.item.name + " @ " + pane.item.host : ""
            }

            Design.Label {
                Layout.fillWidth: true
                text: !pane.host ? qsTr("Host unavailable") : pane.host.peerHost + ":" + pane.host.peerPort + " · " + pane.host.connectionStateName + (pane.snapshot?.controlEnabled ? qsTr(" · control granted") : qsTr(" · read-only"))
                wrapMode: Text.Wrap
            }

            RowLayout {
                Layout.fillWidth: true

                Design.ComboBox {
                    id: control

                    objectName: "remoteSourceControl"
                    Layout.fillWidth: true
                    model: pane.controls
                    textRole: "label"
                    enabled: pane.hasSource
                }

                Design.ComboBox {
                    id: choices

                    objectName: "remoteSourceChoice"
                    visible: pane.hasSelected && ["choice", "values", "bool", "device", "channel", "source", "unionInput"].indexOf(pane.selected.type) >= 0
                    enabled: pane.writable && pane.available
                    model: {
                        if (!pane.selected)
                            return [];
                        if (pane.selected.type === "bool")
                            return [qsTr("Off"), qsTr("On")];
                        if (pane.selected.type === "device") {
                            const names = [];
                            for (let i = 0; i < pane.inputDevices.length; ++i)
                                names.push(pane.inputDevices[i].name);
                            return names;
                        }
                        if (pane.selected.type === "source" || pane.selected.type === "unionInput")
                            return pane.sourceOptions.map(function (s: var): string {
                                return s.name;
                            });
                        if (pane.selected.type === "channel") {
                            const channels = [];
                            for (let i = 0; i < pane.inputDevice.channels.length; ++i)
                                channels.push(pane.inputDevice.channels[i]);
                            channels.push(qsTr("Loop"));
                            return channels;
                        }
                        return pane.selectedChoices;
                    }
                }

                Design.ComboBox {
                    id: slot

                    visible: pane.hasSelected && (pane.selected.type === "unionInput" || pane.selectedHasBand)
                    model: pane.hasSource ? Array.from({
                        length: pane.selected && pane.selected.band ? (pane.sourceData.bands || []).length : (pane.source.count || 0)
                    }, function (_: var, i: int): string {
                        return pane.selected.band ? qsTr("Band %1").arg(i + 1) : qsTr("Input %1").arg(i + 1);
                    }) : []
                    Accessible.name: pane.selected && pane.selected.band ? qsTr("Equalizer band") : qsTr("Host input")

                    onCurrentIndexChanged: if (visible)
                        pane.syncValue()
                }

                RowLayout {
                    id: colorValue

                    visible: pane.hasSelected && pane.selected.type === "color"

                    Design.Button {
                        text: qsTr("Choose color…")

                        onClicked: {
                            colorDialog.selectedColor = pane.selectedColor;
                            colorDialog.open();
                        }
                    }

                    Rectangle {
                        Layout.preferredWidth: 28
                        Layout.preferredHeight: 28
                        radius: Design.Theme.radiusSmall
                        color: pane.selectedColor
                        border.color: Design.Theme.border
                        Accessible.name: qsTr("Selected color")
                    }
                }

                Design.DoubleSpinBox {
                    id: numberValue

                    objectName: "remoteSourceNumber"
                    visible: pane.hasSelected && pane.selected.type === "number"
                    enabled: pane.writable && pane.available
                    Layout.preferredWidth: 150
                    from: pane.numericRange.min
                    to: pane.numericRange.max
                    step: pane.numericRange.step
                    decimals: pane.numericRange.decimals
                    Accessible.name: pane.selected ? pane.selected.label : qsTr("Source value")

                    onValueChanged: if (visible)
                        sourceValue.text = String(numberValue.value)
                }

                Design.TextField {
                    id: sourceValue

                    objectName: "remoteSourceValue"
                    visible: pane.hasSelected && pane.selected.type === "text"
                    enabled: pane.writable && pane.available
                    Layout.preferredWidth: 140
                }

                Design.Button {
                    objectName: "remoteSourceApply"
                    text: qsTr("Apply")
                    enabled: pane.writable && pane.available && pane.source.controls.indexOf(pane.selected.band ? "band" : pane.selected.key) >= 0 && (!choices.visible || choices.currentIndex >= 0) && (!sourceValue.visible || sourceValue.text.trim().length > 0) && (!numberValue.visible || Number.isFinite(numberValue.value))

                    onClicked: {
                        confirmation.field = pane.selected.key;
                        confirmation.bandIndex = pane.selected.band ? slot.currentIndex : -1;
                        confirmation.requestedValue = pane.selected.type === "action" ? pane.selected.actionValue ?? null : pane.selected.type === "bool" ? choices.currentIndex === 1 : pane.selected.type === "device" ? pane.inputDevices[choices.currentIndex].id : pane.selected.type === "source" ? pane.sourceOptions[choices.currentIndex].uuid : pane.selected.type === "unionInput" ? {
                            index: slot.currentIndex,
                            sourceId: pane.sourceOptions[choices.currentIndex].uuid
                        } : pane.selected.type === "values" ? pane.selectedChoices[choices.currentIndex] : pane.selected.type === "channel" || pane.selected.type === "choice" ? choices.currentIndex : pane.selected.type === "number" ? numberValue.value : pane.selected.type === "color" ? pane.selectedColor.toString() : sourceValue.text;
                        confirmation.open();
                    }
                }

                Design.Button {
                    text: qsTr("Refresh")

                    onClicked: if (pane.item)
                        pane.item.refresh()
                }
            }

            Design.Label {
                Layout.fillWidth: true
                text: !pane.hasSource ? qsTr("This host source is unavailable.") : pane.source.kind === "input" ? qsTr("Calibration files and archives are managed locally on the host. A loaded host calibration can be enabled here.") : qsTr("File import and export are managed locally on the host.")
                wrapMode: Text.Wrap
                color: Design.Theme.secondary
            }

            Design.Label {
                Layout.fillWidth: true
                visible: pane.hasSelected && pane.available === false
                text: qsTr("This setting is unavailable for the current host source configuration.")
                wrapMode: Text.Wrap
                color: Design.Theme.secondary
            }

            Design.Label {
                Layout.fillWidth: true
                visible: pane.hasSelected && (pane.selected.type === "source" || pane.selected.type === "unionInput")
                text: qsTr("The host rejects cyclic or overly complex source links.")
                wrapMode: Text.Wrap
                color: Design.Theme.secondary
            }

            Design.Label {
                Layout.fillWidth: true
                text: pane.message
                wrapMode: Text.Wrap
            }
        }
    }
}
