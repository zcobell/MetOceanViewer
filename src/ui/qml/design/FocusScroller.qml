// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T

// Controls that scroll up and down where they are taller than the room they
// have (docs/gui-design.md §6.4), its children, in a column as wide as it is:
//
//     FocusScroller {
//         id: scroller
//         Layout.fillWidth: true
//         Layout.fillHeight: true
//         Layout.margins: -scroller.room
//         CheckBox { ... }
//     }
//
// It scrolls to the control that the keyboard brings the focus to. A press
// leaves everything where it is, under the hand. A Flickable clips, so there is
// `room` around the content for the focus rings of the controls at its edges and,
// at the right, outside them, for the ScrollMark. The negative margins put that
// room outside its place in the layout.
Flickable {
    id: scroller

    default property alias content: column.data
    // More where a control's ring stands off it.
    property real room: Tokens.space2
    // Right of the content, where the scroll mark stands farther out.
    property real roomRight: scroller.room
    // Under the content, where what follows it stands closer.
    property real roomBelow: scroller.room
    // This much of its height is not there yet, or is there still (below 0):
    // what it is in grows to it.
    property real lag: 0

    // Scrolls no further than shows all of `item`; of a taller one, its top.
    function reveal(item: Item) {
        const top = item.mapToItem(scroller.contentItem, 0, 0).y - scroller.room;
        const bottom = top + item.height + scroller.room + scroller.roomBelow;
        scroller.contentY = Math.min(top, Math.max(scroller.contentY, bottom - scroller.height));
    }

    implicitWidth: column.implicitWidth + scroller.room + scroller.roomRight
    implicitHeight: column.implicitHeight + scroller.room + scroller.roomBelow
    contentWidth: scroller.width
    contentHeight: scroller.implicitHeight - scroller.lag
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    interactive: scroller.contentHeight > scroller.height

    ColumnLayout {
        id: column

        x: scroller.room
        y: scroller.room
        width: scroller.width - scroller.room - scroller.roomRight
        spacing: 0
    }

    T.ScrollIndicator.vertical: ScrollMark {
        id: mark

        // As far out as it goes: the rings are beside it.
        rightPadding: 1
        implicitWidth: Tokens.scrollIndicatorWidth + mark.rightPadding
    }

    Connections {
        target: scroller.Window.window

        function onActiveFocusItemChanged() {
            const focused = scroller.Window.activeFocusItem;
            if (QuietFocus.isRinged(focused) && ItemTree.encloses(column, focused))
                scroller.reveal(focused);
        }
    }
}
