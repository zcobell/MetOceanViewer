// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// The pointer over the map (docs/gui-design.md §4.1, §5.5): laid over the
// map item, same size and place, so its positions are the map's pixels. A
// tap goes to MapPointer.tapAt (a station there is selected, or with Shift
// compared), a move with
// no button down to hoverAt, and the pointing hand shows over a station.
// Its handlers only watch (a passive grab), so a drag still pans the map
// beneath, and a drag is no tap.
Item {
    id: area

    required property MapPointer mapPointer

    TapHandler {
        id: tap

        objectName: "mapTap"
        acceptedButtons: Qt.LeftButton
        onTapped: eventPoint => area.mapPointer.tapAt(eventPoint.position, tap.point.modifiers)
    }

    HoverHandler {
        id: hover

        objectName: "mapHover"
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
