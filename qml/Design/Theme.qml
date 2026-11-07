pragma Singleton
import QtQuick

QtObject {
    readonly property bool dark: applicationAppearance.darkMode
    readonly property var lightPalette: ({
        background: "#FFFFFF", surface: "#F4F5F7", raised: "#FFFFFF",
        foreground: "#25282D", secondary: "#626B79", border: "#E1E5EB",
        accent: "#2764EF", selection: "#EDF3FD", warning: "#9C6512", danger: "#C53E36", positive: "#318769"
    })
    readonly property var darkPalette: ({
        background: "#202328", surface: "#1C1F24", raised: "#272B31",
        foreground: "#ECEEF2", secondary: "#ADB5C2", border: "#363C45",
        accent: "#91B5FF", selection: "#293951", warning: "#E6B35F", danger: "#FF9B91", positive: "#90CBAA"
    })
    readonly property var palette: dark ? darkPalette : lightPalette
    readonly property color background: palette.background
    readonly property color surface: palette.surface
    readonly property color raised: palette.raised
    readonly property color foreground: palette.foreground
    readonly property color secondary: palette.secondary
    readonly property color border: palette.border
    readonly property color accent: palette.accent
    readonly property color selection: palette.selection
    readonly property color warning: palette.warning
    readonly property color danger: palette.danger
    readonly property color positive: palette.positive
    readonly property int radius: 8
    readonly property int spacing: 8
}
