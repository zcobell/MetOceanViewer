// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// The shell's top row (docs/gui-design.md §6.6), three cards over the map:
// the brand card (the app's icon and name, and the menu button that opens
// the brand menu), the station search field after it, and the global
// actions at the right edge: theme, help (a menu, decision 101), settings.
//
// The search field searches the stations (StationSearch, §4.8): its text
// is the search's, and its keys drive the search panel (SearchPanel),
// which the Shell shows under it while the field has the focus. Its key cap
// shows the search command's keys, which focus it (Shell.qml).
Item {
    id: row

    required property ShellActions actions
    required property Appearance appearance
    required property StationSearch stationSearch
    // The panel the field's keys drive; the Shell sets it.
    property SearchPanel searchPanel: null
    // The search field, which the search command focuses.
    readonly property alias searchField: search
    // The search card's place in the row: the panel goes under it.
    readonly property rect searchBox: Qt.rect(searchCard.x, searchCard.y, searchCard.width, searchCard.height)

    // Esc on an empty field: the search is done, the Shell moves the focus
    // to the map.
    signal searchClosed

    implicitHeight: brand.implicitHeight

    Card {
        id: brand

        padding: Tokens.space2
        leftPadding: Tokens.space3
        // Its parts speak for themselves.
        Accessible.ignored: true

        Row {
            spacing: Tokens.space3

            Image {
                anchors.verticalCenter: parent.verticalCenter
                source: "images/app-icon.svg"
                sourceSize.width: Tokens.controlHeight - Tokens.space1
                sourceSize.height: Tokens.controlHeight - Tokens.space1
                Accessible.ignored: true
            }

            TextLabel {
                anchors.verticalCenter: parent.verticalCenter
                text: Application.displayName
                font.weight: Tokens.weightSemiBold
            }

            IconButton {
                objectName: "menuButton"
                anchors.verticalCenter: parent.verticalCenter
                glyph: Icons.menu
                text: qsTr("Menu")
                onClicked: brandMenu.toggle()

                BrandMenu {
                    id: brandMenu

                    objectName: "brandMenu"
                    y: parent.height + Tokens.space1
                    actions: row.actions
                }
            }
        }
    }

    Card {
        id: searchCard

        anchors.left: brand.right
        anchors.leftMargin: Tokens.space2
        // As wide as it may be, up to its widest, leaving the actions room.
        width: Math.min(Tokens.searchFieldMaxWidth + searchCard.leftPadding + searchCard.rightPadding, globalActions.x - Tokens.space2 - searchCard.x)
        padding: Tokens.space2
        Accessible.ignored: true

        // Esc on an empty field (SearchField leaves it) closes the search.
        Keys.onEscapePressed: row.searchClosed()

        SearchField {
            id: search

            // Enter chooses the current row; Ctrl Enter (⌘ Enter) toggles
            // its favorite, Shift Enter compares it: once, for a key held down.
            function enter(event: KeyEvent) {
                if (event.isAutoRepeat)
                    return;
                if (event.modifiers & Qt.ControlModifier)
                    row.searchPanel?.toggleCurrentFavorite();
                else if (event.modifiers & Qt.ShiftModifier)
                    row.searchPanel?.compareCurrent();
                else
                    row.searchPanel?.chooseCurrent();
            }

            objectName: "searchField"
            width: parent.width
            placeholderText: qsTr("Search stations by name or ID")
            shortcutHint: row.actions.search.keysText
            Accessible.name: row.actions.search.text
            onTextChanged: {
                row.stationSearch.text = search.text;
                row.searchPanel?.moveToFirst();
            }
            Keys.onUpPressed: row.searchPanel?.moveBy(-1)
            Keys.onDownPressed: row.searchPanel?.moveBy(1)
            Keys.onReturnPressed: event => search.enter(event)
            Keys.onEnterPressed: event => search.enter(event)
        }
    }

    Card {
        id: globalActions

        anchors.right: parent.right
        padding: Tokens.space2
        Accessible.ignored: true

        Row {
            spacing: Tokens.space1

            // Light or dark: the user's choice from now on, over the
            // system's (Settings brings System back, G12).
            IconButton {
                objectName: "themeButton"
                glyph: row.appearance.dark ? Icons.light_mode : Icons.dark_mode
                text: row.appearance.dark ? qsTr("Use light theme") : qsTr("Use dark theme")
                onClicked: row.appearance.theme = row.appearance.dark ? Appearance.Light : Appearance.Dark
            }

            IconButton {
                objectName: "helpButton"
                glyph: Icons.help
                text: qsTr("Help")
                onClicked: helpMenu.toggle()

                HelpMenu {
                    id: helpMenu

                    objectName: "helpMenu"
                    y: parent.height + Tokens.space1
                    // Its right edge under the button's, inside the window.
                    x: parent.width - helpMenu.width
                    actions: row.actions
                }
            }

            IconButton {
                objectName: "settingsButton"
                glyph: Icons.settings
                text: row.actions.settings.text
                onClicked: row.actions.settings.trigger()
            }
        }
    }
}
