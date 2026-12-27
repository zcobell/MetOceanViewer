// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Shapes

// The dashed outline of a place that takes a drop (docs/gui-design.md §6.4),
// in the item it is declared in: a control's own outline, dashed.
//
//     Rectangle { radius: Tokens.radiusMedium; DashedOutline { radius: parent.radius } }
Shape {
    id: outline

    property real radius: 0
    property color color: Tokens.outlineControl

    objectName: "dashedOutline"
    anchors.fill: parent
    // Smooth corners without a multisampled window.
    preferredRendererType: Shape.CurveRenderer
    Accessible.ignored: true

    ShapePath {
        fillColor: "transparent"
        strokeColor: outline.color
        strokeWidth: Tokens.outlineWidth
        strokeStyle: ShapePath.DashLine
        capStyle: ShapePath.FlatCap
        // In line widths.
        dashPattern: [4, 3]

        // The line lies inside the item.
        PathRectangle {
            x: Tokens.outlineWidth / 2
            y: Tokens.outlineWidth / 2
            width: outline.width - Tokens.outlineWidth
            height: outline.height - Tokens.outlineWidth
            radius: outline.radius - Tokens.outlineWidth / 2
        }
    }
}
