import QtQuick
import QtQuick.Controls.Basic
import OpenForkMeasure.Design as Design

// Chevron tab on the panel edge that faces the main content. Collapsed, it
// covers the remaining strip so clicking anywhere on it opens the panel again.
AbstractButton {
    id: control

    property bool collapsed: false
    property int edge: Qt.TopEdge
    property string collapsedText: qsTr("Show")
    property string expandedText: qsTr("Hide")
    readonly property bool horizontalEdge: edge === Qt.TopEdge || edge === Qt.BottomEdge
    // Direction the panel moves when it collapses.
    readonly property real outwardRotation: edge === Qt.TopEdge ? 90 : edge === Qt.BottomEdge ? -90 : edge === Qt.LeftEdge ? 0 : 180
    readonly property real hostWidth: parent ? parent.width : 0
    readonly property real hostHeight: parent ? parent.height : 0

    x: collapsed ? 0 : horizontalEdge ? (hostWidth - width) / 2 : edge === Qt.LeftEdge ? 0 : hostWidth - width
    y: collapsed ? 0 : !horizontalEdge ? (hostHeight - height) / 2 : edge === Qt.TopEdge ? 0 : hostHeight - height
    width: collapsed ? hostWidth : horizontalEdge ? 64 : 12
    height: collapsed ? hostHeight : horizontalEdge ? 12 : 64
    z: 1
    hoverEnabled: true
    focusPolicy: Qt.TabFocus
    text: collapsed ? collapsedText : expandedText
    Accessible.role: Accessible.Button
    Accessible.name: text
    Design.ToolTip.visible: hovered
    Design.ToolTip.delay: 600
    Design.ToolTip.text: text

    contentItem: Item {
    }
    background: Item {
        Rectangle {
            anchors.centerIn: parent
            width: control.horizontalEdge ? 40 : 12
            height: control.horizontalEdge ? 12 : 40
            radius: Design.Theme.radiusSmall
            color: control.down || control.hovered ? Design.Theme.hover : "transparent"
            border.color: control.activeFocus ? Design.Theme.accent : "transparent"

            Text {
                anchors.centerIn: parent
                text: "\u203A"
                font.pointSize: Design.Theme.fontSizeLarge
                color: control.hovered ? Design.Theme.foreground : Design.Theme.secondary
                rotation: control.collapsed ? control.outwardRotation + 180 : control.outwardRotation

                Behavior on rotation {
                    NumberAnimation {
                        duration: Design.Theme.durationNormal
                    }
                }
            }
        }
    }
}
