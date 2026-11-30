import QtQuick
import QtQuick.Controls.Basic as Basic

// Base of every application window: theme colors and the control palette.
Basic.ApplicationWindow {
    color: Theme.background
    palette.windowText: Theme.foreground
    palette.text: Theme.foreground
    palette.buttonText: Theme.foreground
    palette.window: Theme.surface
    palette.button: Theme.surface
    palette.base: Theme.background
    palette.mid: Theme.border
    palette.highlight: Theme.accent
}
