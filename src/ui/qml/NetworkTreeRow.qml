// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// One row of the Data tab's network tree (NetworkTree.qml; docs/gui-design.md
// §6.6, decision 113), indented by its depth: a country (its code, or a
// globe for International), a network (its color dot) or a station type.
// A country or network has a chevron that opens and closes it, a caption
// under its name, and an eye for every type under it: on while all are
// shown, an open eye while some are, a struck one while none is. A type has
// a switch. Each row counts its stations in view. A name the filter matches
// is marked where the typed text is. The model holds every value: a click
// asks it (show, toggle), and the row shows what it then says.
//
// The tree is one Tab stop: neither the eye nor the switch takes the focus,
// and screen readers get the row, a tree item named with its state.
Item {
    id: row

    // NetworkTreeListModel's roles.
    required property int index
    required property string kind
    required property string provider
    required property string badge
    required property string label
    required property int depth
    required property bool expandable
    required property bool expanded
    required property bool shown
    required property bool partlyShown
    required property string caption
    required property var inView
    required property bool countKnown
    required property bool matches
    required property int matchStart
    required property int matchLength
    // The model, which shows, hides, opens and closes.
    required property NetworkTreeListModel rows
    // The keyboard's current row, and whether the tree shows its ring.
    property bool current: false
    property bool ringShown: false

    // Some or all of the row's types are shown.
    readonly property bool anyShown: row.shown || row.partlyShown
    // "1,234 in view", in the user's locale; empty while not known.
    readonly property string countText: row.countKnown ? qsTr("%1 in view").arg(Number(row.inView).toLocaleString(Qt.locale(), "f", 0)) : ""
    readonly property string stateText: row.shown ? qsTr("shown") : row.partlyShown ? qsTr("some types shown") : qsTr("hidden")

    // The row was clicked: the tree makes it the current one.
    signal activated

    // Asks the model to show the types under the row, or to hide them.
    function show(on: bool) {
        row.rows.setShown(row.index, on);
    }
    // Asks the model to open the row's group, or to close it.
    function open(on: bool) {
        row.rows.setExpanded(row.index, on);
    }

    objectName: `networkRow${row.index}`
    // The design note's 34 px pitch, a caption or not.
    implicitHeight: Tokens.controlHeight

    Accessible.role: Accessible.TreeItem
    Accessible.name: [row.label, row.stateText, row.caption, row.countText, row.expandable ? (row.expanded ? qsTr("expanded") : qsTr("collapsed")) : ""].filter(part => part !== "").join(", ")
    Accessible.description: qsTr("level %1").arg(row.depth + 1)
    Accessible.checkable: true
    Accessible.checked: row.shown
    Accessible.checkStateMixed: row.partlyShown
    Accessible.selected: row.current

    Rectangle {
        anchors.fill: parent
        radius: Tokens.radiusSmall
        color: pointer.containsMouse ? Tokens.surfaceHover : "transparent"

        FocusRing {
            visible: row.ringShown
            radius: parent.radius
        }
    }

    // Under the row's content, so the eye and the switch take their own
    // clicks: a click elsewhere makes the row current and opens or closes
    // its group.
    MouseArea {
        id: pointer

        objectName: "rowArea"
        anchors.fill: parent
        hoverEnabled: true
        Accessible.ignored: true
        onClicked: {
            row.activated();
            if (row.expandable)
                row.open(!row.expanded);
        }
    }

    RowLayout {
        id: content

        anchors.fill: parent
        anchors.leftMargin: row.depth * Tokens.treeIndent
        spacing: Tokens.space2

        Icon {
            objectName: "chevron"
            Layout.preferredWidth: Tokens.treeIndent
            glyph: row.expanded ? Icons.expand_more : Icons.chevron_right
            size: Tokens.treeIndent
            color: Tokens.textSecondary
            // A type has no chevron, but keeps its room.
            opacity: row.expandable ? 1 : 0
        }

        // A country's code, or International's globe.
        Rectangle {
            visible: row.kind === "country" && row.badge !== ""
            implicitWidth: code.implicitWidth + 2 * Tokens.space1
            implicitHeight: code.implicitHeight + 2
            radius: Tokens.radiusSmall / 2
            color: "transparent"
            border.color: Tokens.outlineStrong
            border.width: Tokens.outlineWidth

            TextLabel {
                id: code

                anchors.centerIn: parent
                text: row.badge
                color: Tokens.textSecondary
                font.pixelSize: Tokens.overlineSize
                font.weight: Tokens.weightSemiBold
                Accessible.ignored: true
            }
        }

        Icon {
            visible: row.kind === "country" && row.badge === ""
            glyph: Icons.language
            size: Tokens.iconSize - 2
            color: Tokens.textSecondary
        }

        // A network's color.
        Rectangle {
            visible: row.kind === "network"
            implicitWidth: Tokens.providerDotSize
            implicitHeight: Tokens.providerDotSize
            radius: height / 2
            color: Tokens.sourceColor(row.provider, 0)
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 0

            TextLabel {
                id: name

                Layout.fillWidth: true
                text: row.label
                color: row.anyShown ? Tokens.textPrimary : Tokens.textSecondary
                font.weight: row.kind === "type" ? Tokens.weightRegular : row.kind === "country" ? Tokens.weightSemiBold : Tokens.weightMedium
                // The row carries the name.
                Accessible.ignored: true

                // The filter's mark, behind the typed text.
                Rectangle {
                    objectName: "matchMark"
                    visible: row.matchLength > 0
                    x: before.advanceWidth - 1
                    y: (parent.height - height) / 2
                    z: -1
                    width: marked.advanceWidth + 2
                    height: name.font.pixelSize + Tokens.space1
                    radius: 2
                    color: Tokens.warningSoft
                }

                TextMetrics {
                    id: before

                    font: name.font
                    text: row.label.substring(0, row.matchStart)
                }

                TextMetrics {
                    id: marked

                    font: name.font
                    text: row.label.substr(row.matchStart, row.matchLength)
                }
            }

            TextLabel {
                objectName: "caption"
                Layout.fillWidth: true
                visible: row.caption !== ""
                text: row.caption
                color: Tokens.textSecondary
                font.pixelSize: Tokens.captionSize
                Accessible.ignored: true
            }
        }

        NumberLabel {
            text: row.countText
            color: Tokens.textSecondary
            font.pixelSize: Tokens.labelSize
            Accessible.ignored: true
        }

        IconButton {
            id: eye

            objectName: "eye"
            visible: row.kind !== "type"
            checkable: true
            focusPolicy: Qt.NoFocus
            glyph: row.anyShown ? Icons.visibility : Icons.visibility_off
            text: row.kind === "country" ? qsTr("Show the networks of %1").arg(row.label) : qsTr("Show %1 stations").arg(row.label)
            Accessible.ignored: true
            onToggled: row.show(eye.checked)

            // Not a plain binding, which a click would break.
            Binding {
                eye.checked: row.shown
            }
        }

        Toggle {
            id: typeSwitch

            objectName: "typeSwitch"
            visible: row.kind === "type"
            focusPolicy: Qt.NoFocus
            Accessible.ignored: true
            onToggled: row.show(typeSwitch.checked)

            Binding {
                typeSwitch.checked: row.shown
            }
        }
    }
}
