// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// One project layer of the Data tab's "Projects" (docs/gui-design.md §6.6): its
// swatch (a ring, as its markers are drawn), its name and the line under it
// (what it is used as, and its datum or its shift), then its eye (filled while
// the layer is shown, struck while it is hidden) and its menu (ProjectMenu). The
// model holds every value: a button asks the model, and the row shows what the
// model then says. Pointed at, the name shows in whole, with how many stations
// and which days there are; a screen reader hears it with the eye.
RowLayout {
    id: row

    // ProjectLayerListModel's roles.
    required property int index
    required property string name
    required property string detail
    required property string facts
    required property layerColor layerColor
    required property bool shown
    required property bool canZoom
    required property bool hasStations
    required property bool isModel
    required property string shift
    // The model, which shows, zooms to, colors and removes the layer.
    required property ProjectLayerListModel layers

    readonly property alias menuButton: options

    // A dialog is wanted for the layer.
    signal renameRequested
    signal unitsRequested
    signal shiftRequested

    objectName: `projectRow${row.index}`
    Layout.fillWidth: true
    spacing: Tokens.space2

    Rectangle {
        objectName: "swatch"
        Layout.alignment: Qt.AlignVCenter
        implicitWidth: Tokens.providerDotSize
        implicitHeight: Tokens.providerDotSize
        radius: height / 2
        color: "transparent"
        border.width: 2
        border.color: Tokens.layerColor(row.layerColor)
        opacity: row.shown ? 1 : Tokens.disabledOpacity
    }

    ColumnLayout {
        id: words

        Layout.fillWidth: true
        Layout.leftMargin: Tokens.space1
        spacing: 0

        HoverHandler {
            id: hover

            onHoveredChanged: whole.visible = hover.hovered
        }

        ToolTip {
            id: whole

            text: row.facts === "" ? row.name : qsTr("%1 · %2").arg(row.name).arg(row.facts)
        }

        TextLabel {
            Layout.fillWidth: true
            text: row.name
            elide: Text.ElideMiddle
            color: row.shown ? Tokens.textPrimary : Tokens.textSecondary
            font.weight: Tokens.weightMedium
            // The eye carries the name.
            Accessible.ignored: true
        }

        TextLabel {
            objectName: "detail"
            Layout.fillWidth: true
            text: row.detail
            elide: Text.ElideRight
            color: Tokens.textSecondary
            font.pixelSize: Tokens.labelSize
            Accessible.ignored: true
        }
    }

    IconButton {
        id: eye

        objectName: "eye"
        checkable: true
        fillsWhenChecked: true
        glyph: row.shown ? Icons.visibility : Icons.visibility_off
        text: qsTr("Show %1").arg(row.name)
        Accessible.description: [row.detail, row.facts].filter((part, i, all) => part !== "" && all.indexOf(part) === i).join(", ")
        onToggled: row.layers.setShown(row.index, eye.checked)

        Binding {
            eye.checked: row.shown
        }
    }

    IconButton {
        id: options

        objectName: "menuButton"
        // Buttons side by side: the name has the room.
        Layout.leftMargin: -row.spacing
        glyph: Icons.more_vert
        text: qsTr("Options for %1").arg(row.name)
        Accessible.role: Accessible.ButtonMenu
        onClicked: menu.toggle()

        ProjectMenu {
            id: menu

            objectName: "projectMenu"
            // Beside the panel: the rows stay in view.
            x: options.width
            y: options.height
            row: row.index
            layerColor: row.layerColor
            canZoom: row.canZoom
            hasStations: row.hasStations
            isModel: row.isModel
            shift: row.shift
            layers: row.layers
            onRenameRequested: row.renameRequested()
            onOwnColorRequested: ownColor.active = true
            onUnitsRequested: row.unitsRequested()
            onShiftRequested: row.shiftRequested()
            // Once the menu has closed and its button has the focus again: the
            // focus then goes on from there (DataPanel).
            onRemoveRequested: Qt.callLater(motion.remove)
        }
    }

    // Made when it is wanted, and gone with the layer.
    Loader {
        id: ownColor

        active: false
        visible: false
        sourceComponent: OwnColorDialog {
            objectName: "ownColorDialog"
            selectedColor: Tokens.layerColor(row.layerColor)
            onChosen: color => row.layers.setOwnColor(row.index, color)
            onVisibleChanged: {
                if (!visible)
                    Qt.callLater(() => ownColor.active = false);
            }
            Component.onCompleted: open()
        }
    }

    RowMotion {
        id: motion

        item: row
        onRemoved: row.layers.remove(row.index)
    }
}
