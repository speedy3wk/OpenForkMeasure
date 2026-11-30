import QtQuick
import QtQuick.Controls.Basic as Basic
import QtQuick.Controls as Controls

// Popup menu styled like the chart selector: raised surface, rounded corners,
// hairline border. Use with Design.MenuItem and Design.MenuSeparator.
Basic.Menu {
    id: control
    padding: Theme.spacingSmall
    font.pointSize: Theme.fontSizeHeading
    closePolicy: Controls.Popup.CloseOnEscape | Controls.Popup.CloseOnPressOutside

    // A press on the opener closes the menu like any press outside it, and the
    // click that follows must not open it again. The opener calls
    // openerPressed() on press and toggleFromOpener() on click.
    property double closedAt: 0
    property bool blockToggle: false
    onAboutToHide: closedAt = Date.now()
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
    background: Rectangle {
        implicitWidth: 180
        implicitHeight: 40
        radius: Theme.radius
        color: Theme.raised
        border.color: Theme.border
    }
}
