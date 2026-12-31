// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Templates as T
import MetOceanViewer.Design

// The files of the Add data dialog, each with its kind and where it is. The
// selected one's pane is at the right (AddDataPane). One tab stop, the selected
// row: the arrow keys, Home and End select another. A file under way has its
// Cancel.
ListView {
    id: list

    required property AddData addData

    // Null while the row is not made.
    function selectedItem(): Item {
        const row = list.itemAtIndex(list.currentIndex);
        return row ? (row as FileRow).button : null;
    }
    function select(row: int) {
        if (row < 0 || row >= list.count)
            return;
        list.addData.selected.choose(row);
        list.positionViewAtIndex(row, ListView.Contain);
        QuietFocus.give(list.selectedItem(), Qt.TabFocusReason);
    }

    component FileRow: Item {
        id: row

        required property int index
        required property string name
        required property string kind
        required property int status
        required property string statusText
        required property string message
        required property bool pending
        required property bool wrong
        // The message of a session can be a note alone.
        required property bool hasWarnings

        readonly property alias button: open
        readonly property bool current: row.ListView.isCurrentItem
        readonly property bool warned: row.status === AddFileListModel.Added && row.message !== ""
        // The glyph, its color and whether it is filled.
        readonly property var mark: {
            switch (row.status) {
            case AddFileListModel.NeedsOptions:
                return [Icons.tune, Tokens.warning, false];
            case AddFileListModel.Added:
                return row.warned ? [Icons.warning, Tokens.warning, true] : [Icons.check_circle, Tokens.textAccent, true];
            case AddFileListModel.Imported:
                return row.hasWarnings ? [Icons.warning, Tokens.warning, true] : [Icons.check_circle, Tokens.textAccent, true];
            case AddFileListModel.Missing:
                return [Icons.error, Tokens.danger, true];
            case AddFileListModel.Elsewhere:
                return [Icons.warning, Tokens.warning, true];
            case AddFileListModel.Later:
                return [Icons.info, Tokens.textSecondary, true];
            case AddFileListModel.Unreadable:
            case AddFileListModel.Folder:
                return [Icons.error, Tokens.danger, true];
            case AddFileListModel.Cancelled:
                return [Icons.close, Tokens.textSecondary, false];
            default:
                return [Icons.upload_file, Tokens.textSecondary, false];
            }
        }

        objectName: `addFile${row.index}`
        width: ListView.view ? ListView.view.width - ListView.view.leftMargin - ListView.view.rightMargin : 0
        height: Tokens.fileRowHeight

        T.AbstractButton {
            id: open

            objectName: "openFile"
            anchors.fill: parent
            leftPadding: Tokens.space3
            rightPadding: row.pending ? stop.width + 2 * Tokens.space2 : Tokens.space3
            text: row.name
            focusPolicy: row.current || open.activeFocus ? Qt.StrongFocus : Qt.ClickFocus
            onClicked: list.addData.selected.choose(row.index)

            Accessible.role: Accessible.ListItem
            Accessible.description: status.text
            Accessible.selected: row.current

            contentItem: Item {
                Icon {
                    id: icon

                    anchors.left: parent.left
                    anchors.verticalCenter: parent.verticalCenter
                    glyph: row.mark[0]
                    color: row.mark[1]
                    filled: row.mark[2]
                }
                Column {
                    anchors.left: icon.right
                    anchors.leftMargin: Tokens.space3
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter

                    TextLabel {
                        width: parent.width
                        text: row.name
                        elide: Text.ElideMiddle
                        font.weight: Tokens.weightMedium
                        Accessible.ignored: true
                    }
                    TextLabel {
                        id: status

                        objectName: "statusText"
                        width: parent.width
                        text: row.kind === "" ? row.statusText : qsTr("%1 · %2").arg(row.kind).arg(row.statusText)
                        // The tint leaves the secondary color too little
                        // contrast.
                        color: row.wrong ? Tokens.danger : row.current ? Tokens.textPrimary : Tokens.textSecondary
                        elide: Text.ElideRight
                        font.pixelSize: Tokens.labelSize
                        Accessible.ignored: true
                    }
                }
            }

            background: Rectangle {
                radius: Tokens.radiusMedium
                color: row.current ? Tokens.accentSoft : "transparent"

                StateLayer {
                    button: open
                    color: Tokens.textPrimary
                    radius: parent.radius
                }
                FocusRing {
                    visible: open.visualFocus
                    radius: parent.radius
                }
            }
        }

        IconButton {
            id: stop

            objectName: "cancelButton"
            anchors.right: parent.right
            anchors.rightMargin: Tokens.space2
            anchors.verticalCenter: parent.verticalCenter
            visible: row.pending
            glyph: Icons.close
            text: qsTr("Cancel %1").arg(row.name)
            onClicked: list.addData.cancel(row.index)
        }
    }

    model: list.addData.files
    currentIndex: list.addData.selected.row
    leftMargin: Tokens.space3
    rightMargin: Tokens.space3
    topMargin: Tokens.space3
    bottomMargin: Tokens.space3
    spacing: Tokens.space1
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    interactive: list.contentHeight + list.topMargin + list.bottomMargin > list.height
    highlightMoveDuration: 0
    // `select` moves the focus with the selection.
    keyNavigationEnabled: false
    Accessible.role: Accessible.List
    Accessible.name: qsTr("Files")

    // The one that needs options next, too.
    onCurrentIndexChanged: Qt.callLater(() => {
        if (list.currentIndex >= 0)
            list.positionViewAtIndex(list.currentIndex, ListView.Contain);
    })

    T.ScrollIndicator.vertical: ScrollMark {}

    Keys.onUpPressed: list.select(list.currentIndex - 1)
    Keys.onDownPressed: list.select(list.currentIndex + 1)
    Keys.onPressed: event => {
        if (event.key === Qt.Key_Home || event.key === Qt.Key_End) {
            list.select(event.key === Qt.Key_Home ? 0 : list.count - 1);
            event.accepted = true;
        }
    }

    delegate: FileRow {}
}
