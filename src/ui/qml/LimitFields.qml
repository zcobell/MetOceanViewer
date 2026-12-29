// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The limits of the classes of error of high-water marks, to edit
// (docs/phase6-design.md §4.1): each between the two classes that meet there,
// lowest first, in the unit of the marks' file. MarkBreaks holds what is
// entered and says which limit cannot be right and why, which stands beside its
// field and is told as it comes up.
ColumnLayout {
    id: fields

    required property MarkBreaks limits

    // Enter in a field.
    signal accepted

    function focusFirst() {
        const first = limitRows.itemAt(0) as LimitRow;
        first?.field.forceActiveFocus(Qt.PopupFocusReason);
        first?.field.selectAll();
    }

    spacing: Tokens.space1

    component LimitRow: RowLayout {
        id: limit

        required property int index
        readonly property bool wrong: fields.limits.problemAt === limit.index
        readonly property alias field: input

        spacing: Tokens.space2

        MarkSwatch {
            markClass: fields.limits.classAt(limit.index)
        }
        TextField {
            id: input

            objectName: `limit${limit.index}`
            Layout.preferredWidth: Tokens.formWidth / 4
            rightPadding: unitLabel.implicitWidth + Tokens.space3 + Tokens.space2
            maximumLength: 40
            inputMethodHints: Qt.ImhFormattedNumbersOnly
            invalid: limit.wrong
            Accessible.name: qsTr("Limit %1 of %2, %3").arg(limit.index + 1).arg(limitRows.count).arg(fields.limits.unit)
            Accessible.description: limit.wrong ? fields.limits.problem : ""
            onTextEdited: fields.limits.type(limit.index, input.text)
            onAccepted: fields.accepted()

            Binding {
                input.text: fields.limits.texts[limit.index] ?? ""
            }

            TextLabel {
                id: unitLabel

                anchors.right: parent.right
                anchors.rightMargin: Tokens.space3
                anchors.verticalCenter: parent.verticalCenter
                text: fields.limits.unit
                color: Tokens.textSecondary
                Accessible.ignored: true
            }
        }
        MarkSwatch {
            markClass: fields.limits.classAt(limit.index + 1)
        }
        TextLabel {
            objectName: `limitProblem${limit.index}`
            Layout.fillWidth: true
            Layout.preferredWidth: 0
            // It keeps its room: the fields stay where they are.
            text: limit.wrong ? fields.limits.problem : ""
            color: Tokens.danger
            font.pixelSize: Tokens.labelSize
            wrapMode: Text.Wrap
            // The field's description.
            Accessible.ignored: true
        }
    }

    Connections {
        target: fields.limits
        enabled: fields.visible

        property string told: ""

        function onChanged() {
            if (fields.limits.problem === told)
                return;
            told = fields.limits.problem;
            if (told !== "")
                fields.Accessible.announce(told, Accessible.AnnouncementPoliteness.Polite);
        }
    }

    Repeater {
        id: limitRows

        model: fields.limits.texts.length

        delegate: LimitRow {
            Layout.fillWidth: true
        }
    }
}
