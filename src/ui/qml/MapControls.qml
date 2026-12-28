// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer.Design

// The map's controls at the bottom right, or left of the Details card when
// that needs their corner (MapLayout; docs/gui-design.md §5.6), top to
// bottom: the picker of the map's style, Reset view, Zoom in and Zoom out, each on a
// card, the two zoom buttons on one. Main.qml does what they ask, as the
// map's keys do; the picker sets the basemap itself (MapSettings). The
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

    // Picks the basemap of `row` (MapSettings.chooseIndex), and binds the
    // row's check mark again, which the click toggled: a row checks only
    // the basemap picked, even when it was already.
    function choose(row: MenuRow, index: int) {
        controls.mapSettings.chooseIndex(index);
        row.checked = Qt.binding(() => controls.mapSettings.chosenIndex === index);
    }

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
            Menu {
                id: basemapMenu

                objectName: "basemapMenu"
                x: -basemapMenu.width - Tokens.space1
                y: basemapButton.height - basemapMenu.height

                MenuRow {
                    id: followTheme

                    objectName: "followThemeRow"
                    text: qsTr("Follow the theme")
                    checkable: true
                    checked: controls.mapSettings.chosenIndex === -1
                    onTriggered: controls.choose(followTheme, -1)
                }
                // The basemaps' rows follow, from the Instantiator below.
            }

            Component {
                id: serviceSeparator

                MenuSeparator {}
            }

            // One row per basemap (a Menu takes rows made at run time
            // through addItem), after the theme's, a separator before each
            // service's. The model never changes, so the rows are added once,
            // in its order.
            Instantiator {
                model: controls.mapSettings.basemapNames

                delegate: MenuRow {
                    id: basemapRow

                    required property int index
                    required property string modelData

                    text: basemapRow.modelData
                    checkable: true
                    checked: controls.mapSettings.chosenIndex === basemapRow.index
                    onTriggered: controls.choose(basemapRow, basemapRow.index)
                }
                onObjectAdded: (index, row) => {
                    if (controls.mapSettings.serviceRows.includes(index))
                        basemapMenu.addItem(serviceSeparator.createObject(basemapMenu.contentItem) as MenuSeparator);
                    basemapMenu.addItem(row as MenuRow);
                }
                onObjectRemoved: (index, row) => basemapMenu.removeItem(row as MenuRow)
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
