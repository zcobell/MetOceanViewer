// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma Singleton

import QtQuick

// The design tokens (docs/gui-design.md §6.1): every color, size, radius,
// shadow and duration the QML uses, in the light and the dark theme.
// Controls hard-code none of them.
//
// Three inputs, plain properties because a singleton takes no required ones:
// `dark`, which Main.qml binds once to appState.appearance.dark;
// `highContrast`, which Main.qml binds to the platform's contrast preference
// and which thickens outlines and the focus ring (§6.4, item 12); and
// `frosted`, which turns `surface` translucent for the frosted cards. G8
// binds `frosted`; until then it stays false and the cards are solid. Each
// QML engine has its own instance, so a test that sets them leaks nothing
// into the next one.
//
// The values are the approved mockup's (style A, revision A2), except
// where its colors failed the contrast test (tests/ui/test_tokens.cpp,
// the WCAG ratios of §6.1 in both themes): docs/gui-design.md §6.1 lists
// each change. Change a color, run that test.
//
// A token written as another (`observed: tokens.coops`) is an alias: the
// two roles change together. Two tokens that only happen to share a value
// are written apart, with a comment where that is not obvious.
QtObject {
    id: tokens

    // Not a token: the light theme's ink, which its lines, scrim and
    // shadows are made of at low opacity (the dark theme's are white or
    // black).
    readonly property color _ink: Qt.rgba(0.06, 0.09, 0.16, 1)

    // ---- inputs ------------------------------------------------------------

    property bool dark: false
    property bool highContrast: false
    property bool frosted: false

    // ---- surfaces ----------------------------------------------------------

    // A card's fill: surfaceSolid, or surfaceSolid at frostOpacity over the
    // blurred map when frosted.
    readonly property color surface: tokens.frosted ? Qt.alpha(tokens.surfaceSolid, tokens.frostOpacity) : tokens.surfaceSolid
    readonly property real frostOpacity: tokens.dark ? 0.80 : 0.78
    readonly property color surfaceSolid: tokens.dark ? "#1b1e24" : "#ffffff"
    // Fields and segmented tracks; the window behind the map.
    readonly property color surfaceSunken: tokens.dark ? "#24282f" : "#f2f4f7"
    readonly property color surfaceHover: tokens.dark ? "#2c313a" : "#e9ecf1"
    // A segmented control's thumb. In the light theme it has
    // surfaceSolid's value by coincidence: a thumb and a card are restyled
    // for different reasons.
    readonly property color surfaceSelected: tokens.dark ? "#343a45" : "#ffffff"
    // Behind a modal.
    readonly property color scrim: tokens.dark ? Qt.rgba(0, 0, 0, 0.55) : Qt.alpha(tokens._ink, 0.32)
    // Small labels laid straight on the map (the basemap attribution).
    readonly property real mapOverlayOpacity: 0.8

    // ---- lines (translucent: they darken or lighten what is under them) ---

    readonly property color outline: tokens.dark ? Qt.rgba(1, 1, 1, 0.08) : Qt.alpha(tokens._ink, 0.08)
    readonly property color outlineStrong: tokens.dark ? Qt.rgba(1, 1, 1, 0.14) : Qt.alpha(tokens._ink, 0.14)
    readonly property color divider: tokens.dark ? Qt.rgba(1, 1, 1, 0.06) : Qt.alpha(tokens._ink, 0.07)
    // The boundary of a control that has no fill of its own: an unchecked
    // check box, an off switch, an unselected chip. Opaque, and 3:1 against
    // surfaceSolid and surfaceSunken (decision 97): outlineStrong over the
    // surface, its OKLab lightness moved until it passes.
    readonly property color outlineControl: tokens.dark ? "#6e7177" : "#8c8d90"
    // The width of every outline above.
    readonly property int outlineWidth: tokens.highContrast ? 2 : 1

    // ---- text --------------------------------------------------------------

    readonly property color textPrimary: tokens.dark ? "#e8ebf0" : "#0f172a"
    readonly property color textSecondary: tokens.dark ? "#9ba4b3" : "#5b6475"
    // Non-essential text only: it meets 3:1, not 4.5:1.
    readonly property color textTertiary: tokens.dark ? "#7a8494" : "#808898"
    readonly property color textOnAccent: "#ffffff"
    // Text and icons in the accent color: a secondary button's label on
    // accentSoft, a checked icon button's icon. Not `accent`, on which
    // white text must pass, so it cannot lighten in the dark theme.
    readonly property color textAccent: tokens.dark ? "#4c9aff" : "#1567e3"

    // ---- accent and state --------------------------------------------------

    readonly property color accent: tokens.dark ? "#2676d8" : "#1f6feb"
    readonly property color accentSoft: tokens.dark ? Qt.rgba(0.30, 0.60, 1.0, 0.16) : Qt.rgba(0.12, 0.44, 0.92, 0.10)
    readonly property color focusRing: tokens.dark ? "#4c9aff" : "#1668e3"
    readonly property color positive: tokens.dark ? "#3fb68b" : "#12805c"
    readonly property color positiveSoft: tokens.dark ? Qt.rgba(0.25, 0.71, 0.55, 0.14) : "#e5f5ee"
    readonly property color warning: tokens.dark ? "#e0a33a" : "#b26b00"
    readonly property color warningSoft: tokens.dark ? Qt.rgba(0.88, 0.64, 0.23, 0.14) : "#fff4e0"
    readonly property color danger: tokens.dark ? "#f0716b" : "#c4322b"
    readonly property color dangerSoft: tokens.dark ? Qt.rgba(0.94, 0.44, 0.42, 0.14) : "#fdecea"

    // ---- providers (marker fills; 3:1 against the theme's basemap) ---------

    readonly property color coops: tokens.dark ? "#338ced" : "#0d6dcf"
    readonly property color usgs: tokens.dark ? "#00a888" : "#007d5d"
    readonly property color ndbc: tokens.dark ? "#e76624" : "#c24400"

    // ---- series (Phase 5) --------------------------------------------------

    readonly property color observed: tokens.coops
    readonly property color predicted: tokens.dark ? "#7d8797" : "#98a1b0"
    // Not ndbc: a residual series and a provider's markers are recolored
    // for different reasons.
    readonly property color residual: tokens.dark ? "#ff8f4a" : "#b5480f"
    // view::SeriesColor indexes this list (SeriesListModel's and
    // StatListModel's `swatch`): observed, predicted, residual, then the
    // other series' colors, which view::series_color takes in turn.
    readonly property list<color> seriesColors: tokens.dark ? [tokens.observed, tokens.predicted, tokens.residual, "#9887ef", "#4fd1d9", "#d28e05", "#4cc27c"] : [tokens.observed, tokens.predicted, tokens.residual, "#6a4ce2", "#0f7f87", "#d99400", "#1d7a45"]
    // view::CompareSlot indexes this list: the stations A to F of a
    // comparison. projectPalette's first six.
    readonly property list<color> compareSlots: tokens.projectPalette.slice(0, 6)
    readonly property color gridLine: tokens.dark ? "#30353f" : "#dde1e7"
    readonly property color axisLine: tokens.dark ? "#3d434e" : "#c9ced6"

    // ---- projects (decision 56): view::PaletteSlot indexes this list -------
    // A project station is a ring with no halo: each color has 3:1 on its
    // theme's basemap, land and water (test_tokens).

    readonly property list<color> projectPalette: tokens.dark ? ["#e86a9e", "#d28e05", "#9887ef", "#4fd1d9", "#ff8f4a", "#4cc27c", "#b0b8c4", "#6aa9ff"] : ["#c82a70", "#926300", "#6a4ce2", "#0e7980", "#af5110", "#1d7a45", "#4b5361", "#1257c4"]

    // ---- high-water marks (Phase 6): one per class of core::ErrorClasses,
    // lowest first, blue through gray to red (decision 54) -------------------

    readonly property list<color> hwmClasses: tokens.dark ? ["#4f8fe8", "#74a9ed", "#8fb6e4", "#8c9db4", "#a99795", "#e3a083", "#ec8968", "#e2654a"] : ["#1f5fbf", "#578ed7", "#85afe1", "#9aabc2", "#bba8a4", "#e6a283", "#e07b59", "#c8452c"]

    // ---- map ---------------------------------------------------------------

    readonly property color markerStroke: tokens.surfaceSolid
    readonly property color selectionRing: tokens.focusRing
    // Neutral, so that it never reads as a selection.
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
    readonly property int focusRingWidth: tokens.highContrast ? 3 : 2
    readonly property int iconSize: 20

    // ---- controls ----------------------------------------------------------

    readonly property int chipHeight: 28
    readonly property int checkBoxSize: 18
    readonly property int checkMarkSize: 14
    readonly property int switchTrackWidth: 36
    readonly property int switchTrackHeight: 20
    readonly property int switchKnobSize: 16
    // In both themes: the knob sits on `accent` when on.
    readonly property color switchKnob: "#ffffff"
    readonly property int railTabWidth: 48
    readonly property int railTabHeight: 52
    // A count on a rail tab's icon, and the ring of the surface around it.
    readonly property int badgeSize: 16
    readonly property int badgeRing: 2
    // A button's feedback: its foreground color over its fill, at these
    // opacities while hovered and while pressed.
    readonly property real hoverOpacity: 0.08
    readonly property real pressedOpacity: 0.16
    // A disabled control, whole. WCAG asks no contrast of it.
    readonly property real disabledOpacity: 0.4
    // A toast's least height; its ends are half circles of it.
    readonly property int toastHeight: 48
    // A toast's title and body each wrap or elide past this width.
    readonly property int toastTextMaxWidth: 360
    // The narrowest a capped toast's body gets before its title elides.
    readonly property int toastBodyMinWidth: 160

    // ---- shell layout (docs/gui-design.md §6.6) ----------------------------

    // The smallest window (decision 100). A toast never sets it: the toast
    // area caps each toast and its body wraps.
    readonly property int windowMinimumWidth: 960
    readonly property int windowMinimumHeight: 600
    // The left panel beside the rail, and the Details panel.
    readonly property int sidePanelWidth: 320
    readonly property int detailsPanelWidth: 520
    // Kept free under the Details panel for the map controls, scale bar
    // and attribution at the bottom right (§5.6).
    readonly property int detailsBottomClearance: 240
    // The Details panel: the provider's badge, a stat tile's least height,
    // the loading bar and the chart (its placeholder until Phase 5).
    readonly property int detailsBadgeSize: 40
    readonly property int statTileHeight: 76
    readonly property int progressBarHeight: 6
    // A scroll indicator's thumb.
    readonly property int scrollIndicatorWidth: 4
    // A ProgressBar's width when nothing lays it out.
    readonly property int progressBarWidth: 160
    readonly property int chartHeight: 160
    // A chart's lines (LineLayer.qml): the observed series, then the others,
    // the predicted one dashed (dash and gap in line widths).
    readonly property real chartLineWidth: tokens.highContrast ? 3 : 2
    readonly property real chartSecondaryLineWidth: tokens.highContrast ? 2.5 : 1.5
    readonly property list<real> predictedDash: [4, 3]
    // The dot of a sample with a gap on both sides.
    readonly property int chartPointSize: tokens.highContrast ? 5 : 4
    // The map controls' column at the right edge (MapControls.qml): an
    // icon button on a card padded by space1. The toasts stay clear of it.
    readonly property int mapControlsWidth: tokens.controlHeight + 2 * tokens.space1
    // The scale bar left of the controls (ScaleBar.qml): a 144 px room for
    // the bar, padded by space1. The toasts stay clear of it too.
    readonly property int mapScaleWidth: 144 + 2 * tokens.space1
    // The station search field at its widest.
    readonly property int searchFieldMaxWidth: 440
    // The first-run card.
    readonly property int firstRunCardWidth: 560
    // A provider's color dot in the Data tab.
    readonly property int providerDotSize: 12
    // The Data tab's network tree (decision 113): the indent of each level.
    readonly property int treeIndent: 16

    // ---- elevation (MultiEffect shadows) -----------------------------------

    readonly property Elevation elevationCard: Elevation {
        blur: 0.9
        verticalOffset: 6
        color: tokens.dark ? Qt.rgba(0, 0, 0, 0.55) : Qt.alpha(tokens._ink, 0.22)
    }
    // Menus and dialogs: twice a card's offset, in the card's shadow color;
    // MultiEffect's blur stops at 1.
    readonly property Elevation elevationMenu: Elevation {
        blur: 1.0
        verticalOffset: 12
        color: tokens.elevationCard.color
    }
    // MultiEffect.blurMax of every shadow: the blur at `blur` 1, in pixels.
    readonly property int shadowBlurMax: 48

    // ---- stacking -------------------------------------------------------------
    // The popups' overlay stacks them by z from 0, one more for each popup
    // opened: an item of the overlay at this z is above any number of them
    // (the window's drop target, AddDataDropArea).
    readonly property int zAboveEveryPopup: 1000000

    // ---- motion (Qt 6.11 has no reduced-motion hint: keep it short) --------

    readonly property int durationShort: 120
    readonly property int durationMedium: 200
    readonly property int durationLong: 300
    // One crossing of an indeterminate ProgressBar's runner.
    readonly property int progressRunDuration: 1200
    readonly property int easing: Easing.OutCubic
    // Hovering this long shows a tooltip.
    readonly property int toolTipDelay: 600

    // A series' color: view::SeriesColor's index into seriesColors.
    function seriesColor(index: int): color {
        return tokens.seriesColors[index] ?? tokens.observed;
    }

    // ---- sources (decision 105) --------------------------------------------
    // A source is named by its token: a catalog provider's
    // (core::to_token) or a project layer's, projectSource (app's
    // project_source_token; test_tokens pins the two together).

    readonly property string projectSource: "project"
    // The color of a source, or of a palette slot, with no row: the one
    // fallback.
    readonly property color sourceFallback: tokens.textTertiary
    // Each source's markers and badges: its color (a project layer's is its
    // palette slot's, so none here) and its glyph. test_tokens checks a row
    // for every core::DataSource token the app shows and projectSource.
    readonly property var sourceStyles: ({
            noaa_coops: {
                color: tokens.coops,
                glyph: Icons.waves
            },
            usgs: {
                color: tokens.usgs,
                glyph: Icons.water_drop
            },
            ndbc: {
                color: tokens.ndbc,
                glyph: Icons.sailing
            },
            [tokens.projectSource]: {
                color: tokens.sourceFallback,
                glyph: Icons.upload_file
            }
        })

    // The style of `source` ({color, glyph}), a project layer's in palette
    // slot `slot`. No source ("", nothing selected) has the fallback; a
    // token or a slot with no row has it too, with a warning.
    function sourceStyle(source: string, slot: int): var {
        if (source === "")
            return {
                color: tokens.sourceFallback,
                glyph: ""
            };
        const row = tokens.sourceStyles[source];
        if (row === undefined) {
            console.warn("Tokens: no style for the source", source);
            return {
                color: tokens.sourceFallback,
                glyph: ""
            };
        }
        if (source !== tokens.projectSource)
            return row;
        const slotColor = tokens.projectPalette[slot];
        if (slotColor === undefined)
            console.warn("Tokens: no palette slot", slot);
        return {
            color: slotColor ?? tokens.sourceFallback,
            glyph: row.glyph
        };
    }
    function sourceColor(source: string, slot: int): color {
        return tokens.sourceStyle(source, slot).color;
    }
}
