// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

// How many standard deviations the band round the average error has.
SegmentedControl {
    id: control

    required property HwmPlotPanel panel

    objectName: "bandControl"
    Accessible.name: qsTr("Band around the average error")
    model: [qsTr("Off"), "1 σ", "2 σ", "3 σ"]
    onActivated: index => control.panel.band = index

    // Not a plain binding, which a click would break.
    Binding {
        control.currentIndex: control.panel.band
    }
}
