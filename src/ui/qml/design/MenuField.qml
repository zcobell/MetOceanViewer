// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Templates as T

// A field that picks one row of a long, grouped list (docs/gui-design.md
// §6.4): a FieldButton whose popup lists the rows under their groups'
// headings, each with its detail on a second line and the chosen one
// checked, below a filter field when `filterable`.
//
//     MenuField {
//         label: qsTr("Parameter")
//         model: query.productMenu
//         text: query.productMenu.chosenLabel
//         onActivated: row => query.chooseProduct(row)
//     }
//
// The model is app's MenuListModel, or any list model with its roles
// (label, detail, group, chosen, row) and properties (filter, showDormant,
// hiddenCount, total, count): the field writes what is typed to its
// `filter` and the model shows the rows that match. Rows the model hides
// until asked (a USGS series with no recent data) are behind a row at the
// end that shows them. `activated` gives the chosen row's `row` role, its
// row in the whole list, whatever the filter shows.
//
// Open, the filter field has the focus: typing filters, Up and Down move
// the highlight through the rows, Enter chooses the highlighted one, and
// Escape closes; without a filter field the list takes the same keys,
// Space choosing too. Closing gives the focus back to the field, its ring
// shown when the keyboard opened it.
FieldButton {
    id: control

    // The rows; see above.
    required property var model
    // Whether a filter field heads the list.
    property bool filterable: true
    // The filter field's placeholder, which names it to screen readers.
    property string filterPlaceholder: qsTr("Filter")
    // The text of the row that shows the rows the model hides; %n is their
    // number.
    property string hiddenRowText: qsTr("Show %n more", "", control.model ? control.model.hiddenCount : 0)
    // The popup's least width; it is never narrower than the field.
    property int popupMinimumWidth: 0

    // The window's height, which bounds the list's.
    readonly property real windowHeight: Window.height

    // The user chose the row `row` of the whole list.
    signal activated(int row)

    onOpenRequested: rowList.open()

    T.Popup {
        id: rowList

        objectName: "menuFieldPopup"
        // The keyboard opened it: the focus ring shows when it gives the
        // focus back.
        property bool byKeyboard: false
        // The highlighted row; `list.count` for the row that shows the
        // hidden ones; -1 for none.
        property int highlight: -1
        // The list's greatest height: what the window leaves below the
        // field, set on opening.
        property real listMaxHeight: Tokens.controlHeight * 8
        readonly property int hiddenCount: control.model ? control.model.hiddenCount : 0

        // Moves the highlight by `step` rows, the hidden rows' row last.
        function move(step: int) {
            const last = list.count - (rowList.hiddenCount > 0 ? 0 : 1);
            if (last < 0)
                return;
            rowList.highlight = Math.max(0, Math.min(last, rowList.highlight + step));
            if (rowList.highlight < list.count)
                list.positionViewAtIndex(rowList.highlight, ListView.Contain);
            else
                list.positionViewAtEnd();
        }
        function chooseHighlighted() {
            if (rowList.highlight >= 0 && rowList.highlight < list.count)
                (list.itemAtIndex(rowList.highlight) as T.AbstractButton)?.click();
            else if (rowList.highlight === list.count && rowList.hiddenCount > 0)
                control.model.showDormant = true;
        }
        function startAtChosen() {
            const chosen = control.model ? control.model.chosenIndex : -1;
            rowList.highlight = chosen >= 0 ? chosen : (list.count > 0 ? 0 : -1);
            if (rowList.highlight >= 0)
                list.positionViewAtIndex(rowList.highlight, ListView.Center);
        }

        y: control.height + Tokens.space1
        width: Math.max(control.width, control.popupMinimumWidth)
        implicitHeight: rowList.implicitContentHeight + rowList.topPadding + rowList.bottomPadding
        padding: Tokens.space2
        // Keeps it inside the window; the list scrolls in what is left.
        margins: Tokens.space2
        popupType: T.Popup.Item
        focus: true
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutsideParent

        onAboutToShow: {
            rowList.byKeyboard = control.visualFocus;
            pointer.last = Qt.point(-1, -1);
            const below = control.mapToItem(null, 0, control.height).y;
            rowList.listMaxHeight = Math.max(Tokens.controlHeight * 3, control.windowHeight - below - 2 * rowList.margins - rowList.topPadding - rowList.bottomPadding - (filter.visible ? filter.height : 0) - hint.height - 3 * Tokens.space1 - Tokens.space1);
            if (control.model)
                control.model.filter = "";
            filter.text = "";
            rowList.startAtChosen();
        }
        onOpened: (control.filterable ? filter : list).forceActiveFocus(Qt.PopupFocusReason)
        // The focus back to the field, for the keyboard's reason when the
        // keyboard opened it, so its ring shows; the popup may have given
        // it back already, for its own reason.
        onClosed: {
            if (!control.visible || !control.enabled)
                return;
            const reason = rowList.byKeyboard ? Qt.TabFocusReason : Qt.PopupFocusReason;
            if (control.activeFocus && control.focusReason !== reason)
                control.focus = false;
            control.forceActiveFocus(reason);
        }

        contentItem: Column {
            spacing: Tokens.space1

            TextField {
                id: filter

                objectName: "menuFieldFilter"
                visible: control.filterable
                width: parent.width
                implicitHeight: Tokens.controlHeight
                placeholderText: control.filterPlaceholder
                onTextEdited: {
                    control.model.filter = filter.text;
                    rowList.highlight = list.count > 0 ? 0 : -1;
                }
                Keys.onUpPressed: rowList.move(-1)
                Keys.onDownPressed: rowList.move(1)
                Keys.onReturnPressed: rowList.chooseHighlighted()
                Keys.onEnterPressed: rowList.chooseHighlighted()
            }

            ListView {
                id: list

                objectName: "menuFieldList"
                width: parent.width
                height: Math.min(list.contentHeight, rowList.listMaxHeight)
                model: control.model
                clip: true
                highlightMoveDuration: 0
                boundsBehavior: Flickable.StopAtBounds
                // The popup moves the highlight, from the filter field.
                keyNavigationEnabled: false
                // The view gives its current row the focus, so the current
                // row is the highlighted one: Space presses that row, never
                // the first.
                currentIndex: rowList.highlight < list.count ? rowList.highlight : -1
                // No rows made ahead: see PickerField.
                cacheBuffer: 0
                Accessible.role: Accessible.List
                Accessible.name: control.label

                Keys.onUpPressed: rowList.move(-1)
                Keys.onDownPressed: rowList.move(1)
                Keys.onReturnPressed: rowList.chooseHighlighted()
                Keys.onEnterPressed: rowList.chooseHighlighted()
                // The hidden rows' row has no current item: Space on the
                // list itself.
                Keys.onSpacePressed: rowList.chooseHighlighted()

                // Only a moving pointer moves the highlight: rows that
                // appear or scroll under a still one (Qt Quick hovers them
                // again each frame) leave it where the keys put it.
                HoverHandler {
                    id: pointer

                    property point last: Qt.point(-1, -1)

                    onPointChanged: {
                        const at = pointer.point.scenePosition;
                        if (!pointer.hovered || (at.x === pointer.last.x && at.y === pointer.last.y))
                            return;
                        // The first sighting is where the pointer rests
                        // as the popup opens, not a move.
                        const first = pointer.last.x < 0;
                        pointer.last = at;
                        if (first)
                            return;
                        const local = pointer.point.position;
                        const row = list.indexAt(local.x + list.contentX, local.y + list.contentY);
                        if (row >= 0)
                            rowList.highlight = row;
                        else if (rowList.hiddenCount > 0 && local.y + list.contentY >= list.contentHeight - list.footerItem.height)
                            rowList.highlight = list.count;
                    }
                }

                section.property: "group"
                section.criteria: ViewSection.FullString
                section.delegate: TextLabel {
                    required property string section

                    width: ListView.view.width
                    visible: section !== ""
                    height: section === "" ? 0 : implicitHeight
                    topPadding: Tokens.space2
                    bottomPadding: Tokens.space1
                    leftPadding: Tokens.space2
                    text: section
                    font.capitalization: Font.AllUppercase
                    color: Tokens.textSecondary
                    font.pixelSize: Tokens.overlineSize
                    font.weight: Tokens.weightSemiBold
                    font.letterSpacing: Tokens.overlineTracking
                    Accessible.role: Accessible.Heading
                }

                delegate: T.ItemDelegate {
                    id: option

                    required property int index
                    required property string label
                    required property string detail
                    required property bool chosen
                    required property int row

                    width: ListView.view.width
                    implicitWidth: Math.max(option.implicitBackgroundWidth + option.leftInset + option.rightInset, option.implicitContentWidth + option.leftPadding + option.rightPadding)
                    implicitHeight: Math.max(option.implicitBackgroundHeight + option.topInset + option.bottomInset, option.implicitContentHeight + option.topPadding + option.bottomPadding)
                    horizontalPadding: Tokens.space2
                    verticalPadding: Tokens.space1
                    spacing: Tokens.space2
                    text: option.label
                    highlighted: rowList.highlight === option.index
                    focusPolicy: Qt.NoFocus
                    Accessible.role: Accessible.ListItem
                    Accessible.name: option.label
                    Accessible.description: option.detail
                    Accessible.selected: option.chosen

                    onClicked: {
                        control.activated(option.row);
                        rowList.close();
                    }

                    contentItem: Item {
                        implicitWidth: Math.max(optionText.implicitWidth, optionDetail.implicitWidth) + option.spacing + check.implicitWidth
                        implicitHeight: optionText.implicitHeight + (optionDetail.visible ? optionDetail.implicitHeight : 0)

                        TextLabel {
                            id: optionText

                            anchors.left: parent.left
                            anchors.right: check.left
                            anchors.rightMargin: option.spacing
                            anchors.top: parent.top
                            text: option.label
                            font.weight: option.chosen ? Tokens.weightSemiBold : Tokens.weightRegular
                            Accessible.ignored: true
                        }

                        TextLabel {
                            id: optionDetail

                            anchors.left: parent.left
                            anchors.right: check.left
                            anchors.rightMargin: option.spacing
                            anchors.top: optionText.bottom
                            visible: option.detail !== ""
                            text: option.detail
                            color: Tokens.textSecondary
                            font.pixelSize: Tokens.captionSize
                            Accessible.ignored: true
                        }

                        Icon {
                            id: check

                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            glyph: option.chosen ? Icons.check : ""
                            color: Tokens.textAccent
                        }
                    }

                    background: RowBackground {
                        implicitHeight: Tokens.controlHeight
                        highlighted: option.highlighted
                        ringShown: option.highlighted && rowList.byKeyboard
                    }
                }

                footer: Item {
                    width: ListView.view ? ListView.view.width : 0
                    height: showHidden.visible ? showHidden.height + Tokens.space1 : 0

                    T.ItemDelegate {
                        id: showHidden

                        objectName: "menuFieldShowHidden"
                        y: Tokens.space1
                        width: parent.width
                        visible: rowList.hiddenCount > 0
                        implicitHeight: Tokens.controlHeight
                        horizontalPadding: Tokens.space2
                        text: control.hiddenRowText
                        highlighted: rowList.highlight === list.count
                        focusPolicy: Qt.NoFocus
                        Accessible.role: Accessible.Button
                        Accessible.name: showHidden.text
                        onClicked: control.model.showDormant = true

                        contentItem: TextLabel {
                            text: showHidden.text
                            color: Tokens.textAccent
                            verticalAlignment: Text.AlignVCenter
                            Accessible.ignored: true
                        }

                        background: RowBackground {
                            highlighted: showHidden.highlighted
                            ringShown: showHidden.highlighted && rowList.byKeyboard
                        }
                    }
                }
            }

            // Nothing matches what is typed.
            TextLabel {
                objectName: "menuFieldEmpty"
                visible: list.count === 0 && rowList.hiddenCount === 0
                width: parent.width
                padding: Tokens.space2
                text: filter.text === "" ? qsTr("Nothing to choose") : qsTr("Nothing matches “%1”").arg(filter.text)
                color: Tokens.textSecondary
            }

            // The keys, for the keyboard's user.
            TextLabel {
                id: hint

                width: parent.width
                leftPadding: Tokens.space2
                topPadding: Tokens.space1
                text: qsTr("↑ ↓ move · Enter choose · Esc close")
                color: Tokens.textTertiary
                font.pixelSize: Tokens.captionSize
                Accessible.ignored: true
            }
        }

        background: RaisedSurface {
            elevation: Tokens.elevationMenu
            color: Tokens.surfaceSolid
        }
    }
}
