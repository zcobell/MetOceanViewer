// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The selected station in the Details card's header (docs/gui-design.md §4.7):
// its source's badge, the source and the station's type, its name, its id and
// its position.
CardHeading {
    id: heading

    required property Details details

    // The source's row of Tokens.sourceStyles.
    readonly property var style: Tokens.sourceStyle(heading.details.sourceToken, heading.details.sourceColor)

    badgeColor: heading.style.color
    badgeGlyph: heading.style.glyph
    overline: heading.details.stationType === "" ? heading.details.sourceName : qsTr("%1 · %2").arg(heading.details.sourceName).arg(heading.details.stationType)
    title: heading.details.stationName

    NumberLabel {
        Layout.fillWidth: true
        text: heading.details.position === "" ? heading.details.stationId : qsTr("%1  ·  %2").arg(heading.details.stationId).arg(heading.details.position)
        color: Tokens.textSecondary
        font.pixelSize: Tokens.labelSize
    }
}
