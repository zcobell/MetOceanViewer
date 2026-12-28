// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// A constant shift of a project layer (docs/phase6-design.md §2.1, decision
// 134): what is added to every value of one of its series, whether its heights
// are then on another datum, and how much later all of it is. ShiftForm holds
// what is entered and says what comes of it: at the foot the highest value
// before and after, or why the shift cannot be applied. Nothing changes until
// Apply; Remove shift takes all of it off again.
DialogFrame {
    id: dialog

    required property ShiftForm form

    function edit(row: int) {
        dialog.form.open(row);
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
        objectName: "removeShiftButton"
        visible: dialog.form.shifted
        text: qsTr("Remove shift")
        onClicked: {
            dialog.form.removeShift();
            dialog.close();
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
                Layout.fillWidth: true
                uniformCellSizes: true
                spacing: Tokens.space4

                AmountField {
                    id: amount

                    objectName: "amountField"
                    Layout.fillWidth: true
                    label: dialog.form.isHeight ? qsTr("Add to every height") : qsTr("Add to every value")
                    unit: dialog.form.amountUnit
                    value: dialog.form.amount
                    onEdited: text => dialog.form.amount = text
                    onAccepted: dialog.apply()
                }
                AmountField {
                    objectName: "hoursField"
                    Layout.fillWidth: true
                    label: qsTr("Move in time")
                    unit: qsTr("h")
                    value: dialog.form.hours
                    onEdited: text => dialog.form.hours = text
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
                        enabled: dialog.form.datumNow !== ""
                        text: qsTr("The heights are then on another datum")
                        caption: enabled ? qsTr("You know the difference between the two at this place") : qsTr("The datum they are on now is not known. State it first, under “Units and datum”.")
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

            // What comes of it, or why nothing does.
            Rectangle {
                id: outcome

                readonly property bool isProblem: dialog.form.problem !== ""

                Layout.fillWidth: true
                implicitHeight: outcomeText.implicitHeight + 2 * Tokens.space3
                radius: Tokens.radiusMedium
                color: outcome.isProblem ? Tokens.dangerSoft : Tokens.surfaceSunken

                TextLabel {
                    id: outcomeText

                    objectName: "outcome"
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.margins: Tokens.space3
                    anchors.verticalCenter: parent.verticalCenter
                    text: outcome.isProblem ? dialog.form.problem : [dialog.form.example, qsTr("The file is not changed. The shift is shown in the list and the chart.")].filter(said => said !== "").join("\n")
                    color: outcome.isProblem ? Tokens.danger : Tokens.textSecondary
                    font.pixelSize: Tokens.labelSize
                    wrapMode: Text.Wrap
                }
            }
        }
    }

    Connections {
        target: dialog.form

        // A problem as it comes up, not at every key.
        function onChanged() {
            if (dialog.form.problem !== said.last && dialog.opened && dialog.form.problem !== "")
                outcomeText.Accessible.announce(dialog.form.problem, Accessible.AnnouncementPoliteness.Polite);
            said.last = dialog.form.problem;
        }
    }
    QtObject {
        id: said

        property string last: ""
    }
}
