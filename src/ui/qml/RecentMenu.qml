// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQml.Models
import QtQuick
import MetOceanViewer.Design

// The brand menu's menu for ShellActions.openRecent: a row with its folder for
// each of the sessions opened or saved last, and clearRecent's. MacMenuBar.qml
// has the same.
Menu {
    id: menu

    required property ShellActions actions

    objectName: "recentMenu"
    title: menu.actions.openRecent.text
    glyph: menu.actions.openRecent.glyph
    enabled: menu.actions.openRecent.enabled
    // A folder's name may be long: it is elided.
    width: Math.min(menu.implicitWidth, Tokens.sidePanelWidth)

    MenuSeparator {}
    MenuRow {
        objectName: "clearRecent"
        action: menu.actions.clearRecent
    }

    Instantiator {
        model: menu.actions.recentSessions?.rows ?? []

        delegate: MenuRow {
            required property recentSession modelData

            text: modelData.name
            detail: modelData.folder
            onTriggered: menu.actions.recentChosen(modelData)
        }
        onObjectAdded: (index, row) => menu.insertItem(index, row as MenuRow)
        onObjectRemoved: (index, row) => menu.removeItem(row as MenuRow)
    }
}
