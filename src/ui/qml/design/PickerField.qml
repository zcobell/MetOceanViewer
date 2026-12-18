// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Templates as T

// A field that picks one of a list of values (docs/gui-design.md §6.4): a
// combo box on a sunken fill, its value after an optional icon, a detail
// after the value, and a chevron. Its list opens below it on the popup
// surface of a Menu, the current value checked.
//
//     PickerField {
//         Accessible.name: qsTr("Vertical datum")
//         glyph: Icons.straighten
//         model: datums
//         currentIndex: query.datumIndex
//         detail: query.datumName
//         onActivated: index => query.setDatum(index)
//     }
//
// Name it by the label it sits under (Accessible.name); screen readers
// then hear the value as its description. `activated` is the user's
// choice. Space and Enter open the list; there Up and Down highlight,
// Space and Enter choose, Escape closes. Closed, Up and Down choose the
// previous or next value at once (Qt's ComboBox). The outline shows while
// it is hovered, focused or open, the focus ring on keyboard focus.
T.ComboBox {
    id: control

    // An Icons codepoint drawn before the value; none when empty.
    property string glyph: ""
    // Text after the value, lighter, elided first: what the value means.
    property string detail: ""
    // Tabular digits in the value, for dates and numbers.
    property bool tabular: false

    implicitWidth: Math.max(control.implicitBackgroundWidth + control.leftInset + control.rightInset, control.implicitContentWidth + control.leftPadding + control.rightPadding)
    implicitHeight: Math.max(control.implicitBackgroundHeight + control.topInset + control.bottomInset, control.implicitContentHeight + control.topPadding + control.bottomPadding, control.implicitIndicatorHeight + control.topPadding + control.bottomPadding)
    leftPadding: Tokens.space3
    rightPadding: Tokens.space2 + control.indicator.width + control.spacing
    verticalPadding: 0
    spacing: Tokens.space2
    opacity: control.enabled ? 1 : Tokens.disabledOpacity

    // The label names it; the value is the description. Unnamed, Qt names
    // it by its value, and the description would repeat it.
    Accessible.description: control.Accessible.name !== control.displayText ? control.displayText : ""

    // Enter opens the list, as Space does. Qt's ComboBox takes Enter only
    // while the list is open, to choose, and closes the list on Enter's
    // release, so the list opens on the release.
    Keys.onReleased: event => {
        const enter = event.key === Qt.Key_Return || event.key === Qt.Key_Enter;
        if (enter && !control.popup.visible && !event.isAutoRepeat) {
            control.popup.open();
            event.accepted = true;
        } else {
            event.accepted = false;
        }
    }

    delegate: T.ItemDelegate {
        id: option

        required property int index
        required property var model

        width: ListView.view.width
        implicitWidth: Math.max(option.implicitBackgroundWidth + option.leftInset + option.rightInset, option.implicitContentWidth + option.leftPadding + option.rightPadding)
        implicitHeight: Math.max(option.implicitBackgroundHeight + option.topInset + option.bottomInset, option.implicitContentHeight + option.topPadding + option.bottomPadding)
        horizontalPadding: Tokens.space2
        verticalPadding: 0
        spacing: Tokens.space2
        text: control.textRole ? option.model[control.textRole] : option.model.modelData
        highlighted: control.highlightedIndex === option.index
        hoverEnabled: control.hoverEnabled

        contentItem: Item {
            implicitWidth: optionText.implicitWidth + option.spacing + check.implicitWidth
            implicitHeight: Math.max(optionText.implicitHeight, check.implicitHeight)

            TextLabel {
                id: optionText

                anchors.left: parent.left
                anchors.right: check.left
                anchors.rightMargin: option.spacing
                anchors.verticalCenter: parent.verticalCenter
                text: option.text
                font.weight: control.currentIndex === option.index ? Tokens.weightSemiBold : Tokens.weightRegular
                // The option carries the name.
                Accessible.ignored: true
            }

            // The current value's mark.
            Icon {
                id: check

                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                glyph: control.currentIndex === option.index ? Icons.check : ""
                color: Tokens.textAccent
            }
        }

        background: RowBackground {
            implicitHeight: Tokens.controlHeight
            highlighted: option.highlighted
            // The arrow keys move the highlight while the field keeps the
            // focus: the ring marks where they are.
            ringShown: option.highlighted && control.visualFocus
        }
    }

    contentItem: Item {
        implicitWidth: (leading.visible ? leading.implicitWidth + control.spacing : 0) + value.implicitWidth + (detailText.visible ? control.spacing + detailText.implicitWidth : 0)
        implicitHeight: Math.max(leading.implicitHeight, value.implicitHeight)

        Icon {
            id: leading

            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            visible: control.glyph !== ""
            glyph: control.glyph
        }

        TextLabel {
            id: value

            anchors.left: leading.visible ? leading.right : parent.left
            anchors.leftMargin: leading.visible ? control.spacing : 0
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(value.implicitWidth, parent.width - x)
            text: control.displayText
            font.weight: Tokens.weightMedium
            font.features: control.tabular ? {
                "tnum": 1
            } : {}
            // The field carries the name.
            Accessible.ignored: true
        }

        TextLabel {
            id: detailText

            anchors.left: value.right
            anchors.leftMargin: control.spacing
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            visible: control.detail !== ""
            text: control.detail
            color: Tokens.textTertiary
            font.pixelSize: Tokens.labelSize
            Accessible.ignored: true
        }
    }

    indicator: Icon {
        x: control.width - width - Tokens.space2
        y: (control.height - height) / 2
        glyph: Icons.expand_more
        color: Tokens.textTertiary
    }

    background: Rectangle {
        implicitHeight: Tokens.controlHeight
        radius: Tokens.radiusMedium
        color: Tokens.surfaceSunken
        border.color: control.hovered || control.activeFocus || control.popup.visible ? Tokens.outlineStrong : "transparent"
        border.width: Tokens.outlineWidth

        FocusRing {
            visible: control.visualFocus
            radius: parent.radius
        }
    }

    popup: T.Popup {
        id: optionList

        y: control.height + Tokens.space1
        width: control.width
        implicitHeight: optionList.implicitContentHeight + optionList.topPadding + optionList.bottomPadding
        padding: Tokens.space2
        // Keeps it inside the window, where it scrolls if it must.
        margins: Tokens.space2
        // The style decides the default, which may be a native window.
        popupType: T.Popup.Item

        contentItem: ListView {
            implicitHeight: contentHeight
            model: control.delegateModel
            currentIndex: control.highlightedIndex
            highlightMoveDuration: 0
            interactive: contentHeight > height
            clip: true
            // No options made ahead, outside the view: the list makes its
            // options before the popup has a size, and an option made
            // ahead stays culled (hidden from the pointer and from screen
            // readers) until the list scrolls.
            cacheBuffer: 0
        }

        background: PopupSurface {}
    }
}
