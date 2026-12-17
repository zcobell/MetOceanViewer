// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma Singleton

import QtQuick

// The design tokens (docs/gui-design.md §6.1): every color, size, radius,
// shadow and duration the QML uses, in the light and the dark theme.
// Controls hard-code none of them.
//
// Two inputs, plain properties because a singleton takes no required ones:
// `dark`, which Main.qml binds once to appState.appearance.dark, and
// `frosted`, which turns `surface` translucent for the frosted cards (G8
// binds it; until then the cards are solid). Each QML engine has its own
// instance, so a test that sets them leaks nothing into the next one.
//
// The contrast test (tests/ui/test_tokens.cpp) computes the WCAG ratios
// of §6.1 from these values in both themes; change a color, run it.
QtObject {
    id: tokens

    // ---- inputs ------------------------------------------------------------

    property bool dark: false
    property bool frosted: false

    // ---- surfaces ----------------------------------------------------------

    // A card's fill: surfaceSolid, or translucent over the blurred map
    // when frosted.
    readonly property color surface: tokens.frosted ? (tokens.dark ? Qt.rgba(28 / 255, 31 / 255, 37 / 255, 0.72) : Qt.rgba(1, 1, 1, 0.72)) : tokens.surfaceSolid
    readonly property color surfaceSolid: tokens.dark ? "#1c1f25" : "#ffffff"
    // Wells inside a card (fields, the window behind the map).
    readonly property color surfaceSunken: tokens.dark ? "#14161a" : "#f3f5f8"
    readonly property color surfaceHover: tokens.dark ? "#262a32" : "#eceff3"
    readonly property color surfaceSelected: tokens.dark ? "#1f3350" : "#e1ebfb"
    // Behind a modal.
    readonly property color scrim: tokens.dark ? Qt.rgba(0, 0, 0, 0.55) : Qt.rgba(15 / 255, 18 / 255, 24 / 255, 0.45)

    // ---- lines -------------------------------------------------------------

    readonly property color outline: tokens.dark ? "#353b45" : "#d5dae1"
    readonly property color outlineStrong: tokens.dark ? "#5d6674" : "#9aa3af"
    readonly property color divider: tokens.dark ? "#2a2f37" : "#e6e9ee"

    // ---- text --------------------------------------------------------------

    readonly property color textPrimary: tokens.dark ? "#e9ebee" : "#161a20"
    readonly property color textSecondary: tokens.dark ? "#b3b9c3" : "#4b5361"
    // Non-essential text only: it meets 3:1, not 4.5:1.
    readonly property color textTertiary: tokens.dark ? "#8a929e" : "#727a87"
    readonly property color textOnAccent: tokens.dark ? "#0b1424" : "#ffffff"

    // ---- accent and state --------------------------------------------------

    readonly property color accent: tokens.dark ? "#6aa9ff" : "#0a5cc9"
    readonly property color accentSoft: tokens.dark ? "#1f3350" : "#e1ebfb"
    readonly property color focusRing: tokens.dark ? "#7db6ff" : "#0a5cc9"
    readonly property color positive: tokens.dark ? "#4cc27c" : "#1b7a3e"
    readonly property color positiveSoft: tokens.dark ? "#16301f" : "#e3f4e8"
    readonly property color warning: tokens.dark ? "#f0b04a" : "#9a5800"
    readonly property color warningSoft: tokens.dark ? "#352914" : "#fdf0dc"
    readonly property color danger: tokens.dark ? "#ff6e6e" : "#c42b2b"
    readonly property color dangerSoft: tokens.dark ? "#3a1c1c" : "#fde7e7"

    // ---- providers (marker fills; 3:1 against the theme's basemap) ---------

    readonly property color coops: tokens.dark ? "#5c9dff" : "#1257c4"
    readonly property color usgs: tokens.dark ? "#43b97a" : "#1d7a45"
    readonly property color ndbc: tokens.dark ? "#ff8f4a" : "#b5480f"

    // ---- series (Phase 5) --------------------------------------------------

    readonly property color observed: tokens.dark ? "#6aa9ff" : "#1257c4"
    readonly property color predicted: tokens.dark ? "#c39bf0" : "#7b3fb8"
    readonly property color residual: tokens.dark ? "#ff8f4a" : "#b5480f"
    readonly property color gridLine: tokens.dark ? "#2a2f37" : "#e6e9ee"
    readonly property color axisLine: tokens.dark ? "#5d6674" : "#9aa3af"

    // ---- projects (decision 56): view::PaletteSlot indexes this list -------

    readonly property list<color> projectPalette: tokens.dark ? ["#6aa9ff", "#ff8f4a", "#4cc27c", "#c39bf0", "#f06aa8", "#e8c547", "#4fd1d9", "#b0b8c4"] : ["#1257c4", "#c25a12", "#1d7a45", "#7b3fb8", "#b8326e", "#8a6d00", "#0f7f87", "#4b5361"]

    // ---- high-water marks (Phase 6): one per class of core::ErrorClasses,
    // lowest first, blue through gray to red (decision 54) -------------------

    readonly property list<color> hwmClasses: ["#2166ac", "#4393c3", "#92c5de", "#b8c4ce", "#d6c0b8", "#f4a582", "#d6604d", "#b2182b"]

    // ---- map ---------------------------------------------------------------

    readonly property color markerStroke: tokens.dark ? "#0c0c0c" : "#ffffff"
    readonly property color selectionRing: tokens.accent
    readonly property color hoverRing: tokens.dark ? "#b3b9c3" : "#4b5361"

    // ---- type (Inter; the application font is Inter at bodySize) ----------

    // Upper case and tracked (overlineTracking, in pixels).
    readonly property int overlineSize: 10
    readonly property real overlineTracking: 0.8
    readonly property int captionSize: 11
    readonly property int labelSize: 12
    // ui::body_font_pixel_size, the application font's size (a test pins
    // the two equal).
    readonly property int bodySize: 13
    readonly property int titleSize: 17
    readonly property int headlineSize: 22
    readonly property int weightRegular: Font.Normal // 400
    readonly property int weightMedium: Font.Medium // 500
    readonly property int weightSemiBold: Font.DemiBold // 600

    // ---- spacing, radii, sizes ---------------------------------------------

    readonly property int space1: 4
    readonly property int space2: 8
    readonly property int space3: 12
    readonly property int space4: 16
    readonly property int space5: 20
    readonly property int space6: 24
    readonly property int radiusSmall: 6
    readonly property int radiusMedium: 10
    readonly property int radiusLarge: 16
    readonly property int controlHeight: 34
    readonly property int focusRingWidth: 2
    readonly property int iconSize: 20

    // ---- elevation (MultiEffect shadows) -----------------------------------

    // Cards.
    readonly property Elevation elevation1: Elevation {
        blur: 0.4
        verticalOffset: 1
        color: tokens.dark ? Qt.rgba(0, 0, 0, 0.5) : Qt.rgba(15 / 255, 18 / 255, 24 / 255, 0.16)
    }
    // Menus and dialogs.
    readonly property Elevation elevation2: Elevation {
        blur: 0.8
        verticalOffset: 4
        color: tokens.dark ? Qt.rgba(0, 0, 0, 0.6) : Qt.rgba(15 / 255, 18 / 255, 24 / 255, 0.22)
    }

    // ---- motion (Qt 6.11 has no reduced-motion hint: keep it short) --------

    readonly property int durationShort: 120
    readonly property int durationMedium: 200
    readonly property int durationLong: 300
    readonly property int easing: Easing.OutCubic
}
