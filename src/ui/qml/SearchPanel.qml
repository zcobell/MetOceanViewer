// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer.Design

// The station search's list under the search field (docs/gui-design.md
// §4.8, mockup A2's SearchDropdown): with an empty field the favorites,
// then the recents; with text the favorites that match it, then the other
// matches. The provider chip limits the matches; a line of the keys ends
// it. Each row's star adds or removes a favorite. The Shell places it under the search field; its
// keys arrive through the field, which keeps the focus (TopRow): ↑ ↓ move,
// Enter chooses, Ctrl Enter toggles the favorite, Shift Enter adds the station
// to compare, Esc closes. A click
// chooses a row, and moving the pointer over one makes it current. Rows are
// named to C++ by index only (§4.2).
Card {
    id: panel

    required property StationSearch search
    // The most the list may take before it scrolls.
    property real maximumListHeight: 400
    readonly property alias list: list
    readonly property alias scopeMenu: scopeMenu

    // Where the pointer was last seen over a row, in the panel's
    // coordinates; none before the first hover. A row made under a still
    // pointer (the panel shown, or each keystroke remaking the rows) gets a
    // hover too, which must not take the current row from the keys: only
    // a move from a point seen before does.
    property point lastPointer
    property bool pointerSeen: false

    // A row was chosen: the field closes the panel.
    signal chosen

    // The pointer is at (x, y) of `item`, over row `index`: the row becomes
    // current if the pointer moved there from where it was last seen.
    function pointerAt(item: Item, x: real, y: real, index: int) {
        const at = item.mapToItem(panel, x, y);
        const moved = panel.pointerSeen && (at.x !== panel.lastPointer.x || at.y !== panel.lastPointer.y);
        panel.lastPointer = at;
        panel.pointerSeen = true;
        if (moved)
            list.currentIndex = index;
    }

    function moveToFirst() {
        list.currentIndex = list.count > 0 ? 0 : -1;
    }

    function moveBy(step: int) {
        if (list.count === 0)
            return;
        list.currentIndex = Math.max(0, Math.min(list.count - 1, list.currentIndex + step));
        list.positionViewAtIndex(list.currentIndex, ListView.Contain);
    }

    // The list stays open, for the next one.
    function compareCurrent() {
        if (list.currentIndex >= 0)
            panel.search.addToCompare(list.currentIndex);
    }

    function chooseCurrent() {
        if (list.currentIndex < 0)
            return;
        panel.search.choose(list.currentIndex);
        panel.chosen();
    }

    function toggleCurrentFavorite() {
        const at = list.currentIndex;
        if (at < 0)
            return;
        // The station moves in or out of the favorites: the keys follow it.
        list.currentIndex = panel.search.toggleFavorite(at, at);
    }

    padding: Tokens.space2
    // A click inside leaves the focus in the field, which keeps the panel
    // open (a Pane takes the focus on a click by default).
    focusPolicy: Qt.NoFocus
    Accessible.ignored: true

    Column {
        width: parent.width
        spacing: Tokens.space1

        Item {
            width: parent.width
            height: Tokens.chipHeight

            SectionHeading {
                anchors.left: parent.left
                anchors.leftMargin: Tokens.space2
                anchors.verticalCenter: parent.verticalCenter
                text: panel.search.text.trim() === "" ? qsTr("Search") : panel.search.resultCount === 1 ? qsTr("1 match") : qsTr("%1 matches").arg(panel.search.resultCount)
            }

            Chip {
                id: chip

                objectName: "scopeChip"
                anchors.right: parent.right
                // The field keeps the focus: its keys drive the list.
                focusPolicy: Qt.NoFocus
                text: panel.search.scopeNames[panel.search.scopeIndex] + " ▾"
                Accessible.name: qsTr("Sources: %1").arg(panel.search.scopeNames[panel.search.scopeIndex])
                onClicked: scopeMenu.toggle()

                Menu {
                    id: scopeMenu

                    objectName: "scopeMenu"
                    y: parent.height + Tokens.space1
                    x: parent.width - scopeMenu.width
                }

                // One row per source the search can be limited to (All, each
                // provider, Projects: view::search_scopes), made at run time
                // (a Menu takes them through insertItem).
                Instantiator {
                    model: panel.search.scopeNames

                    delegate: MenuRow {
                        id: scopeRow

                        required property int index
                        required property string modelData

                        text: scopeRow.modelData
                        onTriggered: panel.search.scopeIndex = scopeRow.index
                    }
                    onObjectAdded: (index, row) => scopeMenu.insertItem(index, row as MenuRow)
                    onObjectRemoved: (index, row) => scopeMenu.removeItem(row as MenuRow)
                }
            }
        }

        ListView {
            id: list

            objectName: "searchList"
            width: parent.width
            height: Math.min(list.contentHeight, panel.maximumListHeight)
            clip: true
            model: panel.search.rows
            currentIndex: list.count > 0 ? 0 : -1
            boundsBehavior: Flickable.StopAtBounds
            highlightFollowsCurrentItem: false
            Accessible.role: Accessible.List
            Accessible.name: qsTr("Stations")

            // Favorites, Stations (the other matches) and Recent.
            section.property: "sectionTitle"
            section.delegate: Item {
                id: sectionItem

                required property string section

                width: list.width
                height: heading.implicitHeight + Tokens.space3

                SectionHeading {
                    id: heading

                    x: Tokens.space2
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: Tokens.space1
                    text: sectionItem.section
                }
            }

            delegate: Rectangle {
                id: row

                required property int index
                required property int section
                required property string name
                required property string stationId
                required property string source
                required property int paletteSlot
                required property string detail
                required property bool resolved
                required property bool favorite
                readonly property bool current: ListView.isCurrentItem
                readonly property bool recent: row.section === StationListModel.Recents

                width: list.width
                implicitHeight: row.detail !== "" ? Tokens.controlHeight + Tokens.space3 : Tokens.controlHeight
                radius: Tokens.radiusSmall
                color: row.current ? Tokens.surfaceHover : "transparent"
                opacity: row.resolved ? 1 : Tokens.disabledOpacity
                Accessible.role: Accessible.ListItem
                Accessible.name: `${row.name}, ${row.stationId}`
                Accessible.description: row.detail
                Accessible.selected: row.current

                MouseArea {
                    id: pointerArea

                    anchors.fill: parent
                    hoverEnabled: true
                    // Over the star the row stays as the keys left it.
                    function overStar(x: real, y: real): bool {
                        return starButton.contains(pointerArea.mapToItem(starButton, x, y));
                    }

                    onEntered: {
                        if (!pointerArea.overStar(pointerArea.mouseX, pointerArea.mouseY))
                            panel.pointerAt(pointerArea, pointerArea.mouseX, pointerArea.mouseY, row.index);
                    }
                    onPositionChanged: mouse => {
                        if (!pointerArea.overStar(mouse.x, mouse.y))
                            panel.pointerAt(pointerArea, mouse.x, mouse.y, row.index);
                    }
                    onClicked: {
                        list.currentIndex = row.index;
                        panel.chooseCurrent();
                    }
                }

                Icon {
                    id: badge

                    x: Tokens.space2
                    anchors.verticalCenter: parent.verticalCenter
                    visible: row.recent
                    glyph: Icons.history
                    color: Tokens.textTertiary
                }

                Rectangle {
                    id: dot

                    x: row.recent ? badge.x + badge.width + Tokens.space2 : Tokens.space2
                    anchors.verticalCenter: parent.verticalCenter
                    width: row.recent ? Tokens.space2 : Tokens.controlHeight - Tokens.space2
                    height: dot.width
                    radius: dot.width / 2
                    color: Tokens.sourceColor(row.source, row.paletteSlot)
                }

                Column {
                    anchors.left: dot.right
                    anchors.leftMargin: Tokens.space3
                    anchors.right: idLabel.left
                    anchors.rightMargin: Tokens.space3
                    anchors.verticalCenter: parent.verticalCenter

                    TextLabel {
                        width: parent.width
                        text: row.name
                        elide: Text.ElideRight
                        Accessible.ignored: true
                    }
                    TextLabel {
                        width: parent.width
                        visible: row.detail !== ""
                        text: row.detail
                        elide: Text.ElideRight
                        color: Tokens.textTertiary
                        font.pixelSize: Tokens.captionSize
                        Accessible.ignored: true
                    }
                }

                // Adds the station to the favorites or removes it, on any
                // row: it neither chooses the row nor takes the focus from
                // the field, so the panel stays open and the keys' row
                // stays. Ctrl Enter is its key. In one column at the row's
                // right edge, whatever the id's width.
                IconButton {
                    id: starButton

                    objectName: "rowStar"
                    anchors.right: parent.right
                    anchors.rightMargin: Tokens.space1
                    anchors.verticalCenter: parent.verticalCenter
                    focusPolicy: Qt.NoFocus
                    checkable: true
                    fillsWhenChecked: true
                    filledColor: Tokens.warning
                    glyph: Icons.star
                    text: qsTr("Favorite %1").arg(row.name)
                    checked: row.favorite
                    onToggled: {
                        // The station moves in or out of the favorites: the
                        // keys' row follows its station.
                        const current = panel.search.toggleFavorite(row.index, list.currentIndex);
                        // The click broke the binding; the favorites say
                        // (a full list adds nothing).
                        starButton.checked = Qt.binding(() => row.favorite);
                        list.currentIndex = current;
                    }
                }

                NumberLabel {
                    id: idLabel

                    objectName: "rowId"
                    anchors.right: starButton.left
                    anchors.rightMargin: Tokens.space1
                    anchors.verticalCenter: parent.verticalCenter
                    text: row.stationId
                    color: Tokens.textSecondary
                    font.pixelSize: Tokens.labelSize
                    Accessible.ignored: true
                }
            }
        }

        // The keys, as the mockup lists them.
        TextLabel {
            width: parent.width
            leftPadding: Tokens.space2
            topPadding: Tokens.space1
            bottomPadding: Tokens.space1
            text: qsTr("↑ ↓ move · Enter select and zoom · %1 favorite · %2 compare · Esc close").arg(Qt.platform.os === "osx" ? "⌘ Enter" : "Ctrl Enter").arg(Qt.platform.os === "osx" ? "⇧ Enter" : "Shift Enter")
            color: Tokens.textTertiary
            font.pixelSize: Tokens.captionSize
            elide: Text.ElideRight
            Accessible.ignored: true
        }
    }
}
