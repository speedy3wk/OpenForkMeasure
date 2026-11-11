import QtQuick
import OpenForkMeasureModule

// Keyboard shortcut whose key sequence is configured in the ShortcutRegistry.
Shortcut {
    required property string actionId
    sequence: (ShortcutRegistry.sequences[actionId] || [])[0] || ""
}
