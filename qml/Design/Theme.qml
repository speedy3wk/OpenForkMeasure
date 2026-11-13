pragma Singleton
import QtQuick
import OpenForkMeasure

// Central design tokens for the whole application.
//
// Every color, font size, corner radius, border width, spacing and motion value
// that is shared between components lives here. Components read these tokens
// instead of hard-coding literals, so the look can be adjusted in one place.
QtObject {
    // ------------------------------------------------------------------
    // Appearance
    // ------------------------------------------------------------------

    // True when the dark palette is active. Follows the application setting.
    readonly property bool dark: ApplicationAppearance.darkMode

    // ------------------------------------------------------------------
    // Color palettes
    // ------------------------------------------------------------------

    // Light palette: raw values for every semantic color role.
    readonly property var lightPalette: ({
        background: "#FFFFFF", surface: "#F4F5F7", raised: "#FFFFFF",
        foreground: "#25282D", secondary: "#626B79", border: "#E1E5EB",
        accent: "#2764EF", selection: "#EDF3FD", warning: "#8C5A0D", danger: "#C53E36", positive: "#2A7459"
    })

    // Dark palette: the same roles, tuned for dark surfaces.
    readonly property var darkPalette: ({
        background: "#202328", surface: "#1C1F24", raised: "#272B31",
        foreground: "#ECEEF2", secondary: "#ADB5C2", border: "#363C45",
        accent: "#91B5FF", selection: "#293951", warning: "#E6B35F", danger: "#FF9B91", positive: "#90CBAA"
    })

    // Active palette, selected by `dark`.
    readonly property var palette: dark ? darkPalette : lightPalette

    // ------------------------------------------------------------------
    // Semantic colors
    // ------------------------------------------------------------------

    // Window/page background behind all content.
    readonly property color background: palette.background
    // Grouped content areas (cards, panels) that sit on `background`.
    readonly property color surface: palette.surface
    // Raised elements: popups, sheets and elevated containers.
    readonly property color raised: palette.raised
    // Hover/press feedback for interactive rows and buttons. Distinct from
    // `raised` so hover stays visible when `raised` equals `background`.
    readonly property color hover: dark ? "#272B31" : "#F0F2F5"
    // Primary text and icons.
    readonly property color foreground: palette.foreground
    // Secondary text: captions, hints, disabled labels.
    readonly property color secondary: palette.secondary
    // Hairlines, dividers and control outlines.
    readonly property color border: palette.border
    // Brand/interactive accent: focus rings, selected controls, links.
    readonly property color accent: palette.accent
    // Background of selected rows and highlighted list items.
    readonly property color selection: palette.selection
    // Cautionary status text and icons.
    readonly property color warning: palette.warning
    // Destructive actions and error status.
    readonly property color danger: palette.danger
    // Success/positive status.
    readonly property color positive: palette.positive

    // Text and icons drawn on top of an `accent` or `danger` fill.
    readonly property color onAccent: dark ? "#152540" : "#FFFFFF"

    // Checkmark drawn on a user-chosen trace color; stays white in both themes.
    readonly property color onSwatch: "#FFFFFF"

    // Default color assigned to a new source or trace.
    readonly property color defaultSourceColor: "#FFFFFF"

    // Dimming layer behind modal dialogs.
    readonly property color scrim: dark ? "#99000000" : "#55000000"

    // Drop shadow behind floating overlays (cursor readouts, drag proxies).
    readonly property color shadow: dark ? "#000000" : "#FFFFFF"

    // ------------------------------------------------------------------
    // Meter colors
    // ------------------------------------------------------------------

    // Meter tile background and outline (slightly darker than `surface`).
    readonly property color meterSurface: dark ? "#1B1C20" : "#F5F6F8"
    readonly property color meterBorder: dark ? "#34363D" : "#D9DCE2"

    // Level indication shared by every meter and status dot.
    readonly property color meterOk: "#4CAF50"
    readonly property color meterWarn: "#FF9800"
    readonly property color meterOver: "#F44336"
    readonly property color meterUnknown: "#9E9E9E"

    // Destructive hover/press tints for delete affordances.
    readonly property color dangerHover: "#40EF5350"
    readonly property color dangerPressed: "#24EF5350"

    // ------------------------------------------------------------------
    // Typography
    // ------------------------------------------------------------------

    // Icon font used for glyph buttons and symbols.
    readonly property string iconFontFamily: "Osm"

    // Font size scale, in pixels.
    readonly property int fontSizeTiny: 10      // dense annotations
    readonly property int fontSizeCaption: 11   // section headers, row details
    readonly property int fontSizeBody: 12      // default body text
    readonly property int fontSizeLabel: 13     // compact labels and menu items
    readonly property int fontSizeLarge: 16     // emphasized labels, glyph buttons
    readonly property int fontSizeTitle: 17     // toolbar glyph buttons, titles
    readonly property int fontSizeHeading: 18   // dialog and section titles
    readonly property int fontSizeGlyph: 20     // small icon glyphs
    readonly property int fontSizePageTitle: 22 // page-level titles
    readonly property int fontSizeGlyphLarge: 30 // large icon glyphs
    readonly property int fontSizeDisplay: 34   // large numeric readouts

    // Responsive meter readout sizes.
    readonly property int fontSizeMeterCompact: 36
    readonly property int fontSizeMeter: 52
    readonly property int fontSizeMeterFocus: 80

    // Font size used by popup menus.
    readonly property int fontSizeMenu: 12

    // Tabular figures so digits keep a constant width in numeric readouts.
    readonly property var tabularFigures: ({ "tnum": 1 })

    // ------------------------------------------------------------------
    // Shape
    // ------------------------------------------------------------------

    // Hairline radius for thin bars and slivers.
    readonly property int radiusTiny: 2
    // Default corner radius for controls and containers.
    readonly property int radius: 8
    // Small radius for menu items, swatches and inner highlights.
    readonly property int radiusSmall: 4
    // Medium radius for input fields and combo boxes.
    readonly property int radiusMedium: 5
    // Large radius for cards and grouped panels.
    readonly property int radiusLarge: 10
    // Extra-large radius for sheets and dialogs.
    readonly property int radiusXLarge: 12

    // Hairline outline for subtle highlights.
    readonly property real borderWidthHairline: 0.5
    // Standard outline width.
    readonly property int borderWidth: 1
    // Outline width for focused controls.
    readonly property int borderWidthFocus: 2
    // Outline width for emphasis (drop targets, drag proxies).
    readonly property int borderWidthEmphasis: 2
    // Outline width for thick accent frames.
    readonly property int borderWidthThick: 4

    // ------------------------------------------------------------------
    // Spacing
    // ------------------------------------------------------------------

    // Tight spacing inside a single control.
    readonly property int spacingTiny: 2
    // Spacing between closely related items.
    readonly property int spacingSmall: 4
    // Default spacing between controls.
    readonly property int spacingMedium: 8
    // Spacing between groups of controls.
    readonly property int spacingLarge: 12
    // Spacing around page-level sections.
    readonly property int spacingXLarge: 16

    // ------------------------------------------------------------------
    // Sizing
    // ------------------------------------------------------------------

    // Height of standard input controls (buttons, fields, combo boxes).
    readonly property int controlHeight: 34
    // Height of compact controls (disclosure rows).
    readonly property int controlHeightSmall: 28
    // Height of list rows.
    readonly property int controlHeightRow: 30
    // Height of large touch-friendly controls.
    readonly property int controlHeightLarge: 44

    // ------------------------------------------------------------------
    // Motion
    // ------------------------------------------------------------------

    // Quick state transitions (checkmarks, ripples).
    readonly property int durationFast: 100
    // Standard transitions (disclosure chevrons, fades).
    readonly property int durationNormal: 120
    // Slow ambient animations.
    readonly property int durationSlow: 1200
}
