// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtLocation
import QtPositioning
import MetOceanViewer.Design

// The stations that lie on each other, shown over the map while the user picks
// one (docs/gui-design.md §5.5, decision 154): AppState.stationsHere is open or
// not, and this shows it as the trial's choice says, as a list under the
// selected station's label or as discs that fan out round the point. It fills
// the map, so its places are the map's.
//
// Closed by itself, by Escape or a press outside, either says so to
// StationsHere, which MapPointer asks about the tap that press begins. The
// focus goes back to the label when the keyboard opened them, else to the map.
Item {
    id: view

    required property StationsHere here
    required property OverlapTrial trial
    required property Map map
    required property MapLayout mapLayout
    // The selected station's label.
    required property MapStationLabel label
    // Has the map's keys: the focus goes back there.
    required property Item mapItem

    // The markers' names give way to the discs'.
    readonly property bool fannedOut: flyOut.visible
    readonly property string heading: qsTr("%1 stations here").arg(view.here.rows.count)

    // Opened from the label with the keyboard.
    property bool byKeyboard: false
    // Closing gives the focus back: not when the user has taken it elsewhere.
    property bool returnsFocus: true

    // The part of the map for the list and the discs: between the drawer, or
    // the rail where the open panel leaves too little, and the open card.
    readonly property rect room: {
        const layout = view.mapLayout;
        const right = (layout.detailsOpen ? layout.detailsX : layout.windowWidth) - Tokens.space2;
        const roomy = right - layout.drawerRight - Tokens.space2 >= Tokens.stationListWidth;
        const left = (roomy ? layout.drawerRight : layout.railRight) + Tokens.space2;
        const top = layout.topRowBottom + Tokens.space2;
        return Qt.rect(left, top, Math.max(0, right - left), Math.max(0, layout.windowHeight - layout.bottomInset - Tokens.space2 - top));
    }

    function show() {
        const at = view.map.fromCoordinate(QtPositioning.coordinate(view.here.at.lat, view.here.at.lon), false);
        view.byKeyboard = view.label.button.visualFocus;
        view.returnsFocus = true;
        if (view.trial.version === OverlapTrial.FlyOut) {
            const layout = view.here.flyOut(at, view.room);
            // Too many for the room: the list has them all.
            if (layout.fits) {
                flyOut.hub = at;
                flyOut.layout = layout;
                flyOut.byKeyboard = view.byKeyboard;
                flyOut.open();
                return;
            }
        }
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
        list.openedByKeyboard = view.byKeyboard;
        list.open();
    }

    // Closed by StationsHere: chosen, or the map moved.
    function hide() {
        view.returnsFocus = list.activeFocus || flyOut.activeFocus;
        list.close();
        flyOut.close();
    }

    function wasClosed() {
        // Before close(), which calls hide(): this one has no focus any more.
        const returnsFocus = view.returnsFocus;
        view.here.close();
        if (!returnsFocus)
            return;
        // The label is the chosen station's now, which may have no others.
        const pill = view.label.button;
        if (view.byKeyboard && pill.enabled) {
            // The popup may have given the focus back already, for its own
            // reason (Popover).
            if (pill.activeFocus && pill.focusReason !== Qt.TabFocusReason)
                pill.focus = false;
            pill.forceActiveFocus(Qt.TabFocusReason);
        } else {
            QuietFocus.give(view.mapItem, view.byKeyboard ? Qt.TabFocusReason : Qt.PopupFocusReason);
        }
    }

    Connections {
        target: view.here

        function onOpenChanged() {
            if (view.here.open)
                view.show();
            else
                view.hide();
        }
    }

    // The map with its markers, dimmed under the discs.
    Rectangle {
        objectName: "flyOutVeil"
        parent: view.map
        z: 1
        anchors.fill: parent
        visible: flyOut.visible
        color: Tokens.mapVeil
        opacity: flyOut.arrived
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
            heading: view.heading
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

    StationFlyOut {
        id: flyOut

        objectName: "stationsHereFlyOut"
        parent: view
        rows: view.here.rows
        heading: view.heading
        onChosen: row => view.here.choose(row)
        onCompareToggled: row => view.here.toggleCompared(row)
        onClosed: view.wasClosed()
    }
}
