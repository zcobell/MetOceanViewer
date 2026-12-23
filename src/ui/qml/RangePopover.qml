// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import MetOceanViewer.Design

// The Range field's popover (docs/gui-design.md §4.7, decision 114): the
// window of data fetched. The presets, each with the span it covers, apply
// on a click and close it. A Custom range is typed in the From and To
// fields or picked on the calendar, then fetched with "Fetch range";
// nothing is fetched before. The calendar edits the field last focused
// (From first; a pick in From moves on to To), keeping its time of day.
// Days after today are off, and so are days before what the provider
// keeps, with the reason. The times are in the display zone, which the
// line under the calendar names.
T.Popup {
    id: popover

    required property Query query

    // The From and To instants of the Custom range being edited.
    property double fromMs: 0
    property double toMs: 0
    // The calendar edits To (else From).
    property bool editingTo: false
    // What "Fetch range" found wrong; empty when nothing.
    property string problem: ""
    // The keyboard opened it: the field's ring shows when it closes.
    property bool byKeyboard: false
    // The presets' spans, made on opening.
    property list<string> spans: []

    readonly property var fromParsed: popover.query.parseInstant(fromField.text)
    readonly property var toParsed: popover.query.parseInstant(toField.text)

    // The day of `ms`, or -1 when undefined.
    function dayOf(ms: var): int {
        return ms === undefined || ms === null ? -1 : popover.query.dayOfInstant(ms);
    }
    function pickDay(day: int) {
        if (popover.editingTo) {
            popover.toMs = popover.query.instantOnDay(day, popover.toParsed ?? popover.toMs);
            toField.text = popover.query.formatInstant(popover.toMs);
        } else {
            popover.fromMs = popover.query.instantOnDay(day, popover.fromParsed ?? popover.fromMs);
            fromField.text = popover.query.formatInstant(popover.fromMs);
            popover.editingTo = true;
        }
        popover.problem = "";
    }
    function fetchRange() {
        if (popover.fromParsed === undefined || popover.toParsed === undefined) {
            popover.problem = qsTr("Type a date and time, as Dec 19, 2026 21:12.");
            return;
        }
        switch (popover.query.setCustomRange(popover.fromParsed, popover.toParsed)) {
        case Query.Accepted:
            popover.close();
            return;
        case Query.EmptyOrInverted:
            popover.problem = qsTr("From must come before To.");
            return;
        default:
            popover.problem = qsTr("That range is too long or out of reach.");
        }
    }

    width: Math.max(implicitWidth, 380)
    implicitWidth: popover.implicitContentWidth + popover.leftPadding + popover.rightPadding
    implicitHeight: popover.implicitContentHeight + popover.topPadding + popover.bottomPadding
    padding: Tokens.space3
    margins: Tokens.space2
    popupType: T.Popup.Item
    focus: true
    closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutsideParent

    onAboutToShow: {
        popover.byKeyboard = (popover.parent as T.Control)?.visualFocus ?? false;
        popover.spans = popover.query.presetSpans();
        popover.fromMs = popover.query.rangeStartMs;
        popover.toMs = popover.query.rangeEndMs;
        fromField.text = popover.query.formatInstant(popover.fromMs);
        toField.text = popover.query.formatInstant(popover.toMs);
        popover.editingTo = false;
        popover.problem = "";
        calendar.highlight(popover.dayOf(popover.toMs));
    }
    onOpened: presets.itemAt(Math.min(popover.query.rangeIndex, presets.count - 1))?.forceActiveFocus(Qt.PopupFocusReason)
    // The focus back to the field, for the keyboard's reason when the
    // keyboard opened it, so its ring shows.
    onClosed: {
        const opener = popover.parent as T.Control;
        if (!opener || !opener.visible)
            return;
        const reason = popover.byKeyboard ? Qt.TabFocusReason : Qt.PopupFocusReason;
        if (opener.activeFocus && opener.focusReason !== reason)
            opener.focus = false;
        opener.forceActiveFocus(reason);
    }

    contentItem: ColumnLayout {
        spacing: Tokens.space2

        // The presets; the last of rangeNames is Custom, below.
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 0

            Repeater {
                id: presets

                model: popover.query.rangeNames.length - 1

                delegate: T.ItemDelegate {
                    id: preset

                    required property int index
                    readonly property bool chosen: popover.query.rangeIndex === preset.index

                    Layout.fillWidth: true
                    implicitHeight: Tokens.controlHeight
                    horizontalPadding: Tokens.space2
                    spacing: Tokens.space2
                    text: popover.query.rangeNames[preset.index]
                    focusPolicy: Qt.StrongFocus
                    // Checked marks the range in use; a click chooses,
                    // never toggles.
                    checked: preset.chosen
                    Accessible.role: Accessible.RadioButton
                    Accessible.checkable: true
                    Accessible.description: popover.spans[preset.index] ?? ""

                    onClicked: {
                        popover.query.chooseRange(preset.index);
                        popover.close();
                    }
                    Keys.onReturnPressed: preset.click()
                    Keys.onEnterPressed: preset.click()
                    Keys.onUpPressed: presets.itemAt(Math.max(0, preset.index - 1))?.forceActiveFocus(Qt.TabFocusReason)
                    Keys.onDownPressed: presets.itemAt(Math.min(presets.count - 1, preset.index + 1))?.forceActiveFocus(Qt.TabFocusReason)

                    contentItem: RowLayout {
                        spacing: preset.spacing

                        TextLabel {
                            Layout.fillWidth: true
                            text: preset.text
                            font.weight: preset.chosen ? Tokens.weightSemiBold : Tokens.weightRegular
                            Accessible.ignored: true
                        }

                        NumberLabel {
                            text: popover.spans[preset.index] ?? ""
                            color: Tokens.textTertiary
                            font.pixelSize: Tokens.labelSize
                            Accessible.ignored: true
                        }

                        Icon {
                            glyph: preset.chosen ? Icons.check : ""
                            color: Tokens.textAccent
                            Layout.preferredWidth: Tokens.iconSize
                        }
                    }

                    background: Rectangle {
                        radius: Tokens.radiusSmall
                        color: preset.chosen ? Tokens.surfaceSunken : preset.hovered ? Tokens.surfaceHover : "transparent"

                        FocusRing {
                            visible: preset.visualFocus
                            radius: parent.radius
                        }
                    }
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: Tokens.outlineWidth
            color: Tokens.divider
        }

        SectionHeading {
            Layout.fillWidth: true
            Layout.leftMargin: Tokens.space2
            text: popover.query.rangeNames[popover.query.rangeNames.length - 1] ?? ""
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: Tokens.space2

            ColumnLayout {
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                spacing: Tokens.space1

                TextLabel {
                    text: qsTr("From")
                    color: Tokens.textSecondary
                    font.pixelSize: Tokens.labelSize
                    Accessible.ignored: true
                }

                DateField {
                    id: fromField

                    objectName: "rangeFrom"
                    Layout.fillWidth: true
                    Accessible.name: qsTr("From")
                    selected: !popover.editingTo
                    invalid: popover.fromParsed === undefined
                    errorText: qsTr("Not a date and time")
                    onActiveFocusChanged: {
                        if (fromField.activeFocus)
                            popover.editingTo = false;
                    }
                    onTextEdited: {
                        popover.problem = "";
                        if (popover.fromParsed !== undefined)
                            calendar.highlight(popover.dayOf(popover.fromParsed));
                    }
                    Keys.onReturnPressed: popover.fetchRange()
                    Keys.onEnterPressed: popover.fetchRange()
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                spacing: Tokens.space1

                TextLabel {
                    text: qsTr("To")
                    color: Tokens.textSecondary
                    font.pixelSize: Tokens.labelSize
                    Accessible.ignored: true
                }

                DateField {
                    id: toField

                    objectName: "rangeTo"
                    Layout.fillWidth: true
                    Accessible.name: qsTr("To")
                    selected: popover.editingTo
                    invalid: popover.toParsed === undefined
                    errorText: qsTr("Not a date and time")
                    onActiveFocusChanged: {
                        if (toField.activeFocus)
                            popover.editingTo = true;
                    }
                    onTextEdited: {
                        popover.problem = "";
                        if (popover.toParsed !== undefined)
                            calendar.highlight(popover.dayOf(popover.toParsed));
                    }
                    Keys.onReturnPressed: popover.fetchRange()
                    Keys.onEnterPressed: popover.fetchRange()
                }
            }
        }

        MonthCalendar {
            id: calendar

            objectName: "rangeCalendar"
            Layout.alignment: Qt.AlignHCenter
            today: popover.query.today()
            earliestDay: popover.query.earliestDay
            earliestReason: popover.query.historyNote
            rangeStart: popover.dayOf(popover.fromParsed)
            rangeEnd: popover.dayOf(popover.toParsed)
            onPicked: day => popover.pickDay(day)
        }

        TextLabel {
            objectName: "rangeZoneNote"
            Layout.fillWidth: true
            text: popover.query.zoneNote
            color: Tokens.textTertiary
            font.pixelSize: Tokens.captionSize
            wrapMode: Text.WordWrap
        }

        TextLabel {
            objectName: "rangeProblem"
            Layout.fillWidth: true
            visible: popover.problem !== ""
            text: popover.problem
            color: Tokens.danger
            font.pixelSize: Tokens.labelSize
            wrapMode: Text.WordWrap
            Accessible.role: Accessible.AlertMessage
        }

        RowLayout {
            Layout.alignment: Qt.AlignRight
            spacing: Tokens.space2

            Button {
                objectName: "rangeCancel"
                variant: Button.Quiet
                text: qsTr("Cancel")
                onClicked: popover.close()
            }

            Button {
                objectName: "rangeFetch"
                variant: Button.Primary
                text: qsTr("Fetch range")
                onClicked: popover.fetchRange()
            }
        }
    }

    background: Rectangle {
        radius: Tokens.radiusLarge
        color: Tokens.surfaceSolid
        border.color: Tokens.outlineStrong
        border.width: Tokens.outlineWidth
    }
}
