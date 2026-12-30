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
// it, once however long they are held; the focus ring shows on keyboard
// focus. A `badge` above 0 shows that count at the icon's corner; say what it
// counts in Accessible.description.
//
// A checkable one whose icon says the state (a favorite's star) sets
// `fillsWhenChecked`: checked, the icon is drawn filled in `filledColor`
// with no tint; unchecked, its outline in the normal icon color.
//
//     IconButton { glyph: Icons.star; checkable: true; fillsWhenChecked: true
//                  filledColor: Tokens.warning; text: qsTr("Favorite") }
//
// A click or a key asks for what the button does (`requested`). With an
// `unavailableReason` it is drawn disabled but keeps its tab stop and the
// focus, as a FieldButton does: its tooltip says the reason, on a press too,
// and screen readers hear it as its description. For a button that is off for a
// while under its own press, or whose reason is not to be seen beside it.
// `clicked` comes while it is off too, so take `requested`. A button that sets
// its own Accessible.description, as one with a badge does, no longer says the
// reason to screen readers.
//
//     IconButton { glyph: Icons.refresh; text: qsTr("Refresh")
//                  unavailableReason: details.refreshNote
//                  onRequested: details.refresh() }
T.AbstractButton {
    id: control

    required property string glyph
    required text
    property bool fillsWhenChecked: false
    property color filledColor: Tokens.textAccent
    // A count shown at the icon's corner; none when 0.
    property int badge: 0
    // Why the button does nothing now; empty while it does.
    property string unavailableReason: ""
    readonly property bool available: control.unavailableReason === ""

    // The button was pressed while it is available.
    signal requested

    // Hovered or focused from the keyboard: the tooltip opens, after its
    // delay. Escape closes it until this turns false and true again.
    readonly property bool toolTipWanted: control.hovered || control.visualFocus

    implicitWidth: Tokens.controlHeight
    implicitHeight: Tokens.controlHeight
    padding: 0
    opacity: control.enabled && control.available ? 1 : Tokens.disabledOpacity
    // Click focus on every platform: Qt gives buttons Qt.TabFocus on macOS,
    // where a click would not focus one, and FocusReturn would have
    // nothing to give back to (the checklist of gui-design §6.4).
    focusPolicy: Qt.StrongFocus

    // Qt names a checkable button a check box.
    Accessible.role: Accessible.Button
    Accessible.description: control.unavailableReason

    onClicked: {
        if (control.available) {
            // Its text may be about to change under the pointer.
            toolTip.close();
            control.requested();
        } else {
            toolTip.visible = true;
        }
    }
    // Set, not bound, so that Escape can close it.
    onToolTipWantedChanged: toolTip.visible = control.toolTipWanted

    // A key held down presses once: what its press leads to may put the focus on
    // another button. Space presses on its release, and on X11 and Wayland each
    // repeat is a release and a press.
    Keys.onReturnPressed: event => {
        if (!event.isAutoRepeat)
            control.click();
    }
    Keys.onEnterPressed: event => {
        if (!event.isAutoRepeat)
            control.click();
    }
    Keys.onSpacePressed: event => event.accepted = event.isAutoRepeat
    Keys.onReleased: event => event.accepted = event.key === Qt.Key_Space && event.isAutoRepeat
    Keys.onEscapePressed: event => {
        event.accepted = toolTip.visible;
        toolTip.close();
    }

    QtObject {
        id: look

        readonly property bool filled: control.fillsWhenChecked && control.checked
        readonly property color foreground: look.filled ? control.filledColor : control.checked ? Tokens.textAccent : Tokens.textSecondary
    }

    contentItem: Icon {
        glyph: control.glyph
        filled: look.filled
        color: look.foreground

        // The icon fills the button and draws its glyph in the middle.
        Item {
            anchors.centerIn: parent
            // The badge stays inside the button.
            anchors.horizontalCenterOffset: -1
            anchors.verticalCenterOffset: 1
            width: Tokens.iconSize
            height: Tokens.iconSize

            CountBadge {
                count: control.badge
            }
        }
    }

    background: Rectangle {
        radius: Tokens.radiusMedium
        color: control.checked && !control.fillsWhenChecked ? Tokens.accentSoft : "transparent"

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

        text: control.available ? control.text : control.unavailableReason
    }
}
