// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Templates as T
import MetOceanViewer.Design
import "chart"

// A popover with a few stations and high-water marks to choose one of, one row
// each: its disc, its name, what it is, its letter if it is compared, and a check
// if it is the selected one. Under them, where
// `zoomText` says so, a row that zooms the map in.
//
//     StationChoiceList {
//         rows: stationsHere.rows
//         heading: stationsHere.heading
//         onChosen: row => stationsHere.choose(row)
//     }
//
// A click on a row or Enter chooses it, with Shift compares it, if it is a
// station; the popover
// stays open until whoever shows it closes it. Up, Down, Home and End move, and
// Escape closes. Its user places it and gives it `roomHeight`, the most height
// it may have there: at most Tokens.stationListRows rows show, the rest scroll.
// Its parent gets the focus back if it is a control (Popover).
Popover {
    id: control

    required property StationChoices rows
    required property string heading
    // The text of the row that zooms in; none if empty.
    property string zoomText: ""
    property real roomHeight: 0
    // The keyboard opened it: for a parent that is no control (Popover asks one
    // that is).
    property bool openedByKeyboard: false
    // The highlighted row; `rows.count` for the row that zooms.
    property int highlight: 0

    // Its height with no row but the ones that stay.
    readonly property real frameHeight: control.topPadding + control.bottomPadding + title.height + (zoomArea.visible ? zoomArea.height : 0) + hint.height
    // The height it asks for: all its rows, up to the most.
    readonly property real wantedHeight: control.frameHeight + Math.min(control.rows.count, Tokens.stationListRows) * Tokens.stationRowHeight

    signal chosen(int row)
    signal compareToggled(int row)
    signal zoomRequested

    function moveTo(row: int) {
        const last = control.rows.count - (control.zoomText !== "" ? 0 : 1);
        control.highlight = Math.max(0, Math.min(last, row));
        if (control.highlight < control.rows.count)
            list.positionViewAtIndex(control.highlight, ListView.Contain);
    }
    function take(compares: bool) {
        if (control.highlight === control.rows.count)
            control.zoomRequested();
        else if (compares)
            control.compareToggled(control.highlight);
        else
            control.chosen(control.highlight);
    }
    // Does what `key` asks of the list; whether it asks anything.
    function listKey(key: int, shift: bool): bool {
        switch (key) {
        case Qt.Key_Up:
            control.moveTo(control.highlight - 1);
            return true;
        case Qt.Key_Down:
            control.moveTo(control.highlight + 1);
            return true;
        case Qt.Key_Home:
            control.moveTo(0);
            return true;
        case Qt.Key_End:
            control.moveTo(control.rows.count);
            return true;
        case Qt.Key_Return:
        case Qt.Key_Enter:
            control.take(shift);
            return true;
        case Qt.Key_Space:
            // The row that zooms: the list has the focus then, not a row.
            control.take(false);
            return true;
        }
        return false;
    }

    padding: Tokens.space2

    onAboutToShow: {
        if (!(control.parent instanceof T.Control))
            control.byKeyboard = control.openedByKeyboard;
        pointer.last = Qt.point(-1, -1);
        control.highlight = Math.max(0, control.rows.selectedRow);
        list.positionViewAtIndex(control.highlight, ListView.Contain);
    }
    onOpened: list.forceActiveFocus(Qt.PopupFocusReason)

    contentItem: Column {
        SectionHeading {
            id: title

            width: parent.width
            leftPadding: Tokens.space2
            topPadding: Tokens.space1
            bottomPadding: Tokens.space2
            text: control.heading
        }

        ListView {
            id: list

            objectName: "stationChoices"
            width: parent.width
            height: Math.min(control.wantedHeight, Math.max(control.roomHeight, control.frameHeight + 2 * Tokens.stationRowHeight)) - control.frameHeight
            model: control.rows
            clip: true
            highlightMoveDuration: 0
            boundsBehavior: Flickable.StopAtBounds
            keyNavigationEnabled: false
            // The view gives its current row the focus.
            currentIndex: control.highlight < list.count ? control.highlight : -1
            cacheBuffer: 0
            Accessible.role: Accessible.List
            Accessible.name: control.heading

            T.ScrollIndicator.vertical: ScrollMark {}

            Keys.onPressed: event => {
                event.accepted = control.listKey(event.key, (event.modifiers & Qt.ShiftModifier) !== 0);
            }

            // Only a moving pointer moves the highlight (MenuField).
            HoverHandler {
                id: pointer

                property point last: Qt.point(-1, -1)

                onPointChanged: {
                    const at = pointer.point.scenePosition;
                    if (!pointer.hovered || (at.x === pointer.last.x && at.y === pointer.last.y))
                        return;
                    const first = pointer.last.x < 0;
                    pointer.last = at;
                    if (first)
                        return;
                    const local = pointer.point.position;
                    const row = list.indexAt(local.x + list.contentX, local.y + list.contentY);
                    if (row >= 0)
                        control.highlight = row;
                }
            }

            delegate: T.ItemDelegate {
                id: option

                required property int index
                required property string name
                required property string source
                required property layerColor layerColor
                required property bool isMark
                required property hwmClass hwmClass
                required property string detail
                required property bool selected
                required property chartColor mark
                required property string spokenName
                required property string spokenDetail
                // Shift was down as the button was pressed.
                property bool compares: false

                objectName: `stationChoice${option.index}`
                width: ListView.view.width
                height: Tokens.stationRowHeight
                leftPadding: Tokens.space2
                rightPadding: Tokens.space3
                text: option.name
                highlighted: control.highlight === option.index
                focusPolicy: Qt.NoFocus
                Accessible.role: Accessible.ListItem
                Accessible.name: option.spokenName
                Accessible.description: option.spokenDetail
                Accessible.selected: option.selected

                onClicked: {
                    const compares = option.compares;
                    option.compares = false;
                    if (compares)
                        control.compareToggled(option.index);
                    else
                        control.chosen(option.index);
                }

                // A click says nothing of the keys held.
                PointHandler {
                    id: press

                    acceptedButtons: Qt.LeftButton
                    onActiveChanged: {
                        if (press.active)
                            option.compares = (press.point.modifiers & Qt.ShiftModifier) !== 0;
                    }
                }

                contentItem: Item {
                    // As the map draws it; the names begin in one line.
                    Item {
                        id: disc

                        anchors.verticalCenter: parent.verticalCenter
                        width: Tokens.stationDiscSize
                        height: Tokens.stationDiscSize

                        StationDisc {
                            visible: !option.isMark
                            source: option.source
                            layerColor: option.layerColor
                        }
                        HwmSwatch {
                            objectName: "markSwatch"
                            anchors.centerIn: parent
                            visible: option.isMark
                            hwmClass: option.hwmClass
                        }
                    }
                    Column {
                        anchors.left: disc.right
                        anchors.leftMargin: Tokens.space3
                        anchors.right: marks.left
                        anchors.rightMargin: marks.width > 0 ? Tokens.space2 : 0
                        anchors.verticalCenter: parent.verticalCenter

                        TextLabel {
                            width: parent.width
                            text: option.name
                            font.weight: option.selected ? Tokens.weightSemiBold : Tokens.weightRegular
                            Accessible.ignored: true
                        }
                        TextLabel {
                            width: parent.width
                            text: option.detail
                            color: Tokens.textSecondary
                            font.pixelSize: Tokens.captionSize
                            Accessible.ignored: true
                        }
                    }
                    Row {
                        id: marks

                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: Tokens.space2

                        LetterDisc {
                            anchors.verticalCenter: parent.verticalCenter
                            visible: option.mark.hasLetter
                            letter: option.mark.letter
                            ink: option.mark.hasLetter ? Tokens.seriesColor(option.mark) : "transparent"
                        }
                        Icon {
                            anchors.verticalCenter: parent.verticalCenter
                            visible: option.selected
                            glyph: Icons.check
                            color: Tokens.textAccent
                        }
                    }
                }

                background: RowBackground {
                    highlighted: option.highlighted
                    ringShown: option.highlighted && control.byKeyboard
                }
            }
        }

        // Never scrolled away.
        Item {
            id: zoomArea

            width: parent.width
            height: line.height + zoomRow.height + 2 * Tokens.space1
            visible: control.zoomText !== ""

            Rectangle {
                id: line

                y: Tokens.space1
                width: parent.width
                height: Tokens.outlineWidth
                color: Tokens.divider
            }
            T.ItemDelegate {
                id: zoomRow

                objectName: "zoomToStations"
                anchors.top: line.bottom
                anchors.topMargin: Tokens.space1
                width: parent.width
                height: Tokens.controlHeight
                leftPadding: Tokens.space2
                rightPadding: Tokens.space2
                text: control.zoomText
                highlighted: control.highlight === control.rows.count
                focusPolicy: Qt.NoFocus
                Accessible.role: Accessible.Button
                Accessible.name: zoomRow.text
                onClicked: control.zoomRequested()
                onHoveredChanged: {
                    if (zoomRow.hovered)
                        control.highlight = control.rows.count;
                }

                contentItem: Item {
                    Icon {
                        id: zoomGlyph

                        width: Tokens.stationDiscSize
                        height: parent.height
                        glyph: Icons.recenter
                        color: Tokens.textAccent
                    }
                    TextLabel {
                        anchors.left: zoomGlyph.right
                        anchors.leftMargin: Tokens.space3
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        text: zoomRow.text
                        color: Tokens.textAccent
                        Accessible.ignored: true
                    }
                }

                background: RowBackground {
                    highlighted: zoomRow.highlighted
                    ringShown: zoomRow.highlighted && control.byKeyboard
                }
            }
        }

        // The keys, for the keyboard's user.
        TextLabel {
            id: hint

            width: parent.width
            leftPadding: Tokens.space2
            topPadding: Tokens.space2
            text: control.rows.anyStation ? qsTr("↑ ↓ move · Enter select · Shift Enter compare · Esc close") : qsTr("↑ ↓ move · Enter select · Esc close")
            color: Tokens.textTertiary
            font.pixelSize: Tokens.captionSize
            Accessible.ignored: true
        }
    }
}
