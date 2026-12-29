// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// A class of high-water marks as its marks are on the map (docs/phase6-design.md
// §4.1): a disc in the class's color, larger the farther the class is from none,
// so that color is not the only sign; or, of the marks where the model is dry, an
// empty ring. As large as the largest, so that swatches line up.
Item {
    id: swatch

    required property markClass markClass

    implicitWidth: Tokens.markSwatchSize
    implicitHeight: Tokens.markSwatchSize

    Rectangle {
        objectName: "disc"
        anchors.centerIn: parent
        // The steps of view::mark_radius_stops: a fifth each, three at most.
        width: Tokens.markSwatchSize * (1 + 0.2 * swatch.markClass.steps) / 1.6
        height: width
        radius: width / 2
        color: swatch.markClass.dry ? "transparent" : Tokens.hwmClasses[swatch.markClass.ramp]
        border.width: swatch.markClass.dry ? 1.5 : Tokens.outlineWidth
        border.color: swatch.markClass.dry ? Tokens.hwmDry : Tokens.hwmEdge
    }
}
