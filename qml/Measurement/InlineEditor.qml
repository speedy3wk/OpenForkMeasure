pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import "../Design" as Design

Design.Frame {
    id: editor
    property string title: ""
    property bool busy: false
    property bool expanded: false
    visible: expanded
    padding: 16
    width: parent ? parent.width : 480
    signal opened
    signal closed
    function open() {
        expanded = true;
        opened();
    }
    function close() {
        if (!busy) {
            expanded = false;
            closed();
        }
    }
    background: Rectangle {
        color: Design.Theme.surface
        radius: Design.Theme.radius
        border.color: Design.Theme.border
    }
}
