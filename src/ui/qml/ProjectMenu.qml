// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// The menu of a project layer's row (docs/gui-design.md §6.6,
// docs/phase6-design.md §2.1): its name, and for a layer of stations its color,
// what it is used as, its units and datum and its shift; then Zoom to and
// Remove. Color and use change at once; the rest asks its owner for a dialog.
Menu {
    id: menu

    // The row's values (ProjectLayerListModel's roles).
    required property int row
    required property layerColor layerColor
    required property bool canZoom
    required property bool hasStations
    required property bool isModel
    required property string shift
    required property ProjectLayerListModel layers

    // The dialogs that the menu asks its owner for (Shell opens them).
    enum Dialog {
        Rename,
        Units,
        Shift
    }

    // One of Dialog is wanted for the layer.
    signal dialogRequested(int dialog)
    signal ownColorRequested
    signal removeRequested

    MenuRow {
        objectName: "rename"
        glyph: Icons.edit
        text: qsTr("Rename…")
        onTriggered: menu.dialogRequested(ProjectMenu.Rename)
    }

    SwatchMenu {
        objectName: "colorMenu"
        title: qsTr("Color")
        glyph: Icons.palette
        enabled: menu.hasStations
        colors: Tokens.projectPalette
        names: Tokens.projectColorNames
        chosen: menu.layerColor.slot
        onPicked: index => menu.layers.setPaletteSlot(menu.row, index)

        MenuRow {
            objectName: "ownColor"
            glyph: Icons.colorize
            text: qsTr("Custom color…")
            shortcutHint: menu.layerColor.own
            onTriggered: menu.ownColorRequested()
        }
    }

    Menu {
        id: use

        objectName: "useMenu"
        title: qsTr("Use as")
        glyph: Icons.show_chart
        hint: !menu.hasStations ? "" : menu.isModel ? qsTr("Model") : qsTr("Observations")
        enabled: menu.hasStations

        MenuRow {
            id: model

            objectName: "useAsModel"
            checkable: true
            // One of the two, not a switch.
            Accessible.role: Accessible.RadioButton
            checked: menu.isModel
            text: qsTr("Model")
            // The trigger toggled the check: the layer says.
            onTriggered: {
                menu.layers.setModel(menu.row, true);
                model.checked = Qt.binding(() => menu.isModel);
            }
        }
        MenuRow {
            id: observations

            objectName: "useAsObservations"
            checkable: true
            // One of the two, not a switch.
            Accessible.role: Accessible.RadioButton
            checked: !menu.isModel
            text: qsTr("Observations")
            onTriggered: {
                menu.layers.setModel(menu.row, false);
                observations.checked = Qt.binding(() => !menu.isModel);
            }
        }
    }

    MenuRow {
        objectName: "units"
        glyph: Icons.straighten
        text: qsTr("Units and datum…")
        enabled: menu.hasStations
        onTriggered: menu.dialogRequested(ProjectMenu.Units)
    }
    MenuRow {
        objectName: "shift"
        glyph: Icons.swap_vert
        text: qsTr("Shift…")
        shortcutHint: menu.shift
        enabled: menu.hasStations
        onTriggered: menu.dialogRequested(ProjectMenu.Shift)
    }
    MenuSeparator {}
    MenuRow {
        objectName: "zoomTo"
        glyph: Icons.recenter
        text: qsTr("Zoom to")
        enabled: menu.canZoom
        onTriggered: menu.layers.zoomTo(menu.row)
    }
    MenuSeparator {}
    MenuRow {
        objectName: "remove"
        glyph: Icons.close
        text: qsTr("Remove")
        onTriggered: menu.removeRequested()
    }
}
