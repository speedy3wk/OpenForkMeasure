pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic as Basic

Basic.ComboBox {
    id: control
    implicitWidth: Math.max(140, implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: Math.max(34, implicitContentHeight + topPadding + bottomPadding)
    palette.text: Theme.foreground
    palette.buttonText: Theme.foreground
    palette.window: Theme.background
    palette.base: Theme.background
    palette.highlight: Theme.accent
    palette.highlightedText: Theme.background
    delegate: Basic.ItemDelegate {
        id: option
        required property int index
        objectName: "comboBoxOption-" + index
        width: control.popup.width
        text: control.textAt(index)
        font: control.font
        highlighted: control.highlightedIndex === index
        contentItem: Text {
            objectName: "comboBoxOptionText"
            text: option.text
            font: option.font
            color: Theme.foreground
            elide: Text.ElideRight
            verticalAlignment: Text.AlignVCenter
        }
        background: Rectangle {
            objectName: "comboBoxOptionBackground"
            radius: 4
            color: option.highlighted ? Theme.selection : option.hovered ? Theme.surface : Theme.raised
        }
    }
    popup.background: Rectangle {
        radius: Theme.radius
        color: Theme.raised
        border.color: Theme.border
    }
    background: Rectangle {
        radius: 5
        color: Theme.background
        border.color: control.activeFocus ? Theme.accent : Theme.border
        border.width: control.activeFocus ? 2 : 1
    }
}
