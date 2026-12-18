// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Controls.Basic as Basic

// The native macOS menu bar (decision 75; docs/gui-design.md §6.6): the
// brand menu's commands, made only on macOS (Main.qml), where Qt draws a
// MenuBar natively. Qt moves Settings, About and Quit into the application
// menu by their text. The items show no key equivalents: each command's
// keys are its own Shortcut (Command.qml), which works with or without
// this menu bar.
Basic.MenuBar {
    id: bar

    required property ShellActions actions

    Basic.Menu {
        title: qsTr("File")

        Basic.MenuItem {
            action: bar.actions.newSession
        }
        Basic.MenuItem {
            action: bar.actions.openSession
        }
        Basic.MenuItem {
            action: bar.actions.openRecent
        }
        Basic.MenuItem {
            action: bar.actions.saveSession
        }
        Basic.MenuItem {
            action: bar.actions.saveSessionAs
        }
        Basic.MenuSeparator {}
        Basic.MenuItem {
            action: bar.actions.addData
        }
        Basic.MenuItem {
            action: bar.actions.importLegacySession
        }
        Basic.MenuItem {
            action: bar.actions.exportData
        }
        Basic.MenuSeparator {}
        Basic.MenuItem {
            action: bar.actions.settings
        }
        Basic.MenuItem {
            action: bar.actions.quit
        }
    }
    Basic.Menu {
        title: qsTr("Help")

        Basic.MenuItem {
            action: bar.actions.checkForUpdates
        }
        Basic.MenuItem {
            action: bar.actions.about
        }
    }
}
