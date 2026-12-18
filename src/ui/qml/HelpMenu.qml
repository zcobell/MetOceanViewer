// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// The help button's menu (decision 101): the first-run card again, the
// keyboard shortcuts, and the documentation in the browser. The brand menu
// and the macOS Help menu hold the same commands.
Menu {
    id: menu

    required property ShellActions actions

    CommandRow {
        command: menu.actions.showFirstRunCard
    }
    CommandRow {
        command: menu.actions.keyboardShortcuts
    }
    CommandRow {
        command: menu.actions.documentation
    }
}
