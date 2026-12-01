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

    Design.CheckBox {
        objectName: "pianoHighlight"
        Layout.fillWidth: true
        visible: panel.chart && panel.chart.keyboardPosition !== 0
        text: qsTr("Loudest Note")
        checked: panel.chart ? panel.chart.keyboardHighlight : true
        onCheckStateChanged: {
            if (panel.chart)
                panel.chart.keyboardHighlight = checked;
        }
        Design.ToolTip.visible: hovered
        Design.ToolTip.text: qsTr("Highlight each trace's loudest note in its colour")
        Accessible.name: qsTr("Piano keyboard loudest note highlight")
    }

    Design.CheckBox {
        objectName: "pianoHarmonics"
        Layout.fillWidth: true
        visible: panel.chart && panel.chart.keyboardPosition !== 0
        text: qsTr("Harmonics")
        checked: panel.chart ? panel.chart.keyboardHarmonics : true
        onCheckStateChanged: {
            if (panel.chart)
                panel.chart.keyboardHarmonics = checked;
        }
        Design.ToolTip.visible: hovered
        Design.ToolTip.text: qsTr("Mark the harmonics of each trace's loudest note on the keys")
        Accessible.name: qsTr("Piano keyboard harmonics")
    }

    Design.CheckBox {
        objectName: "pianoPianoLayout"
        Layout.fillWidth: true
        visible: panel.chart && panel.chart.keyboardPosition !== 0
        text: qsTr("Piano layout")
        checked: panel.chart ? panel.chart.keyboardLayout === 1 : true
        onCheckStateChanged: {
            if (panel.chart)
                panel.chart.keyboardLayout = checked ? 1 : 0;
        }
        Design.ToolTip.visible: hovered
        Design.ToolTip.text: qsTr("Draw the black keys half height and let the white keys fill the space beside them. " +
                           "Off draws every key as a full-height frequency band.")
        Accessible.name: qsTr("Piano keyboard piano layout")
    }

    TitledCombo {
        objectName: "pianoTemperament"
        Layout.fillWidth: true
        visible: panel.chart && panel.chart.keyboardPosition !== 0
        title: qsTr("Temperament")
        tooltip: qsTr("Tuning system used to place the keys on the frequency axis")
        model: [qsTr("Equal (12-TET)"), qsTr("Just"), qsTr("Pythagorean"),
                qsTr("Meantone (1/4 comma)"), qsTr("Werckmeister III"),
                qsTr("Kirnberger III"), qsTr("Young")]
        currentIndex: panel.chart ? panel.chart.keyboardTemperament : 0
        onActivated: function(index) {
            if (panel.chart)
                panel.chart.keyboardTemperament = index;
        }
        Accessible.name: qsTr("Piano temperament")
    }

    RowLayout {
        Layout.fillWidth: true
        visible: panel.chart && panel.chart.keyboardPosition !== 0
        Design.Label {
            text: qsTr("A4 tuning")
            color: Design.Theme.secondary
        }
        Design.DoubleSpinBox {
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
