// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// One row of the Data panel's network tree (NetworkTree.qml; docs/gui-design.md
// §6.6, decision 113), indented by its depth: a country (its code, or a globe
// for International), a network (its color dot) or a station type. A country or
// network has a chevron that opens and closes it, a caption under its name, and
// an eye for every type under it: filled while all are shown, an outline while
// some are, a struck one while none is. A type has a switch; its name starts
// under its network's. Each row counts its stations in view, the counts ending
// at one edge: the eyes and switches have one column. The filter's words are
// marked where they are in the name. The model holds every value: a click asks
// it (show, toggle), and the row shows what it then says.
//
// The tree is one Tab stop: neither the eye nor the switch takes the focus,
// and screen readers get the row, a tree item named with its state.
Item {
    id: row

    // NetworkTreeListModel's roles.
    required property int index
    required property int kind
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
    // Start and length, by turns, of each part of the label the filter
    // matches.
    required property list<int> marks
    // The model, which shows, hides, opens and closes.
    required property NetworkTreeListModel rows
    // The keyboard's current row, and whether the tree shows its ring.
    property bool current: false
    property bool ringShown: false

    readonly property bool isCountry: row.kind === NetworkTreeListModel.Country
    readonly property bool isType: row.kind === NetworkTreeListModel.Type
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
    // Between networks; the first row stands at the tree's top.
    readonly property real gapAbove: row.isType || row.index === 0 ? 0 : Tokens.space1

    // The design note's 34 px pitch, a caption or not.
    implicitHeight: Tokens.controlHeight + row.gapAbove

    Accessible.role: Accessible.TreeItem
    Accessible.name: [row.label, row.stateText, row.caption, row.countText, row.expandable ? (row.expanded ? qsTr("expanded") : qsTr("collapsed")) : ""].filter(part => part !== "").join(", ")
    Accessible.description: qsTr("level %1").arg(row.depth + 1)
    Accessible.checkable: true
    Accessible.checked: row.shown
    Accessible.checkStateMixed: row.partlyShown
    Accessible.selected: row.current
    // A screen reader's toggle flips the eye or switch, its press does what a
    // click on the row does; a type has only the switch.
    Accessible.onToggleAction: row.show(!row.shown)
    Accessible.onPressAction: row.expandable ? row.open(!row.expanded) : row.show(!row.shown)

    Rectangle {
        anchors.fill: parent
        anchors.topMargin: row.gapAbove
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
        anchors.topMargin: row.gapAbove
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
        anchors.topMargin: row.gapAbove
        anchors.leftMargin: row.depth * Tokens.treeIndent
        spacing: Tokens.space2

        Icon {
            objectName: "chevron"
            // A type has no chevron, but the room of its network's chevron and
            // dot, less its own indent.
            Layout.preferredWidth: row.isType ? Tokens.providerDotSize + content.spacing : Tokens.treeIndent
            glyph: row.expanded ? Icons.expand_more : Icons.chevron_right
            size: Tokens.treeIndent
            color: Tokens.textSecondary
            opacity: row.expandable ? 1 : 0
        }

        // A country's code, or International's globe.
        Rectangle {
            visible: row.isCountry && row.badge !== ""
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
            visible: row.isCountry && row.badge === ""
            glyph: Icons.language
            size: Tokens.iconSize - 2
            color: Tokens.textSecondary
        }

        // A network's color.
        Rectangle {
            visible: !row.isCountry && !row.isType
            implicitWidth: Tokens.providerDotSize
            implicitHeight: Tokens.providerDotSize
            radius: height / 2
            color: Tokens.sourceColor(row.provider, null)
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 0

            TextLabel {
                id: name

                objectName: "name"
                Layout.fillWidth: true
                text: row.label
                color: row.anyShown ? Tokens.textPrimary : Tokens.textSecondary
                font.weight: row.isType ? Tokens.weightRegular : row.isCountry ? Tokens.weightSemiBold : Tokens.weightMedium
                // The row carries the name.
                Accessible.ignored: true

                // The filter's marks, behind the words it matches.
                Repeater {
                    model: row.marks.length / 2

                    delegate: Rectangle {
                        id: mark

                        required property int index
                        readonly property int start: row.marks[2 * mark.index]

                        objectName: `matchMark${mark.index}`
                        visible: mark.width > 0
                        x: before.advanceWidth - 1
                        y: (name.height - mark.height) / 2
                        z: -1
                        // Not past the label, which elides a long name.
                        width: Math.max(0, Math.min(marked.advanceWidth + 2, name.width - mark.x))
                        height: name.font.pixelSize + Tokens.space1
                        radius: 2
                        color: Tokens.warningSoft

                        TextMetrics {
                            id: before

                            font: name.font
                            text: row.label.substring(0, mark.start)
                        }

                        TextMetrics {
                            id: marked

                            font: name.font
                            text: row.label.substr(mark.start, row.marks[2 * mark.index + 1])
                        }
                    }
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
            objectName: "count"
            text: row.countText
            color: Tokens.textSecondary
            font.pixelSize: Tokens.labelSize
            Accessible.ignored: true
        }

        // The eye or the switch, each in the middle of one column, a switch's
        // track wide.
        Item {
            implicitWidth: Tokens.switchTrackWidth
            implicitHeight: Tokens.controlHeight

            IconButton {
                id: eye

                objectName: "eye"
                anchors.centerIn: parent
                visible: !row.isType
                checkable: true
                fillsWhenChecked: true
                focusPolicy: Qt.NoFocus
                glyph: row.anyShown ? Icons.visibility : Icons.visibility_off
                text: row.isCountry ? qsTr("Show the networks of %1").arg(row.label) : qsTr("Show %1 stations").arg(row.label)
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
                anchors.centerIn: parent
                visible: row.isType
                focusPolicy: Qt.NoFocus
                Accessible.ignored: true
                onToggled: row.show(typeSwitch.checked)

                Binding {
                    typeSwitch.checked: row.shown
                }
            }
        }
    }
}
