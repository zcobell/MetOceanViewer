// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// The fill behind a row of a popup's list: a MenuRow, an option of a
// PickerField or a MenuField, a preset of the Range popover. Tokens.surfaceHover while the
// row is highlighted (hovered, or reached with the arrow keys), and the
// focus ring while `ringShown`, keyboard navigation's mark, since the fill
// alone is too faint (§6.4, items 4 and 11).
Rectangle {
    id: row

    required property bool highlighted
    required property bool ringShown

    radius: Tokens.radiusSmall
    color: row.highlighted ? Tokens.surfaceHover : "transparent"

    FocusRing {
        visible: row.ringShown
        radius: parent.radius
    }
}
