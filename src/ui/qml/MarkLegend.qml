// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The legend of a layer of high-water marks, under its row (docs/phase6-design.md
// §4.1): each class of error with its marks' look, its limits and how many marks
// it has, then the marks where the model is dry; and the way to change the
// classes. A click on a row, or Enter, shows the next mark of its class.
//
// The rows are one Tab stop, a list to screen readers, which hear a row whole.
// Keys: ↑ ↓ move, Home and End; Enter and Space show the next mark.
ColumnLayout {
    id: legend

    // ProjectLayerListModel's role: a markLegendRow each.
    required property var classes
    required property string layerName

    // The dialog that edits the classes is wanted.
    signal classesRequested
    // The next mark of a class is wanted.
    signal markRequested(markClass of)

    objectName: "markLegend"
    spacing: 0

    RowLayout {
        Layout.fillWidth: true
        spacing: Tokens.space2

        TextLabel {
            Layout.fillWidth: true
            text: qsTr("Modeled − observed")
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
            // The list carries it.
            Accessible.ignored: true
        }

        LinkButton {
            objectName: "classesButton"
            // Its text ends where the counts do.
            Layout.rightMargin: -Tokens.space1
            text: qsTr("Classes…")
            Accessible.name: qsTr("Classes of %1…").arg(legend.layerName)
            onClicked: legend.classesRequested()
        }
    }

    FocusScope {
        id: list

        property int currentIndex: 0
        // The focus came from a click: no ring.
        property bool pointerFocus: false

        function take(index: int, byKeyboard: bool) {
            if (index < 0 || index >= rows.count)
                return;
            list.currentIndex = index;
            list.pointerFocus = !byKeyboard;
            rows.itemAt(index).forceActiveFocus(byKeyboard ? Qt.TabFocusReason : Qt.OtherFocusReason);
        }

        function show(index: int) {
            const row = legend.classes[index];
            if (row.any)
                legend.markRequested(row.markClass);
        }

        objectName: "classList"
        Layout.fillWidth: true
        implicitHeight: column.implicitHeight
        activeFocusOnTab: true

        Accessible.role: Accessible.List
        Accessible.name: qsTr("Modeled less observed, %1").arg(legend.layerName)
        Accessible.description: qsTr("Arrow keys move. Enter shows the next mark of the class on the map.")

        onActiveFocusChanged: {
            if (!list.activeFocus)
                list.pointerFocus = false;
        }

        Keys.onPressed: event => {
            event.accepted = true;
            switch (event.key) {
            case Qt.Key_Up:
                return list.take(list.currentIndex - 1, true);
            case Qt.Key_Down:
                return list.take(list.currentIndex + 1, true);
            case Qt.Key_Home:
                return list.take(0, true);
            case Qt.Key_End:
                return list.take(rows.count - 1, true);
            case Qt.Key_Return:
            case Qt.Key_Enter:
            case Qt.Key_Space:
                if (!event.isAutoRepeat)
                    list.show(list.currentIndex);
                return;
            default:
                event.accepted = false;
            }
        }

        Column {
            id: column

            width: list.width

            Repeater {
                id: rows

                // The rows stay as their values change, and the focus with them.
                model: legend.classes.length

                delegate: Item {
                    id: row

                    required property int index
                    readonly property markLegendRow entry: legend.classes[row.index]
                    readonly property bool current: row.index === list.currentIndex

                    objectName: `class${row.index}`
                    width: column.width
                    implicitHeight: Tokens.legendRowHeight
                    focus: row.current

                    Accessible.role: Accessible.ListItem
                    Accessible.name: row.entry.spoken
                    Accessible.selected: row.current
                    Accessible.onPressAction: list.show(row.index)

                    RowBackground {
                        anchors.fill: parent
                        anchors.leftMargin: -Tokens.space1
                        anchors.rightMargin: -Tokens.space1
                        highlighted: pointer.containsMouse && row.entry.any
                        ringShown: row.activeFocus && !list.pointerFocus
                    }

                    MouseArea {
                        id: pointer

                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: row.entry.any ? Qt.PointingHandCursor : Qt.ArrowCursor
                        // The row carries it.
                        Accessible.ignored: true
                        onClicked: {
                            list.take(row.index, false);
                            list.show(row.index);
                        }
                    }

                    RowLayout {
                        anchors.fill: parent
                        spacing: Tokens.space2

                        MarkSwatch {
                            objectName: "classSwatch"
                            markClass: row.entry.markClass
                        }
                        NumberLabel {
                            objectName: "classRange"
                            Layout.fillWidth: true
                            text: row.entry.range
                            color: row.entry.any ? Tokens.textPrimary : Tokens.textSecondary
                            font.pixelSize: Tokens.labelSize
                            Accessible.ignored: true
                        }
                        NumberLabel {
                            objectName: "classCount"
                            text: row.entry.count
                            color: Tokens.textSecondary
                            font.pixelSize: Tokens.labelSize
                            Accessible.ignored: true
                        }
                    }
                }
            }
        }
    }
}
