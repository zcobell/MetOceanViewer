// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The Details card, on the right while a station or a high-water mark is
// selected, and in Compare mode and for a scatter plot with or without one. Its
// header names what the content is of: the station (StationHeading), the
// selected mark (HwmHeading), the scatter plot of a layer of marks
// (HwmPlotHeading), or the compared stations (CompareHeading): `mode` says which,
// and each part of the frame the modes that it is for.
//
// Beside it are buttons. Stations and Compare have Compare, with the number of
// compared stations; Refresh, which fetches what is shown again; and Export,
// which asks for the export dialog. They and the scatter plot have Expand, which
// asks for the chart or the plot over the window, once there is one. The scatter
// plot has the way back to what is selected. All have Close, which clears the
// selection and ends Compare mode and the plot; a mark has nothing else. The
// favorite star is the station's alone. In its place Compare mode has the button
// that takes every station out, once there are two (at one, the row's cross does
// the same).
//
// Under the header is `pinned`, which never scrolls: the Shell's QueryBar, or
// CompareBar. The items declared inside the frame are its content: the Shell's
// DetailsPanel, or CompareContent. It scrolls under the header and what is
// pinned when the frame is shorter than it.
//
// When it hides with the focus inside (Close, or the selection cleared
// elsewhere), the focus goes to `focusFallback`, the map (FocusReturn). When
// only the item with the focus goes, as the chart does for a fetch, the focus
// stays in the frame: on `contentFocus`, else on Close.
Card {
    id: frame

    // What the card is of. Compare and the plot end each other (HwmPlotPanel); a
    // plot that opens is active before the comparison has ended, so it is asked
    // first.
    enum Mode {
        Station,
        Mark,
        Compare,
        Plot
    }
    readonly property bool hasSeries: frame.mode === DetailsFrame.Station || frame.mode === DetailsFrame.Compare
    readonly property int mode: {
        if (frame.hwmPlot?.active ?? false)
            return DetailsFrame.Plot;
        if (frame.comparePanel?.comparing ?? false)
            return DetailsFrame.Compare;
        return frame.hwmCard?.active ? DetailsFrame.Mark : DetailsFrame.Station;
    }
    // Where Compare and the plot go back to; none without a selection.
    readonly property string selectedName: frame.hwmCard?.active ? frame.hwmCard.title : frame.details.stationName

    required property Selection selection
    required property Details details
    // Compare mode: the frame shows the compared stations. Without a panel
    // there is no such mode, and no button for it.
    property ComparePanel comparePanel: null
    // The selected high-water mark; null for a frame of stations only.
    property HwmCard hwmCard: null
    // The scatter plot of a layer of marks; null for a frame without one.
    property HwmPlotPanel hwmPlot: null
    // The other stations at the selected one's place; null shows none.
    property AlsoHere alsoHere: null
    // The star's favorites; without them the star is disabled.
    property Favorites favorites: null
    // Where the focus goes when Compare mode's or Station mode's content hides
    // with it.
    readonly property Item modeButton: frame.hasSeries ? compareButton : closeButton
    // There is something to export, or an export to cancel: its button is
    // enabled.
    property bool exportOffered: false
    // Why there is nothing to refresh now; empty when there is.
    property string refreshNote: ""
    // Where the focus goes when the frame hides with it.
    property Item focusFallback: null
    // The content's item to go on from when the one with the focus is gone; null
    // while it has none.
    property Item contentFocus: null
    // The content, under the header.
    default property alias content: slot.data
    // Pinned under the header, above the content: the Details bar.
    property alias pinned: pinnedSlot.data
    // There is a chart to show over the window.
    property bool expandOffered: false
    // The height of the plots in the content, 0 without a chart: they give way
    // while the card grows.
    property real plotsHeight: 0
    // Where the content begins, from the card's top.
    readonly property real contentTop: frame.padding + scroller.y + scroller.room
    // How far the card's lower edge and what stands under the plots still are
    // from their places. The card is `cardLag` shorter than it asks to be.
    readonly property CardGrowth growth: CardGrowth {
        cardHeight: frame.implicitHeight
        plotsHeight: frame.plotsHeight
        steady: frame.visible && own.drawn
    }

    // Expand was pressed.
    signal expandRequested
    // Refresh was pressed, once however fast it was pressed again.
    signal refreshRequested
    // The export button was pressed: the Shell opens the export dialog.
    signal exportRequested
    // As HwmExportButton's, of the scatter plot.
    signal savePlotRequested(int format)
    signal saveMarksRequested
    // All compared stations are to go. `byKeyboard`: the button's ring showed.
    signal clearCompareRequested(bool byKeyboard)

    implicitWidth: Tokens.detailsPanelWidth
    padding: Tokens.space5
    Accessible.name: frame.mode === DetailsFrame.Compare ? qsTr("Compare") : frame.mode === DetailsFrame.Plot ? qsTr("Scatter plot") : qsTr("Details")

    readonly property QtObject painted: QtObject {
        id: own

        // A frame has shown the card since it opened.
        property bool drawn: false

        function show() {
            own.drawn = frame.visible;
        }
    }
    onVisibleChanged: own.drawn = false
    readonly property Connections frames: Connections {
        target: frame.Window.window
        enabled: frame.visible && !own.drawn

        // On this thread, before the frame is laid out; the call comes after it.
        // frameSwapped comes from the render thread, and QML leaks an object for
        // each signal it handles from another thread.
        function onAfterAnimating() {
            Qt.callLater(own.show);
        }
    }

    // Set, not declared as a child: a child of this file would go to the
    // content slot.
    contentItem: ColumnLayout {
        spacing: Tokens.space4

        RowLayout {
            Layout.fillWidth: true
            spacing: Tokens.space3

            StationHeading {
                objectName: "stationHeading"
                Layout.fillWidth: true
                visible: frame.mode === DetailsFrame.Station
                details: frame.details
            }

            Loader {
                Layout.fillWidth: true
                active: frame.mode === DetailsFrame.Mark
                visible: active
                sourceComponent: HwmHeading {
                    objectName: "hwmHeading"
                    mark: frame.hwmCard
                }
            }

            Loader {
                Layout.fillWidth: true
                active: frame.mode === DetailsFrame.Compare
                visible: active
                sourceComponent: CompareHeading {
                    objectName: "compareHeading"
                    panel: frame.comparePanel
                }
            }

            Loader {
                Layout.fillWidth: true
                active: frame.mode === DetailsFrame.Plot
                visible: active
                sourceComponent: HwmPlotHeading {
                    objectName: "hwmPlotHeading"
                    panel: frame.hwmPlot
                }
            }

            RowLayout {
                Layout.alignment: Qt.AlignTop
                spacing: 0

                IconButton {
                    id: star

                    objectName: "favoriteButton"
                    visible: frame.mode === DetailsFrame.Station
                    glyph: Icons.star
                    checkable: true
                    // Outline, or filled when the station is a favorite.
                    fillsWhenChecked: true
                    filledColor: Tokens.warning
                    text: qsTr("Favorite")
                    enabled: frame.favorites?.selectedCanBeFavorite ?? false
                    checked: frame.favorites?.selectedIsFavorite ?? false
                    onToggled: {
                        frame.favorites?.toggleSelected();
                        // The click broke the binding; the favorites say
                        // (a full list adds nothing).
                        star.checked = Qt.binding(() => frame.favorites?.selectedIsFavorite ?? false);
                    }
                }

                IconButton {
                    id: clearButton

                    readonly property int stations: frame.comparePanel?.count ?? 0

                    objectName: "compareClearButton"
                    visible: frame.mode === DetailsFrame.Compare && clearButton.stations >= 2
                    glyph: Icons.playlist_remove
                    text: qsTr("Remove all %1 stations from compare").arg(clearButton.stations)
                    onClicked: frame.clearCompareRequested(clearButton.visualFocus)
                }

                // Compare mode on or off. Off, without a selected station, there
                // is nothing to show, and the card closes.
                IconButton {
                    id: compareButton

                    objectName: "compareButton"
                    visible: frame.comparePanel !== null && frame.hasSeries
                    glyph: Icons.stacked_line_chart
                    checkable: true
                    badge: frame.comparePanel?.count ?? 0
                    text: frame.mode !== DetailsFrame.Compare ? qsTr("Compare") : frame.selection.active ? qsTr("Back to %1").arg(frame.selectedName) : qsTr("Leave compare")
                    Accessible.description: qsTr("%1 compared").arg(compareButton.badge)
                    onToggled: {
                        frame.comparePanel.comparing = compareButton.checked;
                    }

                    // Not a plain binding, which a click would break.
                    Binding {
                        compareButton.checked: frame.mode === DetailsFrame.Compare
                    }
                }

                IconButton {
                    objectName: "backButton"
                    visible: frame.mode === DetailsFrame.Plot && frame.selection.active
                    glyph: Icons.arrow_back
                    text: qsTr("Back to %1").arg(frame.selectedName)
                    onClicked: frame.hwmPlot.close()
                }

                IconButton {
                    objectName: "refreshButton"
                    visible: frame.hasSeries
                    glyph: Icons.refresh
                    text: qsTr("Refresh")
                    unavailableReason: frame.refreshNote
                    onRequested: frame.refreshRequested()
                    // The second click of a double click is no other press.
                    onDoubleClicked: {}
                }

                IconButton {
                    objectName: "downloadDataButton"
                    visible: frame.hasSeries
                    glyph: Icons.download
                    text: qsTr("Export data")
                    enabled: frame.exportOffered
                    onClicked: frame.exportRequested()
                }

                Loader {
                    active: frame.hwmPlot !== null
                    visible: frame.mode === DetailsFrame.Plot
                    sourceComponent: HwmExportButton {
                        objectName: "exportPlotButton"
                        panel: frame.hwmPlot
                        onPlotRequested: format => frame.savePlotRequested(format)
                        onMarksRequested: frame.saveMarksRequested()
                    }
                }

                IconButton {
                    objectName: "expandButton"
                    visible: frame.mode !== DetailsFrame.Mark
                    glyph: Icons.open_in_full
                    text: frame.mode === DetailsFrame.Plot ? qsTr("Expand plot") : qsTr("Expand chart")
                    enabled: frame.expandOffered
                    onClicked: frame.expandRequested()
                }

                IconButton {
                    id: closeButton

                    objectName: "detailsCloseButton"
                    glyph: Icons.close
                    text: frame.mode === DetailsFrame.Compare ? qsTr("Close compare") : frame.mode === DetailsFrame.Plot ? qsTr("Close scatter plot") : qsTr("Close details")
                    onClicked: {
                        frame.hwmPlot?.close();
                        if (frame.comparePanel)
                            frame.comparePanel.close();
                        else
                            frame.selection.clear();
                    }
                }
            }
        }

        Loader {
            Layout.fillWidth: true
            active: frame.alsoHere !== null
            visible: frame.mode === DetailsFrame.Station && (frame.alsoHere?.rows.count ?? 0) > 0
            sourceComponent: AlsoHereRow {
                objectName: "alsoHereRow"
                alsoHere: frame.alsoHere
            }
        }

        // What is pinned sets Layout.fillWidth to span the frame.
        ColumnLayout {
            id: pinnedSlot

            Layout.fillWidth: true
            visible: pinnedSlot.children.length > 0 && frame.hasSeries
            spacing: Tokens.space2
        }

        // The content scrolls when the Shell's cap leaves it less height
        // than it asks.
        FocusScroller {
            id: scroller

            // The chart's ring stands off it.
            room: Tokens.space3
            lag: frame.growth.cardLag
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: -scroller.room

            ColumnLayout {
                id: slot

                spacing: Tokens.space4
            }
        }
    }

    // The progress of the station's refresh, in the room over the content: in
    // sight wherever that is scrolled to, and in no layout, so nothing moves for
    // it. Set, as the content item is.
    readonly property ProgressBar refreshProgress: ProgressBar {
        objectName: "detailsRefreshProgress"
        parent: scroller
        visible: frame.mode === DetailsFrame.Station && frame.details.refreshing
        x: scroller.room
        width: scroller.width - 2 * scroller.room
        // An empty bar would not show that anything is under way.
        indeterminate: !frame.details.progressKnown || frame.details.progressFraction === 0
        value: frame.details.progressFraction
        label: frame.details.progressText
    }

    readonly property FocusReturn focusReturn: FocusReturn {
        area: frame
        fallback: frame.focusFallback
        inside: frame.contentFocus ?? closeButton
    }
}
