// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// One row of the Data panel's network tree (NetworkTree.qml; docs/gui-design.md
// §6.6, decision 113), indented by its depth: a region, a network (its color
// dot) or a station type. A region or network has a chevron that opens and
// closes it, a caption under its name, and an eye for every type under it:
// filled while all are shown, an outline while some are, a struck one while
// none is. A type has a switch; its name starts under its network's. Where its
// region has several countries, a network's caption starts with its own. Each
// row counts its stations in view, the counts ending at one edge: the eyes and
// switches have one column. The filter's words are marked where they are in the
// name and the country. The model holds every value: a click asks it (show,
// toggle), and the row shows what it then says.
//
// The tree is one Tab stop: neither the eye nor the switch takes the focus,
// and screen readers get the row, a tree item named with its state.
Item {
    id: row

    // NetworkTreeListModel's roles.
    required property int index
    required property int kind
    required property string provider
    // The country a network's row names, or empty.
    required property string country
    required property string label
    required property int depth
    required property bool expandable
    required property bool expanded
    required property int coverage
    required property string caption
    // What a screen reader hears of the coverage and the caption.
    required property string spoken
    required property var inView
    required property bool countKnown
    // Start and length, by turns, of each part of the label the filter
    // matches.
    required property list<int> marks
    // The same of the country.
    required property list<int> countryMarks
    // The model, which shows, hides, opens and closes.
    required property NetworkTreeListModel rows
    // The keyboard's current row, and whether the tree shows its ring.
    property bool current: false
    property bool ringShown: false

    readonly property bool isRegion: row.kind === NetworkTreeListModel.Region
    readonly property bool isType: row.kind === NetworkTreeListModel.Type
    // All of the row's types are shown; any of them is.
    readonly property bool allShown: row.coverage === NetworkTreeListModel.Shown
    readonly property bool anyShown: row.coverage !== NetworkTreeListModel.Hidden
    // The line under the name: the country, then the caption.
    readonly property string captionLine: [row.country, row.caption].filter(part => part !== "").join(" · ")
    // The name has the first line to itself and the count is on the caption's:
    // the long names of regions and agencies need the width.
    readonly property bool wideName: (row.isRegion || row.country !== "") && row.captionLine !== ""
    // "1,234 in view", in the user's locale; empty while not known.
    readonly property string countText: row.countKnown ? qsTr("%1 in view").arg(Number(row.inView).toLocaleString(Qt.locale(), "f", 0)) : ""
    // A region that is off draws none, as its caption says: the caption has
    // the width.
    readonly property bool countShown: !row.isRegion || row.anyShown

    // The row was clicked: the tree makes it the current one.
    signal activated

    // Asks the model for what a click on the eye or the switch does: a row
    // that draws anything is hidden, a hidden one shows what it had
    // (view::LastShown).
    function clickEye() {
        row.rows.clickEye(row.index);
    }
    // Asks the model to open the row's group, or to close it.
    function open(on: bool) {
        row.rows.setExpanded(row.index, on);
    }

    objectName: `networkRow${row.index}`
    // Above a region and a network, but not above the first row, which stands
    // at the tree's top.
    readonly property real gapAbove: row.isType || row.index === 0 ? 0 : Tokens.space1

    // The design note's 34 px pitch, a caption or not.
    implicitHeight: Tokens.controlHeight + row.gapAbove

    Accessible.role: Accessible.TreeItem
    Accessible.name: [row.label, row.country, row.spoken, row.countShown ? row.countText : "", row.expandable ? (row.expanded ? qsTr("expanded") : qsTr("collapsed")) : ""].filter(part => part !== "").join(", ")
    Accessible.description: (row.anyShown ? qsTr("level %1, Space hides it") : qsTr("level %1, Space shows it")).arg(row.depth + 1)
    Accessible.checkable: true
    Accessible.checked: row.allShown
    Accessible.checkStateMixed: row.coverage === NetworkTreeListModel.PartlyShown
    Accessible.selected: row.current
    // A screen reader's toggle flips the eye or switch, its press does what a
    // click on the row does; a type has only the switch.
    Accessible.onToggleAction: row.clickEye()
    Accessible.onPressAction: row.expandable ? row.open(!row.expanded) : row.clickEye()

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

        // A network's color.
        Rectangle {
            visible: !row.isRegion && !row.isType
            implicitWidth: Tokens.providerDotSize
            implicitHeight: Tokens.providerDotSize
            radius: height / 2
            color: Tokens.sourceColor(row.provider, null)
        }

        GridLayout {
            Layout.fillWidth: true
            columns: 2
            columnSpacing: content.spacing
            rowSpacing: 0

            MarkedLabel {
                id: name

                objectName: "name"
                Layout.fillWidth: true
                Layout.columnSpan: row.wideName ? 2 : 1
                // Up to the eye's own button, which has room around its icon.
                Layout.rightMargin: row.wideName ? -content.spacing : 0
                text: row.label
                marks: row.marks
                color: row.anyShown ? Tokens.textPrimary : Tokens.textSecondary
                font.weight: row.isType ? Tokens.weightRegular : row.isRegion ? Tokens.weightSemiBold : Tokens.weightMedium
                // The row carries the name.
                Accessible.ignored: true

                // A name or a caption too long for the row, in whole.
                ToolTip {
                    objectName: "whole"
                    visible: pointer.containsMouse && (name.truncated || caption.truncated)
                    text: [row.label, row.captionLine].filter(part => part !== "").join(" · ")
                }
            }

            NumberLabel {
                objectName: "count"
                Layout.row: row.wideName ? 1 : 0
                Layout.column: 1
                Layout.rowSpan: row.wideName ? 1 : 2
                visible: row.countShown
                text: row.countText
                color: Tokens.textSecondary
                font.pixelSize: Tokens.labelSize
                Accessible.ignored: true
            }

            MarkedLabel {
                id: caption

                objectName: "caption"
                Layout.row: 1
                Layout.column: 0
                Layout.fillWidth: true
                visible: text !== ""
                text: row.captionLine
                marks: row.countryMarks
                color: Tokens.textSecondary
                font.pixelSize: Tokens.captionSize
                Accessible.ignored: true
            }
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
                // What a click does.
                text: {
                    if (row.isRegion)
                        return (row.anyShown ? qsTr("Hide the networks of %1") : qsTr("Show the networks of %1")).arg(row.label);
                    return (row.anyShown ? qsTr("Hide %1 stations") : qsTr("Show %1 stations")).arg(row.label);
                }
                Accessible.ignored: true
                checked: row.allShown
                // The click has checked it, which hiding a row that was partly
                // shown would leave so: what it is bound to stays false.
                onToggled: {
                    row.clickEye();
                    eye.checked = Qt.binding(() => row.allShown);
                }
            }

            Toggle {
                id: typeSwitch

                objectName: "typeSwitch"
                anchors.centerIn: parent
                visible: row.isType
                focusPolicy: Qt.NoFocus
                Accessible.ignored: true
                onToggled: row.clickEye()

                Binding {
                    typeSwitch.checked: row.allShown
                }
            }
        }
    }
}
