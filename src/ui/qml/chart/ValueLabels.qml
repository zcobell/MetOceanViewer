// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

// The numbers of a pane's value axis (docs/chart-design.md K12): one per
// value tick, centered on it, right-aligned in this item, which stands left of
// the plot and is as high.
Item {
    id: labels

    required property ValueTickListModel valueTicks

    // The width of the widest label. A function, because a binding cannot
    // follow every label of a Repeater: ask on each frame of the surface, when
    // every row has its label.
    function widest(): real {
        let width = 0;
        for (let i = 0; i < ticks.count; ++i)
            width = Math.max(width, (ticks.itemAt(i) as ValueLabel).labelWidth);
        return width;
    }

    component ValueLabel: Item {
        id: tick

        required y
        required property string label
        readonly property real labelWidth: number.implicitWidth

        NumberLabel {
            id: number

            objectName: "valueLabel"
            anchors.right: parent.right
            y: Math.round(tick.y - height / 2) - tick.y
            text: tick.label
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
            // The chart's description gives the values.
            Accessible.ignored: true
        }
    }

    Repeater {
        id: ticks

        model: labels.valueTicks

        delegate: ValueLabel {
            width: labels.width
        }
    }
}
