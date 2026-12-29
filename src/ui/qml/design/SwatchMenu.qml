// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQml.Models
import QtQuick
import QtQuick.Templates as T

// A Menu that chooses one of a few colors (docs/gui-design.md §6.4): the colors
// as discs, `columns` in a row, the chosen one ringed and checked, then the
// rows declared in it.
//
//     SwatchMenu {
//         title: qsTr("Color")
//         colors: Tokens.projectPalette
//         names: [qsTr("Pink"), qsTr("Ochre")]
//         chosen: 0
//         onPicked: index => layers.setPaletteSlot(row, index)
//         MenuRow { text: qsTr("Own color…") }
//     }
//
// The colors fill their rows: the declared rows go on from the last disc. It
// shows `chosen` (-1 for none of them) and never sets it: `picked` is the
// user's choice, and its owner's to take. The arrow keys move over the discs as
// they stand, and Left from the first column closes a submenu; Space and Enter
// choose. To screen readers each is a radio button with the name of its color.
Menu {
    id: control

    required property list<color> colors
    // What a screen reader calls each of them.
    required property list<string> names
    property int chosen: -1
    readonly property int columns: 4

    signal picked(int index)

    QtObject {
        id: grid

        readonly property real disc: Tokens.controlHeight
        readonly property real cell: grid.disc + Tokens.space4

        // Moves the highlight from disc `index` as `key` says: down from the last
        // discs to the first row under them. Whether it did; every other key is
        // the menu's.
        function move(index: int, key: int): bool {
            const back = control.mirrored ? Qt.Key_Right : Qt.Key_Left;
            const on = control.mirrored ? Qt.Key_Left : Qt.Key_Right;
            const column = index % control.columns;
            const step = key === back && column > 0 ? -1 : key === on && column < control.columns - 1 ? 1 : key === Qt.Key_Up ? -control.columns : key === Qt.Key_Down ? control.columns : 0;
            const next = Math.min(index + step, control.colors.length);
            if (step === 0)
                return false;
            // Nothing over the first row, and perhaps nothing under the last.
            if (next < 0 || next >= control.count)
                return true;
            // The keyboard's reason, so the ring shows.
            control.itemAt(next).forceActiveFocus(Qt.TabFocusReason);
            return true;
        }
    }

    // A row is lower than the cell it stands in: the room under the last one is
    // the menu's padding already. The grid keeps its whole height, so it never
    // scrolls to its last row.
    bottomPadding: Tokens.space2 - (grid.cell - Tokens.controlHeight)

    contentItem: GridView {
        objectName: "swatchGrid"
        implicitWidth: control.columns * grid.cell
        implicitHeight: contentHeight
        cellWidth: grid.cell
        cellHeight: grid.cell
        model: control.contentModel
        interactive: false
        keyNavigationEnabled: false
        currentIndex: control.currentIndex

        header: TextLabel {
            leftPadding: Tokens.space2
            topPadding: Tokens.space1
            height: Tokens.space5 + topPadding
            text: control.title
            color: Tokens.textSecondary
            font.pixelSize: Tokens.overlineSize
            font.weight: Tokens.weightSemiBold
            font.capitalization: Font.AllUppercase
            font.letterSpacing: Tokens.overlineTracking
            // The menu carries it.
            Accessible.ignored: true
        }
    }

    Instantiator {
        model: control.colors.length

        delegate: T.MenuItem {
            id: swatch

            required property int index
            readonly property bool isChosen: swatch.index === control.chosen

            objectName: `swatch${swatch.index}`
            text: control.names[swatch.index] ?? ""
            width: grid.cell
            height: grid.cell
            // The trigger toggles the check, and `chosen` says it again.
            checkable: true
            checked: swatch.isChosen
            Accessible.role: Accessible.RadioButton

            onTriggered: {
                swatch.checked = Qt.binding(() => swatch.isChosen);
                control.picked(swatch.index);
            }
            Keys.onPressed: event => event.accepted = grid.move(swatch.index, event.key)

            contentItem: Item {
                Rectangle {
                    id: disc

                    anchors.centerIn: parent
                    width: grid.disc
                    height: grid.disc
                    radius: width / 2
                    color: control.colors[swatch.index] ?? "transparent"

                    Icon {
                        anchors.centerIn: parent
                        visible: swatch.isChosen
                        glyph: Icons.check
                        color: Tokens.compareSlotText
                    }
                }
                // Round the chosen one, and fainter round the one pointed at.
                Rectangle {
                    anchors.centerIn: parent
                    width: grid.disc + Tokens.space2
                    height: width
                    radius: width / 2
                    color: "transparent"
                    border.width: 2
                    border.color: swatch.isChosen ? Tokens.accent : swatch.highlighted ? Tokens.outline : "transparent"
                }
                FocusRing {
                    anchors.fill: disc
                    visible: swatch.visualFocus || (swatch.activeFocus && swatch.focusReason === Qt.PopupFocusReason && control.openedFromKeyboard)
                    radius: width / 2
                }
            }
        }

        onObjectAdded: (index, item) => control.insertItem(index, item as T.MenuItem)
        onObjectRemoved: (index, item) => control.removeItem(item as T.MenuItem)
    }
}
