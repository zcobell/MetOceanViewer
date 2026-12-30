// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// The map's controls at the bottom right, or left of the Details card when
// that needs their corner (MapLayout; docs/gui-design.md §5.6), top to
// bottom: the picker of the map's style, Reset view, Zoom in and Zoom out, each on a
// card, the two zoom buttons on one. Main.qml does what they ask, as the
// map's keys do; the picker sets the basemap itself (MapStyleMenu). The
// column is Tokens.mapControlsWidth wide, which the toasts stay clear of.
//
// A button keeps the focus when the column moves. When the column hides
// (no room beside the card), the focus goes to `focusFallback`, the map,
// whose keys do the same, and the basemap menu closes.
Column {
    id: controls

    required property MapSettings mapSettings
    // Whether the map can zoom further in or out: a button that cannot is
    // disabled.
    property bool canZoomIn: true
    property bool canZoomOut: true
    // Where the focus goes when the column hides with it.
    property Item focusFallback: null

    signal resetRequested
    signal zoomInRequested
    signal zoomOutRequested

    width: Tokens.mapControlsWidth
    spacing: Tokens.space2
    onVisibleChanged: {
        if (!controls.visible)
            basemapMenu.close();
    }

    FocusReturn {
        area: controls
        fallback: controls.focusFallback
    }

    Card {
        width: controls.width
        padding: Tokens.space1
        Accessible.ignored: true

        IconButton {
            id: basemapButton

            objectName: "basemapButton"
            anchors.horizontalCenter: parent.horizontalCenter
            glyph: Icons.map
            text: qsTr("Map style")
            onClicked: basemapMenu.toggle()

            // Opens to the left of the button, its bottom at the button's.
            MapStyleMenu {
                id: basemapMenu

                objectName: "basemapMenu"
                x: -basemapMenu.width - Tokens.space1
                y: basemapButton.height - basemapMenu.height
                mapSettings: controls.mapSettings
            }
        }
    }

    Card {
        width: controls.width
        padding: Tokens.space1
        Accessible.ignored: true

        IconButton {
            objectName: "resetViewButton"
            anchors.horizontalCenter: parent.horizontalCenter
            glyph: Icons.recenter
            text: qsTr("Reset view")
            onClicked: controls.resetRequested()
        }
    }

    Card {
        width: controls.width
        padding: Tokens.space1
        Accessible.ignored: true

        Column {
            anchors.horizontalCenter: parent.horizontalCenter

            IconButton {
                objectName: "zoomInButton"
                glyph: Icons.add
                text: qsTr("Zoom in")
                enabled: controls.canZoomIn
                onClicked: controls.zoomInRequested()
            }
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                width: Tokens.iconSize
                height: Tokens.outlineWidth
                color: Tokens.divider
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
}
