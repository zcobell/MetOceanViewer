// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// A Material Symbols Rounded icon (docs/gui-design.md §6.3):
//
//     Icon { glyph: Icons.search }
//
// `glyph` is one of the Icons singleton's codepoints, so the lint rejects an
// icon the bundled subset lacks. The font's variable axes are set here:
// `filled` (FILL, the current rail tab), `weight` (wght, 100 to 700), `grade`
// (GRAD, -25 to 200) and the optical size (opsz), which follows the pixel size
// within the font's range, opticalSizeMin to opticalSizeMax. A filled icon
// shows its filled glyph's own codepoint (Icons.filledGlyphs), not the outline
// at FILL 1: Qt's shaper applies the axis to the outlines but not the GSUB
// substitution that swaps in the solid glyph. The color is a Tokens role, the
// secondary text color unless set. An icon is decoration: ignored by screen
// readers; the control around it carries the name.
Text {
    id: icon

    required property string glyph
    property bool filled: false
    property real weight: 400
    property real grade: 0
    property int size: Tokens.iconSize
    // The font's opsz axis.
    readonly property int opticalSizeMin: 20
    readonly property int opticalSizeMax: 48

    text: icon.filled ? (Icons.filledGlyphs[icon.glyph] ?? icon.glyph) : icon.glyph
    textFormat: Text.PlainText
    color: Tokens.textSecondary
    font.family: Icons.fontFamily
    font.pixelSize: icon.size
    font.variableAxes: ({
            "FILL": icon.filled ? 1 : 0,
            "wght": icon.weight,
            "GRAD": icon.grade,
            "opsz": Math.min(icon.opticalSizeMax, Math.max(icon.opticalSizeMin, icon.size))
        })
    horizontalAlignment: Text.AlignHCenter
    verticalAlignment: Text.AlignVCenter

    Accessible.ignored: true
}
