// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The Query tab (docs/gui-design.md §4.7, §6.6): a placeholder until G10c
// fills it with the context line, the time-range presets, start and end,
// product, datum, units and time zone.
ColumnLayout {
    spacing: Tokens.space3

    TextLabel {
        objectName: "queryPlaceholder"
        Layout.fillWidth: true
        text: qsTr("Select a station on the map, or search for one, to choose its time range, product, datum, units and time zone here.")
        color: Tokens.textSecondary
        wrapMode: Text.Wrap
    }
}
