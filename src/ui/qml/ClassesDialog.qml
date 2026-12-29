// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The classes of error of a layer of high-water marks (docs/phase6-design.md
// §4.1): the seven limits between them, each between the two classes that meet
// there, in the unit of the layer's file. MarkClassesForm holds what is entered
// and says which limit cannot be right and why, beside its field. Nothing changes
// until Apply; Reset enters the app's own.
DialogFrame {
    id: dialog

    required property MarkClassesForm form
    readonly property int limits: dialog.form.breaks.length

    function edit(layer: layerKey) {
        dialog.form.open(layer);
        if (dialog.form.active)
            dialog.open();
    }
    function apply() {
        if (dialog.form.apply())
            dialog.close();
    }

    objectName: "classesDialog"
    title: qsTr("Classes of %1").arg(dialog.form.layerName)
    subtitle: qsTr("Modeled − observed, in the unit of the file")
    glyph: Icons.palette
    bodyPadding: 0

    onOpened: {
        const first = limitRows.itemAt(0) as LimitRow;
        first?.field.forceActiveFocus(Qt.PopupFocusReason);
        first?.field.selectAll();
    }
    onClosed: dialog.form.close()

    leadingButtons: Button {
        objectName: "resetButton"
        variant: Button.Quiet
        text: qsTr("Reset")
        onClicked: dialog.form.reset()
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

    component LimitRow: RowLayout {
        id: limit

        required property int index
        readonly property bool wrong: dialog.form.problemAt === limit.index
        readonly property alias field: input

        spacing: Tokens.space2

        MarkSwatch {
            markClass: dialog.form.classAt(limit.index)
        }
        TextField {
            id: input

            objectName: `limit${limit.index}`
            Layout.preferredWidth: Tokens.formWidth / 4
            rightPadding: unitLabel.implicitWidth + Tokens.space3 + Tokens.space2
            maximumLength: 40
            inputMethodHints: Qt.ImhFormattedNumbersOnly
            invalid: limit.wrong
            Accessible.name: qsTr("Limit %1 of %2, %3").arg(limit.index + 1).arg(dialog.limits).arg(dialog.form.unit)
            Accessible.description: limit.wrong ? dialog.form.problem : ""
            onTextEdited: dialog.form.setBreak(limit.index, input.text)
            onAccepted: dialog.apply()

            Binding {
                input.text: dialog.form.breaks[limit.index] ?? ""
            }

            TextLabel {
                id: unitLabel

                anchors.right: parent.right
                anchors.rightMargin: Tokens.space3
                anchors.verticalCenter: parent.verticalCenter
                text: dialog.form.unit
                color: Tokens.textSecondary
                Accessible.ignored: true
            }
        }
        MarkSwatch {
            markClass: dialog.form.classAt(limit.index + 1)
        }
        TextLabel {
            objectName: `limitProblem${limit.index}`
            Layout.fillWidth: true
            Layout.preferredWidth: 0
            // It keeps its room: the fields stay where they are.
            text: limit.wrong ? dialog.form.problem : ""
            color: Tokens.danger
            font.pixelSize: Tokens.labelSize
            wrapMode: Text.Wrap
            // The field's description.
            Accessible.ignored: true
        }
    }

    // A problem is told as it comes up.
    Connections {
        target: dialog.form
        enabled: dialog.opened

        property string told: ""

        function onChanged() {
            if (dialog.form.problem === told)
                return;
            told = dialog.form.problem;
            if (told !== "")
                body.Accessible.announce(told, Accessible.AnnouncementPoliteness.Polite);
        }
    }

    // It scrolls where the window is too low for it.
    FocusScroller {
        id: body

        objectName: "classesBody"
        width: parent ? parent.width : implicitWidth
        height: parent ? parent.height : implicitHeight
        room: Tokens.space6

        ColumnLayout {
            Layout.fillWidth: true
            Layout.preferredWidth: Tokens.formWidth
            spacing: Tokens.space1

            Repeater {
                id: limitRows

                model: dialog.limits

                delegate: LimitRow {
                    Layout.fillWidth: true
                }
            }

            CheckBox {
                id: forNewLayers

                objectName: "forNewLayers"
                Layout.topMargin: Tokens.space2
                text: qsTr("Use for new layers in %1").arg(dialog.form.unit)
                onToggled: dialog.form.forNewLayers = forNewLayers.checked

                // Not a plain binding, which a click would break.
                Binding {
                    forNewLayers.checked: dialog.form.forNewLayers
                }
            }
        }
    }
}
