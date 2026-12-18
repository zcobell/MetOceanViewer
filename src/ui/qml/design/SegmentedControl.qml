// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick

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
// or next option (ChoiceBar). The segments share the width equally. Every
// option is enabled (the model holds labels only); disable the whole
// control, or use a Rail, whose tabs can be disabled one by one.
ChoiceBar {
    id: control

    // The options' labels, in order.
    required property list<string> model

    implicitWidth: Math.max(control.implicitBackgroundWidth + control.leftInset + control.rightInset, control.contentWidth + control.leftPadding + control.rightPadding)
    implicitHeight: Math.max(control.implicitBackgroundHeight + control.topInset + control.bottomInset, control.contentHeight + control.topPadding + control.bottomPadding)
    padding: Tokens.space1
    spacing: 0

    // Qt names a tab bar a page tab list.
    Accessible.role: Accessible.Grouping

    Repeater {
        model: control.model

        ChoiceButton {
            id: segment

            required property string modelData
            // The label's color, and the hover and press feedback's.
            readonly property color foreground: segment.checked ? Tokens.textPrimary : Tokens.textSecondary

            implicitWidth: segment.implicitContentWidth + segment.leftPadding + segment.rightPadding
            // The track's height, less its padding.
            implicitHeight: Tokens.controlHeight - control.topPadding - control.bottomPadding
            horizontalPadding: Tokens.space3
            verticalPadding: 0
            text: segment.modelData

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
