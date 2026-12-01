import QtQuick
import QtQuick.Controls.Basic as Basic
import QtQuick.Layouts

// A coloured dot with a short status label. The dot colour follows `state`;
// the label is supplied by the caller so this stays free of domain wording.
RowLayout {
    id: indicator

    // One of "ready", "busy", "error", "idle".
    property string status: "idle"
    property string text: ""
    // Shown as a tooltip when non-empty, for the reason behind a failure.
    property string detail: ""

    Accessible.role: Accessible.StaticText
    Accessible.name: detail ? text + ". " + detail : text
    spacing: 6

    Rectangle {
        Layout.alignment: Qt.AlignVCenter
        implicitWidth: 8
        implicitHeight: 8
        radius: Theme.radiusSmall
        color: indicator.status === "ready" ? Theme.positive : indicator.status === "error" ? Theme.danger : indicator.status === "busy" ? Theme.warning : Theme.secondary
    }

    Label {
        Layout.alignment: Qt.AlignVCenter
        text: indicator.text
        color: Theme.secondary
        font.pointSize: Theme.fontSizeBody
        elide: Text.ElideRight
        Basic.ToolTip.visible: hover.hovered && indicator.detail.length > 0
        Basic.ToolTip.text: indicator.detail

        HoverHandler {
            id: hover
        }
    }
}
