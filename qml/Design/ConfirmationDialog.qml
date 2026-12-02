pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import OpenForkMeasure.Design as Design

// Short yes/no question on the shared sheet.
Design.Sheet {
    id: dialog

    property string message: ""
    property string confirmText: qsTr("Confirm")
    property bool destructive: false

    signal accepted
    signal rejected

    function accept(): void {
        dialog.close();
        dialog.accepted();
    }

    function reject(): void {
        dialog.close();
        dialog.rejected();
    }

    preferredWidth: 460

    actions: [
        Design.Button {
            id: cancel

            text: qsTr("Cancel")

            onClicked: dialog.reject()
        },
        Design.Button {
            objectName: "confirmAction"
            text: dialog.confirmText
            highlighted: true
            destructive: dialog.destructive

            onClicked: dialog.accept()
        }
    ]

    onOpened: cancel.forceActiveFocus()

    Design.Label {
        Layout.fillWidth: true
        text: dialog.message
        wrapMode: Text.WordWrap
    }
}
