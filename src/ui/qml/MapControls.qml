// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// The map's controls (docs/gui-design.md §5.6): a row at the window's bottom
// left that never moves or hides (decision 163), whatever is open. From left to
// right: the picker of the map's style, Reset view, Zoom in and Zoom out.
// Main.qml does what they ask, as the map's keys do; the picker sets the basemap
// itself (MapStyleMenu). The card is Tokens.mapControlsHeight high, above which
// the open drawer and the toasts end (MapLayout).
Card {
    id: controls

    required property MapSettings mapSettings
    // Whether the map can zoom further in or out: a button that cannot is
    // disabled.
    property bool canZoomIn: true
    property bool canZoomOut: true

    signal resetRequested
    signal zoomInRequested
    signal zoomOutRequested

    implicitHeight: Tokens.mapControlsHeight
    padding: Tokens.space1
    // The buttons speak for themselves.
    Accessible.ignored: true

    contentItem: Row {
        IconButton {
            objectName: "basemapButton"
            glyph: Icons.map
            text: qsTr("Map style")
            onClicked: basemapMenu.toggle()

            // Opens above the card, in line with its left edge.
            MapStyleMenu {
                id: basemapMenu

                objectName: "basemapMenu"
                x: -controls.leftPadding
                y: -basemapMenu.height - controls.topPadding - Tokens.space1
                mapSettings: controls.mapSettings
            }
        }

        // Sets the styles off from what moves the map.
        Item {
            width: 2 * Tokens.space1 + Tokens.outlineWidth
            height: Tokens.controlHeight

            Rectangle {
                anchors.centerIn: parent
                width: Tokens.outlineWidth
                height: Tokens.iconSize
                color: Tokens.divider
            }
        }

        IconButton {
            objectName: "resetViewButton"
            glyph: Icons.recenter
            text: qsTr("Reset view")
            onClicked: controls.resetRequested()
        }
        IconButton {
            objectName: "zoomInButton"
            glyph: Icons.add
            text: qsTr("Zoom in")
            enabled: controls.canZoomIn
            onClicked: controls.zoomInRequested()
        }
        IconButton {
            objectName: "zoomOutButton"
            glyph: Icons.remove
            text: qsTr("Zoom out")
            enabled: controls.canZoomOut
            onClicked: controls.zoomOutRequested()
        }
    }
}
