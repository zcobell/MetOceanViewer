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
// Each key sequence is handled in one place (decision 102):
// - Without a native menu bar, by a Shortcut of the command's own, active
//   while the command is enabled. Not Action.shortcut, which an Action
//   also registers through each item that shows it (the menu rows).
// - On macOS (`keysInMenuBar`), by the native menu bar's item, which shows
//   the key equivalent as Mac apps do: the keys become Action.shortcut and
//   the Shortcut is off. Unverified until a run on a Mac.
// Either way the keys are window shortcuts, inert while a modal popup (a
// dialog, an open menu) holds the focus: the popup handles the keys.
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
    // The native menu bar handles the keys (macOS; Main.qml sets it).
    property bool keysInMenuBar: false

    shortcut: command.keysInMenuBar ? command.keys : ""

    // Its parent chain reaches the Shell's window, which a window shortcut
    // needs to match.
    readonly property Shortcut keyShortcut: Shortcut {
        sequence: command.keys
        enabled: command.enabled && command.keys !== "" && !command.keysInMenuBar
        onActivated: command.trigger()
    }
}
