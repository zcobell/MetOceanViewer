// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// One row of the Data tab's "Observation networks" (DataPanel): its name
// and its count in view. ProviderRow and TypeRow add their switch after
// them. The model holds every value: a switch asks the model (show), and
// the row shows what the model then says.
RowLayout {
    id: row

    // StationTypeListModel's roles.
    required property int index
    required property string label
    required property bool shown
    required property bool partlyShown
    required property var inView
    required property bool countKnown
    // The model, which shows and hides the row's types.
    required property StationTypeListModel rows

    // Some or all of the row's types are shown.
    readonly property bool anyShown: row.shown || row.partlyShown
    // "1,234 in view", in the user's locale; empty while the provider's
    // layer or the map's view is not known yet.
    readonly property string countText: row.countKnown ? qsTr("%1 in view").arg(Number(row.inView).toLocaleString(Qt.locale(), "f", 0)) : ""
    // The name: a provider row draws its color dot in its left padding.
    readonly property alias nameLabel: name

    // Asks the model to show the row's types, or to hide them.
    function show(on: bool) {
        row.rows.setShown(row.index, on);
    }

    objectName: `networkRow${row.index}`
    Layout.fillWidth: true
    Layout.preferredHeight: Tokens.controlHeight
    spacing: Tokens.space3

    TextLabel {
        id: name

        Layout.fillWidth: true
        // A provider's dot, and the indent of its types' names.
        leftPadding: Tokens.providerDotSize + Tokens.space3
        text: row.label
        color: row.anyShown ? Tokens.textPrimary : Tokens.textSecondary
        // The switch carries the name.
        Accessible.ignored: true
    }

    NumberLabel {
        text: row.countText
        color: Tokens.textSecondary
        font.pixelSize: Tokens.labelSize
        // And the count as its description.
        Accessible.ignored: true
    }
}
