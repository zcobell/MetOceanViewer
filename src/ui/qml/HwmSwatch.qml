// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// A class of high-water marks as its marks are on the map: a disc in the class's
// color, larger the farther the class is from none, so that color is not the only
// sign; or, of the marks where the model is dry, an empty ring. As large as the
// largest, so that swatches line up.
Item {
    id: swatch

    required property hwmClass hwmClass

    implicitWidth: Tokens.hwmSwatchSize
    implicitHeight: Tokens.hwmSwatchSize

    Rectangle {
        objectName: "disc"
        anchors.centerIn: parent
        width: Tokens.hwmSwatchSize * swatch.hwmClass.share
        height: width
        radius: width / 2
        color: swatch.hwmClass.dry ? "transparent" : Tokens.hwmColor(swatch.hwmClass)
        border.width: swatch.hwmClass.dry ? 1.5 : Tokens.outlineWidth
        border.color: swatch.hwmClass.dry ? Tokens.hwmColor(swatch.hwmClass) : Tokens.hwmEdge
    }
}
