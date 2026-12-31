// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer
import MetOceanViewer.Design

// Whether the regression goes through zero: the words at the left, the switch at
// the right.
RowLayout {
    id: row

    required property HwmPlotPanel panel
    required property string text

    spacing: Tokens.space2

    TextLabel {
        Layout.fillWidth: true
        text: row.text
        // The switch carries it.
        Accessible.ignored: true
    }
    Toggle {
        id: toggle

        objectName: "throughZero"
        Accessible.name: qsTr("Regression through zero")
        onToggled: row.panel.throughZero = toggle.checked

        // Not a plain binding, which a click would break.
        Binding {
            toggle.checked: row.panel.throughZero
        }
    }
}
