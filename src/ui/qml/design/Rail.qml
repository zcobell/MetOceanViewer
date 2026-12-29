// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// The tabs that switch a page, stacked at its left, as Settings' sections are
// (docs/gui-design.md §6.4): a page tab list of RailTabs, exactly one of them
// current, the first unless currentIndex says otherwise. It draws no surface of
// its own.
//
//     Rail {
//         id: rail
//         Accessible.name: qsTr("Settings sections")
//         RailTab { glyph: Icons.dark_mode; text: qsTr("Appearance") }
//         RailTab { glyph: Icons.map; text: qsTr("Map") }
//     }
//     StackLayout { currentIndex: rail.currentIndex; ... }
//
// The rail is one tab stop; the arrow keys choose the previous or next tab
// (ChoiceBar).
ChoiceBar {
    id: control

    implicitWidth: control.contentItem.implicitWidth + control.leftPadding + control.rightPadding
    implicitHeight: control.contentItem.implicitHeight + control.topPadding + control.bottomPadding
    padding: 0
    spacing: Tokens.space1

    // A column, where T.TabBar lays out a row: each RailTab sets its own
    // width, and the bar gives every tab the tallest one's height.
    contentItem: Column {
        spacing: control.spacing

        Repeater {
            model: control.contentModel
        }
    }
}
