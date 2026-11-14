import QtQuick
import QtQuick.Layouts
import OpenForkMeasure
import OpenForkMeasure.Design as Design

ColumnLayout {
    id: panel
    property VariableChart chart: null
    spacing: 6

    Design.SectionHeader { text: qsTr("Piano keyboard") }

    TitledCombo {
        objectName: "pianoPosition"
        Layout.fillWidth: true
        title: qsTr("Position")
        tooltip: qsTr("Show a keyboard aligned with the frequency axis")
        model: [qsTr("Off"), qsTr("Above"), qsTr("Below")]
        currentIndex: panel.chart ? panel.chart.keyboardPosition : 0
        onActivated: function(index) {
            if (panel.chart)
                panel.chart.keyboardPosition = index;
        }
        Accessible.name: qsTr("Piano keyboard position")
    }

    RowLayout {
        Layout.fillWidth: true
        visible: panel.chart && panel.chart.keyboardPosition !== 0
        Design.Label {
            text: qsTr("A4 tuning")
            color: Design.Theme.secondary
        }
        FloatSpinBox {
            objectName: "pianoTuning"
            Layout.fillWidth: true
            min: 1
            max: 20000
            decimals: 2
            step: 0.1
            units: " Hz"
            value: panel.chart ? panel.chart.referencePitch : 440
            tooltiptext: qsTr("Reference frequency for A4")
            onValueModified: function(newValue: real) {
                if (panel.chart && newValue !== panel.chart.referencePitch)
                    panel.chart.referencePitch = newValue;
            }
            Accessible.name: qsTr("A4 reference frequency")
        }
    }
}
