import QtQuick
import QtQuick.Layouts

RowLayout {
    id: header

    property string text: ""

    Layout.fillWidth: true
    spacing: Theme.spacingSmall

    Label {
        Layout.fillWidth: true
        text: header.text.toUpperCase()
        font.pointSize: Theme.fontSizeCaption
        font.weight: Font.DemiBold
        font.letterSpacing: 0.4
        color: Theme.secondary
        elide: Text.ElideRight
        Accessible.role: Accessible.Heading
        Accessible.name: header.text
    }
}
