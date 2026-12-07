pragma Singleton
import QtQuick

// Central design tokens for the whole application.
//
// Every color, font size, corner radius, border width, spacing and motion value
// that is shared between components lives here. Components read these tokens
// instead of hard-coding literals, so the look can be adjusted in one place.
QtObject {
    // ------------------------------------------------------------------
    // Appearance
    // ------------------------------------------------------------------

    // True when the dark palette is active. The application window binds it to
    // the appearance setting; Design stays independent of the core module.
    property bool dark: false

    // ------------------------------------------------------------------
    // Color palettes
    // ------------------------------------------------------------------

    // Light palette: raw values for every semantic color role.
    // The page is a soft off-white so that `raised` (pure white) reads as a
    // layer above it, and every step between background, surface, hover and
    // border stays visibly separated instead of collapsing into near-white.
    readonly property var lightPalette: ({
            background: "#F6F7F9",
            surface: "#E9EDF2",
            raised: "#FFFFFF",
            foreground: "#1E2228",
            secondary: "#59626F",
            border: "#CBD3DE",
            accent: "#1F5AE0",
            selection: "#D6E4FA",
            warning: "#8A560A",
            danger: "#BE3A31",
            positive: "#256B52"
        })

    // Dark palette: the same roles, tuned for dark surfaces.
    readonly property var darkPalette: ({
            background: "#202328",
            surface: "#1C1F24",
            raised: "#272B31",
            foreground: "#ECEEF2",
            secondary: "#ADB5C2",
            border: "#363C45",
            accent: "#91B5FF",
            selection: "#293951",
            warning: "#E6B35F",
            danger: "#FF9B91",
            positive: "#90CBAA"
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
    readonly property color hover: dark ? "#272B31" : "#DFE4EB"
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
    readonly property color accentForeground: dark ? "#152540" : "#FFFFFF"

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
    // Chart colors
    // ------------------------------------------------------------------

    // Chart plot background. Matches `background` so charts sit flush in the
    // page; the grid and axes carry the separation instead.
    readonly property color chartBackground: background
    // Regular grid lines: the faintest visible step above the plot background.
    readonly property color chartGrid: dark ? "#333A43" : "#D4DCE6"
    // Zero/center grid line: clearly stronger than `chartGrid` so the
    // reference axis stays readable without competing with the traces.
    readonly property color chartCenterLine: dark ? "#8A94A3" : "#6E7A8B"
    // Axis tick labels. Deliberately quieter than `foreground`: the labels
    // frame the traces and must not compete with them.
    readonly property color chartText: dark ? "#8E97A4" : "#6B7480"
    // Axis tick label size in pixels, drawn by the C++ plot. One step below
    // `fontSizeBody` so the labels stay subordinate to the chart content.
    readonly property int chartAxisFontSize: 11
    // Crosshair under the pointer. Uses the accent so the cursor reads as an
    // interactive element in both themes.
    readonly property color chartCursor: accent
    // Piano keyboard keys and their outlines.
    readonly property color pianoWhiteKey: dark ? "#D7DBE1" : "#F2F3F4"
    readonly property color pianoBlackKey: dark ? "#15181C" : "#252A31"
    readonly property color pianoKeyBorder: dark ? "#5A626D" : "#8D949E"
    // Note labels drawn on the white keys; the keys stay light in both themes.
    readonly property color pianoKeyLabel: "#30343A"
    // Note label size in pixels, drawn by the C++ piano keyboard. The keys are
    // narrow, so the labels stay small.
    readonly property int pianoKeyLabelFontSize: 9
    // Series colors of the spectrogram level markers and similar three-series plots.
    readonly property color chartSeries1: "#2196F3"
    readonly property color chartSeries2: "#8BC34A"
    readonly property color chartSeries3: "#F44336"
    // Chart overlay controls that sit on top of a plot: the per-chart action
    // button and the draggable EQ point handle.
    readonly property int chartActionButtonSize: 34
    readonly property int chartPointHandleSize: 24

    // ------------------------------------------------------------------
    // Typography
    // ------------------------------------------------------------------

    // Icon font used for glyph buttons and symbols.
    readonly property string iconFontFamily: "Osm"

    // Font size scale, in points. Points follow the platform's text scaling:
    // 1 pt is 1 px at 72 dpi (macOS) and 4/3 px at 96 dpi (Windows, Linux).
    readonly property real fontSizeTiny: 10      // dense annotations
    readonly property real fontSizeCaption: 11   // section headers, row details
    readonly property real fontSizeBody: 12      // default body text
    readonly property real fontSizeLabel: 13     // compact labels and menu items
    readonly property real fontSizeBodyLarge: 14 // sheet bodies, spin boxes
    readonly property real fontSizeLarge: 16     // emphasized labels, glyph buttons
    readonly property real fontSizeTitle: 17     // toolbar glyph buttons, titles
    readonly property real fontSizeHeading: 18   // dialog and section titles
    readonly property real fontSizeGlyph: 20     // small icon glyphs
    readonly property real fontSizePageTitle: 22 // page-level titles
    readonly property real fontSizeReadoutSmall: 24 // compact value readouts
    readonly property real fontSizeReadout: 28   // value readouts
    readonly property real fontSizeGlyphLarge: 30 // large icon glyphs
    readonly property real fontSizeDisplay: 34   // large numeric readouts
    readonly property real fontSizeReadoutLarge: 44 // calibration readouts

    // Responsive meter readout sizes.
    readonly property real fontSizeMeterCompact: 36
    readonly property real fontSizeMeter: 52
    readonly property real fontSizeMeterFocus: 80

    // Font size used by popup menus.
    readonly property real fontSizeMenu: 12

    // Pixels per point on the primary screen. Only geometry-driven text
    // (sized from an item's height) converts through this.
    readonly property real pixelsPerPoint: Application.screens.length > 0 ? Application.screens[0].logicalPixelDensity * 25.4 / 72 : 96 / 72

    // Tabular figures so digits keep a constant width in numeric readouts.
    readonly property var tabularFigures: ({
            "tnum": 1
        })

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

    // Visible minimum for compact inputs and toolbar controls.
    readonly property int controlHeight: 34
    // Height of compact controls (disclosure rows).
    readonly property int controlHeightSmall: 28
    // Height of list rows.
    readonly property int controlHeightRow: 30
    // Visible minimum for standard form controls and chart type selectors.
    readonly property int controlHeightMedium: 40
    // Height of large touch-friendly controls.
    readonly property int controlHeightLarge: 44
    readonly property int controlWidth: 140
    readonly property int detailPageMaxWidth: 860
    readonly property int menuWidth: 180
    readonly property int menuSeparatorWidth: 200

    // True on devices whose primary input is touch.
    readonly property bool touchPrimary: Qt.platform.os === "ios" || Qt.platform.os === "android"
    // Inset above and below a control's body on touch devices: the visible
    // body keeps `controlHeight` while the hit area grows by the inset (34 + 14 = 48).
    readonly property int touchInset: touchPrimary ? 7 : 0
    readonly property int touchTargetHeight: touchPrimary ? 48 : 0
    // Width of scroll bars; wider on touch devices.
    readonly property int scrollBarWidth: touchPrimary ? 10 : 8
    // Width of the draggable handle between split panes.
    readonly property int splitHandleWidth: touchPrimary ? 12 : 6

    // ------------------------------------------------------------------
    // Motion
    // ------------------------------------------------------------------

    // Quick state transitions (checkmarks, ripples).
    readonly property int durationFast: 100
    // Standard transitions (disclosure chevrons, fades).
    readonly property int durationNormal: 120
    // Slow ambient animations.
    readonly property int durationSlow: 1200
    // One revolution of an indeterminate progress ring.
    readonly property int durationSpinner: 900

    function pixelsForPoints(points: real): real {
        return points * pixelsPerPoint;
    }

    function pointsForPixels(pixels: real): real {
        return pixels / pixelsPerPoint;
    }
}
