// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T
import MetOceanViewer.Design

// The pointer over the map (docs/gui-design.md §4.1, §5.5): laid over the
// map item, same size and place, so its positions are the map's pixels. A
// tap goes to MapPointer.tapAt (a station there is selected, or with Shift
// compared; on empty map the selection is cleared, decision 145), a move with
// no button down to hoverAt, and the pointing hand shows over a station.
// Its handlers only watch (a passive grab), so a drag still pans the map
// beneath, and a drag is no tap.
//
// A press outside an open popover or menu closes it and goes on to the map:
// such a tap says so to tapAt, and on empty map it does nothing more. The
// window's overlay hears each press before the popups close and before the
// map does, while anything shows in it; OpenPopups tells whether a popover or
// a menu was open then. A press that closes the stations here (StationsHere) is
// one of its own: MapPointer then does not show them again.
Item {
    id: area

    required property MapPointer mapPointer
    // Whose press outside MapPointer is told of; null without.
    property StationsHere stationsHere: null
    // Whether the pointer over the map hovers its stations.
    property bool hovers: true

    // A popover or a menu was open as the press being delivered began, and
    // which: MapPointer.Press. Known only while it is delivered: a press that
    // never reaches the map leaves nothing behind.
    property bool popupAtPress: false
    property int closedAtPress: MapPointer.Plain
    // What the press of the tap under way closed.
    property int tapClosed: MapPointer.Plain

    function forgetPress() {
        area.popupAtPress = false;
    }

    T.Overlay.onPressed: {
        area.popupAtPress = OpenPopups.anyOpen;
        area.closedAtPress = area.stationsHere?.open ? MapPointer.ClosedStations : MapPointer.ClosedPopup;
        Qt.callLater(area.forgetPress);
    }

    TapHandler {
        id: tap

        objectName: "mapTap"
        acceptedButtons: Qt.LeftButton
        onPressedChanged: {
            if (tap.pressed) {
                area.tapClosed = area.popupAtPress ? area.closedAtPress : MapPointer.Plain;
                area.popupAtPress = false;
            }
        }
        onTapped: eventPoint => area.mapPointer.tapAt(eventPoint.position, tap.point.modifiers, area.tapClosed, tap.tapCount)
    }

    HoverHandler {
        id: hover

        objectName: "mapHover"
        enabled: area.hovers
        cursorShape: area.mapPointer.overStation ? Qt.PointingHandCursor : Qt.ArrowCursor
        onPointChanged: {
            if (hover.hovered)
                area.mapPointer.hoverAt(hover.point.position);
        }
        onHoveredChanged: {
            if (!hover.hovered)
                area.mapPointer.hoverExited();
        }
    }
}
