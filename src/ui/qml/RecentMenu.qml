// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQml.Models
import QtQuick
import MetOceanViewer.Design

// The brand menu's menu of the sessions opened or saved last, a row each with
// its folder, and a last row that forgets them. MacMenuBar.qml has the same.
Menu {
    id: menu

    required property ShellActions actions

    objectName: "recentMenu"
    title: qsTr("Open recent")
    glyph: Icons.history
    enabled: rows.count > 0
    // A folder's name may be long: it is elided.
    width: Math.min(menu.implicitWidth, Tokens.sidePanelWidth)

    MenuSeparator {}
    MenuRow {
        objectName: "clearRecent"
        text: qsTr("Clear this list")
        onTriggered: menu.actions.recentSessions.clear()
    }

    Instantiator {
        id: rows

        model: menu.actions.recentSessions?.rows ?? []

        delegate: MenuRow {
            required property recentSession modelData
            required property int index

            text: modelData.name
            detail: modelData.folder
            onTriggered: menu.actions.recentChosen(index)
        }
        onObjectAdded: (index, row) => menu.insertItem(index, row as MenuRow)
        onObjectRemoved: (index, row) => menu.removeItem(row as MenuRow)
    }
}
