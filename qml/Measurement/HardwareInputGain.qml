import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import OpenForkMeasure
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Elements as Elements

ColumnLayout {
    id: control
    objectName: "hardwareInputGainControl"
    property Measurement measurement: null
    property bool busy: false
    readonly property bool available: control.measurement !== null &&
        control.measurement.hardwareInputGainAvailable
    readonly property bool settable: control.available && control.measurement.hardwareInputGainSettable
    readonly property bool shared: control.available && control.measurement.hardwareInputGainShared
    readonly property bool sharedControlAvailable: control.available &&
        control.measurement.hardwareInputGainSharedControlAvailable
    readonly property bool hardwareProven: control.available && control.measurement.hardwareInputGainHardwareProven
    readonly property bool calibrationInvalid: control.measurement !== null &&
        !control.measurement.hardwareInputGainCalibrationValid
    readonly property int gainChannel: control.measurement ? control.measurement.hardwareInputGainChannel : -1
    readonly property real minimumDb: control.measurement ? control.measurement.hardwareInputGainMinimumDb : 0
    readonly property real maximumDb: control.measurement ? control.measurement.hardwareInputGainMaximumDb : 0
    readonly property real valueDb: control.measurement ? control.measurement.hardwareInputGainDb : 0
    property real sliderDraft: available ? valueDb : 0
    property bool sliderDirty: false
    property bool expanded: false
    spacing: Design.Theme.spacingSmall
    visible: control.available || control.calibrationInvalid

    Design.Disclosure {
        id: disclosure
        objectName: "hardwareInputGainDisclosure"
        Layout.fillWidth: true
        checked: control.expanded
        text: !control.available ? qsTr("Input gain · unavailable") :
            qsTr("Input gain · %1 · %2 dB").arg(control.shared ? qsTr("device shared") :
                qsTr("channel %1").arg(control.gainChannel + 1)).arg(control.valueDb.toFixed(1))
        Accessible.name: text
        onToggled: control.expanded = disclosure.checked
    }

    Design.Label {
        objectName: "hardwareInputGainCollapsedWarning"
        Layout.fillWidth: true
        visible: control.calibrationInvalid && !control.expanded
        wrapMode: Text.WordWrap
        color: Design.Theme.danger
        text: qsTr("Input-gain state needs verification.")
    }

    ColumnLayout {
        Layout.fillWidth: true
        visible: control.expanded
        spacing: Design.Theme.spacingSmall

        RowLayout {
            Layout.fillWidth: true
            visible: control.settable
            Slider {
                id: slider
                objectName: "hardwareInputGainSlider"
                Layout.fillWidth: true
                from: control.minimumDb
                to: control.maximumDb
                value: control.sliderDraft
                enabled: !control.busy
                onMoved: {
                    control.sliderDraft = slider.value;
                    control.sliderDirty = true;
                }
                onPressedChanged: {
                    if (!slider.pressed && control.sliderDirty) {
                        control.sliderDirty = false;
                        control.measurement.hardwareInputGainDb = control.sliderDraft;
                        control.sliderDraft = control.valueDb;
                    }
                }
                Accessible.name: qsTr("Input gain slider")
            }
            Elements.FloatSpinBox {
                objectName: "hardwareInputGainValue"
                implicitWidth: 132
                value: control.valueDb
                from: control.minimumDb
                to: control.maximumDb
                decimals: 1
                step: 0.1
                units: " dB"
                enabled: !control.busy
                onValueModified: function(newValue: real) {
                    control.measurement.hardwareInputGainDb = newValue;
                }
                tooltiptext: qsTr("The operating system or device reports the current input gain. The read-back value may be rounded.")
                Accessible.name: qsTr("Input gain in dB")
            }
        }

        Design.Label {
            objectName: "hardwareInputGainStatus"
            Layout.fillWidth: true
            visible: control.available
            wrapMode: Text.WordWrap
            color: control.available && !control.settable ? Design.Theme.secondary : Design.Theme.warning
            text: !control.hardwareProven ?
                    qsTr("The operating system or device reports an input-volume control, but does not identify it as dedicated physical microphone gain. It is read-only.") :
                control.shared ? qsTr("This control affects the whole input device and other sources using it. It is observed only and never changed here.") :
                !control.settable ? qsTr("This input gain control is read-only.") :
                !control.measurement.hardwareInputGainObservable ?
                    qsTr("External gain changes are not reported by this device.") :
                qsTr("Changing this channel's input gain invalidates SPL calibration. Calibrate again after adjusting it.")
        }
        Design.Label {
            objectName: "hardwareInputGainSharedControlStatus"
            Layout.fillWidth: true
            visible: control.sharedControlAvailable && !control.shared
            wrapMode: Text.WordWrap
            color: Design.Theme.secondary
            text: qsTr("A shared device input-volume control is also reported. It is observed only and is never changed here.")
        }
        Design.Label {
            objectName: "hardwareInputGainCalibrationWarning"
            Layout.fillWidth: true
            visible: control.calibrationInvalid
            wrapMode: Text.WordWrap
            color: Design.Theme.danger
            text: !control.available ?
                qsTr("A previously reported input control is unavailable. Its changes cannot be monitored; verify the input manually.") :
                !control.measurement.hardwareInputGainObservable ?
                    qsTr("Changes to this input control cannot be monitored continuously; verify the input manually.") :
                    qsTr("The current input control is not verified for the saved SPL calibration. Run guided source calibration in Analysis, then create a new measurement preparation.")
        }
        Design.Label {
            objectName: "hardwareInputGainError"
            Layout.fillWidth: true
            visible: control.measurement !== null && control.measurement.hardwareInputGainError.length > 0
            wrapMode: Text.WordWrap
            color: Design.Theme.danger
            text: control.measurement ? control.measurement.hardwareInputGainError : ""
        }
    }

    Connections {
        target: control.measurement
        function onHardwareInputGainChanged(): void {
            if (!slider.pressed) {
                control.sliderDraft = control.valueDb;
                control.sliderDirty = false;
            }
        }
    }
}
