// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

// A series' value at the crosshair, in the readout and in the legend. "Missing",
// "Dry" and the dash are no values, and paler.
NumberLabel {
    id: value

    // ReadoutListModel's.
    required property int valueState

    readonly property bool isValue: value.valueState === ReadoutListModel.Value

    color: value.isValue ? Tokens.textPrimary : Tokens.textSecondary
    font.weight: value.isValue ? Tokens.weightSemiBold : Tokens.weightMedium
    // Whoever shows it says what it is of.
    Accessible.ignored: true
}
