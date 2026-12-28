// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// Another name for a project layer (docs/phase6-design.md §2.1), wherever the
// app shows one: the list, a station's header, the legends. The file keeps its
// own.
DialogFrame {
    id: dialog

    required property ProjectLayerListModel layers

    // Its layer's row, and the name it had.
    property int row: -1
    property string before: ""
    readonly property bool canApply: field.text.trim() !== ""

    function rename(row: int, name: string) {
        dialog.row = row;
        dialog.before = name;
        field.text = name;
        dialog.open();
    }
    function apply() {
        if (!dialog.canApply)
            return;
        dialog.layers.rename(dialog.row, field.text);
        dialog.close();
    }

    objectName: "renameDialog"
    title: qsTr("Rename %1").arg(dialog.before)
    glyph: Icons.edit

    onOpened: {
        field.forceActiveFocus(Qt.PopupFocusReason);
        field.selectAll();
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
            text: qsTr("Rename")
            enabled: dialog.canApply
            onClicked: dialog.apply()
        }
    ]

    ColumnLayout {
        TextField {
            id: field

            objectName: "nameField"
            Layout.fillWidth: true
            Layout.preferredWidth: Tokens.formWidth
            maximumLength: 200
            Accessible.name: qsTr("Name")
            onAccepted: dialog.apply()
        }
    }
}
