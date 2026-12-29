// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The selected high-water mark in the Details card's header
// (docs/phase6-design.md §4.1): a badge in the color of its class, which mark of
// which file it is, and its position.
CardHeading {
    id: heading

    required property MarkCard mark

    badgeColor: heading.mark.markClass.dry ? Tokens.hwmDry : Tokens.hwmClasses[heading.mark.markClass.ramp]
    badgeGlyph: Icons.water_drop
    overline: qsTr("High-water mark")
    title: heading.mark.title

    NumberLabel {
        Layout.fillWidth: true
        text: heading.mark.position
        color: Tokens.textSecondary
        font.pixelSize: Tokens.labelSize
    }
}
