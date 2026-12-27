// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The bar's Range field (docs/gui-design.md §4.7) with its popover: the window
// of data fetched, the selected station's (QueryBar) or the compared ones'
// (CompareBar). It is off, with the reason, where there is no range to choose.
FieldButton {
    id: button

    required property RangeField range
    required property DisplaySetting displaySetting

    // Its dates only, and no wider than this: its neighbours need the room.
    // The tooltip has the times.
    readonly property real shownWidth: Math.min(implicitWidth, 212)

    // Closes the popover.
    function dismiss() {
        popover.dismiss();
    }

    objectName: "rangeField"
    Layout.minimumWidth: button.shownWidth
    Layout.maximumWidth: button.shownWidth
    label: qsTr("Range")
    glyph: Icons.calendar_today
    text: button.range.rangeText
    fullText: button.range.rangeDescription
    unavailableReason: button.range.rangeNote
    onOpenRequested: popover.toggle()

    RangePopover {
        id: popover

        objectName: "rangePopover"
        range: button.range
        display: button.displaySetting
        y: button.height + Tokens.space1
        x: button.width - popover.width
    }
}
