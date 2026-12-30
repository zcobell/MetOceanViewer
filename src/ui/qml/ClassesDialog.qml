// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The classes of error of a layer of high-water marks: the seven limits between
// them (LimitFields). Nothing changes until Apply; Reset enters the app's own. It
// closes when its layer goes.
DialogFrame {
    id: dialog

    required property MarkClassesForm form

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

    onOpened: limitFields.focusFirst()
    onClosed: dialog.form.close()

    readonly property Connections edited: Connections {
        target: dialog.form

        function onChanged() {
            if (!dialog.form.active)
                dialog.close();
        }
    }

    leadingButtons: Button {
        objectName: "resetButton"
        variant: Button.Quiet
        text: qsTr("Reset")
        onClicked: dialog.form.limits.reset()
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
            enabled: dialog.form.canApply
            onClicked: dialog.apply()
        }
    ]

    // It scrolls where the window is too low for it.
    FocusScroller {
        objectName: "classesBody"
        width: parent ? parent.width : implicitWidth
        height: parent ? parent.height : implicitHeight
        room: Tokens.space6

        ColumnLayout {
            Layout.fillWidth: true
            Layout.preferredWidth: Tokens.formWidth
            spacing: Tokens.space1

            LimitFields {
                id: limitFields

                Layout.fillWidth: true
                limits: dialog.form.limits
                onAccepted: dialog.apply()
            }

            CheckBox {
                id: forNewLayers

                objectName: "forNewLayers"
                Layout.topMargin: Tokens.space2
                text: qsTr("Use for new layers in %1").arg(dialog.form.limits.unit)
                onToggled: dialog.form.forNewLayers = forNewLayers.checked

                // Not a plain binding, which a click would break.
                Binding {
                    forNewLayers.checked: dialog.form.forNewLayers
                }
            }
        }
    }
}
