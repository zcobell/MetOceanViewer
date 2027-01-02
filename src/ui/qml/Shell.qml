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
// - Left: the drawer, one card that grows from the Data button (DataButton) into
//   the Data panel (SidePanel), whose header that button then is. Open, it runs
//   down to the map's controls, so nothing in it moves with its content. The
//   button opens and closes it; the panel's hide button and Esc inside the
//   drawer close it. Never on hover. Open or closed is remembered
//   (SidePanelState); closed at first.
// - Right: the Details card (DetailsFrame), while a station is selected or
//   the compared stations are shown (AppState.comparePanel). Of a station it
//   has the Details bar (QueryBar: Parameter, Datum, Range) pinned under its
//   header, and the DetailsPanel; in Compare mode, which its header's Compare
//   button and the Compare stations command enter, the CompareBar (measure,
//   Range) and the CompareContent. Close leaves both. Of a
//   layer of high-water marks it has the scatter plot (HwmPlotCard), which the
//   layer's menu and a mark's card open. MapLayout caps its height.
//   The units line of the chart opens a quick menu of units and zones; its "All
//   time zones…" opens Settings at Units & time.
// - Bottom left: the map's controls, which Main.qml puts over the shell. The
//   open drawer and the toasts end above them (MapLayout).
// - Bottom center: the toasts (ToastArea), each capped to the room MapLayout
//   gives them, so that none lies on Details while it is open; and above them
//   the first-run card (FirstRunCard) until it is dismissed; Help's "Show
//   welcome card" shows it again. It stays clear of the drawer and of Details:
//   while that leaves it no room, it hides (it is not dismissed) until Details
//   closes.
// - Add data (§4.9): the window's drop target (AddDataDropArea), the
//   dialog with the file list (AddDataDialog); the Add data command and
//   "Add more…" ask Main.qml for the file chooser (addFilesRequested).
// - The expanded chart (ExpandedChart) over it all, from Details' Expand
//   button or Enter on its chart. It closes by itself when Details has no
//   chart any more. The scatter plot has one of its own (ExpandedPlot).
// - Export (chart-design §7.4): the dialog (ExportDialog), opened by the button
//   in Details, by the expanded chart's, over which it opens, and by the Export
//   command; it asks Main.qml for the save dialog
//   (saveFileRequested). The scatter plot, a layer's marks and the statistics
//   of model runs have no such dialog, only the save dialog (savePlot,
//   saveMarks, saveStatistics).
// - A project layer's dialogs, which its menu in the Data panel asks for
//   (RenameDialog, UnitsDialog, ShiftDialog), and that of a layer of high-water
//   marks (ClassesDialog).
// - Sessions: their commands, and the questions before New, Open or Quit loses
//   work (UnsavedDialog) and before a save replaces what another program wrote
//   (ReplaceFileDialog). SessionCommands says when. Main.qml has the file
//   dialogs (openSessionRequested, sessionFileRequested).
// - The question before a quit while an export is saved (QuitDialog; decision
//   129), which Main.qml's window asks for as it closes.
// - The About, Settings, release notes and Keyboard shortcuts dialogs, and
//   the commands with their keys (ShellActions): what each command does is
//   here.
//
// Focus, when what holds it goes away (one rule, eight cases): a dismissed
// or expired toast gives it back to the item that had it before, else to
// the map (`focusFallback`); Details closing with the focus inside, and the
// first-run card's Dismiss, give it to the map; a part of Details that goes
// while Details stays, as the chart does for a fetch, gives it to the part in
// its place (Cancel, Retry, the chart); what Compare mode shows or hides gives
// it to the Compare button, which says so; the panel, as it closes, gives it to the
// Data button; a removed project layer gives it to the row in its place. A dialog
// gives it back to its opener; the expanded chart and the export dialog, whose
// opener may have gone with the chart, else to the map.
//
// Tab goes through the shell in that order: top row, Data button, panel, Details,
// first-run card, toasts, and then to the map's controls, which Main.qml puts
// after the shell. The items fill the window but only the cards take clicks: the
// rest reaches the map underneath.
Item {
    id: shell

    required property AppState appState
    // Where the focus goes when the item that had it is gone (a dismissed
    // toast's opener): the map. Main.qml sets it.
    property Item focusFallback: null
    // The commands, which the macOS menu bar shows too.
    readonly property ShellActions actions: ShellActions {
        // Not the chart of what waits behind a mark's card or a scatter plot; but
        // the export under way, whose Cancel is in the dialog.
        canOpenExport: shell.exportOffered && !shell.appState.fileSaver.pending && (details.hasSeries || shell.appState.fileSaver.busy)
        canCompare: shell.appState.comparePanel.count > 0
        canRefresh: details.visible && details.hasSeries && shell.cardShown.refreshNote === ""
        recentSessions: shell.appState.recentSessions
    }
    // The export dialog has something to do: a chart to export, or an export
    // under way to cancel.
    readonly property bool exportOffered: shell.appState.details.hasChart || shell.comparePanel.hasChart || shell.appState.fileSaver.busy
    readonly property ComparePanel comparePanel: shell.appState.comparePanel
    // What the card shows in either mode, and which of the two it does.
    readonly property StationShown stationShown: StationShown {
        details: shell.appState.details
    }
    readonly property CompareShown compareShown: CompareShown {
        panel: shell.comparePanel
    }
    readonly property CardShown cardShown: shell.comparePanel.comparing ? shell.compareShown : shell.stationShown
    // Whether the drawer is open (remembered).
    readonly property bool panelOpen: shell.appState.sidePanel.open
    // Help asked for the first-run card after it was dismissed.
    property bool firstRunCardRequested: false
    // The height the map keeps at the bottom right for the attribution:
    // Main.qml measures it. Details ends above it.
    property real mapBottomInset: 0
    // Who stands where beside Details: here, in Main.qml and on the map.
    readonly property MapLayout mapLayout: MapLayout {
        windowWidth: shell.width
        windowHeight: shell.height
        topRowBottom: topRow.y + topRow.height
        // Where the drawer is going, not where it is on the way.
        closedDrawerRight: drawer.x + drawer.closedSize.width
        drawerRight: drawer.x + (shell.panelOpen ? drawer.openSize : drawer.closedSize).width
        bottomInset: shell.mapBottomInset
        detailsOpen: details.visible
        detailsX: details.x
        detailsY: details.y
        detailsImplicitHeight: details.implicitHeight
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
    // The same for the station file of a run, which goes to addData.run.
    signal stationFileRequested
    // A session's file chooser, and its save dialog on `file` (SessionFileDialog):
    // Main.qml opens the platform's, whose answers go to
    // AppState.sessionCommands.
    signal openSessionRequested
    signal sessionFileRequested(file: url)
    // The save dialog of the FileSaver's proposal, on `file` and with
    // `nameFilter`: Main.qml opens the platform's (ExportFileDialog), which ends
    // the proposal.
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

    // Does what a project layer's menu asks for, one of ProjectMenu.LayerAction.
    function actOnLayer(action: int, layer: layerKey) {
        switch (action) {
        case ProjectMenu.Rename:
            return renameDialog.edit(layer);
        case ProjectMenu.Units:
            return unitsDialog.edit(layer);
        case ProjectMenu.Shift:
            return shiftDialog.edit(layer);
        case ProjectMenu.CompareAll:
            return allStationsDialog.compareAll(layer);
        case ProjectMenu.Classes:
            return classesDialog.edit(layer);
        case ProjectMenu.ScatterPlot:
            return shell.appState.hwmPlot.open(layer);
        case ProjectMenu.ExportMarks:
            return shell.saveMarks(layer);
        }
    }

    // Save the scatter plot that is open, in one of HwmExport.PlotFormat.
    function savePlot(format: int) {
        shell.askWhere(shell.appState.hwmExport.proposePlot(format), format === HwmExport.Png ? qsTr("PNG image (%1)").arg("*.png") : qsTr("PDF (%1)").arg("*.pdf"));
    }
    // Save a layer's high-water marks.
    function saveMarks(layer: layerKey) {
        shell.askWhere(shell.appState.hwmExport.proposeMarks(layer), qsTr("CSV (%1)").arg("*.csv"));
    }
    // Save the statistics of the runs beside the gauge that is shown.
    function saveStatistics() {
        shell.askWhere(shell.appState.comparisonExport.proposeStatistics(), qsTr("CSV (%1)").arg("*.csv"));
    }
    // Save the statistics of all stations of a run.
    function saveAllStations() {
        shell.askWhere(shell.appState.allStations.proposeStatistics(), qsTr("CSV (%1)").arg("*.csv"));
    }
    // Opens the save dialog on what is proposed as `file`. It is empty while
    // another file is being saved: the export dialog shows that one, with its
    // Cancel.
    function askWhere(file: url, nameFilter: string) {
        if (file.toString() !== "")
            shell.saveFileRequested(file, nameFilter);
        else if (shell.appState.fileSaver.busy)
            shell.openExport();
    }

    // Opens the export dialog, one at a time with its save dialog. Not every
    // platform's save dialog keeps the button in Details from being pressed;
    // and that is not disabled meanwhile, since it would lose the focus it gets
    // back.
    function openExport() {
        if (!shell.appState.fileSaver.pending)
            exportDialog.open();
    }

    // A command's dialog opens once the event that triggered it is
    // handled: a menu row's command runs while the menu still holds the
    // focus, and the dialog must give the focus back to where it was
    // before the menu opened. Save and Save as open none of ours at once: the
    // system's dialog, or a question after a look at the file.
    Connections {
        target: shell.actions.newSession

        function onTriggered() {
            Qt.callLater(shell.appState.sessionCommands.startNew);
        }
    }
    Connections {
        target: shell.actions.openSession

        function onTriggered() {
            shell.openSessionRequested();
        }
    }
    Connections {
        target: shell.actions

        function onRecentChosen(session: recentSession) {
            Qt.callLater(shell.appState.sessionCommands.openRecent, session);
        }
    }
    Connections {
        target: shell.actions.clearRecent

        function onTriggered() {
            shell.appState.recentSessions.clear();
        }
    }
    Connections {
        target: shell.actions.saveSession

        function onTriggered() {
            shell.appState.sessionCommands.save();
        }
    }
    Connections {
        target: shell.actions.saveSessionAs

        function onTriggered() {
            shell.appState.sessionCommands.saveAs();
        }
    }
    Connections {
        target: shell.appState.sessionCommands

        function onSaveFileRequested(proposed: url) {
            shell.sessionFileRequested(proposed);
        }
    }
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
        target: shell.actions.refresh

        function onTriggered() {
            shell.cardShown.refresh();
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
    // The action of the toast that says why the Mapbox style picked is not
    // shown (MapSettings).
    Connections {
        target: shell.appState.mapSettings

        function onSettingsRequested() {
            shell.openSettings("map");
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

    // The drawer: the Data button and, while open, the panel, as one surface.
    Card {
        id: drawer

        // Closes the panel; the focus, if it was inside, goes to the button.
        function closePanel() {
            const focusInside = shell.Window.activeFocusItem !== null && ItemTree.encloses(sidePanel, shell.Window.activeFocusItem);
            shell.appState.sidePanel.setOpen(false);
            if (focusInside)
                dataButton.forceActiveFocus(Qt.TabFocusReason);
        }

        objectName: "drawer"
        anchors.left: topRow.left
        anchors.top: topRow.bottom
        anchors.topMargin: Tokens.space2
        readonly property size closedSize: Qt.size(Tokens.dataButtonWidth + 2 * Tokens.space2, Tokens.dataButtonHeight + 2 * Tokens.space2)
        readonly property size openSize: Qt.size(Tokens.sidePanelWidth, shell.mapLayout.aboveControls - drawer.y)
        readonly property DrawerMotion motion: DrawerMotion {
            open: shell.panelOpen
        }

        width: drawer.motion.between(drawer.closedSize.width, drawer.openSize.width)
        height: drawer.motion.between(drawer.closedSize.height, drawer.openSize.height)
        padding: 0
        // The button and the panel speak for themselves.
        Accessible.ignored: true
        Keys.onEscapePressed: event => {
            if (shell.panelOpen)
                drawer.closePanel();
            else
                event.accepted = false;
        }

        contentItem: Item {
            // The page has its final size while the card grows.
            clip: drawer.motion.growth < 1

            // First in the Tab order, over the panel, whose header it is.
            DataButton {
                id: dataButton

                objectName: "dataButton"
                z: 1
                x: Tokens.space2
                y: drawer.motion.between(Tokens.space2, sidePanel.topPadding)
                motion: drawer.motion
                projects: shell.appState.projectLayers.count
                onClicked: {
                    if (shell.panelOpen)
                        drawer.closePanel();
                    else
                        shell.appState.sidePanel.setOpen(true);
                }
            }

            SidePanel {
                id: sidePanel

                objectName: "sidePanel"
                visible: shell.panelOpen || drawer.motion.pageOpacity > 0
                opacity: drawer.motion.pageOpacity
                x: -Tokens.space2 * (1 - drawer.motion.pageArrived)
                width: Tokens.sidePanelWidth
                height: drawer.openSize.height
                title: dataButton.text
                onHideRequested: drawer.closePanel()

                DataPanel {
                    objectName: "dataPanel"
                    networks: shell.appState.stationLayers.networkTree
                    projectLayers: shell.appState.projectLayers
                    // Once the menu has closed and given the focus back.
                    onActionRequested: (action, layer) => Qt.callLater(shell.actOnLayer, action, layer)
                    onMarkRequested: (layer, hwmClass) => shell.appState.hwmWalk.showNext(layer, hwmClass)
                }

                footer: Button {
                    objectName: "addDataButton"
                    Layout.fillWidth: true
                    variant: Button.Primary
                    glyph: Icons.add
                    text: shell.actions.addData.text
                    enabled: shell.actions.addData.enabled
                    onClicked: shell.actions.addData.trigger()
                }
            }
        }
    }

    CardMotion {
        card: details
        away: Qt.point(Tokens.space6, 0)
        goesBack: true
        // The station is gone from it at once: an empty card fades.
        standIn: Component {
            RaisedSurface {
                elevation: Tokens.elevationCard
            }
        }
    }
    CardMotion {
        card: firstRunCard
        away: Qt.point(0, Tokens.space2)
    }

    DetailsFrame {
        id: details

        objectName: "detailsFrame"
        anchors.right: topRow.right
        anchors.top: topRow.bottom
        anchors.topMargin: Tokens.space2
        height: shell.mapLayout.heightOf(details.implicitHeight - details.growth.cardLag)
        visible: shell.appState.selection.active || shell.appState.comparePanel.comparing || shell.appState.hwmPlot.active
        selection: shell.appState.selection
        details: shell.appState.details
        comparePanel: shell.appState.comparePanel
        hwmCard: shell.appState.hwmCard
        hwmPlot: shell.appState.hwmPlot
        alsoHere: shell.appState.alsoHere
        favorites: shell.appState.favorites
        exportOffered: shell.exportOffered
        expandOffered: details.mode === DetailsFrame.Plot ? shell.appState.hwmPlot.lines.plotted : shell.cardShown.hasChart
        refreshNote: shell.cardShown.refreshNote
        plotsHeight: {
            switch (details.mode) {
            case DetailsFrame.Compare:
                return compareContent.plotsHeight;
            case DetailsFrame.Station:
                return detailsPanel.plotsHeight;
            default:
                return 0;
            }
        }
        focusFallback: shell.focusFallback
        // Compare has no one item to act on: its button has it, as when what the
        // card shows changes (below).
        contentFocus: {
            switch (details.mode) {
            case DetailsFrame.Station:
                return detailsPanel.mainItem;
            case DetailsFrame.Plot:
                return hwmPlotCard.mainItem;
            default:
                return details.modeButton;
            }
        }
        onExpandRequested: {
            if (details.mode === DetailsFrame.Plot)
                expandedPlot.open();
            else
                expandedChart.open();
        }
        onExportRequested: shell.openExport()
        onSavePlotRequested: format => shell.savePlot(format)
        onSaveMarksRequested: shell.saveMarks(shell.appState.hwmPlot.layer)
        onRefreshRequested: shell.cardShown.refresh()
        onClearCompareRequested: byKeyboard => compareContent.clear(byKeyboard)
        pinned: [
            QueryBar {
                id: queryBar

                objectName: "queryBar"
                Layout.fillWidth: true
                visible: details.mode === DetailsFrame.Station
                query: shell.appState.query
                display: shell.appState.displaySetting
                shownName: shell.appState.details.seriesTitle
            },
            CompareBar {
                id: compareBar

                objectName: "compareBar"
                Layout.fillWidth: true
                visible: details.mode === DetailsFrame.Compare
                panel: shell.appState.comparePanel
                display: shell.appState.displaySetting
                onMeasureChosen: index => compareContent.showMeasure(index)
            }
        ]

        DetailsPanel {
            id: detailsPanel

            objectName: "detailsPanel"
            Layout.fillWidth: true
            visible: details.mode === DetailsFrame.Station
            details: shell.appState.details
            chartName: shell.stationShown.chartName
            lag: details.growth.plotsLag
            display: shell.appState.displaySetting
            chartExpanded: expandedChart.visible
            comparison: shell.appState.comparisonCard
            // Where the card is as high as it can be.
            roomBelow: shell.mapLayout.heightOf(shell.height) - details.contentTop - Tokens.space2
            onSettingsRequested: section => shell.openSettings(section)
            onExpandRequested: expandedChart.open()
            onMeasuresRequested: measuresDialog.open()
        }

        HwmPanel {
            objectName: "hwmPanel"
            Layout.fillWidth: true
            visible: details.mode === DetailsFrame.Mark
            mark: shell.appState.hwmCard
            onPlotRequested: shell.appState.hwmPlot.openSelected()
        }

        HwmPlotCard {
            id: hwmPlotCard

            objectName: "hwmPlotCard"
            Layout.fillWidth: true
            visible: details.mode === DetailsFrame.Plot
            panel: shell.appState.hwmPlot
            plotExpanded: expandedPlot.visible
            onExpandRequested: {
                if (details.expandOffered)
                    expandedPlot.open();
            }
        }

        CompareContent {
            id: compareContent

            objectName: "compareContent"
            Layout.fillWidth: true
            visible: details.mode === DetailsFrame.Compare
            panel: shell.appState.comparePanel
            chartName: shell.compareShown.chartName
            lag: details.growth.plotsLag
            display: shell.appState.displaySetting
            chartExpanded: expandedChart.visible
            onSettingsRequested: section => shell.openSettings(section)
            onExpandRequested: expandedChart.open()
        }
    }

    // What the card shows changes under the focus, by a row's Ctrl Enter for
    // one: the button that says so has it then.
    Instantiator {
        model: [queryBar, compareBar, detailsPanel, compareContent, hwmPlotCard]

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
        // Beside Details or under a short one. Where they would meet, the card
        // waits.
        readonly property bool clearOfDetails: !details.visible || firstRunCard.x + firstRunCard.width <= details.x || firstRunCard.y >= details.y + details.height
        visible: (shell.appState.firstRun.shown || shell.firstRunCardRequested) && firstRunCard.clearOfDetails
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
        x: shell.mapLayout.toastsCenter - toasts.width / 2
        anchors.bottom: parent.bottom
        anchors.bottomMargin: shell.height - shell.mapLayout.aboveControls
        maximumToastWidth: shell.mapLayout.toastsMaximumWidth
        notifications: shell.appState.notifications
        focusFallback: shell.focusFallback
    }

    AddDataDialog {
        id: addDataDialog

        addData: shell.appState.addData
        onAddMoreRequested: shell.addFilesRequested()
        onStationFileRequested: shell.stationFileRequested()
    }

    // Drops land anywhere, over any card or dialog: in the popups' overlay.
    AddDataDropArea {
        parent: shell.popupOverlay
        addData: shell.appState.addData
    }

    ExpandedChart {
        id: expandedChart

        readonly property bool ready: shell.cardShown.hasChart

        objectName: "expandedChart"
        comparing: shell.comparePanel.comparing
        title: shell.cardShown.title
        subtitle: shell.cardShown.subtitle
        glyph: shell.cardShown.glyph
        chartName: shell.cardShown.chartName
        chart: shell.cardShown.chart
        focusFallback: shell.focusFallback
        exportOffered: shell.exportOffered
        onExportRequested: shell.openExport()
        comparison: shell.comparePanel.comparing ? null : shell.appState.comparisonCard
        onMeasuresRequested: measuresDialog.open()
        // After this signal's other slots: what opened it is hidden or disabled
        // by then, and closing sees that it cannot have the focus back.
        onReadyChanged: {
            if (!expandedChart.ready)
                Qt.callLater(expandedChart.close);
        }
    }

    ExpandedPlot {
        id: expandedPlot

        objectName: "expandedPlotDialog"
        panel: shell.appState.hwmPlot
        focusFallback: shell.focusFallback
        onClassesRequested: shell.actOnLayer(ProjectMenu.Classes, shell.appState.hwmPlot.layer)
        onSavePlotRequested: format => shell.savePlot(format)
        onSaveMarksRequested: shell.saveMarks(shell.appState.hwmPlot.layer)
    }
    // A mark was selected, or the layer has gone; after this signal's other
    // slots, as the expanded chart.
    Connections {
        target: shell.appState.hwmPlot

        function onActiveChanged() {
            if (!shell.appState.hwmPlot.active)
                Qt.callLater(expandedPlot.close);
        }
    }

    // The dialogs of a project layer's menu (ProjectMenu).
    RenameDialog {
        id: renameDialog

        layers: shell.appState.projectLayers
        focusFallback: shell.focusFallback
    }
    UnitsDialog {
        id: unitsDialog

        form: shell.appState.unitsForm
        focusFallback: shell.focusFallback
    }
    ShiftDialog {
        id: shiftDialog

        form: shell.appState.shiftForm
        focusFallback: shell.focusFallback
    }
    ClassesDialog {
        id: classesDialog

        form: shell.appState.hwmClassesForm
        focusFallback: shell.focusFallback
    }

    MeasuresDialog {
        id: measuresDialog

        card: shell.appState.comparisonCard
        focusFallback: shell.focusFallback
        onExportRequested: shell.saveStatistics()
    }
    AllStationsDialog {
        id: allStationsDialog

        stations: shell.appState.allStations
        focusFallback: shell.focusFallback
        onExportRequested: shell.saveAllStations()
    }
    // What a button beside a run or a station that has no numbers asks for. The
    // event that pressed it is handled first: the dialog gives the focus back to
    // it.
    Connections {
        target: shell.appState.allStations

        function onUnitsRequested(layer: layerKey) {
            Qt.callLater(shell.actOnLayer, ProjectMenu.Units, layer);
        }
        function onShiftRequested(layer: layerKey) {
            Qt.callLater(shell.actOnLayer, ProjectMenu.Shift, layer);
        }
    }
    Connections {
        target: shell.appState.comparisonCard

        function onUnitsRequested(layer: layerKey) {
            Qt.callLater(shell.actOnLayer, ProjectMenu.Units, layer);
        }
        function onShiftRequested(layer: layerKey) {
            Qt.callLater(shell.actOnLayer, ProjectMenu.Shift, layer);
        }
    }

    ExportDialog {
        id: exportDialog

        exporter: shell.appState.exporter
        saver: shell.appState.fileSaver
        details: shell.appState.details
        // Its stations may still load: the dialog says of each what it lacks.
        compareChart: shell.comparePanel.count > 0 ? shell.comparePanel.chart : null
        // As short as a station's name: six names would set the dialog's width.
        compareName: shell.comparePanel.count === 1 ? shell.comparePanel.memberNames : qsTr("%1 stations").arg(shell.comparePanel.count)
        comparing: shell.comparePanel.comparing
        // The expanded chart it was opened from may close under it.
        focusFallback: shell.focusFallback
        onSaveRequested: (file, nameFilter) => shell.saveFileRequested(file, nameFilter)
    }

    // Above any dialog that is open as it opens. One that opens later covers it
    // in turn (Add data, for a file dropped or opened from the system) and gives
    // it the focus back.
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

    // Above what is open, as QuitDialog.
    UnsavedDialog {
        session: shell.appState.sessionCommands
        guard: shell.appState.quitGuard
        focusFallback: quitDialog.focusFallback
    }
    ReplaceFileDialog {
        session: shell.appState.sessionCommands
        focusFallback: quitDialog.focusFallback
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
