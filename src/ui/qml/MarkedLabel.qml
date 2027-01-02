// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2027 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import MetOceanViewer.Design

// A line of text with a filter's marks behind the parts it matches.
TextLabel {
    id: label

    // Start and length, by turns, of each part of the text to mark.
    property list<int> marks

    Repeater {
        model: label.marks.length / 2

        delegate: Rectangle {
            id: mark

            required property int index
            readonly property int start: label.marks[2 * mark.index]

            objectName: `matchMark${mark.index}`
            visible: mark.width > 0
            x: before.advanceWidth - 1
            y: (label.height - mark.height) / 2
            z: -1
            // Not past the label, which elides a long text.
            width: Math.max(0, Math.min(marked.advanceWidth + 2, label.width - mark.x))
            height: label.font.pixelSize + Tokens.space1
            radius: 2
            color: Tokens.warningSoft

            TextMetrics {
                id: before

                font: label.font
                text: label.text.substring(0, mark.start)
            }

            TextMetrics {
                id: marked

                font: label.font
                text: label.text.substr(mark.start, label.marks[2 * mark.index + 1])
            }
        }
    }
}
