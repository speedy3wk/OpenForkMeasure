import QtQuick
import QtQuick.Layouts

// Large measured value with caption, used wherever a single number is the answer.
ColumnLayout {
    id: readout

    property string label: ""
    property string value: "\u2014"
    property string unit: ""
    property string caption: ""
    property color valueColor: Theme.foreground
    property real valueSize: Theme.fontSizeDisplay

    Accessible.role: Accessible.StaticText
    Accessible.name: [label, value, unit, caption].filter(Boolean).join(" ")
    spacing: Theme.spacingTiny

    Label {
        Layout.fillWidth: true
        visible: text.length > 0
        text: readout.label
        color: Theme.secondary
        font.pointSize: Theme.fontSizeBody
        elide: Text.ElideRight
    }

    RowLayout {
        spacing: Theme.spacingSmall

        Label {
            text: readout.value
            color: readout.valueColor
            font.pointSize: readout.valueSize
            font.weight: Font.DemiBold
            font.features: Theme.tabularFigures
        }

        Label {
            Layout.alignment: Qt.AlignBaseline
            visible: text.length > 0
            text: readout.unit
            color: Theme.secondary
        }
    }

    Label {
        Layout.fillWidth: true
        visible: text.length > 0
        text: readout.caption
        color: Theme.secondary
        font.pointSize: Theme.fontSizeBody
        wrapMode: Text.WordWrap
    }
}
