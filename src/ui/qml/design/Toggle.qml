// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// An on/off switch (docs/gui-design.md §6.4), its text, if any, at the
// right of the track. A switch without text needs an Accessible.name.
// Space and Enter flip it, as do a click and a drag of the knob; the focus
// ring shows around the track on keyboard focus.
T.Switch {
    id: control

    implicitWidth: Math.max(control.implicitBackgroundWidth + control.leftInset + control.rightInset, control.implicitContentWidth + control.leftPadding + control.rightPadding)
    implicitHeight: Math.max(control.implicitBackgroundHeight + control.topInset + control.bottomInset, control.implicitContentHeight + control.topPadding + control.bottomPadding, control.implicitIndicatorHeight + control.topPadding + control.bottomPadding)
    padding: Tokens.space1
    spacing: Tokens.space2
    opacity: control.enabled ? 1 : Tokens.disabledOpacity

    // Qt names a Switch a check box.
    Accessible.role: Accessible.Switch

    Keys.onReturnPressed: control.click()
    Keys.onEnterPressed: control.click()

    indicator: Rectangle {
        implicitWidth: Tokens.switchTrackWidth
        implicitHeight: Tokens.switchTrackHeight
        x: control.mirrored ? control.width - width - control.rightPadding : control.leftPadding
        y: control.topPadding + (control.availableHeight - height) / 2
        radius: height / 2
        color: control.checked ? Tokens.accent : Tokens.surfaceHover
        border.color: control.checked ? "transparent" : Tokens.outlineStrong
        border.width: Tokens.outlineWidth

        Rectangle {
            readonly property real inset: (parent.height - height) / 2

            x: inset + control.visualPosition * (parent.width - width - 2 * inset)
            y: inset
            width: Tokens.switchKnobSize
            height: Tokens.switchKnobSize
            radius: height / 2
            color: Tokens.switchKnob
            border.color: Tokens.outline
            border.width: Tokens.outlineWidth

            Behavior on x {
                enabled: !control.down

                NumberAnimation {
                    duration: Tokens.durationShort
                    easing.type: Tokens.easing
                }
            }
        }

        FocusRing {
            visible: control.visualFocus
            radius: parent.radius
        }
    }

    contentItem: TextLabel {
        leftPadding: control.mirrored ? 0 : control.indicator.width + (control.text !== "" ? control.spacing : 0)
        rightPadding: control.mirrored ? control.indicator.width + (control.text !== "" ? control.spacing : 0) : 0
        text: control.text
        verticalAlignment: Text.AlignVCenter
        // The switch carries the name.
        Accessible.ignored: true
    }
}
