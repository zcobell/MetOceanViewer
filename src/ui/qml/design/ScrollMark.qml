// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// Where a Flickable's view is in its content (docs/gui-design.md §6.4), shown
// while the content is taller than the view:
//
//     Flickable { T.ScrollIndicator.vertical: ScrollMark {} }
//
// Attached so, it is placed at the Flickable's right edge and follows its
// position. One that stands beside the Flickable is given its size and position.
// It takes no press and is ignored by screen readers. Keep its
// strip, `implicitWidth`, clear of the content.
T.ScrollIndicator {
    id: control

    implicitWidth: Tokens.scrollIndicatorWidth + Tokens.space1
    padding: 0
    rightPadding: Tokens.space1
    // Of a year of rows there is still something to see.
    minimumSize: 0.05
    Accessible.ignored: true

    contentItem: Rectangle {
        objectName: "scrollMark"
        implicitWidth: Tokens.scrollIndicatorWidth
        implicitHeight: Tokens.scrollIndicatorWidth
        radius: width / 2
        color: Tokens.textTertiary
        visible: control.size < 1
    }
}
