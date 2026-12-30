// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQml
import MetOceanViewer.Design

// The card shows the compared stations (CardShown): their one chart.
CardShown {
    id: shown

    required property ComparePanel panel

    title: shown.panel.heading
    subtitle: shown.panel.unitLine
    glyph: Icons.stacked_line_chart
    chartName: qsTr("%1 chart, %2").arg(shown.panel.chartTitle).arg(shown.panel.memberNames)
    chart: shown.panel.chart
    hasChart: shown.panel.hasChart
    refreshNote: shown.panel.refreshNote

    function refresh() {
        shown.panel.refresh();
    }
}
