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
    property int valueSize: Theme.fontSizeDisplay
    spacing: Theme.spacingTiny
    Label {
        Layout.fillWidth: true
        visible: text.length > 0
        text: readout.label
        color: Theme.secondary
        font.pixelSize: Theme.fontSizeBody
        elide: Text.ElideRight
    }
    RowLayout {
        spacing: Theme.spacingSmall
        Label {
            text: readout.value
            color: readout.valueColor
            font.pixelSize: readout.valueSize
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
        font.pixelSize: Theme.fontSizeBody
        wrapMode: Text.WordWrap
    }
}
