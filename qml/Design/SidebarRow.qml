import QtQuick
import QtQuick.Controls.Basic as Basic
import QtQuick.Layouts

// Source-list row: optional status dot, title and trailing status text.
Basic.ItemDelegate {
    id: row

    property string title: text
    property string detail: ""
    property color dotColor: "transparent"
    property bool selected: false

    hoverEnabled: true
    topInset: Theme.touchInset
    bottomInset: Theme.touchInset
    implicitHeight: Math.max(Theme.controlHeightRow, content.implicitHeight + 10) + 2 * Theme.touchInset
    leftPadding: 10
    rightPadding: 10
    Accessible.name: detail ? title + ", " + detail : title

    contentItem: RowLayout {
        id: content

        spacing: Theme.spacingMedium

        Rectangle {
            visible: row.dotColor.a > 0
            Layout.preferredWidth: 8
            Layout.preferredHeight: 8
            radius: Theme.radiusSmall
            color: row.dotColor
        }

        Label {
            Layout.fillWidth: true
            text: row.title
            font.weight: row.selected ? Font.DemiBold : Font.Normal
            elide: Text.ElideRight
        }

        Label {
            visible: text.length > 0
            text: row.detail
            font.pointSize: Theme.fontSizeCaption
            color: Theme.secondary
            elide: Text.ElideRight
            Layout.maximumWidth: row.width * 0.45
        }
    }
    background: Rectangle {
        radius: Theme.radiusMedium
        color: row.selected ? Theme.selection : row.hovered ? Theme.hover : "transparent"
        border.color: row.activeFocus ? Theme.accent : "transparent"
    }
}
