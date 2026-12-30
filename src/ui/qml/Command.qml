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
//   the key equivalent as Mac apps do (MacMenuBar.qml), and the Shortcut is
//   off. Unverified until a run on a Mac.
// The Shortcut is the window's, inert while a modal popup (a dialog, an open
// menu) holds the focus: the popup handles the keys. The menu bar's items are
// disabled then.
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
    // The native menu bar's item waits, while the command itself does not
    // (MacMenuBar.qml sets it while a dialog is open).
    property bool heldInMenuBar: false

    // What the native menu bar's item runs. It is the command's child, and not
    // the item's, because a window shortcut needs a parent chain that reaches
    // the window; so does the Shortcut below.
    readonly property T.Action menuBarAction: T.Action {
        text: command.text
        shortcut: command.keysInMenuBar ? command.keys : ""
        enabled: command.enabled && !command.heldInMenuBar
        onTriggered: command.trigger()
    }

    readonly property Shortcut keyShortcut: Shortcut {
        sequence: command.keys
        // Keys held down are one press.
        autoRepeat: false
        enabled: command.enabled && command.keys !== "" && !command.keysInMenuBar
        onActivated: command.trigger()
    }
}
