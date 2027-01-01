// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// The colors a chart is drawn with, for one theme (docs/chart-design.md
// §7.5). Tokens takes its own colors of these names from the theme shown;
// Tokens.palette gives the ones of any theme, for a chart drawn for paper
// while the window is dark. Each line color has 3:1 against `surface`
// (test_tokens).
QtObject {
    id: palette

    required property bool dark
    required property bool highContrast

    // What the chart lies on: the card.
    readonly property color surface: palette.dark ? "#1b1e24" : "#ffffff"
    readonly property color textPrimary: palette.dark ? "#e8ebf0" : "#0f172a"
    readonly property color textSecondary: palette.dark ? "#9ba4b3" : "#5b6475"
    readonly property color textTertiary: palette.dark ? "#7a8494" : "#808898"
    // The accent as a text or a line, and what lies under it.
    readonly property color textAccent: palette.dark ? "#4c9aff" : "#1567e3"
    readonly property color accentSoft: palette.dark ? Qt.rgba(0.30, 0.60, 1.0, 0.16) : Qt.rgba(0.12, 0.44, 0.92, 0.10)

    // Opaque, since a gridline crosses others.
    readonly property color gridLine: palette.highContrast ? palette.axisLine : palette.dark ? "#30353f" : "#dde1e7"
    readonly property color axisLine: palette.dark ? "#3d434e" : "#c9ced6"

    readonly property color observed: palette.dark ? "#338ced" : "#0d6dcf"
    readonly property color predicted: palette.dark ? "#7d8797" : "#8c95a4"
    readonly property color residual: palette.dark ? "#ff8f4a" : "#b5480f"
    // view::SeriesColor indexes this list: observed, predicted, residual, then
    // the other series' colors, which view::series_color takes in turn.
    readonly property list<color> seriesColors: palette.dark ? [palette.observed, palette.predicted, palette.residual, "#9887ef", "#4fd1d9", "#d28e05", "#4cc27c"] : [palette.observed, palette.predicted, palette.residual, "#6a4ce2", "#0f7f87", "#cb8600", "#1d7a45"]
    // view::CompareSlot indexes this list: the stations A to F of a comparison.
    readonly property list<color> compareSlots: palette.dark ? ["#e86a9e", "#d28e05", "#9887ef", "#4fd1d9", "#ff8f4a", "#4cc27c"] : ["#c82a70", "#926300", "#6a4ce2", "#0e7980", "#af5110", "#1d7a45"]
    // A slot's letter on its color.
    readonly property color compareSlotText: palette.surface
}
