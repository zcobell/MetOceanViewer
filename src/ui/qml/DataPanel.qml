// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The Data tab (docs/gui-design.md §6.6): "Observation networks", one row
// per row of StationLayers' `rows` (each provider, then its station
// types, indented), then "Projects" with the Add data button.
//
// A provider row has its color dot, its name, the stations it draws in
// view and an eye button for all its types; a type row its name, its
// count in view and a switch. The model holds every value: a switch the
// user flips asks the model (setShown), and the row shows what the model
// then says. While a provider's layer or the map's view is not known yet,
// no count shows.
//
// Projects come with G13 (the project layers and Add data); until then the
// section is the empty state, a drop zone, and the button is disabled with
// its command.
ColumnLayout {
    id: panel

    required property StationLayers stationLayers
    required property Command addData

    spacing: Tokens.space3

    // The color of a provider's markers, by its token.
    function providerColor(provider: string): color {
        switch (provider) {
        case "noaa_coops":
            return Tokens.coops;
        case "usgs":
            return Tokens.usgs;
        case "ndbc":
            return Tokens.ndbc;
        default:
            console.warn(`DataPanel: no color for provider ${provider}`);
            return Tokens.textTertiary;
        }
    }

    // "1,234 in view", in the user's locale; empty while not known.
    function inViewText(known: bool, count: int): string {
        return known ? qsTr("%1 in view").arg(Number(count).toLocaleString(Qt.locale(), "f", 0)) : "";
    }

    SectionHeading {
        text: qsTr("Observation networks")
    }

    Repeater {
        model: panel.stationLayers.rows

        RowLayout {
            id: networkRow

            required property int index
            required property string provider
            required property string label
            required property bool isProvider
            required property bool shown
            required property bool partlyShown
            required property var inView
            required property bool countKnown

            readonly property string countText: panel.inViewText(networkRow.countKnown, networkRow.countKnown ? networkRow.inView : 0)

            objectName: `networkRow${networkRow.index}`
            Layout.fillWidth: true
            Layout.preferredHeight: Tokens.controlHeight
            // A type row starts under its provider's name.
            Layout.leftMargin: networkRow.isProvider ? 0 : Tokens.providerDotSize + Tokens.space3
            spacing: Tokens.space3

            Rectangle {
                visible: networkRow.isProvider
                implicitWidth: Tokens.providerDotSize
                implicitHeight: Tokens.providerDotSize
                radius: height / 2
                color: panel.providerColor(networkRow.provider)
            }

            TextLabel {
                Layout.fillWidth: true
                text: networkRow.label
                color: networkRow.shown || networkRow.partlyShown ? Tokens.textPrimary : Tokens.textSecondary
                font.weight: networkRow.isProvider ? Tokens.weightMedium : Tokens.weightRegular
                // The switch carries the name.
                Accessible.ignored: true
            }

            NumberLabel {
                text: networkRow.countText
                color: Tokens.textSecondary
                font.pixelSize: Tokens.labelSize
                // And the count as its description.
                Accessible.ignored: true
            }

            // A provider: an eye for all its types. On while all are
            // shown; a click shows them all, or, when all are, none.
            IconButton {
                id: eye

                objectName: "eye"
                visible: networkRow.isProvider
                checkable: true
                glyph: networkRow.shown || networkRow.partlyShown ? Icons.visibility : Icons.visibility_off
                text: qsTr("Show %1 stations").arg(networkRow.label)
                Accessible.description: networkRow.partlyShown ? [networkRow.countText, qsTr("some types shown")].filter(part => part !== "").join(", ") : networkRow.countText
                onToggled: panel.stationLayers.rows.setShown(networkRow.index, eye.checked)

                // Not a plain binding, which a click would break.
                Binding {
                    eye.checked: networkRow.shown
                }
            }

            // A type: its own switch.
            Toggle {
                id: typeSwitch

                objectName: "typeSwitch"
                visible: !networkRow.isProvider
                Accessible.name: networkRow.label
                Accessible.description: networkRow.countText
                onToggled: panel.stationLayers.rows.setShown(networkRow.index, typeSwitch.checked)

                Binding {
                    typeSwitch.checked: networkRow.shown
                }
            }
        }
    }

    Rectangle {
        Layout.fillWidth: true
        Layout.topMargin: Tokens.space1
        implicitHeight: Tokens.outlineWidth
        color: Tokens.divider
    }

    SectionHeading {
        text: qsTr("Projects")
    }

    // The empty state: a drop zone (G13 accepts the drop).
    Rectangle {
        objectName: "dropZone"
        Layout.fillWidth: true
        implicitHeight: dropHint.implicitHeight + 2 * Tokens.space5
        radius: Tokens.radiusMedium
        color: Tokens.surfaceSunken
        border.color: Tokens.outlineStrong
        border.width: Tokens.outlineWidth

        ColumnLayout {
            id: dropHint

            anchors.centerIn: parent
            width: parent.width - 2 * Tokens.space4
            spacing: Tokens.space1

            Icon {
                Layout.alignment: Qt.AlignHCenter
                glyph: Icons.upload_file
            }

            TextLabel {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Bring your own data")
                font.weight: Tokens.weightSemiBold
            }

            TextLabel {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Station netCDF and IMEDS files. Drop them here or anywhere on the map.")
                color: Tokens.textSecondary
                font.pixelSize: Tokens.labelSize
                wrapMode: Text.Wrap
            }
        }
    }

    Button {
        Layout.fillWidth: true
        variant: Button.Primary
        glyph: Icons.add
        text: panel.addData.text
        enabled: panel.addData.enabled
        onClicked: panel.addData.trigger()
    }
}
