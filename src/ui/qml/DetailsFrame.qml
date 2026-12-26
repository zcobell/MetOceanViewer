// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The Details panel's frame (docs/gui-design.md §4.7, §6.6), on the right
// while a station is selected, and in Compare mode with or without one
// (docs/chart-design.md §7.3). Its header is the selected station's
// (Details): the provider's badge, the provider and station type, the
// name, the id and position; then the favorite star (a check box: whether
// the station is a favorite, Favorites), Export, which asks for the
// export dialog, Expand, which asks for the chart over the window, once there
// is one, and Close, which clears the selection. In Compare mode the header is
// the set's, without the star, and Close ends the mode too. The Compare button
// is there in both, with the number of compared stations. Under the header, `pinned`
// (the Shell's QueryBar), which never scrolls. Its content is the items
// declared inside it (a default content slot): the Shell puts the DetailsPanel
// there. The content scrolls under the header and the pinned item when the
// frame is shorter than it.
//
// When it hides with the focus inside (Close, or the selection cleared
// elsewhere), the focus goes to `focusFallback`, the map (FocusReturn).
Card {
    id: frame

    // The badge's color and glyph: the source's row of Tokens.sourceStyles, or
    // Compare mode's own.
    readonly property var sourceStyle: frame.comparing ? ({
            color: Tokens.textAccent,
            glyph: Icons.stacked_line_chart
        }) : Tokens.sourceStyle(frame.details.sourceToken, frame.details.sourceSlot)
    readonly property bool comparing: frame.comparePanel?.comparing ?? false

    required property Selection selection
    required property Details details
    // Compare mode: the frame shows the compared stations. Without a panel
    // there is no such mode, and no button for it.
    property ComparePanel comparePanel: null
    // The star's favorites; without them the star is disabled.
    property Favorites favorites: null
    // Where the focus goes when Compare mode's or Station mode's content hides
    // with it.
    readonly property alias modeButton: compareButton
    // There is something to export, or an export to cancel: its button is
    // enabled.
    property bool exportOffered: false
    // Where the focus goes when the frame hides with it.
    property Item focusFallback: null
    // The content, under the header.
    default property alias content: slot.data
    // Pinned under the header, above the content: the Details bar.
    property alias pinned: pinnedSlot.data
    // There is a chart to show over the window.
    property bool expandOffered: false

    // Expand was pressed.
    signal expandRequested
    // The export button was pressed: the Shell opens the export dialog.
    signal exportRequested

    implicitWidth: Tokens.detailsPanelWidth
    padding: Tokens.space5
    Accessible.name: frame.comparing ? qsTr("Compare") : qsTr("Details")

    // Set, not declared as a child: a child of this file would go to the
    // content slot.
    contentItem: ColumnLayout {
        spacing: Tokens.space4

        RowLayout {
            Layout.fillWidth: true
            spacing: Tokens.space3

            Rectangle {
                Layout.alignment: Qt.AlignTop
                implicitWidth: Tokens.detailsBadgeSize
                implicitHeight: Tokens.detailsBadgeSize
                radius: Tokens.radiusMedium
                color: Qt.alpha(frame.sourceStyle.color, Tokens.dark ? 0.22 : 0.12)

                Icon {
                    anchors.centerIn: parent
                    glyph: frame.sourceStyle.glyph
                    filled: true
                    color: frame.sourceStyle.color
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2

                SectionHeading {
                    objectName: "detailsProvider"
                    Layout.fillWidth: true
                    text: frame.comparing ? qsTr("Compare · %1 of %2 stations").arg(frame.comparePanel.count).arg(frame.comparePanel.capacity) : frame.details.stationType === "" ? frame.details.sourceName : qsTr("%1 · %2").arg(frame.details.sourceName).arg(frame.details.stationType)
                    Accessible.role: Accessible.StaticText
                }

                TextLabel {
                    objectName: "detailsStationName"
                    Layout.fillWidth: true
                    text: frame.comparing ? frame.comparePanel.title : frame.details.stationName
                    font.pixelSize: Tokens.titleSize
                    font.weight: Tokens.weightSemiBold
                    Accessible.role: Accessible.Heading
                }

                // The compared stations' names; one line, as the rows under it
                // have each in full.
                TextLabel {
                    objectName: "detailsMemberNames"
                    Layout.fillWidth: true
                    visible: frame.comparing && text !== ""
                    text: frame.comparePanel?.memberNames ?? ""
                    color: Tokens.textSecondary
                    font.pixelSize: Tokens.labelSize
                    Accessible.ignored: true
                }

                NumberLabel {
                    Layout.fillWidth: true
                    visible: !frame.comparing
                    text: frame.details.position === "" ? frame.details.stationId : qsTr("%1  ·  %2").arg(frame.details.stationId).arg(frame.details.position)
                    color: Tokens.textSecondary
                    font.pixelSize: Tokens.labelSize
                }
            }

            RowLayout {
                Layout.alignment: Qt.AlignTop
                spacing: 0

                IconButton {
                    id: star

                    objectName: "favoriteButton"
                    visible: !frame.comparing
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

                // Compare mode on or off. Off, without a selected station, there
                // is nothing to show, and the card closes.
                IconButton {
                    id: compareButton

                    objectName: "compareButton"
                    visible: frame.comparePanel !== null
                    glyph: Icons.stacked_line_chart
                    checkable: true
                    badge: frame.comparePanel?.count ?? 0
                    text: !frame.comparing ? qsTr("Compare") : frame.selection.active ? qsTr("Back to %1").arg(frame.details.stationName) : qsTr("Leave compare")
                    Accessible.description: qsTr("%1 compared").arg(compareButton.badge)
                    onToggled: {
                        frame.comparePanel.comparing = compareButton.checked;
                    }

                    // Not a plain binding, which a click would break.
                    Binding {
                        compareButton.checked: frame.comparing
                    }
                }

                IconButton {
                    objectName: "downloadDataButton"
                    glyph: Icons.download
                    text: qsTr("Export data")
                    enabled: frame.exportOffered
                    onClicked: frame.exportRequested()
                }

                IconButton {
                    objectName: "expandButton"
                    glyph: Icons.open_in_full
                    text: qsTr("Expand chart")
                    enabled: frame.expandOffered
                    onClicked: frame.expandRequested()
                }

                IconButton {
                    objectName: "detailsCloseButton"
                    glyph: Icons.close
                    text: frame.comparing ? qsTr("Close compare") : qsTr("Close details")
                    onClicked: {
                        if (frame.comparePanel)
                            frame.comparePanel.close();
                        else
                            frame.selection.clear();
                    }
                }
            }
        }

        // What is pinned sets Layout.fillWidth to span the frame.
        ColumnLayout {
            id: pinnedSlot

            Layout.fillWidth: true
            visible: pinnedSlot.children.length > 0
            spacing: Tokens.space2
        }

        // The content scrolls when the Shell's cap leaves it less height
        // than it asks. It is clipped a little outside the content, whose
        // controls and chart have their focus rings around them.
        Flickable {
            id: scroller

            readonly property int ringRoom: Tokens.space1 + Tokens.focusRingWidth

            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: -scroller.ringRoom
            Layout.rightMargin: -scroller.ringRoom
            implicitHeight: slot.implicitHeight
            contentWidth: width
            contentHeight: slot.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            interactive: scroller.contentHeight > scroller.height

            ColumnLayout {
                id: slot

                x: scroller.ringRoom
                width: scroller.width - 2 * scroller.ringRoom
                spacing: Tokens.space4
            }
        }
    }

    readonly property FocusReturn focusReturn: FocusReturn {
        area: frame
        fallback: frame.focusFallback
    }
}
