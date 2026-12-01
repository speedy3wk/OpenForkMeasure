import QtQuick
import QtQuick.Controls.Basic as Basic

// Hairline divider between groups of menu items.
Basic.MenuSeparator {
    padding: 0
    topPadding: Theme.spacingSmall
    bottomPadding: Theme.spacingSmall

    contentItem: Rectangle {
        implicitWidth: 200
        implicitHeight: 1
        color: Theme.border
    }
}
