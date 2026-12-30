// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQml

// What the card shows, as its chart and the words about it (docs/gui-design.md
// §6.6): the Shell picks one, a StationShown or a CompareShown, and whoever
// shows the chart elsewhere, as the ExpandedChart does, or names it to a screen
// reader takes the words from there. Something new to show in the card is
// another of these.
QtObject {
    required property string title
    // A line under the title; empty for none.
    required property string subtitle
    // An Icons codepoint.
    required property string glyph
    // The chart's name for screen readers.
    required property string chartName
    required property Chart chart
    // The chart has something to show. Not while data are fetched, for one.
    required property bool hasChart
    // Why refresh() does nothing now; empty when it does.
    required property string refreshNote

    // Fetches what is shown again.
    function refresh() {
    }
}
