// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// One command of the shell (docs/gui-design.md §6.6): an Action, with the
// icon its menu row shows and its keyboard shortcut. The brand menu's rows
// and the macOS menu bar's items take it as their `action`, so a command
// has one text, one enabled state and one `triggered` wherever it appears;
// ShellActions lists them, the Shell says what each does.
//
//     Command { text: qsTr("Settings"); glyph: Icons.settings; keys: "Ctrl+," }
//
// The keys are a Shortcut of the command's own, active while the command
// is enabled: one registration of each key sequence, however many items
// show the command. Not Action.shortcut, which an Action also registers
// through the items that use it (the menu rows).
T.Action {
    id: command

    // An Icons codepoint for the command's menu row; none when empty.
    property string glyph: ""
    // The key sequence, as Shortcut takes it ("Ctrl+,"; Ctrl is Command on
    // macOS); none when empty.
    property string keys: ""
    // The sequence as the platform writes it ("Ctrl+," or "⌘,"), for menu
    // rows and key caps; empty when the command has no keys.
    readonly property string keysText: command.keyShortcut.nativeText

    // Its parent chain reaches the Shell's window, which a window shortcut
    // needs to match.
    readonly property Shortcut keyShortcut: Shortcut {
        sequence: command.keys
        enabled: command.enabled && command.keys !== ""
        onActivated: command.trigger()
    }
}
