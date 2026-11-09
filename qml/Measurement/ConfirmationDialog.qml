pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as Basic
import QtQuick.Layouts
import "../Design" as Design

Basic.Dialog {
    id: dialog
    property string message: ""
    property string confirmText: qsTr("Confirm")
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    width: Math.min(parent.width - 32, 500)
    height: Math.min(parent.height - 32, Math.max(240, font.pixelSize * 15))
    padding: 20
    background: Rectangle {
        color: Design.Theme.raised
        radius: 14
        border.color: Design.Theme.border
    }
    header: Design.Label {
        text: dialog.title
        padding: 20
        font.pixelSize: Math.max(20, dialog.font.pixelSize * 1.25)
        font.bold: true
        wrapMode: Text.WordWrap
    }
    contentItem: ScrollView {
        id: messageScroll
        implicitHeight: messageLabel.implicitHeight
        contentWidth: availableWidth
        clip: true
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        Design.Label {
            id: messageLabel
            width: messageScroll.availableWidth
            text: dialog.message
            wrapMode: Text.WordWrap
        }
    }
    footer: Item {
        implicitHeight: actions.implicitHeight + 24
        RowLayout {
            id: actions
            anchors.fill: parent
            anchors.margins: 12
            Item { Layout.fillWidth: true }
            Design.Button {
                id: cancel
                text: qsTr("Cancel")
                onClicked: dialog.reject()
            }
            Design.Button {
                objectName: "confirmAction"
                text: dialog.confirmText
                highlighted: true
                onClicked: dialog.accept()
            }
        }
    }
    onOpened: cancel.forceActiveFocus()
}
