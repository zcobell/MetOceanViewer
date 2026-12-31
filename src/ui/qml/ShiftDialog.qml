// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// A constant shift of a project layer (docs/phase6-design.md §2.1, decision
// 52): what is added to every value of one of its series, whether its heights
// are then on another datum, and how much later all of it is. ShiftForm holds
// what is entered and says what comes of it: at the foot the highest value
// before and after, or why the shift cannot be applied. A factor that came with a
// session of MetOceanViewer 4 is told above the shift, and can only be removed.
// Nothing changes until Apply: "Remove factor" and "Remove shift" take theirs
// out of the entries.
DialogFrame {
    id: dialog

    required property ShiftForm form

    function edit(layer: layerKey) {
        dialog.form.open(layer);
        if (dialog.form.active)
            dialog.open();
    }
    function apply() {
        if (dialog.form.apply())
            dialog.close();
    }

    objectName: "shiftDialog"
    title: qsTr("Shift %1").arg(dialog.form.layerName)
    subtitle: dialog.form.columnLine
    glyph: Icons.swap_vert
    bodyPadding: 0

    onOpened: {
        amount.field.forceActiveFocus(Qt.PopupFocusReason);
        amount.field.selectAll();
    }

    leadingButtons: Button {
        id: removeShift

        objectName: "removeShiftButton"
        visible: dialog.form.shifted
        enabled: dialog.form.shiftEntered
        text: qsTr("Remove shift")
        // It is off without a shift, which is entered in the field.
        onClicked: {
            const reason = removeShift.focusReason;
            dialog.form.removeShift();
            QuietFocus.give(amount.field, reason);
        }
    }
    buttons: [
        Button {
            objectName: "cancelButton"
            variant: Button.Quiet
            text: qsTr("Cancel")
            onClicked: dialog.close()
        },
        Button {
            objectName: "applyButton"
            variant: Button.Primary
            text: qsTr("Apply")
            enabled: dialog.form.problem === ""
            onClicked: dialog.apply()
        }
    ]

    // It scrolls where the window is too low for it.
    FocusScroller {
        objectName: "shiftBody"
        width: parent ? parent.width : implicitWidth
        height: parent ? parent.height : implicitHeight
        room: Tokens.space6

        ColumnLayout {
            Layout.fillWidth: true
            Layout.preferredWidth: Tokens.formWidth
            spacing: Tokens.space4

            ColumnLayout {
                Layout.fillWidth: true
                visible: dialog.form.columnNames.length > 1
                spacing: Tokens.space1

                FormLabel {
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

            RowLayout {
                objectName: "factorRow"
                Layout.fillWidth: true
                visible: dialog.form.factor !== ""
                spacing: Tokens.space2

                TextLabel {
                    objectName: "factorText"
                    Layout.fillWidth: true
                    text: qsTr("Every value is first multiplied by a factor: %1").arg(dialog.form.factor)
                    wrapMode: Text.Wrap
                }
                LinkButton {
                    id: removeFactor

                    objectName: "removeFactorButton"
                    text: qsTr("Remove factor")
                    // It goes with the factor.
                    onClicked: {
                        const reason = removeFactor.focusReason;
                        dialog.form.removeFactor();
                        QuietFocus.give(amount.field, reason);
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                uniformCellSizes: true
                spacing: Tokens.space4

                AmountField {
                    id: amount

                    objectName: "amountField"
                    Layout.fillWidth: true
                    // One line, though only one has a hint.
                    Layout.alignment: Qt.AlignTop
                    label: dialog.form.isHeight ? qsTr("Add to every height") : qsTr("Add to every value")
                    unit: dialog.form.amountUnit
                    value: dialog.form.amount
                    onEdited: text => dialog.form.amount = text
                    onAccepted: dialog.apply()
                }
                AmountField {
                    objectName: "laterField"
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignTop
                    label: qsTr("Make later by")
                    hint: qsTr("Negative is earlier.")
                    unit: dialog.form.laterUnitNames[dialog.form.laterUnit]
                    units: dialog.form.laterUnitNames
                    value: dialog.form.later
                    onEdited: text => dialog.form.later = text
                    onUnitChosen: index => dialog.form.laterUnit = index
                    onAccepted: dialog.apply()
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                visible: dialog.form.isHeight
                spacing: Tokens.space2

                ChoiceList {
                    objectName: "datumChoice"
                    Layout.fillWidth: true
                    Accessible.name: qsTr("Datum of the heights")
                    currentIndex: dialog.form.onAnotherDatum ? 1 : 0
                    onActivated: index => dialog.form.onAnotherDatum = index === 1

                    ChoiceRow {
                        glyph: Icons.straighten
                        text: dialog.form.datumNow === "" ? qsTr("The heights stay on their datum") : qsTr("The heights stay on %1").arg(dialog.form.datumNow)
                        caption: qsTr("A correction, such as a missing seasonal rise of the sea")
                    }
                    ChoiceRow {
                        glyph: Icons.swap_vert
                        enabled: dialog.form.datumObstacle === ""
                        text: qsTr("Put the heights on another datum")
                        caption: enabled ? qsTr("The same difference is used at every station.") : dialog.form.datumObstacle
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    Layout.leftMargin: Tokens.space3
                    enabled: dialog.form.onAnotherDatum
                    spacing: Tokens.space2

                    FormLabel {
                        text: qsTr("New datum")
                        opacity: parent.enabled ? 1 : Tokens.disabledOpacity
                    }
                    PickerField {
                        id: datumField

                        objectName: "datumField"
                        Layout.preferredWidth: Tokens.formWidth / 3
                        Accessible.name: qsTr("New datum")
                        model: dialog.form.datumNames
                        currentIndex: dialog.form.datumIndex
                        displayText: datumField.currentIndex < 0 ? qsTr("Choose") : datumField.currentText
                        onActivated: index => dialog.form.datumIndex = index
                    }
                }
            }

            OutcomeLine {
                Layout.fillWidth: true
                live: dialog.opened
                problem: dialog.form.problem
                outcome: [dialog.form.example, qsTr("The file is not changed. The shift is shown in the list and the chart.")].filter(said => said !== "").join("\n")
            }
        }
    }
}
