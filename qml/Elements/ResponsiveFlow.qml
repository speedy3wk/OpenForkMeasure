import QtQuick
import QtQuick.Layouts

Flow {
    // Flow is a positioner, not a layout. Its children's Layout.* properties
    // have no effect; size them with width or implicitWidth instead.
    spacing: 8
    Layout.fillWidth: true
    Layout.preferredHeight: childrenRect.height
}
