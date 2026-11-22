import QtQuick
import OpenForkMeasure

// Keyboard shortcut whose key sequence is configured in the ShortcutRegistry.
Shortcut {
    required property string actionId
    sequence: (ShortcutRegistry.sequences[actionId] || [])[0] || ""
}
