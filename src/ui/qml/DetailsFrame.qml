// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The Details panel's frame (docs/gui-design.md §4.7, §6.6), on the right
// while a station is selected. Its header is the selected station's
// (Details): the provider's badge, the provider and station type, the
// name, the id and position; then the favorite star (a check box: whether
// the station is a favorite, Favorites), Export, which asks for the
// export dialog, Expand, which asks for the chart over the window, once there
// is one, and Close, which clears the selection. Under the header, `pinned`
// (the Shell's QueryBar), which never scrolls. Its content is the items
// declared inside it (a default content slot): the Shell puts the DetailsPanel
// there. The content scrolls under the header and the pinned item when the
// frame is shorter than it.
//
// When it hides with the focus inside (Close, or the selection cleared
// elsewhere), the focus goes to `focusFallback`, the map (FocusReturn). When
// only the item with the focus goes, as the chart does for a fetch, the focus
// stays in the frame: on `contentFocus`, else on Close.
Card {
    id: frame

    // The badge's color and glyph: the source's row of Tokens.sourceStyles.
    readonly property var sourceStyle: Tokens.sourceStyle(frame.details.sourceToken, frame.details.sourceSlot)

    required property Selection selection
    required property Details details
    // The star's favorites; without them the star is disabled.
    property Favorites favorites: null
    // There is something to export, or an export to cancel: its button is
    // enabled.
    property bool exportOffered: false
    // Where the focus goes when the frame hides with it.
    property Item focusFallback: null
    // The content's item to go on from when the one with the focus is gone; null
    // while it has none.
    property Item contentFocus: null
    // The content, under the header.
    default property alias content: slot.data
    // Pinned under the header, above the content: the Details bar.
    property alias pinned: pinnedSlot.data

    // Expand was pressed.
    signal expandRequested
    // The export button was pressed: the Shell opens the export dialog.
    signal exportRequested

    implicitWidth: Tokens.detailsPanelWidth
    padding: Tokens.space5
    Accessible.name: qsTr("Details")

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
                    text: frame.details.stationType === "" ? frame.details.sourceName : qsTr("%1 · %2").arg(frame.details.sourceName).arg(frame.details.stationType)
                    Accessible.role: Accessible.StaticText
                }

                TextLabel {
                    objectName: "detailsStationName"
                    Layout.fillWidth: true
                    text: frame.details.stationName
                    font.pixelSize: Tokens.titleSize
                    font.weight: Tokens.weightSemiBold
                    Accessible.role: Accessible.Heading
                }

                NumberLabel {
                    Layout.fillWidth: true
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
                    enabled: frame.details.hasChart
                    onClicked: frame.expandRequested()
                }

                IconButton {
                    id: closeButton

                    objectName: "detailsCloseButton"
                    glyph: Icons.close
                    text: qsTr("Close details")
                    onClicked: frame.selection.clear()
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
        inside: frame.contentFocus ?? closeButton
    }
}
