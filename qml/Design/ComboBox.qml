pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic as Basic

Basic.ComboBox {
    id: control

    // Draws a divider above this entry, e.g. between quick picks and the full list.
    property int separatorIndex: -1
    final property bool compact: false

    implicitWidth: Math.max(140, implicitContentWidth + leftPadding + rightPadding)
    topInset: Theme.touchInset
    bottomInset: Theme.touchInset
    implicitHeight: Math.max(control.compact ? Theme.controlHeight : Theme.controlHeightMedium, implicitContentHeight + topPadding + bottomPadding) + 2 * Theme.touchInset
    palette.text: Theme.foreground
    palette.buttonText: Theme.foreground
    palette.window: Theme.background
    palette.base: Theme.background
    palette.highlight: Theme.accent
    palette.highlightedText: Theme.background
    // No popup padding: Qt sizes the popup to the raw content height, so any
    // padding here leaves the list a few pixels short and shows a scrollbar.
    popup.padding: 0
    activeFocusOnTab: true
    Accessible.role: Accessible.ComboBox
    Accessible.name: displayText

    delegate: Basic.ItemDelegate {
        id: option

        required property int index
        required property var model

        objectName: "comboBoxOption-" + index
        width: control.popup.availableWidth
        implicitHeight: Math.max(Theme.touchTargetHeight, Theme.controlHeightMedium, implicitContentHeight + topPadding + bottomPadding)
        leftPadding: Theme.spacingLarge
        rightPadding: Theme.spacingLarge
        topPadding: Theme.spacingMedium
        bottomPadding: Theme.spacingMedium
        // Read the role through the delegate's model so a renamed entry refreshes while the list is open.
        // Arrays and plain lists carry no roles and fall back to textAt().
        text: {
            const value = control.textRole && option.model ? option.model[control.textRole] : undefined;
            return value !== undefined ? String(value) : control.textAt(option.index);
        }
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
            radius: Theme.radiusSmall
            color: option.highlighted ? Theme.selection : option.hovered ? Theme.surface : "transparent"

            Rectangle {
                objectName: "comboBoxOptionSeparator"
                visible: option.index === control.separatorIndex
                width: parent.width
                height: Theme.borderWidth
                color: Theme.border
            }
        }
    }
    popup.background: Rectangle {
        radius: Theme.radius
        color: Theme.raised
        border.color: Theme.border
    }
    background: Rectangle {
        radius: Theme.radiusMedium
        color: Theme.background
        border.color: control.activeFocus ? Theme.accent : Theme.border
        border.width: control.activeFocus ? Theme.borderWidthFocus : Theme.borderWidth
    }
}
