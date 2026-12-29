// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// The colors of what the app draws on the map, for one theme
// (docs/gui-design.md §6.1). Tokens takes its own colors of these names from
// the theme shown; Tokens.mapPalette gives those of either theme, since over
// satellite imagery the marks are the light theme's in both
// (docs/gui-design.md §5.2). Each color has 3:1 on its theme's basemap, land
// and water (test_tokens).
QtObject {
    id: palette

    // The same theme's chart colors, some of which the map shares.
    required property ChartPalette chart
    readonly property bool dark: palette.chart.dark

    // The catalog providers' marker fills, by their token (core::to_token).
    readonly property var sources: ({
            // The observed series' blue: the two change together.
            noaa_coops: palette.chart.observed,
            usgs: palette.dark ? "#00a888" : "#007d5d",
            ndbc: palette.dark ? "#e76624" : "#c24400"
        })
    // The color of a source, or of a palette slot, with no row.
    readonly property color sourceFallback: palette.chart.textTertiary

    // view::PaletteSlot indexes this list (decision 56). A project station
    // is a ring with no halo. The first ones are the compare slots'.
    readonly property list<color> projectPalette: [...palette.chart.compareSlots, ...(palette.dark ? ["#b0b8c4", "#6aa9ff"] : ["#4b5361", "#1257c4"])]

    // What each of them is called, in the same order.
    readonly property list<string> projectColorNames: [qsTr("Pink"), qsTr("Ochre"), qsTr("Violet"), qsTr("Teal"), qsTr("Orange"), qsTr("Green"), qsTr("Gray"), qsTr("Blue")]

    // The color of a project layer: `layer` is the app's layerColor, a slot of
    // the palette or the user's own color. No color (a layer that is gone) has
    // the fallback; a slot with no row has it too, with a warning.
    function layerColor(layer: var): color {
        if (layer.own !== "")
            return layer.own;
        if (layer.slot < 0)
            return palette.sourceFallback;
        const slotColor = palette.projectPalette[layer.slot];
        if (slotColor === undefined)
            console.warn("MapPalette: no palette slot", layer.slot);
        return slotColor ?? palette.sourceFallback;
    }

    // High-water marks (decision 54): one per class of core::ErrorClasses,
    // lowest first, blue through gray to red. The two ends are dark or strong
    // enough to be told from the networks' colors by anyone (test_tokens).
    readonly property list<color> hwmClasses: palette.dark ? ["#3c60d3", "#74a9ed", "#8fb6e4", "#8c9db4", "#a99795", "#e3a083", "#ec8968", "#d02246"] : ["#1c3f94", "#578ed7", "#85afe1", "#9aabc2", "#bba8a4", "#e6a283", "#e07b59", "#96001e"]
    // Round each disc, outside its outline: the light classes have no 3:1 on
    // the light basemap, and this has.
    readonly property color hwmEdge: palette.dark ? palette.markerStroke : "#666e7b"
    // The ring of a mark where the model is dry. Neutral: it has no error.
    readonly property color hwmDry: palette.hoverRing

    // A marker's outline, and the halo under a compared station's ring; over
    // imagery, under every ring.
    readonly property color markerStroke: palette.chart.surface
    readonly property color selectionRing: palette.dark ? "#4c9aff" : "#1668e3"
    // Neutral, so that it never reads as a selection.
    readonly property color hoverRing: palette.dark ? "#b3b9c3" : "#4b5361"
}
