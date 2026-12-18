// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// The shell over the map (docs/gui-design.md §6.6): everything in the main
// window but the map, laid out as the approved mockup has it.
//
// - Top row: the brand card with its menu, the station search, and the
//   theme, help and settings buttons (TopRow).
// - Left: the rail with the Data and Query tabs, and the panel of the
//   current tab beside it (SidePanel). Choosing the current tab again, or
//   the panel's hide button, hides the panel; choosing a tab shows it.
// - Right: the Details frame, while a station is selected (DetailsFrame).
// - Bottom center: the toasts (ToastArea), and above them the first-run
//   card until it is dismissed (WelcomeCard; Help shows it again).
// - The About and Settings dialogs, and the commands with their keys
//   (ShellActions): what each command does is here.
//
// Tab goes through the shell in that order: top row, rail, panel, Details,
// first-run card, toasts. The items fill the window but only the cards
// take clicks: the rest reaches the map underneath.
Item {
    id: shell

    required property AppState appState
    // Where the focus goes when the item that had it is gone (a dismissed
    // toast's opener): the map. Main.qml sets it.
    property Item focusFallback: null
    // The commands, which the macOS menu bar shows too.
    readonly property ShellActions actions: ShellActions {}
    // Whether the left panel shows; the rail always does.
    property bool panelOpen: true
    // Help asked for the first-run card after it was dismissed.
    property bool welcomeRequested: false

    // The Quit command: Main.qml quits.
    signal quitRequested

    // A command's dialog opens once the event that triggered it is
    // handled: a menu row's command runs while the menu still holds the
    // focus, and the dialog must give the focus back to where it was
    // before the menu opened.
    Connections {
        target: shell.actions.settings

        function onTriggered() {
            Qt.callLater(settingsDialog.open);
        }
    }
    Connections {
        target: shell.actions.about

        function onTriggered() {
            Qt.callLater(aboutDialog.open);
        }
    }
    Connections {
        target: shell.actions.quit

        function onTriggered() {
            shell.quitRequested();
        }
    }
    Connections {
        target: shell.actions.search

        function onTriggered() {
            topRow.searchField.forceActiveFocus(Qt.ShortcutFocusReason);
        }
    }

    TopRow {
        id: topRow

        x: Tokens.space4
        y: Tokens.space4
        width: shell.width - 2 * Tokens.space4
        actions: shell.actions
        appearance: shell.appState.appearance
        onHelpRequested: shell.welcomeRequested = !shell.welcomeRequested
    }

    Card {
        id: railCard

        anchors.left: topRow.left
        anchors.top: topRow.bottom
        anchors.topMargin: Tokens.space2
        padding: Tokens.space2
        // The rail speaks for itself.
        Accessible.ignored: true

        Rail {
            id: rail

            // The tab whose panel shows or showed last: Data at the start.
            // Not bound to currentIndex, which has already changed when
            // `activated` arrives.
            property int shownTab: 0

            objectName: "rail"
            Accessible.name: qsTr("Panels")
            onActivated: index => {
                shell.panelOpen = !(shell.panelOpen && index === rail.shownTab);
                rail.shownTab = index;
            }

            RailTab {
                glyph: Icons.database
                text: qsTr("Data")
                // G13: the number of project layers, described for screen
                // readers.
                badge: 0
            }
            RailTab {
                glyph: Icons.tune
                text: qsTr("Query")
            }
        }
    }

    SidePanel {
        id: sidePanel

        objectName: "sidePanel"
        anchors.left: railCard.right
        anchors.leftMargin: Tokens.space2
        anchors.top: railCard.top
        height: Math.min(sidePanel.implicitHeight, shell.height - sidePanel.y - Tokens.space4)
        visible: shell.panelOpen
        currentIndex: rail.currentIndex
        title: (rail.currentItem as RailTab)?.text ?? ""
        stationLayers: shell.appState.stationLayers
        addData: shell.actions.addData
        // The focus was on the hide button: it goes to the current tab.
        onHideRequested: {
            shell.panelOpen = false;
            rail.currentItem.forceActiveFocus(Qt.TabFocusReason);
        }
    }

    DetailsFrame {
        id: details

        objectName: "detailsFrame"
        anchors.right: topRow.right
        anchors.top: topRow.bottom
        anchors.topMargin: Tokens.space2
        height: Math.min(details.implicitHeight, shell.height - details.y - Tokens.detailsBottomClearance)
        visible: shell.appState.selection.active
        selection: shell.appState.selection
    }

    WelcomeCard {
        id: welcomeCard

        objectName: "welcomeCard"
        // Centered in the window, but clear of the side panel (A2 moves it
        // right of center for the panel).
        x: Math.max((shell.width - welcomeCard.width) / 2, (sidePanel.visible ? sidePanel.x + sidePanel.width : railCard.x + railCard.width) + Tokens.space4)
        anchors.bottom: toasts.top
        anchors.bottomMargin: Tokens.space3
        visible: shell.appState.firstRun.shown || shell.welcomeRequested
        updateCheckOn: shell.appState.firstRun.updateCheckOn
        searchKeys: shell.actions.search.keysText
        // The focus was on the Dismiss button: it goes to the map.
        onDismissRequested: {
            if (shell.appState.firstRun.shown)
                shell.appState.firstRun.dismiss();
            shell.welcomeRequested = false;
            shell.focusFallback?.forceActiveFocus(Qt.OtherFocusReason);
        }
        onUpdateSettingsRequested: settingsDialog.openAt("updates")
    }

    ToastArea {
        id: toasts

        objectName: "toastArea"
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Tokens.space4
        notifications: shell.appState.notifications
        focusFallback: shell.focusFallback
    }

    AboutDialog {
        id: aboutDialog

        objectName: "aboutDialog"
    }

    SettingsDialog {
        id: settingsDialog

        objectName: "settingsDialog"
    }
}
