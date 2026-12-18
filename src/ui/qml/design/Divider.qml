// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// A line between the parts of a surface (internal to the design module):
// Tokens.divider at Tokens.outlineWidth, so it thickens in high contrast.
// Horizontal; its user sets its width or anchors.
Rectangle {
    implicitHeight: Tokens.outlineWidth
    color: Tokens.divider
}
