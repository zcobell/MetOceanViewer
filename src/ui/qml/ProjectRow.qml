// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// One project layer of the Data panel's "Projects" (docs/gui-design.md §6.6): its
// swatch (a ring, as its markers are drawn), its name and the line under it
// (what it is used as, and its datum or its shift), then its eye (filled while
// the layer is shown, struck while it is hidden) and its menu (ProjectMenu). The
// model holds every value: a button asks the model, and the row shows what the
// model then says. Pointed at, or with
// the focus on a button, the name shows in whole, with how many stations and
// which days there are, until Escape; a screen reader hears it with the eye.
// Where later layers cover some of its stations, a third line says how many.
// Under a shown layer of high-water marks is its legend (HwmLegend), and its
// menu is a HwmMenu.
ColumnLayout {
    id: row

    // ProjectLayerListModel's roles.
    required property int index
    required property string name
    required property string detail
    required property string facts
    required property string covered
    required property string spoken
    required property layerKey layerKey
    required property layerColor layerColor
    required property int lineStyle
    required property bool onlyPredictions
    required property bool shown
    required property bool canZoom
    required property bool hasStations
    required property bool isModel
    required property string shift
    // Of a layer of high-water marks: a hwmLegendRow each.
    required property var legend
    // The model, which shows, zooms to, colors and removes the layer.
    required property ProjectLayerListModel layers

    readonly property alias menuButton: options

    // One of ProjectMenu.LayerAction is wanted for the layer.
    signal actionRequested(int action, layerKey layer)
    // The next high-water mark of a class of the layer is wanted.
    signal markRequested(layerKey layer, hwmClass wanted)

    // Escape on a button: closes the button's own tooltip (IconButton) and this
    // one, which came with the same focus.
    function closeFacts(event: var) {
        if (whole.visible)
            event.accepted = true;
        whole.visible = false;
    }

    objectName: `projectRow${row.index}`
    Layout.fillWidth: true
    spacing: 0

    RowLayout {
        id: line

        Layout.fillWidth: true
        spacing: Tokens.space2

        Rectangle {
            objectName: "swatch"
            Layout.alignment: Qt.AlignVCenter
            implicitWidth: Tokens.providerDotSize
            implicitHeight: Tokens.providerDotSize
            radius: height / 2
            color: "transparent"
            border.width: row.hasStations ? 2 : 0
            border.color: Tokens.layerColor(row.layerColor)
            opacity: row.shown ? 1 : Tokens.disabledOpacity
            // High-water marks have the ramp of their classes.
            gradient: row.hasStations ? null : ramp

            Gradient {
                id: ramp

                orientation: Gradient.Horizontal

                GradientStop {
                    position: 0
                    color: Tokens.hwmClasses[1]
                }
                GradientStop {
                    position: 0.5
                    color: Tokens.hwmClasses[3]
                }
                GradientStop {
                    position: 1
                    color: Tokens.hwmClasses[6]
                }
            }
        }

        ColumnLayout {
            id: words

            Layout.fillWidth: true
            Layout.leftMargin: Tokens.space1
            spacing: 0

            // Pointed at, or with a button reached by keys.
            readonly property bool askedFor: hover.hovered || eye.visualFocus || (options.visualFocus && !options.menu.visible)
            // Set, not bound, so that Escape can close it.
            onAskedForChanged: whole.visible = words.askedFor

            HoverHandler {
                id: hover
            }

            ToolTip {
                id: whole

                objectName: "whole"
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

            TextLabel {
                objectName: "covered"
                Layout.fillWidth: true
                visible: row.covered !== ""
                text: row.covered
                wrapMode: Text.Wrap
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
            Accessible.description: row.spoken
            onToggled: row.layers.setShown(row.index, eye.checked)
            Keys.onEscapePressed: event => row.closeFacts(event)

            Binding {
                eye.checked: row.shown
            }
        }

        IconButton {
            id: options

            readonly property Menu menu: row.hasStations ? menu : hwmMenu

            objectName: "menuButton"
            // Buttons side by side: the name has the room.
            Layout.leftMargin: -line.spacing
            glyph: Icons.more_vert
            text: qsTr("Options for %1").arg(row.name)
            Accessible.role: Accessible.ButtonMenu
            onClicked: options.menu.toggle()
            Keys.onEscapePressed: event => row.closeFacts(event)

            ProjectMenu {
                id: menu

                objectName: "projectMenu"
                // Beside the panel: the rows stay in view.
                x: options.width
                y: options.height
                row: row.index
                layerColor: row.layerColor
                lineStyle: row.lineStyle
                onlyPredictions: row.onlyPredictions
                canZoom: row.canZoom
                isModel: row.isModel
                shift: row.shift
                layers: row.layers
                onActionRequested: action => row.actionRequested(action, row.layerKey)
                onOwnColorRequested: ownColor.active = true
                // Once the menu has closed and its button has the focus again: the
                // focus then goes on from there (DataPanel).
                onRemoveRequested: Qt.callLater(motion.remove)
            }

            HwmMenu {
                id: hwmMenu

                objectName: "hwmMenu"
                x: options.width
                y: options.height
                row: row.index
                canZoom: row.canZoom
                layers: row.layers
                onActionRequested: action => row.actionRequested(action, row.layerKey)
                onRemoveRequested: Qt.callLater(motion.remove)
            }
        }
    }

    Loader {
        Layout.fillWidth: true
        // Under the name.
        Layout.leftMargin: Tokens.providerDotSize + Tokens.space2 + Tokens.space1
        Layout.bottomMargin: Tokens.space2
        active: !row.hasStations && row.shown
        visible: active
        sourceComponent: HwmLegend {
            classes: row.legend
            layerName: row.name
            onClassesRequested: row.actionRequested(ProjectMenu.Classes, row.layerKey)
            onMarkRequested: wanted => row.markRequested(row.layerKey, wanted)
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
