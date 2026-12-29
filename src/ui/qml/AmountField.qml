// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// A number with its label over it and its unit in it, as a form asks for one:
//
//     AmountField { label: qsTr("Move in time"); unit: "h"; value: form.hours
//                   onEdited: text => form.hours = text }
//
// It shows `value` and never sets it: what is typed is `edited`, and its
// owner's to take. Empty it shows 0. Screen readers hear the label and the unit.
ColumnLayout {
    id: amount

    required property string label
    required property string unit
    required property string value
    // A line under the field, which a screen reader hears with it; none if
    // empty.
    property string hint: ""
    readonly property alias field: input

    signal edited(string text)
    signal accepted

    spacing: Tokens.space1

    FormLabel {
        Layout.fillWidth: true
        text: amount.label
    }

    TextField {
        id: input

        Layout.fillWidth: true
        // Asked instead of the label's `visible`, which is false as the dialog leaves.
        rightPadding: amount.unit !== "" ? unitLabel.implicitWidth + Tokens.space3 + Tokens.space2 : Tokens.space3
        maximumLength: 40
        placeholderText: "0"
        inputMethodHints: Qt.ImhFormattedNumbersOnly
        Accessible.name: amount.unit === "" ? amount.label : qsTr("%1, %2").arg(amount.label).arg(amount.unit)
        Accessible.description: amount.hint
        onTextEdited: amount.edited(input.text)
        onAccepted: amount.accepted()

        Binding {
            input.text: amount.value
        }

        TextLabel {
            id: unitLabel

            anchors.right: parent.right
            anchors.rightMargin: Tokens.space3
            anchors.verticalCenter: parent.verticalCenter
            visible: amount.unit !== ""
            text: amount.unit
            color: Tokens.textSecondary
            Accessible.ignored: true
        }
    }

    TextLabel {
        Layout.fillWidth: true
        visible: amount.hint !== ""
        text: amount.hint
        color: Tokens.textSecondary
        font.pixelSize: Tokens.captionSize
        wrapMode: Text.Wrap
        // The field's description.
        Accessible.ignored: true
    }
}
