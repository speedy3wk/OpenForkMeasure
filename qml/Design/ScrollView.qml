import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.Basic as Basic

// Scroll area with themed scroll bars at the shared bar width.
Basic.ScrollView {
    ScrollBar.vertical: Basic.ScrollBar {
        policy: Basic.ScrollBar.AsNeeded
        implicitWidth: Theme.scrollBarWidth
    }
    ScrollBar.horizontal: Basic.ScrollBar {
        policy: Basic.ScrollBar.AsNeeded
        implicitHeight: Theme.scrollBarWidth
    }
}
