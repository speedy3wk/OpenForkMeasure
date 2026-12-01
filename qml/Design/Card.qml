import QtQuick
import QtQuick.Layouts

// Grouped content on the shared surface. Defaults suit lists of SettingRows separated by Dividers.
Rectangle {
    id: card

    default property alias content: column.data
    property alias spacing: column.spacing
    property real horizontalPadding: 14
    property real verticalPadding: 4

    Layout.fillWidth: true
    implicitWidth: column.implicitWidth + 2 * horizontalPadding
    implicitHeight: column.implicitHeight + 2 * verticalPadding
    radius: Theme.radiusLarge
    color: Theme.surface
    border.color: Theme.border

    ColumnLayout {
        id: column

        x: card.horizontalPadding
        y: card.verticalPadding
        width: card.width - 2 * card.horizontalPadding
        spacing: 0
    }
}
