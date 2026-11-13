import QtQuick
import QtQuick.Controls.Basic as Basic
import QtQuick.Controls as Controls

// Popup menu styled like the chart selector: raised surface, rounded corners,
// hairline border. Use with Design.MenuItem and Design.MenuSeparator.
Basic.Menu {
    id: control
    padding: Theme.spacingSmall
    font.pixelSize: Theme.fontSizeHeading
    // Close on press outside the *parent* (the button that opened it), not the
    // menu itself. With the default CloseOnPressOutside the press closes the
    // menu and the button's onClicked immediately reopens it, so the button
    // could never toggle the menu shut.
    closePolicy: Controls.Popup.CloseOnEscape | Controls.Popup.CloseOnPressOutsideParent
    background: Rectangle {
        implicitWidth: 180
        implicitHeight: 40
        radius: Theme.radius
        color: Theme.raised
        border.color: Theme.border
    }
}
