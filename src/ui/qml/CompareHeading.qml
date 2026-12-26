// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The compared stations in the Details card's header (docs/chart-design.md
// §7.3): how many there are, what is compared, and their names.
CardHeading {
    id: heading

    required property ComparePanel panel

    badgeColor: Tokens.textAccent
    badgeGlyph: Icons.stacked_line_chart
    overline: qsTr("Compare · %1 of %2 stations").arg(heading.panel.count).arg(heading.panel.capacity)
    title: heading.panel.title

    // One line, as the rows under it have each in full.
    TextLabel {
        objectName: "compareNames"
        Layout.fillWidth: true
        visible: text !== ""
        text: heading.panel.memberNames
        color: Tokens.textSecondary
        font.pixelSize: Tokens.labelSize
        Accessible.ignored: true
    }
}
