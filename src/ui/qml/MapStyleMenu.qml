// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQml.Models
import QtQuick
import QtQuick.Templates as T
import MetOceanViewer.Design

// The menu of the map's styles (docs/gui-design.md §5.6): "Follow the theme",
// then what MapSettings offers, a separator before each service's, and under
// Satellite the check box of its labels, enabled while Satellite is picked.
//
// Unlike the app's other menus it stays open on a pick, so that one can look at
// one style after the other: the map changes behind it and the check mark
// moves. A press outside it, Escape and its button close it. Qt's Menu closes on
// a MenuRow, so its rows are none. For such rows Qt's arrow keys move only
// currentIndex: the menu gives the row there the focus, and a row that has the
// focus by other means tells the menu (follow).
Menu {
    id: menu

    required property MapSettings mapSettings

    // The row with the focus, null for none.
    property Item focusedRow: null

    // `row` has the focus, by whatever way it came: the arrow keys go on from
    // there.
    function follow(row: Item) {
        if (!row.activeFocus)
            return;
        menu.focusedRow = row;
        menu.currentIndex = row.ObjectModel.index;
    }
    // As in the other menus, the mouse and the keys highlight one row between
    // them.
    function point(row: T.AbstractButton) {
        if (row.hovered)
            row.forceActiveFocus(Qt.OtherFocusReason);
    }

    onCurrentIndexChanged: {
        // Null at -1, no row.
        const row = menu.itemAt(menu.currentIndex);
        if (row && row !== menu.focusedRow)
            row.forceActiveFocus(Qt.TabFocusReason);
    }
    // Opened again, it starts with no row highlighted.
    onClosed: {
        if (menu.focusedRow)
            menu.focusedRow.focus = false;
        menu.focusedRow = null;
    }

    Component {
        id: serviceSeparator

        MenuSeparator {}
    }

    Component {
        id: satelliteLabels

        CheckBox {
            id: labels

            objectName: "satelliteLabels"
            text: qsTr("Labels")
            // Heard without the row above.
            Accessible.name: qsTr("Satellite labels")
            // Its box under Satellite's name.
            leftPadding: Tokens.space2 + Tokens.iconSize + Tokens.space2
            enabled: menu.mapSettings.chosenIndex === menu.mapSettings.satelliteRow
            checked: menu.mapSettings.satelliteLabels
            onToggled: menu.mapSettings.satelliteLabels = labels.checked
            onHoveredChanged: menu.point(labels)
            onActiveFocusChanged: menu.follow(labels)

            background: RowBackground {
                implicitHeight: Tokens.controlHeight
                highlighted: labels.activeFocus
                // The box has it.
                ringShown: false
            }
        }
    }

    // The model never changes: the rows are added once, in its order.
    Instantiator {
        model: [qsTr("Follow the theme")].concat(menu.mapSettings.basemapNames)

        delegate: T.ItemDelegate {
            id: style

            required property int index
            required property string modelData
            // MapSettings.chooseIndex's, -1 for the theme's.
            readonly property int choice: style.index - 1

            objectName: `mapStyle${style.index}`
            implicitWidth: style.contentItem.implicitWidth + style.leftPadding + style.rightPadding
            implicitHeight: Tokens.controlHeight
            horizontalPadding: Tokens.space2
            spacing: Tokens.space2
            text: style.modelData
            focusPolicy: Qt.StrongFocus
            // A click chooses, never toggles.
            checked: menu.mapSettings.chosenIndex === style.choice
            Accessible.role: Accessible.RadioButton
            Accessible.checkable: true

            onClicked: menu.mapSettings.chooseIndex(style.choice)
            onHoveredChanged: menu.point(style)
            onActiveFocusChanged: menu.follow(style)
            Keys.onReturnPressed: style.click()
            Keys.onEnterPressed: style.click()

            contentItem: Item {
                implicitWidth: check.width + style.spacing + label.implicitWidth

                Icon {
                    id: check

                    anchors.verticalCenter: parent.verticalCenter
                    width: Tokens.iconSize
                    glyph: style.checked ? Icons.check : ""
                    color: Tokens.textAccent
                }
                TextLabel {
                    id: label

                    anchors.left: check.right
                    anchors.leftMargin: style.spacing
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    text: style.text
                    // The row carries the name.
                    Accessible.ignored: true
                }
            }

            background: RowBackground {
                highlighted: style.activeFocus
                ringShown: style.visualFocus
            }
        }
        onObjectAdded: (index, row) => {
            if (menu.mapSettings.serviceRows.includes(index - 1))
                menu.addItem(serviceSeparator.createObject(menu.contentItem) as Item);
            menu.addItem(row as Item);
            if (index - 1 === menu.mapSettings.satelliteRow)
                menu.addItem(satelliteLabels.createObject(menu.contentItem) as Item);
        }
        onObjectRemoved: (index, row) => menu.removeItem(row as Item)
    }
}
