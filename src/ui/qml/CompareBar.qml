// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The bar in Compare mode (docs/chart-design.md §7.3), pinned under the header
// where Station mode has the QueryBar: what the chart draws of every station,
// and the one range they are fetched over. The range is off, with the reason,
// while no station that is compared has one.
ColumnLayout {
    id: bar

    required property ComparePanel panel
    required property DisplaySetting display

    // Another measure is wanted.
    signal measureChosen(int index)

    spacing: Tokens.space1

    onVisibleChanged: {
        if (!bar.visible)
            range.dismiss();
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: Tokens.space2

        SegmentedControl {
            objectName: "measureControl"
            Layout.fillWidth: true
            Accessible.name: qsTr("Measure")
            model: bar.panel.measureNames
            currentIndex: bar.panel.measureIndex
            onActivated: index => bar.measureChosen(index)
        }

        RangeButton {
            id: range

            range: bar.panel.range
            displaySetting: bar.display
        }
    }

    TextLabel {
        objectName: "compareRangeNote"
        Layout.fillWidth: true
        visible: text !== ""
        text: bar.panel.range.rangeLimitNote
        color: Tokens.textSecondary
        font.pixelSize: Tokens.captionSize
        wrapMode: Text.WordWrap
    }
}
