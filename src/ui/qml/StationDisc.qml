// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// A station as the map draws it near by, for a row or a button that stands for
// it: a disc of its source's color with the source's glyph, or a project
// layer's ring in its layer's color.
Item {
    id: disc

    // StationFacts' token, and its layer's color (Tokens.sourceStyle).
    required property string source
    required property layerColor layerColor
    property real size: Tokens.stationDiscSize
    readonly property var look: Tokens.sourceStyle(disc.source, disc.layerColor)
    readonly property bool hollow: disc.source === Tokens.projectSource

    implicitWidth: disc.size
    implicitHeight: disc.size
    Accessible.ignored: true

    Rectangle {
        anchors.fill: parent
        radius: width / 2
        color: disc.hollow ? Tokens.markerStroke : disc.look.color
        border.color: disc.hollow ? disc.look.color : Tokens.markerStroke
        border.width: disc.hollow ? 4 : 2
    }
    Icon {
        anchors.centerIn: parent
        visible: !disc.hollow
        glyph: disc.look.glyph
        size: Math.round(disc.size * 0.62)
        color: Tokens.textOnAccent
    }
}
