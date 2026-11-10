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
    implicitHeight: Math.max(30, content.implicitHeight + 10)
    leftPadding: 10
    rightPadding: 10
    Accessible.name: detail ? title + ", " + detail : title
    contentItem: RowLayout {
        id: content
        spacing: 8
        Rectangle {
            visible: row.dotColor.a > 0
            Layout.preferredWidth: 8
            Layout.preferredHeight: 8
            radius: 4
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
            font.pixelSize: 11
            color: Theme.secondary
            elide: Text.ElideRight
            Layout.maximumWidth: row.width * 0.45
        }
    }
    background: Rectangle {
        radius: 6
        color: row.selected ? Theme.selection : row.hovered ? Theme.raised : "transparent"
        border.color: row.activeFocus ? Theme.accent : "transparent"
    }
}
