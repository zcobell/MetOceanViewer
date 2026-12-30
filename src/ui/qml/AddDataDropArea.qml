// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// The window's one drop target for Add data (docs/gui-design.md §4.9): a
// DropArea over the whole window, in the popups' overlay and above every popup,
// so a modal's scrim, the cards and the map never take a drop first. Its parent
// is the overlay, which the Shell gives it: an item's own Overlay.overlay is
// null until the item is in a window, and this item is in none until it is
// parented there. A drag that carries no local file is refused at drag-enter,
// so the cursor says so (AddData.accepts); a drop goes to AddData.addFiles,
// which joins it to the dialog's list while the dialog is open. While a drag
// that would be taken is over the window, the overlay says where it goes.
DropArea {
    id: area

    required property AddData addData
    // A drag that would be taken is over the window.
    readonly property bool dragging: area.containsDrag
    // The last drag ended in a drop: what says where to drop goes at once.
    property bool dropped: false

    objectName: "addDataDropArea"
    anchors.fill: parent
    z: Tokens.zAboveEveryPopup
    keys: ["text/uri-list"]

    onEntered: drag => {
        area.dropped = false;
        drag.accepted = area.addData.accepts(drag.urls);
    }
    onDropped: drop => {
        area.dropped = true;
        if (!area.addData.accepts(drop.urls))
            return;
        drop.acceptProposedAction();
        area.addData.addFiles(drop.urls);
    }

    Rectangle {
        objectName: "dropOverlay"
        anchors.fill: parent
        opacity: area.dragging ? 1 : 0
        visible: opacity > 0
        color: Tokens.scrim

        Behavior on opacity {
            enabled: Tokens.motion && !area.dropped

            NumberAnimation {
                duration: Tokens.durationShort
                easing.type: Tokens.easing
            }
        }

        // The window's edge, outlined: the drop lands anywhere inside.
        Rectangle {
            anchors.fill: parent
            anchors.margins: Tokens.space4
            radius: Tokens.radiusLarge
            color: "transparent"
            border.color: Tokens.accent
            border.width: 2
        }

        Rectangle {
            anchors.centerIn: parent
            width: message.implicitWidth + 2 * Tokens.space6
            height: message.implicitHeight + 2 * Tokens.space5
            radius: Tokens.radiusLarge
            color: Tokens.accent

            Column {
                id: message

                anchors.centerIn: parent
                spacing: Tokens.space2

                Icon {
                    anchors.horizontalCenter: parent.horizontalCenter
                    glyph: Icons.upload_file
                    color: Tokens.textOnAccent
                    size: 2 * Tokens.iconSize
                }

                TextLabel {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: area.addData.dialogOpen ? qsTr("Drop to add to the list") : qsTr("Drop to add data")
                    color: Tokens.textOnAccent
                    font.weight: Tokens.weightSemiBold
                    font.pixelSize: Tokens.titleSize
                }

                TextLabel {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: qsTr("Station files, ADCIRC output and high-water marks")
                    color: Tokens.textOnAccent
                }
            }
        }
    }
}
