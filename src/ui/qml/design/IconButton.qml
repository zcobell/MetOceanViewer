// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// A square button that shows only an icon (docs/gui-design.md §6.4):
//
//     IconButton { glyph: Icons.settings; text: qsTr("Settings") }
//
// Its text is never drawn: it is the tooltip, shown on hover and on
// keyboard focus, and the name screen readers announce, so it is required.
// Escape hides the tooltip until the pointer or the focus comes back.
// Checkable: checked, the icon takes the accent on a tint of it, and it is
// still a button to screen readers, a pressed one. Space and Enter press
// it; the focus ring shows on keyboard focus.
T.AbstractButton {
    id: control

    required property string glyph
    required text

    // Hovered or focused from the keyboard: the tooltip opens, after its
    // delay. Escape closes it until this turns false and true again.
    readonly property bool toolTipWanted: control.hovered || control.visualFocus

    implicitWidth: Tokens.controlHeight
    implicitHeight: Tokens.controlHeight
    padding: 0
    opacity: control.enabled ? 1 : Tokens.disabledOpacity

    // Qt names a checkable button a check box.
    Accessible.role: Accessible.Button

    // Set, not bound, so that Escape can close it.
    onToolTipWantedChanged: toolTip.visible = control.toolTipWanted

    Keys.onReturnPressed: control.click()
    Keys.onEnterPressed: control.click()
    Keys.onEscapePressed: event => {
        event.accepted = toolTip.visible;
        toolTip.close();
    }

    QtObject {
        id: look

        readonly property color foreground: control.checked ? Tokens.textAccent : Tokens.textSecondary
    }

    contentItem: Icon {
        glyph: control.glyph
        color: look.foreground
    }

    background: Rectangle {
        radius: Tokens.radiusMedium
        color: control.checked ? Tokens.accentSoft : "transparent"

        StateLayer {
            button: control
            color: look.foreground
            radius: parent.radius
        }

        FocusRing {
            visible: control.visualFocus
            radius: parent.radius
        }
    }

    ToolTip {
        id: toolTip

        text: control.text
    }
}
