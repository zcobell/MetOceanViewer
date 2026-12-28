// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// What a project layer's file leaves out (docs/phase6-design.md §2.1): what each
// of its series measures, in which unit and above which datum. What the file
// says is shown and cannot be changed; the rest the user states. UnitsForm holds
// what is stated. Nothing changes until Apply. Of a file that says it all, the
// dialog only shows it.
DialogFrame {
    id: dialog

    required property UnitsForm form

    function edit(row: int) {
        dialog.form.open(row);
        if (dialog.form.active)
            dialog.open();
    }

    // One thing that is known, or stated from a list.
    component Stated: RowLayout {
        id: stated

        required property string label
        required property statedField field

        signal chosen(int row)

        Layout.fillWidth: true
        spacing: Tokens.space3
        // To screen readers a known one is a line of text.
        Accessible.role: Accessible.StaticText
        Accessible.name: qsTr("%1: %2").arg(stated.label).arg(stated.field.applies ? stated.field.text : known.text)
        Accessible.ignored: picker.visible

        FormLabel {
            Layout.preferredWidth: Tokens.formWidth / 4
            text: stated.label
        }
        TextLabel {
            id: known

            Layout.fillWidth: true
            Layout.preferredHeight: Tokens.controlHeight
            visible: !picker.visible
            verticalAlignment: Text.AlignVCenter
            text: stated.field.applies ? stated.field.text : qsTr("None: it is not measured from one")
            color: stated.field.applies ? Tokens.textPrimary : Tokens.textSecondary
            elide: Text.ElideRight
            Accessible.ignored: true
        }
        PickerField {
            id: picker

            objectName: "statedPicker"

            Layout.fillWidth: true
            visible: stated.field.applies && !stated.field.known
            Accessible.name: stated.label
            model: stated.field.choices
            currentIndex: stated.field.index
            onActivated: index => stated.chosen(index)
        }
    }

    objectName: "unitsDialog"
    title: qsTr("Units and datum of %1").arg(dialog.form.layerName)
    glyph: Icons.straighten
    bodyPadding: 0

    buttons: [
        Button {
            objectName: "cancelButton"
            variant: Button.Quiet
            text: dialog.form.complete ? qsTr("Close") : qsTr("Cancel")
            onClicked: dialog.close()
        },
        Button {
            objectName: "applyButton"
            variant: Button.Primary
            visible: !dialog.form.complete
            text: qsTr("Apply")
            enabled: dialog.form.problem === ""
            onClicked: {
                if (dialog.form.apply())
                    dialog.close();
            }
        }
    ]

    FocusScroller {
        objectName: "unitsBody"
        width: parent ? parent.width : implicitWidth
        height: parent ? parent.height : implicitHeight
        room: Tokens.space6

        ColumnLayout {
            Layout.fillWidth: true
            Layout.preferredWidth: Tokens.formWidth
            spacing: Tokens.space2

            TextLabel {
                Layout.fillWidth: true
                Layout.preferredWidth: 0
                Layout.bottomMargin: Tokens.space2
                text: dialog.form.complete ? qsTr("The file says all of this itself.") : qsTr("State what the file does not say. What it says itself cannot be changed here.")
                color: Tokens.textSecondary
                font.pixelSize: Tokens.labelSize
                wrapMode: Text.Wrap
            }

            RowLayout {
                Layout.fillWidth: true
                visible: dialog.form.columnNames.length > 1
                spacing: Tokens.space3

                FormLabel {
                    Layout.preferredWidth: Tokens.formWidth / 4
                    text: qsTr("Series")
                }
                PickerField {
                    objectName: "columnField"
                    Layout.fillWidth: true
                    Accessible.name: qsTr("Series")
                    model: dialog.form.columnNames
                    currentIndex: dialog.form.column
                    onActivated: index => dialog.form.column = index
                }
            }

            Stated {
                objectName: "quantity"
                label: qsTr("Quantity")
                field: dialog.form.quantity
                onChosen: row => dialog.form.chooseQuantity(row)
            }
            Stated {
                objectName: "unit"
                label: qsTr("Unit")
                field: dialog.form.unit
                onChosen: row => dialog.form.chooseUnit(row)
            }
            Stated {
                objectName: "datum"
                label: qsTr("Datum")
                field: dialog.form.datum
                onChosen: row => dialog.form.chooseDatum(row)
            }

            TextLabel {
                objectName: "problem"
                Layout.fillWidth: true
                Layout.preferredWidth: 0
                visible: dialog.form.problem !== ""
                text: dialog.form.problem
                color: Tokens.danger
                font.pixelSize: Tokens.labelSize
                wrapMode: Text.Wrap
            }
        }
    }
}
