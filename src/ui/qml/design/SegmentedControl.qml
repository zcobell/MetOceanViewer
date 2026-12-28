// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Templates as T

// A choice of one among a few options, side by side on a sunken track, the
// chosen one raised (docs/gui-design.md §6.4). To screen readers a group of
// radio buttons, named by its Accessible.name, which it needs:
//
//     SegmentedControl {
//         Accessible.name: qsTr("Units")
//         model: [qsTr("Metric"), qsTr("English")]
//         currentIndex: query.units
//         onActivated: index => query.setUnits(index)
//     }
//
// One option is always chosen: the first unless currentIndex says
// otherwise. The group is one tab stop; the arrow keys choose the previous
// or next option (ChoiceBar). The segments share the width equally, each
// asking for the widest label's room, so no label elides. Every
// option is enabled (the model holds labels only); disable the whole
// control, or use a ChoiceList, whose rows can be disabled one by one and say
// why.
ChoiceBar {
    id: control

    // The options' labels, in order. They may change while the control shows,
    // their number not.
    required property list<string> model

    // The widest segment's label and padding. Qt's TabBar sums its
    // segments' implicit widths, then gives each an equal share: each asks
    // for the widest, so the widest label fits its share.
    readonly property real widestSegment: {
        let widest = 0;
        for (let i = 0; i < control.count; ++i) {
            const segment = control.itemAt(i) as T.Control;
            if (segment)
                widest = Math.max(widest, segment.implicitContentWidth + segment.leftPadding + segment.rightPadding);
        }
        return widest;
    }

    implicitWidth: Math.max(control.implicitBackgroundWidth + control.leftInset + control.rightInset, control.contentWidth + control.leftPadding + control.rightPadding)
    implicitHeight: Math.max(control.implicitBackgroundHeight + control.topInset + control.bottomInset, control.contentHeight + control.topPadding + control.bottomPadding)
    padding: Tokens.space1
    spacing: 0

    // Qt names a tab bar a page tab list.
    Accessible.role: Accessible.Grouping

    Repeater {
        // By number, so that a segment outlives its label: Qt's TabBar does not
        // show segments made anew in place of others.
        model: control.model.length

        ChoiceButton {
            id: segment

            required property int index
            // The label's color, and the hover and press feedback's.
            readonly property color foreground: segment.checked ? Tokens.textPrimary : Tokens.textSecondary

            implicitWidth: control.widestSegment
            // The track's height, less its padding.
            implicitHeight: Tokens.controlHeight - control.topPadding - control.bottomPadding
            horizontalPadding: Tokens.space3
            verticalPadding: 0
            text: control.model[segment.index] ?? ""

            // Qt names a tab button a page tab.
            Accessible.role: Accessible.RadioButton

            contentItem: TextLabel {
                text: segment.text
                color: segment.foreground
                font.pixelSize: Tokens.labelSize
                font.weight: segment.checked ? Tokens.weightSemiBold : Tokens.weightMedium
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                // The segment carries the name.
                Accessible.ignored: true
            }

            background: Rectangle {
                radius: Tokens.radiusSmall
                color: segment.checked ? Tokens.surfaceSelected : "transparent"
                // The chosen segment's own boundary (decision 97).
                border.color: segment.checked ? Tokens.outlineControl : "transparent"
                border.width: Tokens.outlineWidth

                StateLayer {
                    button: segment
                    color: segment.foreground
                    radius: parent.radius
                }

                FocusRing {
                    visible: segment.visualFocus
                    radius: parent.radius
                }
            }
        }
    }

    contentItem: Row {
        spacing: control.spacing

        Repeater {
            model: control.contentModel
        }
    }

    background: Rectangle {
        implicitHeight: Tokens.controlHeight
        radius: Tokens.radiusMedium
        color: Tokens.surfaceSunken
    }
}
