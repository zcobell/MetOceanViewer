// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import QtQuick.Shapes
import MetOceanViewer.Design

// The selected station while it is not compared (docs/chart-design.md §7.3): a
// dashed row with the hollow letter it would take, Add, and Details, which goes
// back to it. In a full set Add is off, and the row says why.
Item {
    id: candidate

    required property ComparePanel panel

    // Add was pressed. `byKeyboard`: its ring showed.
    signal addRequested(bool byKeyboard)

    implicitHeight: content.implicitHeight + 2 * Tokens.space2

    Accessible.role: Accessible.Grouping
    Accessible.name: qsTr("%1, selected, not compared").arg(candidate.panel.candidateName)
    Accessible.description: candidate.panel.candidateNote

    Shape {
        anchors.fill: parent

        ShapePath {
            strokeColor: Tokens.outlineControl
            strokeWidth: Tokens.outlineWidth
            strokeStyle: ShapePath.DashLine
            dashPattern: [4, 3]
            fillColor: "transparent"

            PathRectangle {
                x: Tokens.outlineWidth / 2
                y: Tokens.outlineWidth / 2
                width: candidate.width - Tokens.outlineWidth
                height: candidate.height - Tokens.outlineWidth
                radius: Tokens.radiusMedium
            }
        }
    }

    ColumnLayout {
        id: content

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: Tokens.space1
        anchors.rightMargin: Tokens.space2
        anchors.verticalCenter: parent.verticalCenter
        spacing: Tokens.space1

        RowLayout {
            Layout.fillWidth: true
            spacing: Tokens.space2

            LetterDisc {
                Layout.rightMargin: Tokens.space1
                letter: candidate.panel.candidateLetter
                size: Tokens.memberDiscSize
                hollow: true
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0

                TextLabel {
                    objectName: "candidateName"
                    Layout.fillWidth: true
                    text: candidate.panel.candidateName
                    font.weight: Tokens.weightMedium
                    Accessible.ignored: true
                }

                NumberLabel {
                    objectName: "candidateDetail"
                    Layout.fillWidth: true
                    text: candidate.panel.candidateDetail
                    color: Tokens.textSecondary
                    font.pixelSize: Tokens.captionSize
                }
            }

            Button {
                id: add

                objectName: "candidateAdd"
                glyph: Icons.add
                text: qsTr("Add")
                enabled: candidate.panel.candidateLetter !== ""
                Accessible.name: qsTr("Add %1 to compare").arg(candidate.panel.candidateName)
                Accessible.description: candidate.panel.candidateNote
                onClicked: candidate.addRequested(add.visualFocus)
            }

            Button {
                objectName: "candidateDetails"
                variant: Button.Quiet
                text: qsTr("Details")
                Accessible.name: qsTr("Details of %1").arg(candidate.panel.candidateName)
                onClicked: candidate.panel.comparing = false
            }
        }

        RowLayout {
            Layout.fillWidth: true
            visible: candidate.panel.candidateNote !== ""
            spacing: Tokens.space2

            Icon {
                glyph: Icons.info
                size: Tokens.captionSize + 2
                color: Tokens.textSecondary
            }

            TextLabel {
                objectName: "candidateNote"
                Layout.fillWidth: true
                text: candidate.panel.candidateNote
                color: Tokens.textSecondary
                font.pixelSize: Tokens.captionSize
                wrapMode: Text.WordWrap
            }
        }
    }
}
