pragma ComponentBehavior: Bound
import QtQuick
import OpenForkMeasure.Design as Design

// Sheet-styled assistant that can be embedded inline or hosted in a modal dialog.
Design.Frame {
    id: editor

    property string title: ""
    property string subtitle: ""
    property bool busy: false
    property bool expanded: false
    property real maximumHeight: 640
    default property alias content: layout.content
    property alias actions: layout.actions
    property alias scrollObjectName: layout.scrollObjectName

    signal opened
    signal closed

    function open(): void {
        editor.expanded = true;
        editor.opened();
        layout.scrollToTop();
    }

    function close(): void {
        if (!editor.busy) {
            editor.expanded = false;
            editor.closed();
        }
    }

    visible: expanded
    padding: 0
    width: parent ? parent.width : 560
    implicitHeight: Math.min(maximumHeight, layout.implicitHeight)
    height: implicitHeight

    background: Rectangle {
        color: Design.Theme.raised
        radius: Design.Theme.radiusXLarge
        border.color: Design.Theme.border
    }
    contentItem: SheetLayout {
        id: layout

        title: editor.title
        subtitle: editor.subtitle
        baseFontSize: editor.font.pointSize
    }
}
