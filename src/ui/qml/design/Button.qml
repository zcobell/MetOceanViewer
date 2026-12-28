// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// A push button (docs/gui-design.md §6.4): its text, after an optional
// icon, in one of four variants.
//
//     Button { variant: Button.Primary; glyph: Icons.add; text: qsTr("Add data…") }
//
//   Primary    the one main action of a view: white on the accent
//   Secondary  any other action (the default): accent on a tint of it
//   Danger     an action that destroys something: red on a tint of red
//   Quiet      an action that should recede: primary text on a sunken fill
//
// Space and Enter press it, once however long they are held; the focus ring shows
// on keyboard focus.
T.Button {
    id: control

    enum Variant {
        Primary,
        Secondary,
        Danger,
        Quiet
    }

    property int variant: Button.Secondary
    // An Icons codepoint drawn before the text; none when empty.
    property string glyph: ""

    QtObject {
        id: look

        // The variant's text and icon color, and its fill.
        readonly property var colors: {
            switch (control.variant) {
            case Button.Primary:
                return [Tokens.textOnAccent, Tokens.accent];
            case Button.Secondary:
                return [Tokens.textAccent, Tokens.accentSoft];
            case Button.Danger:
                return [Tokens.danger, Tokens.dangerSoft];
            case Button.Quiet:
                return [Tokens.textPrimary, Tokens.surfaceSunken];
            default:
                console.warn(`Button: no variant ${control.variant}; drawn as Secondary`);
                return [Tokens.textAccent, Tokens.accentSoft];
            }
        }
        readonly property color foreground: look.colors[0]
        readonly property color fill: look.colors[1]
    }

    implicitWidth: Math.max(control.implicitBackgroundWidth + control.leftInset + control.rightInset, control.implicitContentWidth + control.leftPadding + control.rightPadding)
    implicitHeight: Math.max(control.implicitBackgroundHeight + control.topInset + control.bottomInset, control.implicitContentHeight + control.topPadding + control.bottomPadding)
    horizontalPadding: Tokens.space3
    verticalPadding: 0
    spacing: Tokens.space2
    opacity: control.enabled ? 1 : Tokens.disabledOpacity
    // Click focus on every platform: Qt gives buttons Qt.TabFocus on macOS,
    // where a click would not focus one, and FocusReturn would have
    // nothing to give back to (the checklist of gui-design §6.4).
    focusPolicy: Qt.StrongFocus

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

    contentItem: Item {
        implicitWidth: content.implicitWidth
        implicitHeight: content.implicitHeight

        Row {
            id: content

            anchors.centerIn: parent
            spacing: control.spacing

            Icon {
                anchors.verticalCenter: parent.verticalCenter
                visible: control.glyph !== ""
                glyph: control.glyph
                color: look.foreground
            }

            TextLabel {
                anchors.verticalCenter: parent.verticalCenter
                text: control.text
                color: look.foreground
                font.weight: Tokens.weightSemiBold
                // The button carries the name.
                Accessible.ignored: true
            }
        }
    }

    background: Rectangle {
        implicitWidth: Tokens.controlHeight
        implicitHeight: Tokens.controlHeight
        radius: Tokens.radiusMedium
        color: look.fill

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
}
