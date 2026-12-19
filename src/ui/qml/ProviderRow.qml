// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// A provider's row of the Data tab: its color dot, its name, the stations
// it draws in view (each once, so not the sum of its type rows) and an eye
// button for all its types. The eye is on while all are shown; a click
// shows them all, or, when all are, none.
NetworkRow {
    id: row

    // The provider's token (StationTypeListModel's `provider` role).
    required property string provider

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
            console.warn(`ProviderRow: no color for provider ${provider}`);
            return Tokens.textTertiary;
        }
    }

    nameLabel.font.weight: Tokens.weightMedium

    Rectangle {
        parent: row.nameLabel
        anchors.verticalCenter: parent.verticalCenter
        implicitWidth: Tokens.providerDotSize
        implicitHeight: Tokens.providerDotSize
        radius: height / 2
        color: row.providerColor(row.provider)
    }

    IconButton {
        id: eye

        objectName: "eye"
        checkable: true
        glyph: row.anyShown ? Icons.visibility : Icons.visibility_off
        text: qsTr("Show %1 stations").arg(row.label)
        Accessible.description: row.partlyShown ? [row.countText, qsTr("some types shown")].filter(part => part !== "").join(", ") : row.countText
        onToggled: row.show(eye.checked)

        // Not a plain binding, which a click would break.
        Binding {
            eye.checked: row.shown
        }
    }
}
