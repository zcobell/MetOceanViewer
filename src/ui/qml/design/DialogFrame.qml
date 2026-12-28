// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// A dialog (docs/gui-design.md §6.4): a ModalHost with a header (an
// optional icon, the title, an optional subtitle, optional controls and a
// Close button), the body inside `bodyPadding`, and an optional footer of
// buttons at the right, each part divided from the next by a line.
//
//     DialogFrame {
//         title: qsTr("Settings")
//         subtitle: qsTr("Changes apply immediately")
//         glyph: Icons.settings
//         headerControls: IconButton { ... }   // left of Close
//         SettingsPage { ... }            // the body: one item, or a layout
//         buttons: Button { text: qsTr("Done"); onClicked: ... }
//     }
//
// The body sizes the dialog from its one child's implicit size, as a
// Card does, unless the dialog's width and height are set. A Dialog to
// screen readers, named by its title; the subtitle is read as text. The
// footer shows only when it holds a button.
//
// The header and footer are laid out in the dialog's content, not in the
// Dialog's own header and footer, which Qt places after the content among
// the dialog's children: Tab and screen readers would reach the body
// before the header. So do not set `header`, `footer` or
// `standardButtons`: `buttons` is the way to add buttons.
ModalHost {
    id: frame

    // A line under the title; none when empty.
    property string subtitle: ""
    // An Icons codepoint shown in a tile before the title; none when empty.
    property string glyph: ""
    // Around the body. 0 for a body that lays out its own edges.
    property real bodyPadding: Tokens.space6
    // The body: the dialog's children.
    default property alias body: bodyPane.contentData
    // Controls in the header, laid out left to right, the last beside Close. Tab
    // goes through them in that order, then to Close and the body. None, or none
    // that is visible, take no room.
    property alias headerControls: controlRow.data
    // The footer's buttons, laid out left to right at its right end.
    property alias buttons: buttonRow.data

    // A button apart from those, at the footer's left end: what undoes, say. None
    // that is visible takes no room.
    property alias leadingButtons: leadingRow.data

    // The dialog's one content child: the frame's layout. The body goes
    // into bodyPane, not here.
    contentData: Item {
        anchors.fill: parent
        implicitWidth: Math.max(header.implicitWidth, bodyPane.implicitWidth, footer.hasButtons ? footer.implicitWidth : 0)
        implicitHeight: header.implicitHeight + bodyPane.implicitHeight + (footer.hasButtons ? footer.implicitHeight : 0)

        Item {
            id: header

            // Before the tile (or the title), between the parts, after the
            // Close button.
            readonly property real leading: Tokens.space6
            readonly property real gap: Tokens.space3
            readonly property real trailing: Tokens.space4
            // Asked instead of the tile's `visible`, which is false once the
            // dialog has closed and only its picture shows (Leaving).
            readonly property bool hasTile: frame.glyph !== ""

            objectName: "header"
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            // Its widest: the margins, the tile, the longer title line, the
            // controls and the Close button, each gap once.
            implicitWidth: header.leading + (header.hasTile ? tile.width + header.gap : 0) + Math.max(titleLabel.implicitWidth, subtitleLabel.implicitWidth) + header.gap + (controlRow.implicitWidth > 0 ? controlRow.implicitWidth + controlRow.spacing : 0) + closeButton.implicitWidth + header.trailing
            implicitHeight: Math.max(tile.height, titles.implicitHeight, controlRow.implicitHeight, closeButton.implicitHeight) + 2 * Tokens.space5
            height: header.implicitHeight

            Rectangle {
                id: tile

                objectName: "glyphTile"
                anchors.left: parent.left
                anchors.leftMargin: header.leading
                anchors.verticalCenter: parent.verticalCenter
                width: Tokens.controlHeight
                height: Tokens.controlHeight
                visible: header.hasTile
                radius: Tokens.radiusMedium
                color: Tokens.accentSoft

                Icon {
                    anchors.centerIn: parent
                    glyph: frame.glyph
                    color: Tokens.textAccent
                }
            }

            Column {
                id: titles

                anchors.left: header.hasTile ? tile.right : parent.left
                anchors.leftMargin: header.hasTile ? header.gap : header.leading
                anchors.right: controlRow.left
                anchors.rightMargin: header.gap
                anchors.verticalCenter: parent.verticalCenter

                TextLabel {
                    id: titleLabel

                    width: titles.width
                    text: frame.title
                    font.pixelSize: Tokens.titleSize
                    font.weight: Tokens.weightSemiBold
                    // The dialog carries the title as its name.
                    Accessible.ignored: true
                }

                TextLabel {
                    id: subtitleLabel

                    width: titles.width
                    visible: frame.subtitle !== ""
                    text: frame.subtitle
                    color: Tokens.textSecondary
                    font.pixelSize: Tokens.labelSize
                }
            }

            Row {
                id: controlRow

                objectName: "headerControls"
                anchors.right: closeButton.left
                // Without a control the titles reach as far as to Close.
                anchors.rightMargin: controlRow.implicitWidth > 0 ? controlRow.spacing : 0
                anchors.verticalCenter: parent.verticalCenter
                spacing: Tokens.space2
            }

            IconButton {
                id: closeButton

                objectName: "closeButton"
                anchors.right: parent.right
                anchors.rightMargin: header.trailing
                anchors.verticalCenter: parent.verticalCenter
                glyph: Icons.close
                text: qsTr("Close")
                onClicked: frame.close()
            }

            Divider {
                objectName: "headerDivider"
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
            }
        }

        T.Pane {
            id: bodyPane

            objectName: "body"
            anchors.top: header.bottom
            anchors.bottom: footer.hasButtons ? footer.top : parent.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            implicitWidth: bodyPane.implicitContentWidth + bodyPane.leftPadding + bodyPane.rightPadding
            implicitHeight: bodyPane.implicitContentHeight + bodyPane.topPadding + bodyPane.bottomPadding
            padding: frame.bodyPadding
            background: null
            // A layout piece: its children are the dialog's to screen
            // readers.
            Accessible.ignored: true
        }

        Item {
            id: footer

            // As header.hasTile.
            readonly property bool hasButtons: buttonRow.children.length > 0

            objectName: "footer"
            anchors.bottom: parent.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            implicitWidth: buttonRow.implicitWidth + (leadingRow.implicitWidth > 0 ? leadingRow.implicitWidth + Tokens.space6 : 0) + 2 * Tokens.space6
            implicitHeight: buttonRow.implicitHeight + 2 * Tokens.space4
            height: footer.implicitHeight
            visible: footer.hasButtons

            Divider {
                objectName: "footerDivider"
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
            }

            // First: Tab reaches it first, as it stands.
            Row {
                id: leadingRow

                objectName: "leadingButtons"
                anchors.left: parent.left
                anchors.leftMargin: Tokens.space6
                anchors.verticalCenter: parent.verticalCenter
                spacing: Tokens.space2
            }

            Row {
                id: buttonRow

                anchors.right: parent.right
                anchors.rightMargin: Tokens.space6
                anchors.verticalCenter: parent.verticalCenter
                spacing: Tokens.space2
            }
        }
    }
}
