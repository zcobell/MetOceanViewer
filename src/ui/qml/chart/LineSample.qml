// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Shapes
import MetOceanViewer
import MetOceanViewer.Design

// A level piece of a line in one of the patterns, as LineLayer strokes it: what
// the menu of the line styles shows.
Shape {
    id: sample

    required property color color
    // A LinePattern.
    required property int linePattern

    implicitWidth: Tokens.lineSampleWidth
    implicitHeight: Tokens.chartLineWidth
    preferredRendererType: Shape.GeometryRenderer
    Accessible.ignored: true

    ShapePath {
        startY: Tokens.chartLineWidth / 2
        fillColor: "transparent"
        strokeColor: sample.color
        strokeWidth: Tokens.chartLineWidth
        strokeStyle: sample.linePattern === LinePattern.Solid ? ShapePath.SolidLine : ShapePath.DashLine
        dashPattern: Tokens.lineDashes[sample.linePattern]
        capStyle: ShapePath.FlatCap

        PathLine {
            x: Tokens.lineSampleWidth
            y: Tokens.chartLineWidth / 2
        }
    }
}
