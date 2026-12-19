// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The shell over the map (docs/gui-design.md §6.6): everything in the main
// window but the map, laid out as the approved mockup has it.
//
// - Top row: the brand card with its menu, the station search with its
//   panel of results, favorites and recents, and the theme, help (a menu,
//   decision 101) and settings buttons (TopRow).
// - Left: the rail with the Data and Query tabs, and beside it the panel
//   (SidePanel) with one page per tab, declared here in the rail's order.
//   Choosing the current tab again, or the panel's hide button, hides the
//   panel; choosing a tab shows it.
// - Right: the Details frame, while a station is selected (DetailsFrame),
//   with the DetailsPanel in its content slot; the frame has the station's
//   header and Close, the Shell caps its height.
// - Bottom center: the toasts (ToastArea), each capped clear of the map's
//   bottom-right corner, its controls and scale bar (decision 100), and above them the first-run card
//   (FirstRunCard) until it is dismissed; Help's "Show welcome card" shows
//   it again. It stays clear of the side panel and of Details: while
//   Details leaves it no room, it hides (it is not dismissed) until Details
//   closes.
// - The About, Settings, release notes and Keyboard shortcuts dialogs, and
//   the commands
//   with their keys (ShellActions): what each command does is here.
//
// Focus, when what holds it goes away (one rule, four cases): a dismissed
// or expired toast gives it back to the item that had it before, else to
// the map (`focusFallback`); Details closing with the focus inside, and the
// first-run card's Dismiss, give it to the map; the panel's hide button
// gives it to the current rail tab. A dialog gives it back to its opener.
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
    property bool firstRunCardRequested: false
    // The height the map keeps at the bottom right for its own items (the
    // attribution): Main.qml measures it. The toasts sit above it.
    property real mapBottomInset: 0
    // The right edge of the cards at the left: the panel's, or the rail's
    // while the panel is hidden.
    readonly property real leftCardsRight: sidePanel.visible ? sidePanel.x + sidePanel.width : railCard.x + railCard.width

    // The Quit command: Main.qml quits.
    signal quitRequested
    // A page of the project to open in the browser (Documentation, Settings,
    // the update toast), only ever from openLink: Main.qml opens it.
    signal linkRequested(url link)

    // The project's page: every link the shell opens is under it.
    readonly property url projectUrl: "https://github.com/zcobell/MetOceanViewer"
    // The user documentation (decision 101). For now the project's page;
    // replaceable once the documentation has a site.
    readonly property url documentationUrl: shell.projectUrl

    // The one way out to the browser: `link` goes to linkRequested if it
    // is the project's page or under it (https by the prefix); any other
    // is dropped and logged. Returns whether it went.
    function openLink(link: url): bool {
        const text = link.toString();
        const project = shell.projectUrl.toString();
        if (text.startsWith("https://") && (text === project || text.startsWith(project + "/"))) {
            shell.linkRequested(link);
            return true;
        }
        console.info(`Not opened: ${text} is not a page of the project`);
        return false;
    }

    // Opens Settings at `section` ("" for the first), once the event that
    // asked is handled (see the commands below).
    function openSettings(section: string) {
        Qt.callLater(() => settingsDialog.openAt(section));
    }

    // A command's dialog opens once the event that triggered it is
    // handled: a menu row's command runs while the menu still holds the
    // focus, and the dialog must give the focus back to where it was
    // before the menu opened.
    Connections {
        target: shell.actions.settings

        function onTriggered() {
            shell.openSettings("");
        }
    }
    Connections {
        target: shell.actions.about

        function onTriggered() {
            Qt.callLater(aboutDialog.open);
        }
    }
    Connections {
        target: shell.actions.showFirstRunCard

        function onTriggered() {
            shell.firstRunCardRequested = true;
        }
    }
    Connections {
        target: shell.actions.keyboardShortcuts

        function onTriggered() {
            Qt.callLater(shortcutsDialog.open);
        }
    }
    Connections {
        target: shell.actions.documentation

        function onTriggered() {
            shell.openLink(shell.documentationUrl);
        }
    }
    Connections {
        target: shell.actions.quit

        function onTriggered() {
            shell.quitRequested();
        }
    }
    Connections {
        target: shell.actions.checkForUpdates

        function onTriggered() {
            shell.appState.releaseCheck.checkNow();
        }
    }
    // The update toast's actions (ReleaseCheck): the notes in a dialog,
    // once the toast's own event is handled; the page in the browser.
    Connections {
        target: shell.appState.releaseCheck

        function onReleaseNotesRequested(title: string, notes: string, link: url) {
            Qt.callLater(() => releaseNotesDialog.showNotes(title, notes, link));
        }
        function onDownloadRequested(link: url) {
            shell.openLink(link);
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
        stationSearch: shell.appState.stationSearch
        searchPanel: searchPanel
        onSearchClosed: shell.focusFallback?.forceActiveFocus(Qt.OtherFocusReason)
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

            // The tab whose panel shows or showed last: the first, Data, at
            // the start. Not bound to currentIndex, which has already
            // changed when `activated` arrives.
            property int shownTab: 0

            objectName: "rail"
            Accessible.name: qsTr("Panels")
            onActivated: index => {
                shell.panelOpen = !(shell.panelOpen && index === rail.shownTab);
                rail.shownTab = index;
            }

            // One tab per page of the side panel, in its order.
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
        // The focus was on the hide button: it goes to the current tab.
        onHideRequested: {
            shell.panelOpen = false;
            rail.currentItem.forceActiveFocus(Qt.TabFocusReason);
        }

        // One page per rail tab, in the rail's order.
        DataPanel {
            objectName: "dataPanel"
            stationLayers: shell.appState.stationLayers
            addData: shell.actions.addData
        }

        QueryPanel {
            objectName: "queryPanel"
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
        details: shell.appState.details
        favorites: shell.appState.favorites
        focusFallback: shell.focusFallback

        DetailsPanel {
            objectName: "detailsPanel"
            Layout.fillWidth: true
            details: shell.appState.details
            query: shell.appState.query
        }
    }

    // Under the search field while it has the focus (or the provider menu
    // is open), over the cards below it.
    SearchPanel {
        id: searchPanel

        objectName: "searchPanel"
        x: topRow.x + topRow.searchBox.x
        y: topRow.y + topRow.searchBox.y + topRow.searchBox.height + Tokens.space1
        width: topRow.searchBox.width
        maximumListHeight: shell.height - searchPanel.y - 3 * Tokens.controlHeight - Tokens.space4
        visible: topRow.searchField.activeFocus || searchPanel.providerMenu.opened
        search: shell.appState.stationSearch
        // A row was chosen: the field starts empty next time, and the map
        // has the focus (and flies to the station).
        onChosen: {
            topRow.searchField.clear();
            shell.focusFallback?.forceActiveFocus(Qt.OtherFocusReason);
        }
    }

    FirstRunCard {
        id: firstRunCard

        objectName: "firstRunCard"
        // Centered in the window, but clear of the side panel (A2 moves it
        // right of center for the panel).
        x: Math.max((shell.width - firstRunCard.width) / 2, shell.leftCardsRight + Tokens.space4)
        // Narrower than its own width in a narrow window.
        width: Math.min(firstRunCard.implicitWidth, shell.width - shell.leftCardsRight - 2 * Tokens.space4)
        anchors.bottom: toasts.top
        anchors.bottomMargin: Tokens.space3
        // Not over Details: where the two would meet, the card waits.
        readonly property bool clearOfDetails: !details.visible || firstRunCard.x + firstRunCard.width <= details.x || firstRunCard.y >= details.y + details.height
        visible: (shell.appState.firstRun.shown || shell.firstRunCardRequested) && firstRunCard.clearOfDetails
        updateCheckOn: shell.appState.firstRun.updateCheckOn
        searchKeys: shell.actions.search.keysText
        // The focus was on the Dismiss button: it goes to the map. A card
        // Help showed again is already dismissed, which dismiss() leaves be.
        onDismissRequested: {
            shell.appState.firstRun.dismiss();
            shell.firstRunCardRequested = false;
            shell.focusFallback?.forceActiveFocus(Qt.OtherFocusReason);
        }
        onUpdateSettingsRequested: shell.openSettings("updates")
    }

    ToastArea {
        id: toasts

        objectName: "toastArea"
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: shell.mapBottomInset + Tokens.space2
        // Centered and clear, on both sides, of the map controls' column
        // and the scale bar beside it at the bottom right (Main.qml).
        maximumToastWidth: shell.width - 2 * (Tokens.space4 + Tokens.mapControlsWidth + Tokens.space3 + Tokens.mapScaleWidth + Tokens.space2)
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
        appState: shell.appState
        projectUrl: shell.projectUrl
        onLinkRequested: link => shell.openLink(link)
    }

    ReleaseNotesDialog {
        id: releaseNotesDialog

        objectName: "releaseNotesDialog"
        onLinkRequested: link => shell.openLink(link)
    }

    ShortcutsDialog {
        id: shortcutsDialog

        objectName: "shortcutsDialog"
        actions: shell.actions
    }
}
