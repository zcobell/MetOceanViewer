// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQml
import MetOceanViewer.Design

// The card shows a station (CardShown): Details' chart, titled by the station
// and what is measured there.
CardShown {
    id: shown

    required property Details details

    readonly property string station: qsTr("%1 %2").arg(shown.details.sourceName).arg(shown.details.stationId)

    title: qsTr("%1 · %2").arg(shown.details.stationName).arg(shown.details.seriesTitle)
    subtitle: shown.details.unitLine === "" ? shown.station : qsTr("%1 · %2").arg(shown.station).arg(shown.details.unitLine)
    glyph: Tokens.sourceStyle(shown.details.sourceToken, shown.details.sourceColor).glyph
    chartName: qsTr("%1 chart, %2").arg(shown.details.seriesTitle).arg(shown.details.stationName)
    chart: shown.details.chart
    hasChart: shown.details.hasChart
    refreshNote: shown.details.refreshNote

    function refresh() {
        shown.details.refresh();
    }
}
