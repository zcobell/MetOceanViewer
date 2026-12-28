// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// A field that opens a popup (docs/gui-design.md §6.4): on a field's sunken
// fill, an optional icon, the field's label in a lighter type, its value,
// and a chevron, or a turning mark while `busy`. MenuField is one; the
// Details bar's Range field opens its own popover.
//
//     FieldButton {
//         label: qsTr("Range")
//         glyph: Icons.calendar_today
//         text: query.rangeText
//         onOpenRequested: rangePopover.toggle()
//     }
//
// Space, Enter and Alt Down ask for the popup (openRequested), as a click
// does. A field with an `unavailableReason` is drawn disabled but keeps
// its tab stop: a click or a key shows the reason in its tooltip, which
// screen readers hear as its description, instead of asking for the
// popup. Screen readers hear "<label>: <value>", a combo box (it has a
// popup); a long value elides, and the tooltip shows it whole. A field
// whose value is a short form gives the whole in `fullText`: screen readers
// hear it for the value, and the tooltip always shows it.
T.AbstractButton {
    id: control

    // What the field is: "Parameter", "Datum".
    required property string label
    // The label shows before the value unless a glyph stands for it.
    readonly property bool labelShown: control.label !== "" && control.glyph === ""
    // An Icons codepoint before the label; none when empty.
    property string glyph: ""
    // The value is not known yet (a list loading): a turning mark replaces
    // the chevron.
    property bool busy: false
    // Why the field cannot open now; empty while it can.
    property string unavailableReason: ""
    // The value's own description (its unit, what it stands for).
    property string detail: ""
    // The value in full, when `text` is a short form of it.
    property string fullText: ""
    // What the field says of itself, aloud and in its tooltip.
    readonly property string spoken: {
        const whole = control.fullText || control.text;
        return whole === "" ? control.label : qsTr("%1: %2").arg(control.label).arg(whole);
    }

    readonly property bool available: control.unavailableReason === ""
    // Hovered or focused from the keyboard with something to say: the
    // value in full, or why the field is off.
    readonly property bool toolTipWanted: (control.hovered || control.visualFocus) && (!control.available || control.fullText !== "" || value.truncated)

    // The popup is wanted, or, while it is open, its end: the popup's
    // toggle() does either.
    signal openRequested

    implicitWidth: Math.max(control.implicitBackgroundWidth + control.leftInset + control.rightInset, control.implicitContentWidth + control.leftPadding + control.rightPadding)
    implicitHeight: Math.max(control.implicitBackgroundHeight + control.topInset + control.bottomInset, control.implicitContentHeight + control.topPadding + control.bottomPadding)
    leftPadding: Tokens.space3
    rightPadding: Tokens.space2
    verticalPadding: 0
    spacing: Tokens.space2
    opacity: control.enabled && control.available ? 1 : Tokens.disabledOpacity
    focusPolicy: Qt.StrongFocus

    Accessible.role: Accessible.ComboBox
    Accessible.name: control.spoken
    Accessible.description: control.available ? control.detail : control.unavailableReason

    function request() {
        if (control.available) {
            // Not over the popup.
            toolTip.close();
            control.openRequested();
        } else {
            toolTip.visible = true;
        }
    }

    onClicked: control.request()
    onToolTipWantedChanged: toolTip.visible = control.toolTipWanted
    Keys.onReturnPressed: control.request()
    Keys.onEnterPressed: control.request()
    Keys.onDownPressed: event => {
        if (event.modifiers & Qt.AltModifier)
            control.request();
        else
            event.accepted = false;
    }
    Keys.onEscapePressed: event => {
        event.accepted = toolTip.visible;
        toolTip.close();
    }

    contentItem: Item {
        implicitWidth: (control.glyph !== "" ? leading.implicitWidth + control.spacing : 0) + (control.labelShown ? labelText.implicitWidth + control.spacing : 0) + value.implicitWidth + control.spacing + trailing.width
        implicitHeight: Math.max(leading.implicitHeight, value.implicitHeight, trailing.height)

        Icon {
            id: leading

            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            visible: control.glyph !== ""
            glyph: control.glyph
            color: Tokens.textSecondary
        }

        TextLabel {
            id: labelText

            anchors.left: control.glyph !== "" ? leading.right : parent.left
            anchors.leftMargin: control.glyph !== "" ? control.spacing : 0
            anchors.verticalCenter: parent.verticalCenter
            visible: control.labelShown
            width: control.labelShown ? implicitWidth : 0
            text: control.label
            color: Tokens.textSecondary
            font.pixelSize: Tokens.labelSize
            // The field carries the name.
            Accessible.ignored: true
        }

        TextLabel {
            id: value

            anchors.left: labelText.right
            anchors.leftMargin: control.labelShown ? control.spacing : 0
            anchors.right: trailing.left
            anchors.rightMargin: control.spacing
            anchors.verticalCenter: parent.verticalCenter
            text: control.text
            color: control.busy ? Tokens.textSecondary : Tokens.textPrimary
            font.weight: control.busy ? Tokens.weightRegular : Tokens.weightMedium
            Accessible.ignored: true
        }

        // The chevron, or the turning mark while busy.
        Item {
            id: trailing

            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            width: chevron.implicitWidth
            height: chevron.implicitHeight

            Icon {
                id: chevron

                anchors.centerIn: parent
                visible: !control.busy
                glyph: Icons.expand_more
                color: Tokens.textTertiary
            }

            Icon {
                objectName: "busyMark"
                anchors.centerIn: parent
                visible: control.busy
                glyph: Icons.progress_activity
                color: Tokens.textTertiary

                RotationAnimator on rotation {
                    running: control.busy && control.visible
                    from: 0
                    to: 360
                    duration: Tokens.progressRunDuration
                    loops: Animation.Infinite
                }
            }
        }
    }

    background: FieldBackground {
        outlined: control.hovered || control.activeFocus || control.down
        ringShown: control.visualFocus
    }

    ToolTip {
        id: toolTip

        text: control.available ? control.spoken : control.unavailableReason
    }
}
