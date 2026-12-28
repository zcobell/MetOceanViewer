// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// One project layer of the Data tab's "Projects" (docs/gui-design.md §6.6): its
// palette swatch (a ring, as its markers are drawn), its name and the line
// under it (stations and time span), then its eye (filled while the layer is
// shown, struck while it is hidden), Zoom to and Remove. The model holds every
// value: a button asks the model, and the row shows what the model then says.
RowLayout {
    id: row

    // ProjectLayerListModel's roles.
    required property int index
    required property string name
    required property string detail
    required property int paletteSlot
    required property bool shown
    required property bool canZoom
    // The model, which shows, zooms to and removes the layer.
    required property ProjectLayerListModel layers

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
        border.color: Tokens.sourceColor(Tokens.projectSource, row.paletteSlot)
        opacity: row.shown ? 1 : Tokens.disabledOpacity
    }

    ColumnLayout {
        Layout.fillWidth: true
        Layout.leftMargin: Tokens.space1
        spacing: 0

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
        Accessible.description: row.detail
        onToggled: row.layers.setShown(row.index, eye.checked)

        Binding {
            eye.checked: row.shown
        }
    }

    IconButton {
        objectName: "zoomTo"
        // Buttons side by side: the name has the room.
        Layout.leftMargin: -row.spacing
        glyph: Icons.recenter
        text: qsTr("Zoom to %1").arg(row.name)
        enabled: row.canZoom
        onClicked: row.layers.zoomTo(row.index)
    }

    IconButton {
        objectName: "remove"
        Layout.leftMargin: -row.spacing
        glyph: Icons.close
        text: qsTr("Remove %1").arg(row.name)
        onClicked: motion.remove()
    }

    RowMotion {
        id: motion

        item: row
        onRemoved: row.layers.remove(row.index)
    }
}
