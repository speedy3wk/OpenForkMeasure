import QtQuick
import QtQuick.Layouts

RowLayout {
    id: header
    property string text: ""
    Layout.fillWidth: true
    spacing: 4
    Label {
        Layout.fillWidth: true
        text: header.text.toUpperCase()
        font.pixelSize: 11
        font.weight: Font.DemiBold
        font.letterSpacing: 0.4
        color: Theme.secondary
        elide: Text.ElideRight
        Accessible.role: Accessible.Heading
        Accessible.name: header.text
    }
}
