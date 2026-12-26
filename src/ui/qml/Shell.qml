// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQml.Models
import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import MetOceanViewer.Design

// The shell over the map (docs/gui-design.md §6.6): everything in the main
// window but the map, laid out as the approved mockup has it.
//
// - Top row: the brand card with its menu, the station search with its
//   panel of results, favorites and recents, and the theme, help (a menu,
//   decision 101) and settings buttons (TopRow).
// - Left: the drawer (decision 104), one card holding the rail and, while
//   open, the panel (SidePanel) grown out of it, with one page per tab,
//   declared here in the rail's order; the current tab is joined to the
//   panel. The rail has one tab, Data (decision 120): it opens and closes
//   the panel.
//   Choosing a tab opens the drawer on it or swaps its page; choosing the
//   current tab again, the panel's hide button or Esc inside the drawer
//   closes it. Never on hover. Open or closed is remembered
//   (SidePanelState); closed at first.
// - Right: the Details card (DetailsFrame), while a station is selected or
//   the compared stations are shown (AppState.comparePanel). Of a station it
//   has the Details bar (QueryBar: Parameter, Datum, Range) pinned under its
//   header, and the DetailsPanel; in Compare mode, which its header's Compare
//   button and the Compare stations command enter, the CompareBar (measure,
//   Range) and the CompareContent. Close leaves both. MapLayout caps its height
//   and says what moves aside for it. The units line of the chart opens a quick
//   menu of units and zones; its "All time zones…" opens Settings at Units &
//   time.
// - Bottom center: the toasts (ToastArea), each capped clear of the map's
//   bottom-right corner, its controls and scale bar (decision 100), or
//   beside those when they stand aside for Details; and above them the
//   first-run card (FirstRunCard) until it is dismissed; Help's "Show
//   welcome card" shows it again. It stays clear of the side panel, of
//   Details and of the controls aside: while those leave it no room, it
//   hides (it is not dismissed) until Details closes.
// - Add data (§4.9): the window's drop target (AddDataDropArea), the
//   dialog with the file list (AddDataDialog); the Add data command and
//   "Add more…" ask Main.qml for the file chooser (addFilesRequested).
// - The expanded chart (ExpandedChart) over it all, from Details' Expand
//   button or Enter on its chart. It closes by itself when Details has no
//   chart any more.
// - Export (chart-design §7.4): the dialog (ExportDialog), opened by the button
//   in Details, by the expanded chart's, over which it opens, and by the Export
//   command; it asks Main.qml for the save dialog
//   (saveFileRequested).
// - The question before a quit while an export is saved (QuitDialog; decision
//   129), which Main.qml's window asks for as it closes.
// - The About, Settings, release notes and Keyboard shortcuts dialogs, and
//   the commands with their keys (ShellActions): what each command does is
//   here.
//
// Focus, when what holds it goes away (one rule, seven cases): a dismissed
// or expired toast gives it back to the item that had it before, else to
// the map (`focusFallback`); Details closing with the focus inside, and the
// first-run card's Dismiss, give it to the map; a part of Details that goes
// while Details stays, as the chart does for a fetch, gives it to the part in
// its place (Cancel, Retry, the chart); what Compare mode shows or hides gives
// it to the Compare button, which says so; the panel's hide button gives it to
// the current rail tab. A dialog gives it back to its opener; the expanded
// chart and the export dialog, whose opener may have gone with the chart, else
// to the map.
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
    readonly property ShellActions actions: ShellActions {
        canOpenExport: shell.exportOffered && !shell.choosingExportFile
        canCompare: shell.appState.comparePanel.count > 0
    }
    // Main.qml's save dialog for an export is open: another cannot start.
    property bool choosingExportFile: false
    // The export dialog has something to do: a chart to export, or an export
    // under way to cancel.
    readonly property bool exportOffered: shell.appState.details.hasChart || shell.comparePanel.hasChart || shell.appState.exporter.busy
    readonly property ComparePanel comparePanel: shell.appState.comparePanel
    // What the card shows has a chart, to see over the window.
    readonly property bool cardCharted: shell.comparePanel.comparing ? shell.comparePanel.hasChart : shell.appState.details.hasChart
    // One of the dialogs below is open: the macOS menu bar, which it does not
    // cover, waits for it.
    readonly property bool dialogOpen: expandedChart.visible || addDataDialog.visible || exportDialog.visible || quitDialog.visible || aboutDialog.visible || settingsDialog.visible || releaseNotesDialog.visible || shortcutsDialog.visible
    // Whether the drawer's panel shows (remembered); the rail always does.
    readonly property bool panelOpen: shell.appState.sidePanel.open
    // Help asked for the first-run card after it was dismissed.
    property bool firstRunCardRequested: false
    // The height the map keeps at the bottom right for its own items (the
    // attribution): Main.qml measures it. The toasts sit above it.
    property real mapBottomInset: 0
    // Who stands where beside Details: here, in Main.qml and on the map.
    readonly property MapLayout mapLayout: MapLayout {
        windowWidth: shell.width
        windowHeight: shell.height
        topRowBottom: topRow.y + topRow.height
        railRight: drawer.x + drawer.leftPadding + rail.width + drawer.rightPadding
        drawerRight: drawer.x + drawer.width
        bottomInset: shell.mapBottomInset
        detailsOpen: details.visible
        detailsX: details.x
        detailsY: details.y
        detailsImplicitHeight: details.implicitHeight
        toastShown: toasts.count > 0
    }
    // The popups' overlay of the shell's window, for the drop target: the
    // shell's own attached property, which follows the shell into its
    // window.
    readonly property Item popupOverlay: T.Overlay.overlay

    // The Quit command, or the answer to QuitDialog: Main.qml quits.
    signal quitRequested
    // Add data's file chooser: Main.qml opens the platform's, whose files
    // go to AppState.addData.
    signal addFilesRequested
    // The export's save dialog, on `file` and with `nameFilter`: Main.qml opens
    // the platform's (ExportFileDialog).
    signal saveFileRequested(file: url, nameFilter: string)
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

    // Opens the export dialog, one at a time with its save dialog. Not every
    // platform's save dialog keeps the button in Details from being pressed;
    // and that is not disabled meanwhile, since it would lose the focus it gets
    // back.
    function openExport() {
        if (!shell.choosingExportFile)
            exportDialog.open();
    }

    // A command's dialog opens once the event that triggered it is
    // handled: a menu row's command runs while the menu still holds the
    // focus, and the dialog must give the focus back to where it was
    // before the menu opened.
    Connections {
        target: shell.actions.addData

        function onTriggered() {
            shell.addFilesRequested();
        }
    }
    Connections {
        target: shell.actions.compareStations

        function onTriggered() {
            shell.appState.comparePanel.comparing = true;
        }
    }
    Connections {
        target: shell.actions.exportData

        function onTriggered() {
            Qt.callLater(shell.openExport);
        }
    }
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
        onSearchClosed: QuietFocus.give(shell.focusFallback, Qt.OtherFocusReason)
    }

    // The drawer: the rail and, while open, the panel, as one surface.
    Card {
        id: drawer

        // Closes the panel; the focus, if it was inside, goes to the
        // current tab.
        function closePanel() {
            const focusInside = shell.Window.activeFocusItem !== null && ItemTree.encloses(drawer, shell.Window.activeFocusItem);
            shell.appState.sidePanel.setOpen(false);
            if (focusInside)
                rail.currentItem.forceActiveFocus(Qt.TabFocusReason);
        }

        objectName: "drawer"
        anchors.left: topRow.left
        anchors.top: topRow.bottom
        anchors.topMargin: Tokens.space2
        height: shell.panelOpen ? Math.min(drawer.implicitHeight, shell.height - drawer.y - Tokens.space4) : drawer.implicitHeight
        padding: Tokens.space2
        // The rail and the panel speak for themselves.
        Accessible.ignored: true
        Keys.onEscapePressed: event => {
            if (shell.panelOpen)
                drawer.closePanel();
            else
                event.accepted = false;
        }

        contentItem: RowLayout {
            spacing: 0

            Rail {
                id: rail

                // The tab whose panel shows or showed last: the first, Data,
                // at the start. Not bound to currentIndex, which has already
                // changed when `activated` arrives.
                property int shownTab: 0

                objectName: "rail"
                Layout.alignment: Qt.AlignTop
                // Over the join, which runs under the current tab.
                z: 1
                Accessible.name: qsTr("Panels")
                onActivated: index => {
                    shell.appState.sidePanel.setOpen(!(shell.panelOpen && index === rail.shownTab));
                    rail.shownTab = index;
                }

                // One tab per page of the side panel, in its order.
                RailTab {
                    joined: shell.panelOpen
                    glyph: Icons.database
                    text: qsTr("Data")
                    // The number of project layers, described for screen
                    // readers.
                    badge: shell.appState.projectLayers.count
                }
            }

            // The seam between the rail and the panel: a divider, open at
            // the current tab. The join is the current tab's tint, drawn
            // here as one shape from the tab's left edge to the panel (the
            // joined tab draws none), so the tab and the panel read as one.
            Item {
                id: seam

                readonly property Item tab: rail.currentItem
                readonly property real tabTop: seam.tab ? seam.tab.mapToItem(seam, 0, 0).y : 0
                readonly property real tabBottom: seam.tabTop + (seam.tab?.height ?? 0)

                visible: shell.panelOpen
                Layout.fillHeight: true
                implicitWidth: Tokens.space2

                Rectangle {
                    objectName: "drawerJoin"
                    // From the tab's left edge to the panel, rounded where
                    // the tab is. From geometry the layout sets, not
                    // mapToItem, which is not re-evaluated when the layout
                    // moves the items (the rail has no padding, so its tabs
                    // start at its left edge).
                    x: rail.x - seam.x
                    y: seam.tabTop
                    width: seam.width - x
                    height: seam.tabBottom - seam.tabTop
                    radius: Tokens.radiusMedium
                    topRightRadius: 0
                    bottomRightRadius: 0
                    color: Tokens.accentSoft
                }
                Rectangle {
                    x: seam.width / 2
                    width: 1
                    height: seam.tabTop
                    color: Tokens.divider
                }
                Rectangle {
                    x: seam.width / 2
                    y: seam.tabBottom
                    width: 1
                    height: Math.max(0, seam.height - seam.tabBottom)
                    color: Tokens.divider
                }
            }

            SidePanel {
                id: sidePanel

                objectName: "sidePanel"
                visible: shell.panelOpen
                Layout.fillHeight: true
                Layout.preferredWidth: Tokens.sidePanelWidth
                currentIndex: rail.currentIndex
                title: (rail.currentItem as RailTab)?.text ?? ""
                onHideRequested: drawer.closePanel()

                // One page per rail tab, in the rail's order.
                DataPanel {
                    objectName: "dataPanel"
                    networks: shell.appState.stationLayers.networkTree
                    projectLayers: shell.appState.projectLayers
                }

                // And one footer per tab, in the same order.
                footers: [
                    Button {
                        objectName: "addDataButton"
                        variant: Button.Primary
                        glyph: Icons.add
                        text: shell.actions.addData.text
                        enabled: shell.actions.addData.enabled
                        onClicked: shell.actions.addData.trigger()
                    }
                ]
            }
        }
    }

    DetailsFrame {
        id: details

        objectName: "detailsFrame"
        anchors.right: topRow.right
        anchors.top: topRow.bottom
        anchors.topMargin: Tokens.space2
        height: shell.mapLayout.detailsHeight
        visible: shell.appState.selection.active || shell.appState.comparePanel.comparing
        selection: shell.appState.selection
        details: shell.appState.details
        comparePanel: shell.appState.comparePanel
        favorites: shell.appState.favorites
        exportOffered: shell.exportOffered
        expandOffered: shell.cardCharted
        focusFallback: shell.focusFallback
        // Compare has no one item to act on: its button has it, as when what the
        // card shows changes (below).
        contentFocus: details.comparing ? details.modeButton : detailsPanel.mainItem
        onExpandRequested: expandedChart.open()
        onExportRequested: shell.openExport()
        pinned: [
            QueryBar {
                id: queryBar

                objectName: "queryBar"
                Layout.fillWidth: true
                visible: !details.comparing
                query: shell.appState.query
                display: shell.appState.displaySetting
            },
            CompareBar {
                id: compareBar

                objectName: "compareBar"
                Layout.fillWidth: true
                visible: details.comparing
                panel: shell.appState.comparePanel
                display: shell.appState.displaySetting
            }
        ]

        DetailsPanel {
            id: detailsPanel

            objectName: "detailsPanel"
            Layout.fillWidth: true
            visible: !details.comparing
            details: shell.appState.details
            display: shell.appState.displaySetting
            chartExpanded: expandedChart.visible
            onSettingsRequested: section => shell.openSettings(section)
            onExpandRequested: expandedChart.open()
        }

        CompareContent {
            id: compareContent

            objectName: "compareContent"
            Layout.fillWidth: true
            visible: details.comparing
            panel: shell.appState.comparePanel
            display: shell.appState.displaySetting
            chartExpanded: expandedChart.visible
            onSettingsRequested: section => shell.openSettings(section)
            onExpandRequested: expandedChart.open()
        }
    }

    // What the card shows changes under the focus, by a row's Ctrl Enter for
    // one: the button that says so has it then.
    Instantiator {
        model: [queryBar, compareBar, detailsPanel, compareContent]

        delegate: FocusReturn {
            required property Item modelData

            area: modelData
            fallback: details.modeButton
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
        visible: topRow.searchField.activeFocus || searchPanel.scopeMenu.opened
        search: shell.appState.stationSearch
        // A row was chosen: the field starts empty next time, and the map
        // has the focus (and flies to the station).
        onChosen: {
            topRow.searchField.clear();
            QuietFocus.give(shell.focusFallback, Qt.OtherFocusReason);
        }
    }

    FirstRunCard {
        id: firstRunCard

        objectName: "firstRunCard"
        // Centered in the window, but clear of the side panel (A2 moves it
        // right of center for the panel).
        x: Math.max((shell.width - firstRunCard.width) / 2, shell.mapLayout.drawerRight + Tokens.space4)
        // Narrower than its own width in a narrow window.
        width: Math.min(firstRunCard.implicitWidth, shell.width - shell.mapLayout.drawerRight - 2 * Tokens.space4)
        anchors.bottom: toasts.top
        anchors.bottomMargin: Tokens.space3
        // Not over Details, nor over the controls and scale bar beside it:
        // where they would meet, the card waits. Under a short Details it
        // has room only while the controls are not beside that.
        readonly property bool clearOfDetailsGroup: !details.visible || firstRunCard.x + firstRunCard.width <= shell.mapLayout.detailsGroupLeft || (!shell.mapLayout.toastsAside && firstRunCard.y >= details.y + details.height)
        visible: (shell.appState.firstRun.shown || shell.firstRunCardRequested) && firstRunCard.clearOfDetailsGroup
        updateCheckOn: shell.appState.firstRun.updateCheckOn
        searchKeys: shell.actions.search.keysText
        // The focus was on the Dismiss button: it goes to the map. A card
        // Help showed again is already dismissed, which dismiss() leaves be.
        onDismissRequested: {
            shell.appState.firstRun.dismiss();
            shell.firstRunCardRequested = false;
            QuietFocus.give(shell.focusFallback, Qt.OtherFocusReason);
        }
        onUpdateSettingsRequested: shell.openSettings("updates")
    }

    ToastArea {
        id: toasts

        objectName: "toastArea"
        // Clear of the map controls' column and the scale bar beside it
        // (Main.qml), wherever those stand.
        x: shell.mapLayout.toastsCenter - toasts.width / 2
        anchors.bottom: parent.bottom
        anchors.bottomMargin: shell.mapBottomInset + Tokens.space2
        maximumToastWidth: shell.mapLayout.toastsMaximumWidth
        notifications: shell.appState.notifications
        focusFallback: shell.focusFallback
    }

    AddDataDialog {
        id: addDataDialog

        addData: shell.appState.addData
        onAddMoreRequested: shell.addFilesRequested()
    }

    // Drops land anywhere, over any card or dialog: in the popups' overlay.
    AddDataDropArea {
        parent: shell.popupOverlay
        addData: shell.appState.addData
    }

    ExpandedChart {
        id: expandedChart

        readonly property Details details: shell.appState.details
        readonly property ComparePanel panel: shell.comparePanel
        // Not while data are fetched, nor without a station.
        readonly property bool ready: shell.cardCharted
        readonly property string station: qsTr("%1 %2").arg(expandedChart.details.sourceName).arg(expandedChart.details.stationId)

        objectName: "expandedChart"
        comparing: expandedChart.panel.comparing
        title: expandedChart.comparing ? expandedChart.panel.heading : qsTr("%1 · %2").arg(expandedChart.details.stationName).arg(expandedChart.details.seriesTitle)
        subtitle: expandedChart.comparing ? expandedChart.panel.unitLine : expandedChart.details.unitLine === "" ? expandedChart.station : qsTr("%1 · %2").arg(expandedChart.station).arg(expandedChart.details.unitLine)
        chartName: expandedChart.comparing ? qsTr("%1 chart, %2").arg(expandedChart.panel.chartTitle).arg(expandedChart.panel.memberNames) : qsTr("%1 chart, %2").arg(expandedChart.details.seriesTitle).arg(expandedChart.details.stationName)
        focusFallback: shell.focusFallback
        glyph: expandedChart.comparing ? Icons.stacked_line_chart : Tokens.sourceStyle(expandedChart.details.sourceToken, expandedChart.details.sourceSlot).glyph
        chart: expandedChart.comparing ? expandedChart.panel.chart : expandedChart.details.chart
        exportOffered: shell.exportOffered
        onExportRequested: shell.openExport()
        // After this signal's other slots: what opened it is hidden or disabled
        // by then, and closing sees that it cannot have the focus back.
        onReadyChanged: {
            if (!expandedChart.ready)
                Qt.callLater(expandedChart.close);
        }
    }

    ExportDialog {
        id: exportDialog

        exporter: shell.appState.exporter
        details: shell.appState.details
        // Its stations may still load: the dialog says of each what it lacks.
        comparison: shell.comparePanel.count > 0 ? shell.comparePanel.chart : null
        // As short as a station's name: six names would set the dialog's width.
        comparisonName: shell.comparePanel.count === 1 ? shell.comparePanel.memberNames : qsTr("%1 stations").arg(shell.comparePanel.count)
        comparing: shell.comparePanel.comparing
        // The expanded chart it was opened from may close under it.
        focusFallback: shell.focusFallback
        onSaveRequested: (file, nameFilter) => shell.saveFileRequested(file, nameFilter)
    }

    // Above any dialog that is open: it opens last, and nothing opens while it
    // is.
    QuitDialog {
        id: quitDialog

        guard: shell.appState.quitGuard
        // An export that ends takes the export dialog's Cancel with it.
        focusFallback: exportDialog.visible ? exportDialog.firstField : shell.focusFallback
    }
    Connections {
        target: shell.appState.quitGuard

        function onQuitAgreed() {
            shell.quitRequested();
        }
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
