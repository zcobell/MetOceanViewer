// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// The text of a check box or a switch (internal to the design module), its
// contentItem: beside the button's indicator, which it leaves room for,
// with the button's spacing between them when there is text. The button
// carries the name.
TextLabel {
    id: label

    required property T.AbstractButton button

    readonly property real indicatorRoom: label.button.indicator.width + (label.button.text !== "" ? label.button.spacing : 0)

    leftPadding: label.button.mirrored ? 0 : label.indicatorRoom
    rightPadding: label.button.mirrored ? label.indicatorRoom : 0
    text: label.button.text
    verticalAlignment: Text.AlignVCenter
    Accessible.ignored: true
}
