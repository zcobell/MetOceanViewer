// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer
import MetOceanViewer.Design

// The layer of a scatter plot in the Details card's header: its name, and how
// many marks it has.
CardHeading {
    id: heading

    required property HwmPlotPanel panel

    badgeColor: Tokens.textAccent
    badgeGlyph: Icons.scatter_plot
    overline: qsTr("High-water marks")
    title: heading.panel.title

    NumberLabel {
        objectName: "plotFacts"
        Layout.fillWidth: true
        text: heading.panel.facts
        color: Tokens.textSecondary
        font.pixelSize: Tokens.labelSize
    }
}
