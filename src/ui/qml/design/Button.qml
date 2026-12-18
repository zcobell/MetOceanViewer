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
// Space and Enter press it; the focus ring shows on keyboard focus.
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

    readonly property color foregroundColor: {
        switch (control.variant) {
        case Button.Primary:
            return Tokens.textOnAccent;
        case Button.Danger:
            return Tokens.danger;
        case Button.Quiet:
            return Tokens.textPrimary;
        default:
            return Tokens.textAccent;
        }
    }
    readonly property color fillColor: {
        switch (control.variant) {
        case Button.Primary:
            return Tokens.accent;
        case Button.Danger:
            return Tokens.dangerSoft;
        case Button.Quiet:
            return Tokens.surfaceSunken;
        default:
            return Tokens.accentSoft;
        }
    }

    implicitWidth: Math.max(control.implicitBackgroundWidth + control.leftInset + control.rightInset, control.implicitContentWidth + control.leftPadding + control.rightPadding)
    implicitHeight: Math.max(control.implicitBackgroundHeight + control.topInset + control.bottomInset, control.implicitContentHeight + control.topPadding + control.bottomPadding)
    horizontalPadding: Tokens.space3
    verticalPadding: 0
    spacing: Tokens.space2
    opacity: control.enabled ? 1 : Tokens.disabledOpacity

    Keys.onReturnPressed: control.click()
    Keys.onEnterPressed: control.click()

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
                color: control.foregroundColor
            }

            TextLabel {
                anchors.verticalCenter: parent.verticalCenter
                text: control.text
                color: control.foregroundColor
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
        color: control.fillColor

        StateLayer {
            button: control
            color: control.foregroundColor
            radius: parent.radius
        }

        FocusRing {
            visible: control.visualFocus
            radius: parent.radius
        }
    }
}
