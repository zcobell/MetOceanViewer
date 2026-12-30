// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtLocation
import QtPositioning
import MetOceanViewer.Design

// The stations that lie on each other, listed over the map while the user picks
// one (docs/gui-design.md §5.5, decision 161): AppState.stationsHere is open or
// not, and this shows its list, under the selected station's label. It fills the
// map, so its places are the map's.
//
// Closed by itself, by Escape or a press outside, the list says so to
// StationsHere, which MapPointer asks about the tap that press begins. The
// focus goes back to the label when the keyboard opened them, else to the map.
Item {
    id: view

    required property StationsHere here
    required property Map map
    required property MapLayout mapLayout
    // The selected station's label.
    required property MapStationLabel label
    // Has the map's keys: the focus goes back there.
    required property Item mapItem

    // The part of the map for the list: between the drawer, or the closed one's
    // place where the open one leaves too little, and the open card; and above
    // the map's buttons, which the list would otherwise cover.
    readonly property rect room: {
        const layout = view.mapLayout;
        const right = (layout.detailsOpen ? layout.detailsX : layout.windowWidth) - Tokens.space2;
        const roomy = right - layout.drawerRight - Tokens.space2 >= Tokens.stationListWidth;
        const left = (roomy ? layout.drawerRight : layout.closedDrawerRight) + Tokens.space2;
        const top = layout.topRowBottom + Tokens.space2;
        return Qt.rect(left, top, Math.max(0, right - left), Math.max(0, layout.aboveControls - top));
    }

    function show() {
        const at = view.map.fromCoordinate(QtPositioning.coordinate(view.here.at.lat, view.here.at.lon), false);
        // Under the label, or under the marker of a station that is not
        // selected.
        const onLabel = view.here.aroundSelected && view.label.button.enabled;
        const pill = view.label.button;
        const beside = Tokens.space6;
        // By the station's place, not the label's, which it has a frame after
        // it is shown.
        anchor.width = onLabel ? pill.width : 0;
        anchor.height = onLabel ? pill.height : 2 * Tokens.space3;
        anchor.x = !onLabel ? at.x : view.label.leftSide ? at.x - beside - anchor.width : at.x + beside;
        anchor.y = at.y - anchor.height / 2;
        list.openedByKeyboard = view.label.button.visualFocus;
        list.open();
    }

    function wasClosed() {
        // Before close(), which dismisses the list: that has no focus any more.
        const returnsFocus = list.returnsFocus;
        view.here.close();
        if (!returnsFocus)
            return;
        // The label is the chosen station's now, which may have no others.
        const pill = view.label.button;
        if (list.byKeyboard && pill.enabled) {
            // The popup may have given the focus back already, for its own
            // reason (Popover).
            if (pill.activeFocus && pill.focusReason !== Qt.TabFocusReason)
                pill.focus = false;
            pill.forceActiveFocus(Qt.TabFocusReason);
        } else {
            QuietFocus.give(view.mapItem, list.byKeyboard ? Qt.TabFocusReason : Qt.PopupFocusReason);
        }
    }

    Connections {
        target: view.here

        function onOpenChanged() {
            if (view.here.open)
                view.show();
            else
                // Chosen, or the map moved.
                list.dismiss();
        }
    }

    // What the list hangs from: a press on it closes nothing, as the label's
    // own press does.
    Item {
        id: anchor

        StationChoiceList {
            id: list

            readonly property real below: view.room.y + view.room.height - (anchor.y + anchor.height + Tokens.space1)
            readonly property real above: anchor.y - Tokens.space1 - view.room.y
            readonly property bool goesUp: list.below < list.wantedHeight && list.above > list.below

            objectName: "stationsHereList"
            rows: view.here.rows
            heading: qsTr("%1 stations here").arg(view.here.rows.count)
            zoomText: view.here.zoomParts ? qsTr("Zoom in to these %1 stations").arg(view.here.rows.count) : ""
            roomHeight: list.goesUp ? list.above : list.below
            width: Math.min(Tokens.stationListWidth, view.room.width)
            x: Math.max(view.room.x, Math.min(anchor.x, view.room.x + view.room.width - list.width)) - anchor.x
            y: list.goesUp ? -list.height - Tokens.space1 : anchor.height + Tokens.space1
            onChosen: row => view.here.choose(row)
            onCompareToggled: row => view.here.toggleCompared(row)
            onZoomRequested: view.here.zoomIn()
            onClosed: view.wasClosed()
        }
    }
}
