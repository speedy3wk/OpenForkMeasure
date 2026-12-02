import QtQuick
import QtQuick.Controls.Basic as Basic

Basic.SpinBox {
    id: control

    implicitWidth: Theme.controlWidth
    implicitHeight: Math.max(Theme.controlHeight, implicitContentHeight + 2 * Theme.spacingSmall) + 2 * Theme.touchInset
    topInset: Theme.touchInset
    bottomInset: Theme.touchInset
    leftPadding: down.indicator.visible ? down.indicator.width : 8
    rightPadding: up.indicator.visible ? up.indicator.width : 8
    font.features: Theme.tabularFigures
    activeFocusOnTab: true
    Accessible.role: Accessible.SpinBox
    Accessible.name: displayText

    contentItem: TextInput {
        text: control.displayText
        font: control.font
        color: control.enabled ? Theme.foreground : Theme.secondary
        selectionColor: Theme.accent
        selectedTextColor: Theme.background
        horizontalAlignment: Qt.AlignHCenter
        verticalAlignment: Qt.AlignVCenter
        readOnly: !control.editable
        validator: control.validator
        inputMethodHints: control.inputMethodHints
    }
    down.indicator: Rectangle {
        x: 0
        width: 30
        height: control.height
        color: "transparent"
        enabled: control.enabled && control.value > control.from

        Rectangle {
            anchors.fill: parent
            anchors.margins: 4
            radius: Theme.radiusSmall
            color: control.down.pressed ? Theme.selection : Theme.surface
            visible: parent.enabled && (control.down.pressed || control.down.hovered)
        }

        Text {
            anchors.centerIn: parent
            text: "\u2212"
            font.pointSize: Theme.fontSizeLarge
            color: !parent.enabled ? Theme.secondary : control.down.pressed || control.down.hovered ? Theme.accent : Theme.foreground
        }
    }
    up.indicator: Rectangle {
        x: control.width - width
        width: 30
        height: control.height
        color: "transparent"
        enabled: control.enabled && control.value < control.to

        Rectangle {
            anchors.fill: parent
            anchors.margins: 4
            radius: Theme.radiusSmall
            color: control.up.pressed ? Theme.selection : Theme.surface
            visible: parent.enabled && (control.up.pressed || control.up.hovered)
        }

        Text {
            anchors.centerIn: parent
            text: "+"
            font.pointSize: Theme.fontSizeLarge
            color: !parent.enabled ? Theme.secondary : control.up.pressed || control.up.hovered ? Theme.accent : Theme.foreground
        }
    }
    background: Rectangle {
        radius: Theme.radiusMedium
        color: control.enabled ? Theme.background : Theme.surface
        border.color: control.activeFocus ? Theme.accent : Theme.border
        border.width: control.activeFocus ? Theme.borderWidthFocus : Theme.borderWidth
    }

    Component.onCompleted: (control.contentItem as TextInput).selectByMouse = true
    onFocusChanged: {
        if (control.focus) {
            (control.contentItem as TextInput).selectAll();
        }
    }
    Keys.onEscapePressed: control.focus = false
    Keys.onReturnPressed: control.focus = false

    Connections {
        function onEditingFinished() {
            control.focus = false;
        }

        target: control.contentItem
    }
}
