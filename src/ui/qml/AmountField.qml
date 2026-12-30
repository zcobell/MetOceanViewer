// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// A number with its label over it and its unit in it, as a form asks for one:
//
//     AmountField { label: qsTr("Add to every height"); unit: "m"
//                   value: form.amount; onEdited: text => form.amount = text }
//
// With `units`, `unit` is one of them and the user can choose another, in a
// picker beside the number.
// It shows `value` and never sets it: what is typed is `edited`, and its
// owner's to take. Empty it shows 0. Screen readers hear the label and the unit.
ColumnLayout {
    id: amount

    required property string label
    required property string unit
    required property string value
    // The units to choose from; none for a unit that is given.
    property list<string> units: []
    readonly property bool choosesUnit: amount.units.length > 0
    // A line under the field, which a screen reader hears with it; none if
    // empty.
    property string hint: ""
    readonly property alias field: input

    signal edited(string text)
    signal unitChosen(int index)
    signal accepted

    spacing: Tokens.space1

    FormLabel {
        Layout.fillWidth: true
        text: amount.label
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: Tokens.space2

        TextField {
            id: input

            Layout.fillWidth: true
            // Asked instead of the label's `visible`, which is false as the dialog leaves.
            rightPadding: unitLabel.shown ? unitLabel.implicitWidth + Tokens.space3 + Tokens.space2 : Tokens.space3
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

                readonly property bool shown: amount.unit !== "" && !amount.choosesUnit

                anchors.right: parent.right
                anchors.rightMargin: Tokens.space3
                anchors.verticalCenter: parent.verticalCenter
                visible: unitLabel.shown
                text: amount.unit
                color: Tokens.textSecondary
                Accessible.ignored: true
            }
        }

        PickerField {
            objectName: "unitField"
            // Of one width, whichever is chosen.
            Layout.preferredWidth: Tokens.formWidth / 4
            visible: amount.choosesUnit
            Accessible.name: qsTr("%1, unit").arg(amount.label)
            model: amount.units
            currentIndex: amount.units.indexOf(amount.unit)
            onActivated: index => amount.unitChosen(index)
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
