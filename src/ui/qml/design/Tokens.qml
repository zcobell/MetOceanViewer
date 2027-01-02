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
// `frosted`, which turns `surface` translucent for the frosted cards (§6.5).
// Nothing binds `frosted`, so the cards are solid. Each QML engine has its own
// instance, so a test that sets them leaks nothing into the next one.
//
// The values are the approved mockup's (style A, revision A2), except
// where its colors failed the contrast test (tests/ui/test_tokens.cpp,
// the WCAG ratios of §6.1 in both themes): docs/gui-design.md §6.1 lists
// each change. Change a color, run that test.
//
// A token written as another (`focusRing: tokens._shownMap.selectionRing`) is an alias: the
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
    // Things may move (docs/gui-design.md §6.7). Off, every duration below is 0.
    property bool motion: false

    // ---- the chart's colors ------------------------------------------------
    // The one source of the colors a chart is drawn with, some of which the
    // rest of the window shares (the card, the texts).

    // Those of a theme, whichever is shown: an image of the chart is painted
    // with the light ones (docs/chart-design.md §7.5).
    function palette(dark: bool, highContrast: bool): ChartPalette {
        return tokens._palettes[(dark ? 1 : 0) + (highContrast ? 2 : 0)];
    }
    readonly property list<ChartPalette> _palettes: [
        ChartPalette {
            dark: false
            highContrast: false
        },
        ChartPalette {
            dark: true
            highContrast: false
        },
        ChartPalette {
            dark: false
            highContrast: true
        },
        ChartPalette {
            dark: true
            highContrast: true
        }
    ]
    readonly property ChartPalette _shown: tokens.palette(tokens.dark, tokens.highContrast)

    // ---- the map's colors --------------------------------------------------

    // Those of a theme, whichever is shown: over satellite imagery the marks
    // are the light theme's (docs/gui-design.md §5.2).
    function mapPalette(dark: bool): MapPalette {
        return tokens._mapPalettes[dark ? 1 : 0];
    }
    readonly property list<MapPalette> _mapPalettes: [
        MapPalette {
            chart: tokens.palette(false, false)
        },
        MapPalette {
            chart: tokens.palette(true, false)
        }
    ]
    readonly property MapPalette _shownMap: tokens.mapPalette(tokens.dark)

    // ---- surfaces ----------------------------------------------------------

    // A card's fill: surfaceSolid, or surfaceSolid at frostOpacity over the
    // blurred map when frosted.
    readonly property color surface: tokens.frosted ? Qt.alpha(tokens.surfaceSolid, tokens.frostOpacity) : tokens.surfaceSolid
    readonly property real frostOpacity: tokens.dark ? 0.80 : 0.78
    readonly property color surfaceSolid: tokens._shown.surface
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
    // The same over satellite imagery, whose ground may be of any brightness:
    // textSecondary keeps 4.5:1 on it (test_tokens).
    readonly property real imageryOverlayOpacity: 0.9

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

    readonly property color textPrimary: tokens._shown.textPrimary
    readonly property color textSecondary: tokens._shown.textSecondary
    // Non-essential text only: it meets 3:1, not 4.5:1.
    readonly property color textTertiary: tokens._shown.textTertiary
    readonly property color textOnAccent: "#ffffff"
    // Text and icons in the accent color: a secondary button's label on
    // accentSoft, a checked icon button's icon. Not `accent`, on which
    // white text must pass, so it cannot lighten in the dark theme.
    readonly property color textAccent: tokens._shown.textAccent

    // ---- accent and state --------------------------------------------------

    readonly property color accent: tokens.dark ? "#2676d8" : "#1f6feb"
    readonly property color accentSoft: tokens._shown.accentSoft
    readonly property color focusRing: tokens._shownMap.selectionRing
    readonly property color positive: tokens.dark ? "#3fb68b" : "#12805c"
    readonly property color warning: tokens.dark ? "#e0a33a" : "#b26b00"
    readonly property color warningSoft: tokens.dark ? Qt.rgba(0.88, 0.64, 0.23, 0.14) : "#fff4e0"
    readonly property color danger: tokens.dark ? "#f0716b" : "#c4322b"
    readonly property color dangerSoft: tokens.dark ? Qt.rgba(0.94, 0.44, 0.42, 0.14) : "#fdecea"

    // ---- providers (marker fills; 3:1 against the theme's basemap) ---------

    readonly property color coops: tokens._shownMap.sources.noaa_coops
    readonly property color usgs: tokens._shownMap.sources.usgs
    readonly property color ndbc: tokens._shownMap.sources.ndbc

    // ---- series (ChartPalette) ---------------------------------------------

    readonly property color observed: tokens._shown.observed
    readonly property color predicted: tokens._shown.predicted
    // Not ndbc: a residual series and a provider's markers are recolored
    // for different reasons.
    readonly property color residual: tokens._shown.residual
    readonly property list<color> seriesColors: tokens._shown.seriesColors
    readonly property list<color> compareSlots: tokens._shown.compareSlots
    readonly property color compareSlotText: tokens._shown.compareSlotText
    readonly property color gridLine: tokens._shown.gridLine
    readonly property color axisLine: tokens._shown.axisLine

    // ---- projects (decision 56): view::PaletteSlot indexes this list -------

    // The check mark on a disc of projectPalette (SwatchMenu).
    readonly property color swatchCheck: tokens._shown.compareSlotText
    readonly property list<color> projectPalette: tokens._shownMap.projectPalette
    readonly property list<string> projectColorNames: tokens._shownMap.projectColorNames

    // ---- high-water marks: one per class of core::ErrorClasses,
    // lowest first, blue through gray to red ----------------------------------

    readonly property list<color> hwmClasses: tokens._shownMap.hwmClasses
    readonly property color hwmDry: tokens._shownMap.hwmDry
    readonly property color hwmEdge: tokens._shownMap.hwmEdge
    // The color a class of marks (hwmClass) is told by.
    function hwmColor(hwmClass: var): color {
        return hwmClass.dry ? tokens.hwmDry : tokens.hwmClasses[hwmClass.ramp];
    }

    // ---- map (MapPalette) --------------------------------------------------

    readonly property color markerStroke: tokens._shownMap.markerStroke
    readonly property color selectionRing: tokens._shownMap.selectionRing
    readonly property color hoverRing: tokens._shownMap.hoverRing

    // ---- type (Inter; the application font is Inter at bodySize) ----------

    // Upper case and tracked (overlineTracking, in pixels).
    readonly property int overlineSize: 10
    readonly property real overlineTracking: 0.8
    readonly property int captionSize: 11
    readonly property int labelSize: 12
    // ui::body_font_pixel_size, the application font's size (a test pins
    // the two equal).
    readonly property int bodySize: 13
    // What the pane of a dialog is about.
    readonly property int paneTitleSize: 15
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
    // A count at a button's icon, and the ring of the surface around it.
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
    // The closed drawer's button, an icon over its caption; open, the gap
    // between its icon and its title (DataButton.qml).
    readonly property int dataButtonWidth: 48
    readonly property int dataButtonHeight: 52
    readonly property int dataTitleGap: 10
    // The open drawer, and the Details panel.
    readonly property int sidePanelWidth: 328
    readonly property int detailsPanelWidth: 520
    // The Details panel: the provider's badge, a stat tile's least height and
    // the loading bar.
    readonly property int detailsBadgeSize: 40
    readonly property int statTileHeight: 76
    // The comparison's table in Details: its columns n, Bias, RMSE, R², Peak.
    readonly property list<int> comparisonColumns: [44, 66, 62, 42, 112]
    // The table of all stations of a run: a row, the source's icon, the gauge's
    // name at least, and the columns after it: the ID, which goes where there is
    // no room, then distance, n, bias, RMSE, R² and peak. And a field for a time.
    readonly property int stationsRowHeight: 38
    readonly property int stationsIconWidth: 44
    readonly property int stationsNameMinWidth: 150
    readonly property list<int> stationsColumns: [96, 88, 76, 92, 92, 76, 196]
    readonly property int timeFieldWidth: 184
    // "All measures": the table and its column of names at least; the room that
    // the runs' columns share, and one of them at least and at most.
    readonly property int measuresMinWidth: 700
    readonly property int measuresNameWidth: 260
    readonly property int measuresRunsWidth: 440
    readonly property int measuresRunMinWidth: 96
    readonly property int measuresRunMaxWidth: 144
    // The list of runs or tiles beside the expanded chart, before it scrolls.
    readonly property int statisticsMaxHeight: 240
    readonly property int progressBarHeight: 6
    // A scroll indicator's thumb.
    readonly property int scrollIndicatorWidth: 4
    // A ProgressBar's width when nothing lays it out.
    readonly property int progressBarWidth: 160
    // The row of the map's controls (MapControls.qml): icon buttons on a card
    // padded by space1.
    readonly property int mapControlsHeight: tokens.controlHeight + 2 * tokens.space1
    // The scale bar beside the attribution (ScaleBar.qml): a 144 px room for
    // the bar, padded by space1.
    readonly property int mapScaleWidth: 144 + 2 * tokens.space1
    // How far a station's marks reach at most: a compared one's letter, 14.8 px
    // up and to the right of a gauge at its largest (view::compare_letter_offset)
    // and 9 px in radius. A selected member's ring ends at 21.
    readonly property int mapMarkRadius: 24
    // The stations here (decision 161): a disc with a source's color and glyph,
    // the count on the selected station's label, and the list and its rows.
    readonly property int stationDiscSize: 26
    readonly property int moreCountHeight: 18
    readonly property int stationListWidth: 360
    readonly property int stationListRows: 8
    readonly property int stationRowHeight: 46
    // The least width of the free map beside Details for which the open side
    // panel counts (docs/chart-design.md §7.1).
    readonly property int freeMapMinWidth: 120
    // The same of the toasts' room beside the open side panel: a toast's two
    // actions, Details and Close fit in it.
    readonly property int toastRoomMinWidth: 330
    // What a toast leaves free on both sides while the side panel and Details
    // are closed: at the left, the map's style menu fits in it.
    readonly property int toastSideRoom: 230
    // The station search field at its widest.
    readonly property int searchFieldMaxWidth: 440
    // The first-run card.
    readonly property int firstRunCardWidth: 560
    // The fields of a dialog that is a form.
    readonly property int formWidth: 432
    // The Add data dialog: its body, the list of files at its left, a row of it.
    readonly property int addDataWidth: 900
    readonly property int addDataHeight: 484
    readonly property int fileListWidth: 312
    readonly property int fileRowHeight: 52
    // A provider's color dot in the Data panel.
    readonly property int providerDotSize: 12
    // The largest class of high-water marks in a legend, and a legend's row.
    readonly property int hwmSwatchSize: 16
    readonly property int legendRowHeight: 24
    // The Data panel's network tree (decision 113): the indent of each level.
    readonly property int treeIndent: 16
    // The Data panel's drop zone: the hint, and the line it is under projects.
    readonly property int dropZoneHeight: 84
    readonly property int dropLineHeight: 36

    // ---- the chart (docs/chart-design.md §7.1, §7.5) -----------------------

    // Of the plots in the Details panel: the first pane's, then each further
    // pane's under a title row. The time axis is under the last.
    readonly property int chartHeight: 140
    readonly property int chartPaneHeight: 96
    // The least of the first pane's, where a table over the chart leaves it no
    // more.
    readonly property int chartLowHeight: 64
    readonly property int chartPaneTitleHeight: 34
    readonly property int chartAxisHeight: 22
    // The least distance between two value labels, and between the labels left
    // of the plots and the plots.
    readonly property int chartValueSpacing: 24
    readonly property int chartLabelGap: tokens.space2
    // The names of a zone whose clocks change in the window: the widest two,
    // "UTC+10:30/+11:00", fit. A name alone has the room it needs.
    readonly property int chartZoneMaxWidth: 104
    readonly property int chartRuleWidth: 1 // a gridline, the axis line, a tick
    readonly property int chartTickLength: 4
    // The observed series' line, then the others'.
    readonly property real chartLineWidth: tokens.highContrast ? 3 : 2
    readonly property real chartSecondaryLineWidth: tokens.highContrast ? 2.5 : 1.5
    // The highlighted station's line in compare: wider than any other.
    readonly property real chartHighlightLineWidth: tokens.highContrast ? 5 : 3.5
    // Dash and gap in line widths (view::dash_of), by view::LinePattern: solid,
    // the predicted series' short dashes, then the long dashes and the dots that
    // a project layer can have.
    readonly property list<var> lineDashes: [[], [4, 3], [10, 3], [1, 2]]
    // The dot of a sample with a gap on both sides.
    readonly property int chartPointSize: tokens.highContrast ? 5 : 4
    readonly property int crosshairWidth: tokens.highContrast ? 2 : 1
    readonly property int crosshairDotSize: 9
    readonly property int nowLineWidth: tokens.highContrast ? 2 : 1
    // What stands at the top of the first plot, and the room it has there
    // free of lines: the zoom pill while zoomed, else the label "Now".
    readonly property int chartPillInset: 2 // from the plot's top; the readout card's too
    readonly property int chartPillHeight: 26
    readonly property int chartPillRoom: tokens.chartPillInset + tokens.chartPillHeight + 6
    readonly property int chartNowRoom: 16
    // A series' label in the readout card elides past this width.
    readonly property int readoutLabelMaxWidth: 160
    // The scatter plot of high-water marks: the largest discs, the ring round a
    // mark that stands out, the band's limits and their dashes, the least width of
    // the values in its card; a line of the statistics, and their column in the
    // Details card; the column of the classes in the expanded plot.
    readonly property real plotDiscRadius: 6.5
    readonly property int plotRingGap: 3
    readonly property int plotRingWidth: tokens.highContrast ? 3 : 2
    readonly property int plotBandLineWidth: 1
    readonly property list<real> plotBandDashes: [3, 3]
    readonly property int plotReadoutWidth: 112
    readonly property int statisticRowHeight: 26
    readonly property int statisticsWidth: 158
    readonly property int plotClassesMinWidth: 200
    // The expanded chart: the column of its series, the least height of a pane
    // that shares the chart's, the overview strip and the handles of its window.
    readonly property int legendWidth: 272
    readonly property int chartSharedPaneMinHeight: 120
    readonly property int overviewHeight: 64
    readonly property int brushHandleWidth: 8
    readonly property int brushHandleHeight: 26
    readonly property int brushHandleRadius: 3
    readonly property int brushBorderWidth: tokens.highContrast ? 3 : 2
    // Of the card's color, over what of the overview is not in the window.
    readonly property real overviewShadeOpacity: 0.62
    // The expanded chart's table: the column of times, a series', a row and
    // the head.
    readonly property int tableTimeWidth: 184
    readonly property int tableColumnWidth: 144
    readonly property int tableColumnMinWidth: 112
    readonly property int tableRowHeight: 28
    readonly property int tableHeadHeight: 48
    // A series' swatch beside its name: bars, `swatchGap` apart, how many and
    // how wide by view::LinePattern. The long dashes and the dots take more
    // room than the others, or they would look like them.
    readonly property list<int> swatchBars: [1, 2, 2, 6]
    readonly property list<int> swatchBarWidths: [12, 5, 10, 2]
    readonly property int swatchGap: 2
    readonly property int swatchHeight: 3
    // A line in the menu of the styles.
    readonly property int lineSampleWidth: 56
    // The disc under a station's letter in compare, the column right of the
    // plots that is kept for those at the lines' ends (both view's:
    // mov/view/letter_column.hpp), and the line from an end to its disc.
    readonly property int letterDiscSize: 15
    // The compared stations' list: a row's disc, and its buttons' width in two
    // columns.
    readonly property int memberDiscSize: 22
    readonly property int compactButtonWidth: 26
    readonly property int letterColumnWidth: 24
    readonly property int letterLeaderWidth: tokens.highContrast ? 2 : 1

    // ---- elevation (shadows) -----------------------------------------------

    readonly property Elevation elevationCard: Elevation {
        blur: 33
        verticalOffset: 6
        color: tokens.dark ? Qt.rgba(0, 0, 0, 0.55) : Qt.alpha(tokens._ink, 0.22)
    }
    // Menus and dialogs: twice a card's offset, in the card's shadow color.
    readonly property Elevation elevationMenu: Elevation {
        blur: 37
        verticalOffset: 12
        color: tokens.elevationCard.color
    }
    // How far any shadow reaches past its surface, at most: what a picture of
    // the surface takes in (Leaving).
    readonly property int shadowReach: 60

    // ---- stacking -------------------------------------------------------------
    // The popups' overlay stacks them by z from 0, one more for each popup
    // opened: an item of the overlay at this z is above any number of them
    // (the window's drop target, AddDataDropArea).
    readonly property int zAboveEveryPopup: 1000000

    // ---- motion (Qt 6.11 has no reduced-motion hint: keep it short) --------

    // How long something takes to change (docs/gui-design.md §6.7).
    readonly property int durationShort: tokens.motion ? 120 : 0
    readonly property int durationMedium: tokens.motion ? 200 : 0
    readonly property int durationLong: tokens.motion ? 300 : 0
    // New lines of a chart draw in from left to right: a pen that starts, runs
    // and comes to rest, not a thing that arrives.
    readonly property int durationDraw: tokens.motion ? 800 : 0
    readonly property int easingDraw: Easing.InOutQuad
    // A wheel's zoom, of the map and of the chart, closes on its target with
    // this time constant: about two thirds of the way gone after it, all of it
    // after three.
    readonly property int glideTimeConstant: 80
    // A hand that has not moved for this long is at rest: let go, it leaves the
    // map or the chart where it is, and Qt's speed, the last move's, counts no
    // more.
    readonly property int handRestTime: 60
    // One crossing of an indeterminate ProgressBar's runner.
    readonly property int progressRunDuration: 1200
    readonly property int easing: Easing.OutCubic
    // Hovering this long shows a tooltip.
    readonly property int toolTipDelay: 600
    readonly property int toolTipMaxWidth: 360

    // The color of a series, wherever it shows (line, chip, tile, readout,
    // legend): `series` is the app's chartColor, a value that says whose color
    // it is. A palette with no case has the fallback, with a warning;
    // test_tokens has a row for every kind the app knows.
    function seriesColor(series: var): color {
        switch (series.palette) {
        case "series":
            return tokens.seriesColors[series.index] ?? tokens.observed;
        case "compare":
            return tokens.compareSlots[series.index] ?? tokens.observed;
        case "layer":
            return tokens.layerColor({
                slot: series.index,
                own: series.own
            });
        }
        console.warn("Tokens: no palette of series colors", series.palette);
        return tokens.observed;
    }

    // ---- sources (decision 105) --------------------------------------------
    // A source is named by its token: a catalog provider's
    // (core::to_token) or a project layer's, projectSource (app's
    // project_source_token; test_tokens pins the two together).

    readonly property string projectSource: "project"
    // The color of a source, a palette slot or a layer with none: the one
    // fallback.
    readonly property color sourceFallback: tokens._shownMap.sourceFallback
    // Each source's markers and badges: its color (a project layer has
    // its own, layerColor, so none here) and its glyph. test_tokens checks a row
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

    // The color of a project layer (MapPalette.layerColor), in the theme shown.
    function layerColor(layer: var): color {
        return tokens._shownMap.layerColor(layer);
    }

    // The style of `source` ({color, glyph}), a project layer's in its color
    // `layer` (layerColor). No source ("", nothing selected) has the fallback;
    // a token with no row has it too, with a warning.
    function sourceStyle(source: string, layer: var): var {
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
        return {
            color: tokens.layerColor(layer),
            glyph: row.glyph
        };
    }
    function sourceColor(source: string, layer: var): color {
        return tokens.sourceStyle(source, layer).color;
    }
}
