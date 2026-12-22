// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// An on/off switch (docs/gui-design.md §6.4), its text, if any, at the
// right of the track. A switch without text needs an Accessible.name.
// Space, Enter and a click flip it; the focus ring shows around the track
// on keyboard focus. Off, the track's outline is Tokens.outlineControl.
T.Switch {
    id: control

    implicitWidth: Math.max(control.implicitBackgroundWidth + control.leftInset + control.rightInset, control.implicitContentWidth + control.leftPadding + control.rightPadding)
    implicitHeight: Math.max(control.implicitBackgroundHeight + control.topInset + control.bottomInset, control.implicitContentHeight + control.topPadding + control.bottomPadding, control.implicitIndicatorHeight + control.topPadding + control.bottomPadding)
    padding: Tokens.space1
    spacing: Tokens.space2
    opacity: control.enabled ? 1 : Tokens.disabledOpacity
    // Click focus on every platform: Qt gives buttons Qt.TabFocus on macOS,
    // where a click would not focus one, and FocusReturn would have
    // nothing to give back to (the checklist of gui-design §6.4).
    focusPolicy: Qt.StrongFocus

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
        border.color: control.checked ? "transparent" : Tokens.outlineControl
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

    contentItem: IndicatorLabel {
        button: control
    }
}
