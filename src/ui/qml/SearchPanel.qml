// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer.Design

// The station search's list under the search field (docs/gui-design.md
// §4.8, mockup A2's SearchDropdown): the results of what was typed, with
// the provider chip that limits them, then the favorites, then the recents,
// and a line of the keys. The Shell places it under the search field; its
// keys arrive through the field, which keeps the focus (TopRow): ↑ ↓ move,
// Enter chooses, Ctrl Enter toggles the favorite, Esc closes. A click
// chooses a row. Rows are named to C++ by index only (§4.2).
Card {
    id: panel

    required property StationSearch search
    // The most the list may take before it scrolls.
    property real maximumListHeight: 400
    readonly property alias list: list
    readonly property alias providerMenu: providerMenu

    // A row was chosen: the field closes the panel.
    signal chosen

    function moveToFirst() {
        list.currentIndex = list.count > 0 ? 0 : -1;
    }

    function moveBy(step: int) {
        if (list.count === 0)
            return;
        list.currentIndex = Math.max(0, Math.min(list.count - 1, list.currentIndex + step));
        list.positionViewAtIndex(list.currentIndex, ListView.Contain);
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
        panel.search.toggleFavorite(at);
        // The rows were made again: stay on the same row.
        list.currentIndex = Math.min(at, list.count - 1);
    }

    // The color of a provider's markers, by its token.
    function providerColor(provider: string): color {
        switch (provider) {
        case "noaa_coops":
            return Tokens.coops;
        case "usgs":
            return Tokens.usgs;
        case "ndbc":
            return Tokens.ndbc;
        default:
            return Tokens.textTertiary;
        }
    }

    function sectionTitle(section: string): string {
        switch (section) {
        case "favorites":
            return qsTr("Favorites");
        case "recents":
            return qsTr("Recent");
        default:
            return panel.search.resultCount === 1 ? qsTr("Stations · 1 match") : qsTr("Stations · %1 matches").arg(panel.search.resultCount);
        }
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
                text: panel.search.text.trim() === "" ? qsTr("Search") : panel.sectionTitle("results")
            }

            Chip {
                id: chip

                objectName: "providerChip"
                anchors.right: parent.right
                // The field keeps the focus: its keys drive the list.
                focusPolicy: Qt.NoFocus
                text: panel.search.providerNames[panel.search.providerIndex] + " ▾"
                Accessible.name: qsTr("Providers: %1").arg(panel.search.providerNames[panel.search.providerIndex])
                onClicked: providerMenu.open()

                Menu {
                    id: providerMenu

                    objectName: "providerMenu"
                    y: parent.height
                    x: parent.width - providerMenu.width

                    MenuRow {
                        text: panel.search.providerNames[0]
                        onTriggered: panel.search.providerIndex = 0
                    }
                    MenuRow {
                        text: panel.search.providerNames[1]
                        onTriggered: panel.search.providerIndex = 1
                    }
                    MenuRow {
                        text: panel.search.providerNames[2]
                        onTriggered: panel.search.providerIndex = 2
                    }
                    MenuRow {
                        text: panel.search.providerNames[3]
                        onTriggered: panel.search.providerIndex = 3
                    }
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

            // The results' own heading is the panel's; favorites and
            // recents get one each.
            section.property: "section"
            section.delegate: Item {
                id: sectionItem

                required property string section

                width: list.width
                height: sectionItem.section === "results" ? 0 : heading.implicitHeight + Tokens.space3

                SectionHeading {
                    id: heading

                    x: Tokens.space2
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: Tokens.space1
                    visible: sectionItem.section !== "results"
                    text: panel.sectionTitle(sectionItem.section)
                }
            }

            delegate: Rectangle {
                id: row

                required property int index
                required property string section
                required property string name
                required property string stationId
                required property string provider
                required property string detail
                required property bool resolved
                required property bool favorite
                readonly property bool current: ListView.isCurrentItem
                readonly property bool result: row.section === "results"

                width: list.width
                implicitHeight: row.result ? Tokens.controlHeight + Tokens.space3 : Tokens.controlHeight
                radius: Tokens.radiusSmall
                color: row.current ? Tokens.surfaceHover : "transparent"
                opacity: row.resolved ? 1 : Tokens.disabledOpacity
                Accessible.role: Accessible.ListItem
                Accessible.name: `${row.name}, ${row.stationId}`
                Accessible.description: row.detail
                Accessible.selected: row.current

                MouseArea {
                    anchors.fill: parent
                    hoverEnabled: true
                    onEntered: list.currentIndex = row.index
                    onClicked: {
                        list.currentIndex = row.index;
                        panel.chooseCurrent();
                    }
                }

                Icon {
                    id: badge

                    x: Tokens.space2
                    anchors.verticalCenter: parent.verticalCenter
                    visible: !row.result
                    glyph: row.section === "favorites" ? Icons.star : Icons.history
                    filled: row.section === "favorites"
                    color: row.section === "favorites" ? Tokens.warning : Tokens.textTertiary
                }

                Rectangle {
                    id: dot

                    x: row.result ? Tokens.space2 : badge.x + badge.width + Tokens.space2
                    anchors.verticalCenter: parent.verticalCenter
                    width: row.result ? Tokens.controlHeight - Tokens.space2 : Tokens.space2
                    height: dot.width
                    radius: dot.width / 2
                    color: panel.providerColor(row.provider)
                }

                Column {
                    anchors.left: dot.right
                    anchors.leftMargin: Tokens.space3
                    anchors.right: favoriteMark.visible ? favoriteMark.left : idLabel.left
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
                        visible: row.result || !row.resolved
                        text: row.detail
                        elide: Text.ElideRight
                        color: Tokens.textTertiary
                        font.pixelSize: Tokens.captionSize
                        Accessible.ignored: true
                    }
                }

                Icon {
                    id: favoriteMark

                    anchors.right: idLabel.left
                    anchors.rightMargin: Tokens.space2
                    anchors.verticalCenter: parent.verticalCenter
                    visible: row.result && row.favorite
                    glyph: Icons.star
                    filled: true
                    color: Tokens.warning
                }

                NumberLabel {
                    id: idLabel

                    anchors.right: parent.right
                    anchors.rightMargin: Tokens.space3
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
            text: qsTr("↑ ↓ move · Enter select and zoom · %1 favorite · Esc close").arg(Qt.platform.os === "osx" ? "⌘ Enter" : "Ctrl Enter")
            color: Tokens.textTertiary
            font.pixelSize: Tokens.captionSize
            elide: Text.ElideRight
            Accessible.ignored: true
        }
    }
}
