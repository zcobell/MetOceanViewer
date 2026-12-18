// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// A line between groups of rows in a Menu (docs/gui-design.md §6.4). A
// separator to screen readers; the arrow keys pass over it.
T.MenuSeparator {
    id: control

    implicitWidth: Math.max(control.implicitBackgroundWidth + control.leftInset + control.rightInset, control.implicitContentWidth + control.leftPadding + control.rightPadding)
    implicitHeight: Math.max(control.implicitBackgroundHeight + control.topInset + control.bottomInset, control.implicitContentHeight + control.topPadding + control.bottomPadding)
    horizontalPadding: Tokens.space2
    verticalPadding: Tokens.space1

    contentItem: Rectangle {
        implicitHeight: Tokens.outlineWidth
        color: Tokens.divider
    }
}
