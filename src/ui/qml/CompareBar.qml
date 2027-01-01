// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The bar in Compare mode (docs/chart-design.md §7.3), pinned under the header
// where Station mode has the QueryBar: what the chart draws of every station,
// and the one range they are fetched over. The range is disabled, with the
// reason, while no compared station has one.
ColumnLayout {
    id: bar

    required property ComparePanel panel
    required property DisplaySetting display

    // Another measure is wanted.
    signal measureChosen(int index)

    spacing: Tokens.space1

    onVisibleChanged: {
        if (bar.visible)
            return;
        range.dismiss();
        menu.dismiss();
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: Tokens.space2

        SegmentedControl {
            objectName: "measureControl"
            Layout.fillWidth: true
            visible: !bar.panel.hasRuns
            Accessible.name: qsTr("Measure")
            model: bar.panel.measureNames
            currentIndex: bar.panel.measureIndex
            onActivated: index => bar.measureChosen(index)
        }

        // Each run brings two more measures, and the bar has room for three.
        MenuField {
            id: menu

            objectName: "measureMenu"
            Layout.fillWidth: true
            Layout.minimumWidth: 120
            Layout.preferredWidth: implicitWidth
            visible: bar.panel.hasRuns
            label: qsTr("Measure")
            glyph: Icons.show_chart
            model: bar.panel.measureMenu
            text: bar.panel.measureText
            filterable: false
            onActivated: row => bar.measureChosen(row)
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
