pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic as Basic

// Popup menu styled like the chart selector: raised surface, rounded corners,
// hairline border. Use with Design.MenuItem and Design.MenuSeparator.
Basic.Menu {
    id: control

    // A press on the opener closes the menu like any press outside it, and the
    // click that follows must not open it again. The opener calls
    // openerPressed() on press and toggleFromOpener() on click.
    property double closedAt: 0
    property bool blockToggle: false

    function openerPressed(): void {
        blockToggle = Date.now() - closedAt < 50;
    }

    function toggleFromOpener(): void {
        if (blockToggle) {
            blockToggle = false;
            return;
        }
        if (visible)
            close();
        else
            open();
    }

    implicitWidth: {
        let itemWidth = 0;
        for (let index = 0; index < control.count; ++index) {
            const item = control.itemAt(index) as Basic.MenuItem;
            if (item)
                itemWidth = Math.max(itemWidth, item.implicitContentWidth + item.leftPadding + item.rightPadding, item.implicitBackgroundWidth + item.leftInset + item.rightInset);
        }
        return Math.max(control.implicitBackgroundWidth + control.leftInset + control.rightInset, itemWidth + control.leftPadding + control.rightPadding);
    }
    padding: Theme.spacingSmall
    font.pointSize: Theme.fontSizeMenu
    closePolicy: Basic.Popup.CloseOnEscape | Basic.Popup.CloseOnPressOutside

    background: Rectangle {
        implicitWidth: Theme.menuWidth
        implicitHeight: 40
        radius: Theme.radius
        color: Theme.raised
        border.color: Theme.border
    }

    onAboutToHide: closedAt = Date.now()
}
