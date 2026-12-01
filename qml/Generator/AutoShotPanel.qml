pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import OpenForkMeasure.Design as Design
import OpenForkMeasure.Elements
import OpenForkMeasure

// Controls for the generator automation (AutoShotStateMachine).
ColumnLayout {
    id: panel
    required property AutoShotStateMachine shot
    property int controlHeight: 44
    readonly property bool levelCheck: shot.workflow === 0
    readonly property AbstractSource selectedSource: Sources.selected ? Sources.selected.data : null
    readonly property bool directEqTrace: shot.workflow === 6 && selectedSource &&
        selectedSource.objectName !== "Input"
    readonly property bool showMonitor: shot.busy && (levelCheck || shot.noiseActive)
    readonly property bool readyPanel: shot.busy === false && levelCheck === false &&
        directEqTrace === false
    spacing: 8

    function formatDb(value: real): string {
        return value <= -139.9 ? "\u2212\u221e" : Formatter.number(value, 1)
    }

    Connections {
        target: panel.shot
        function onAnnouncement(text: string): void {
            if (text.length > 0)
                status.Accessible.announce(text)
        }
        function onChanged(): void {
            if (panel.shot.busy && !assistant.visible)
                assistant.open();
        }
    }

    Flow {
        Layout.fillWidth: true
        Layout.preferredHeight: childrenRect.height
        spacing: 8

        DropDown {
            id: workflowSelect
            objectName: "autoShotWorkflow"
            width: 190
            height: panel.controlHeight
            enabled: !panel.shot.busy
            model: panel.shot.workflows
            currentIndex: panel.shot.workflow
            onActivated: function(index) { panel.shot.workflow = index }
            Design.ToolTip.visible: hovered
            Design.ToolTip.text: qsTr("automation workflow")
        }
        Design.Button {
            objectName: "autoShotStart"
            height: panel.controlHeight
            visible: !panel.shot.busy
            highlighted: true
            enabled: panel.levelCheck || panel.directEqTrace || panel.shot.hasSessionLevel
            text: panel.directEqTrace ? qsTr("Analyse selected trace") : qsTr("Start with noise")
            onClicked: {
                assistant.open();
                panel.shot.start(Sources);
            }
            Design.ToolTip.visible: hovered && !enabled
            Design.ToolTip.text: qsTr("Run the level check first.")
        }
        Design.Button {
            objectName: "autoShotReopen"
            height: panel.controlHeight
            visible: panel.shot.busy || panel.shot.message.length > 0
            text: qsTr("Open assistant")
            onClicked: assistant.open()
        }
        Design.Button {
            objectName: "autoShotStop"
            height: panel.controlHeight
            visible: panel.shot.busy
            destructive: true
            text: panel.shot.noiseActive ? qsTr("Stop noise") : qsTr("Stop")
            onClicked: panel.shot.stop()
        }
        Design.CheckBox {
            objectName: "autoShotRecommended"
            height: panel.controlHeight
            visible: panel.readyPanel
            text: qsTr("Recommended settings")
            checked: panel.shot.useRecommended
            onToggled: panel.shot.useRecommended = checked
            Design.ToolTip.visible: hovered
            Design.ToolTip.text: panel.shot.presetSummary
        }
        Design.Label {
            height: panel.controlHeight
            visible: parameters.visible
            verticalAlignment: Text.AlignVCenter
            color: Design.Theme.secondary
            text: panel.shot.workflow === 5 ? qsTr("Positions") :
                  panel.shot.workflow === 3 ? qsTr("Crossover Hz") : qsTr("EQ Hz")
        }
        Row {
            id: parameters
            spacing: 8
            visible: !panel.shot.busy && (panel.shot.workflow === 3 || panel.shot.workflow === 5 || panel.shot.workflow === 6)
            Design.SpinBox {
                objectName: "autoShotPositions"
                visible: panel.shot.workflow === 5
                height: panel.controlHeight
                from: 2
                to: 12
                value: panel.shot.positions
                onValueModified: panel.shot.positions = value
                Accessible.name: qsTr("Microphone positions")
            }
            Design.SpinBox {
                objectName: "autoShotLow"
                visible: panel.shot.workflow !== 5
                width: 120
                height: panel.controlHeight
                editable: true
                from: 20
                to: panel.shot.workflow === 3 ? 1000 : 20000
                stepSize: panel.shot.workflow === 3 ? 5 : 10
                value: panel.shot.workflow === 3 ? panel.shot.crossoverLow : panel.shot.eqLow
                onValueModified: {
                    if (panel.shot.workflow === 3)
                        panel.shot.crossoverLow = value
                    else
                        panel.shot.eqLow = value
                }
                Accessible.name: qsTr("Lower frequency")
            }
            Design.SpinBox {
                objectName: "autoShotHigh"
                visible: panel.shot.workflow !== 5
                width: 120
                height: panel.controlHeight
                editable: true
                from: 20
                to: panel.shot.workflow === 3 ? 1000 : 20000
                stepSize: panel.shot.workflow === 3 ? 5 : 100
                value: panel.shot.workflow === 3 ? panel.shot.crossoverHigh : panel.shot.eqHigh
                onValueModified: {
                    if (panel.shot.workflow === 3)
                        panel.shot.crossoverHigh = value
                    else
                        panel.shot.eqHigh = value
                }
                Accessible.name: qsTr("Upper frequency")
            }
        }
        Design.Disclosure {
            id: details
            objectName: "autoShotDetails"
            height: panel.controlHeight
            visible: !panel.shot.busy
            text: qsTr("Details")
        }
    }

    Design.Label {
        objectName: "autoShotSessionLevel"
        Layout.fillWidth: true
        visible: panel.shot.busy === false && panel.levelCheck === false
        wrapMode: Text.WordWrap
        font.pointSize: Design.Theme.fontSizeBody
        color: panel.shot.hasSessionLevel ? Design.Theme.secondary : Design.Theme.warning
        text: panel.shot.hasSessionLevel ?
                  qsTr("Test level %1 dBFS (from the level check, this session).").arg(panel.formatDb(panel.shot.sessionLevel)) :
                  qsTr("Run the level check first; it sets the test level for all noise workflows.")
    }

    Design.Label {
        objectName: "autoShotDescription"
        Layout.fillWidth: true
        visible: details.checked && !panel.shot.busy
        wrapMode: Text.WordWrap
        font.pointSize: Design.Theme.fontSizeBody
        color: Design.Theme.secondary
        text: panel.shot.description + "\n" + panel.shot.presetSummary
    }

    Design.Sheet {
        id: assistant
        objectName: "autoShotAssistant"
        preferredWidth: 640
        title: panel.shot.workflows[panel.shot.workflow]
        subtitle: panel.shot.step
        onAboutToHide: if (panel.shot.busy) panel.shot.stop()
        Component.onDestruction: if (panel.shot.busy) panel.shot.stop()

        Design.Label {
            id: status
            objectName: "autoShotStatus"
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            textFormat: Text.PlainText
            color: panel.shot.error.length || panel.shot.levelStatus === 3 ? Design.Theme.danger :
                panel.shot.levelStatus === 2 ? Design.Theme.warning : Design.Theme.foreground
            text: panel.shot.state === 6 ?
                panel.shot.levelStatus === 0 ? qsTr("Waiting for the input levels to settle…") :
                panel.shot.guidance.length ? panel.shot.guidance[0] :
                qsTr("The inputs are usable. Accept this test level; matching dBFS levels is not required.") :
                panel.shot.message
            Accessible.role: Accessible.StaticText
            Accessible.name: text
        }
        Design.Label {
            objectName: "autoShotResult"
            Layout.fillWidth: true
            visible: text.length > 0 && text !== panel.shot.message
            wrapMode: Text.WordWrap
            textFormat: Text.PlainText
            text: panel.shot.result
        }
        GridLayout {
            objectName: "autoShotMonitor"
            Layout.fillWidth: true
            columns: width >= 560 ? 4 : 2
            uniformCellWidths: true
            columnSpacing: 16
            rowSpacing: 16
            visible: panel.showMonitor

            Design.Readout {
                Layout.fillWidth: true
                label: qsTr("Microphone")
                value: panel.formatDb(panel.shot.micRms)
                unit: "dBFS"
                caption: qsTr("peak %1").arg(panel.formatDb(panel.shot.micPeak))
                valueSize: Design.Theme.fontSizeReadoutSmall
            }
            Design.Readout {
                Layout.fillWidth: true
                label: qsTr("Reference")
                value: panel.formatDb(panel.shot.referenceRms)
                unit: "dBFS"
                caption: qsTr("peak %1").arg(panel.formatDb(panel.shot.referencePeak))
                valueSize: Design.Theme.fontSizeReadoutSmall
            }
            Design.Readout {
                Layout.fillWidth: true
                label: qsTr("SNR")
                value: Number.isFinite(panel.shot.snr) && panel.shot.noiseFloor > -139.9 ?
                    Formatter.number(panel.shot.snr, 1) : "\u2014"
                unit: "dB"
                caption: qsTr("minimum 10 dB")
                valueSize: Design.Theme.fontSizeReadoutSmall
            }
            Design.Readout {
                Layout.fillWidth: true
                label: qsTr("Test level")
                value: panel.formatDb(panel.shot.outputLevel)
                unit: "dBFS"
                valueSize: Design.Theme.fontSizeReadoutSmall
            }
        }
        Flow {
            objectName: "autoShotLevelButtons"
            Layout.fillWidth: true
            Layout.preferredHeight: childrenRect.height
            spacing: 8
            visible: panel.levelCheck && (panel.shot.state === 6 || panel.shot.state === 3)
            Repeater {
                model: [-6, -1, 1, 3]
                delegate: Design.Button {
                    required property int modelData
                    height: panel.controlHeight
                    text: (modelData > 0 ? "+" : "\u2212") + Math.abs(modelData) + " dB"
                    Accessible.name: (modelData > 0 ? qsTr("Raise test level by %1 dB") :
                        qsTr("Lower test level by %1 dB")).arg(Math.abs(modelData))
                    onClicked: panel.shot.adjustLevel(modelData)
                }
            }
        }
        Design.Disclosure {
            id: monitorDetails
            text: qsTr("Technical details")
        }
        Design.Label {
            Layout.fillWidth: true
            visible: monitorDetails.checked
            wrapMode: Text.WordWrap
            color: Design.Theme.secondary
            text: panel.shot.presetSummary + "\n" +
                qsTr("Background noise: %1 dBFS. Only raise the test level if SNR is insufficient; otherwise keep noise brief and quiet.")
                    .arg(panel.formatDb(panel.shot.noiseFloor)) + "\n" +
                qsTr("dBFS is a digital level reference; it does not measure acoustic SPL or safe exposure.") +
                (panel.shot.guidance.length > 1 ? "\n" + panel.shot.guidance.slice(1).join("\n") : "")
        }
        actions: [
            Design.Button {
                objectName: "autoShotAssistantStop"
                height: panel.controlHeight
                visible: panel.shot.busy
                destructive: true
                text: panel.shot.noiseActive ? qsTr("Stop noise") : qsTr("Stop")
                onClicked: panel.shot.stop()
            },
            Design.Button {
                objectName: "autoShotSecondary"
                height: panel.controlHeight
                visible: text.length > 0
                text: panel.shot.secondaryAction
                onClicked: panel.shot.secondary()
            },
            Design.Button {
                objectName: "autoShotPrimary"
                height: panel.controlHeight
                visible: text.length > 0
                highlighted: true
                enabled: panel.shot.state !== 6 || panel.shot.levelStatus === 1 || panel.shot.levelStatus === 2
                text: panel.shot.primaryAction
                onClicked: panel.shot.primary()
            },
            Design.Button {
                objectName: "autoShotAssistantClose"
                height: panel.controlHeight
                visible: !panel.shot.busy
                text: qsTr("Close")
                onClicked: assistant.close()
            }
        ]
    }
}
