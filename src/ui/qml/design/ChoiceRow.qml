// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// One option of a ChoiceList (docs/gui-design.md §6.4): an icon, its text and
// under it a caption, which wraps; "" for none. Current, it is tinted and
// outlined in the accent, with a check mark at the right.
//
// Disabled alone, for an option that is not possible now, the caption should
// say why: the icon and the text are dimmed, the caption stays readable.
// Screen readers hear the caption as the row's description.
//
// Only the list's `stop` is a tab stop; the others take focus from a click, and
// from the list's arrow keys.
T.AbstractButton {
    id: control

    required property string glyph
    required property string caption
    required text

    // The list this row is in, or null: its parent is the list's column.
    readonly property ChoiceList list: control.parent?.parent as ChoiceList
    // Its place in the list. Not `index`, which a Repeater's delegate declares.
    readonly property int place: control.list ? control.list.rows.indexOf(control) : -1
    readonly property bool current: control.list !== null && control.place === control.list.currentIndex

    // The icon's and the text's color, and the hover and press feedback's.
    readonly property color foreground: control.current ? Tokens.textAccent : Tokens.textPrimary
    // Of all but the caption. A disabled list dims itself whole.
    readonly property real strength: control.enabled || !control.list || !control.list.enabled ? 1 : Tokens.disabledOpacity

    width: control.list ? control.list.width : control.implicitWidth
    implicitWidth: 2 * (Tokens.iconSize + control.spacing) + name.implicitWidth + control.leftPadding + control.rightPadding
    implicitHeight: Math.max(Tokens.controlHeight, control.contentItem.implicitHeight + control.topPadding + control.bottomPadding)
    horizontalPadding: Tokens.space3
    verticalPadding: Tokens.space2
    spacing: Tokens.space3
    focusPolicy: (control.list !== null && control.place === control.list.stop) || control.activeFocus ? Qt.StrongFocus : Qt.ClickFocus

    checkable: true
    checked: control.current
    onClicked: {
        control.list?.activated(control.place);
        // The click toggled it and broke the binding; the list's owner says
        // which row is chosen.
        control.checked = Qt.binding(() => control.current);
    }
    Keys.onReturnPressed: control.click()
    Keys.onEnterPressed: control.click()

    Accessible.role: Accessible.RadioButton
    Accessible.description: control.caption

    contentItem: Item {
        implicitHeight: Math.max(Tokens.iconSize, words.height)

        Icon {
            id: icon

            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            glyph: control.glyph
            color: control.current ? Tokens.textAccent : Tokens.textSecondary
            opacity: control.strength
        }

        Column {
            id: words

            anchors.left: icon.right
            anchors.right: mark.left
            anchors.leftMargin: control.spacing
            anchors.rightMargin: control.spacing
            anchors.verticalCenter: parent.verticalCenter

            TextLabel {
                id: name

                width: words.width
                text: control.text
                color: control.foreground
                opacity: control.strength
                font.weight: control.current ? Tokens.weightSemiBold : Tokens.weightMedium
                // The row carries the name and the description.
                Accessible.ignored: true
            }

            TextLabel {
                width: words.width
                visible: control.caption !== ""
                text: control.caption
                // The tint leaves the secondary color too little contrast.
                color: control.current ? Tokens.textPrimary : Tokens.textSecondary
                font.pixelSize: Tokens.labelSize
                wrapMode: Text.Wrap
                Accessible.ignored: true
            }
        }

        // It keeps its place while hidden, so the captions wrap alike.
        Icon {
            id: mark

            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            visible: control.current
            glyph: Icons.check
            color: Tokens.textAccent
            opacity: control.strength
        }
    }

    background: Rectangle {
        radius: Tokens.radiusMedium
        color: control.current ? Tokens.accentSoft : "transparent"
        border.color: control.current ? Tokens.accent : "transparent"
        border.width: Tokens.outlineWidth

        StateLayer {
            button: control
            color: control.foreground
            radius: parent.radius
        }

        FocusRing {
            visible: control.visualFocus
            radius: parent.radius
        }
    }
}
