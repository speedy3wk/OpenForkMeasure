pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as Basic
import "../Design" as Design

// Modal sheet for short forms. Content goes into the scrollable body; actions into `actions`.
Basic.Popup {
    id: sheet
    property string title: ""
    property string subtitle: ""
    property int preferredWidth: 520
    default property alias content: layout.content
    property alias actions: layout.actions
    property alias scrollObjectName: layout.scrollObjectName
    readonly property bool expanded: visible
    readonly property real maximumHeight: Math.max(120, (parent ? parent.height : 600) - 48)
    function scrollToTop() {
        layout.scrollToTop();
    }
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape
    width: Math.min(parent ? parent.width - 32 : preferredWidth, preferredWidth)
    height: Math.min(maximumHeight, layout.implicitHeight + topPadding + bottomPadding)
    padding: 0
    Overlay.modal: Rectangle { color: Design.Theme.dark ? "#99000000" : "#55000000" }
    background: Rectangle {
        color: Design.Theme.raised
        radius: 12
        border.color: Design.Theme.border
    }
    contentItem: SheetLayout {
        id: layout
        title: sheet.title
        subtitle: sheet.subtitle
        baseFontSize: sheet.font.pixelSize
    }
}
