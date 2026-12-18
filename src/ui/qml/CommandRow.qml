// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// A menu row that shows a Command: its text, icon and keys, enabled while
// the command is; choosing it triggers the command.
//
//     CommandRow { command: actions.settings }
MenuRow {
    id: row

    required property Command command

    action: row.command
    glyph: row.command.glyph
    shortcutHint: row.command.keysText
}
