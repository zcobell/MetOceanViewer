// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// A check box (docs/gui-design.md §6.4), its text, if any, at the right of
// the box. Checked, the box fills with the accent and shows a check mark;
// partially checked (tristate), a dash; unchecked, an empty box outlined
// in Tokens.outlineControl. A box without text needs an Accessible.name.
// Space and Enter cycle it; the focus ring shows around the box on
// keyboard focus.
T.CheckBox {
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

    // Qt does not report a partially checked box as mixed.
    Accessible.checkStateMixed: control.checkState === Qt.PartiallyChecked

    Keys.onReturnPressed: control.click()
    Keys.onEnterPressed: control.click()

    indicator: Rectangle {
        implicitWidth: Tokens.checkBoxSize
        implicitHeight: Tokens.checkBoxSize
        x: control.mirrored ? control.width - width - control.rightPadding : control.leftPadding
        y: control.topPadding + (control.availableHeight - height) / 2
        radius: Tokens.radiusSmall
        color: control.checkState === Qt.Unchecked ? "transparent" : Tokens.accent
        border.color: control.checkState === Qt.Unchecked ? Tokens.outlineControl : "transparent"
        border.width: Tokens.outlineWidth

        Icon {
            anchors.centerIn: parent
            visible: control.checkState !== Qt.Unchecked
            glyph: control.checkState === Qt.PartiallyChecked ? Icons.remove : Icons.check
            size: Tokens.checkMarkSize
            weight: Tokens.weightSemiBold
            color: Tokens.textOnAccent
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
