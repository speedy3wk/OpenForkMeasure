import QtQuick
import QtQuick.Layouts
import OpenForkMeasure
import OpenForkMeasure.Elements
import OpenForkMeasure.Design as Design

// Output device and channels of the local signal generator, shown as optional detail.
ColumnLayout {
    id: output
    property GeneratorModel generator: null
    spacing: 0

    Design.SettingRow {
        label: qsTr("Output")
        DropDown {
            id: device
            Accessible.name: qsTr("Generator output device")
            implicitWidth: Math.min(260, Math.max(160, output.width * 0.5))
            implicitHeight: 34
            enabled: !!output.generator && !output.generator.enabled
            model: DeviceModel {
                id: deviceModel
                scope: DeviceModel.OutputOnly
            }
            textRole: "name"
            valueRole: "id"
            currentIndex: output.generator ? deviceModel.indexOf(output.generator.deviceId) : -1
            onActivated: function(index) {
                output.generator.deviceId = deviceModel.deviceId(index);
                channels.list = deviceModel.channelNames(index);
            }
            // The delegate's initial index is available only after construction.
            Component.onCompleted: channels.list = deviceModel.channelNames(currentIndex)
            Connections {
                target: deviceModel
                function onModelReset() { channels.list = deviceModel.channelNames(device.currentIndex); }
            }
        }
    }
    Design.SettingRow {
        label: qsTr("Channels")
        GeneratorChannelSelect {
            id: channels
            Accessible.name: qsTr("Generator output channels")
            implicitWidth: Math.min(260, Math.max(160, output.width * 0.5))
            implicitHeight: 34
            tooltip: qsTr("Output channels")
            dataObject: output.generator
        }
    }
}
