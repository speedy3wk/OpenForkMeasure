import QtQuick
import QtQuick.Controls.Basic as Basic

// Disclosure triangle used instead of checkboxes for showing optional detail.
Basic.AbstractButton {
    id: control

    checkable: true
    hoverEnabled: true
    implicitHeight: Theme.controlHeightSmall
    implicitWidth: label.implicitWidth + chevron.width + 10
    Accessible.role: Accessible.Button
    Accessible.name: text

    contentItem: Item {
        Text {
            id: chevron

            anchors.verticalCenter: parent.verticalCenter
            width: 12
            text: "\u203A"
            font.pointSize: Theme.fontSizeLarge
            color: Theme.secondary
            rotation: control.checked ? 90 : 0
            horizontalAlignment: Text.AlignHCenter

            Behavior on rotation {
                NumberAnimation {
                    duration: Theme.durationNormal
                }
            }
        }

        Text {
            id: label

            anchors.left: chevron.right
            anchors.leftMargin: 6
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            text: control.text
            font: control.font
            color: control.hovered ? Theme.foreground : Theme.secondary
            elide: Text.ElideRight
        }
    }
    background: Rectangle {
        radius: Theme.radiusSmall
        color: "transparent"
        border.color: control.activeFocus ? Theme.accent : "transparent"
    }
}
