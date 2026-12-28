// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import MetOceanViewer.Design

// The Range field's popover (docs/gui-design.md §4.7, decision 119): the
// window of data fetched. The presets, each with the span it covers, apply
// on a click and close it. A Custom range is typed in the From and To
// fields or picked on the calendar, then fetched with "Fetch range";
// nothing is fetched before. The calendar edits the field last pressed or
// focused (From first; a pick in From moves on to To), keeping its time of
// day; one day picked for both is that whole day.
//
// The two instants are what is edited: a field shows its instant in the
// display zone, and only typing in it makes a new one, so a range left
// alone stays as it is, whatever its text cannot say (which of an autumn
// night's two 01:30s). Days after today are off (more than two years
// after it for predictions, decision 121), and so are days before what the
// provider keeps, on the calendar and typed alike, with the reason under
// the field.
Popover {
    id: popover

    required property RangeField range
    required property DisplaySetting display

    // The Custom range being edited, in milliseconds since the epoch;
    // undefined while what its field holds is no time.
    property var fromMs: undefined
    property var toMs: undefined
    // Why each field cannot be fetched; empty when it can.
    property string fromProblem: ""
    property string toProblem: ""
    // The calendar edits To (else From).
    property bool editingTo: false
    // What "Fetch range" found wrong with the two; empty when nothing.
    property string problem: ""
    // Read on opening and when the zone changes: they move with the clock.
    property list<string> spans: []
    property int today: 0
    property var earliestDay: undefined
    property int latestDay: 0

    // The day of `ms`, or undefined.
    function dayOf(ms: var): var {
        return ms === undefined ? undefined : popover.range.dayOfInstant(ms);
    }
    // Why the field `text` of the instant `ms` cannot be fetched.
    function problemOf(ms: var, text: string): string {
        return ms === undefined ? popover.range.textProblem(text) : popover.range.boundProblem(ms);
    }
    function setFrom(ms: var) {
        popover.fromMs = ms;
        popover.fromProblem = popover.problemOf(ms, fromField.text);
        popover.problem = "";
    }
    function setTo(ms: var) {
        popover.toMs = ms;
        popover.toProblem = popover.problemOf(ms, toField.text);
        popover.problem = "";
    }
    // The instants and what is off, as the display zone and the clock have
    // them now; a field that holds no time keeps what was typed.
    function refresh() {
        popover.spans = popover.range.presetSpans();
        popover.today = popover.range.today();
        popover.earliestDay = popover.range.earliestDay();
        popover.latestDay = popover.range.latestDay();
        if (popover.fromMs !== undefined)
            fromField.text = popover.range.formatInstant(popover.fromMs);
        if (popover.toMs !== undefined)
            toField.text = popover.range.formatInstant(popover.toMs);
        popover.setFrom(popover.fromMs ?? popover.range.parseInstant(fromField.text));
        popover.setTo(popover.toMs ?? popover.range.parseInstant(toField.text));
        calendar.highlight(popover.dayOf(popover.editingTo ? popover.toMs : popover.fromMs) ?? popover.today);
    }
    function pickDay(day: int) {
        // The range set gives a time of day to a field that holds none.
        if (!popover.editingTo) {
            const from = popover.range.instantOnDay(day, popover.fromMs ?? popover.range.rangeStartMs ?? 0);
            fromField.text = popover.range.formatInstant(from);
            popover.setFrom(from);
            popover.editingTo = true;
            return;
        }
        let to = popover.range.instantOnDay(day, popover.toMs ?? popover.range.rangeEndMs ?? 0);
        // One day for both, at times that make no range: the whole day.
        if (popover.dayOf(popover.fromMs) === day && to <= popover.fromMs) {
            const from = popover.range.startOfDay(day);
            fromField.text = popover.range.formatInstant(from);
            popover.setFrom(from);
            to = popover.range.endOfDay(day);
        }
        toField.text = popover.range.formatInstant(to);
        popover.setTo(to);
    }
    function fetchRange() {
        // The fields say what is wrong with either.
        if (popover.fromProblem !== "" || popover.toProblem !== "")
            return;
        switch (popover.range.setCustomRange(popover.fromMs, popover.toMs)) {
        case RangeField.Accepted:
            popover.close();
            return;
        case RangeField.EmptyOrInverted:
            popover.problem = qsTr("From must come before To.");
            return;
        default:
            // Midnight passed while it was open: say what is off now.
            popover.refresh();
        }
    }

    width: Math.max(implicitWidth, 380)
    padding: Tokens.space3

    onAboutToShow: {
        popover.fromMs = popover.range.rangeStartMs;
        popover.toMs = popover.range.rangeEndMs;
        // The latest month in view; the first pick is From's.
        popover.editingTo = true;
        popover.refresh();
        popover.editingTo = false;
    }
    onOpened: {
        const preset = presets.itemAt(popover.range.rangeIndex);
        (preset ?? fromField).forceActiveFocus(Qt.PopupFocusReason);
    }

    Connections {
        target: popover.display
        enabled: popover.visible

        function onZoneChanged() {
            popover.refresh();
        }
    }

    contentItem: ColumnLayout {
        spacing: Tokens.space2

        // The presets; the last of rangeNames is Custom, below.
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 0

            Repeater {
                id: presets

                model: popover.range.rangeNames.length - 1

                delegate: T.ItemDelegate {
                    id: preset

                    required property int index
                    readonly property bool chosen: popover.range.rangeIndex === preset.index

                    Layout.fillWidth: true
                    implicitHeight: Tokens.controlHeight
                    horizontalPadding: Tokens.space2
                    spacing: Tokens.space2
                    text: popover.range.rangeNames[preset.index]
                    focusPolicy: Qt.StrongFocus
                    // Checked marks the range in use; a click chooses,
                    // never toggles.
                    checked: preset.chosen
                    Accessible.role: Accessible.RadioButton
                    Accessible.checkable: true
                    Accessible.description: popover.spans[preset.index] ?? ""

                    onClicked: {
                        popover.range.chooseRange(preset.index);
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

                    background: RowBackground {
                        highlighted: preset.hovered || preset.visualFocus
                        ringShown: preset.visualFocus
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
            text: popover.range.rangeNames[popover.range.rangeNames.length - 1] ?? ""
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
                    invalid: popover.fromProblem !== ""
                    errorText: popover.fromProblem
                    onActiveFocusChanged: {
                        if (fromField.activeFocus)
                            popover.editingTo = false;
                    }
                    // The calendar's days take no focus: a press here again
                    // is no change of it.
                    onPressed: popover.editingTo = false
                    onTextEdited: {
                        popover.setFrom(popover.range.parseInstant(fromField.text));
                        if (popover.fromMs !== undefined)
                            calendar.highlight(popover.range.dayOfInstant(popover.fromMs));
                    }
                    Keys.onReturnPressed: popover.fetchRange()
                    Keys.onEnterPressed: popover.fetchRange()
                }

                TextLabel {
                    objectName: "rangeFromProblem"
                    Layout.fillWidth: true
                    visible: popover.fromProblem !== ""
                    text: popover.fromProblem
                    color: Tokens.danger
                    font.pixelSize: Tokens.captionSize
                    wrapMode: Text.WordWrap
                    // The field's description says it.
                    Accessible.ignored: true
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
                    invalid: popover.toProblem !== ""
                    errorText: popover.toProblem
                    onActiveFocusChanged: {
                        if (toField.activeFocus)
                            popover.editingTo = true;
                    }
                    // The calendar's days take no focus: a press here again
                    // is no change of it.
                    onPressed: popover.editingTo = true
                    onTextEdited: {
                        popover.setTo(popover.range.parseInstant(toField.text));
                        if (popover.toMs !== undefined)
                            calendar.highlight(popover.range.dayOfInstant(popover.toMs));
                    }
                    Keys.onReturnPressed: popover.fetchRange()
                    Keys.onEnterPressed: popover.fetchRange()
                }

                TextLabel {
                    objectName: "rangeToProblem"
                    Layout.fillWidth: true
                    visible: popover.toProblem !== ""
                    text: popover.toProblem
                    color: Tokens.danger
                    font.pixelSize: Tokens.captionSize
                    wrapMode: Text.WordWrap
                    // The field's description says it.
                    Accessible.ignored: true
                }
            }
        }

        MonthCalendar {
            id: calendar

            objectName: "rangeCalendar"
            Layout.alignment: Qt.AlignHCenter
            today: popover.today
            earliestDay: popover.earliestDay
            latestDay: popover.latestDay
            earliestReason: popover.range.historyNote
            futureReason: popover.range.futureNote
            rangeStart: popover.dayOf(popover.fromMs)
            rangeEnd: popover.dayOf(popover.toMs)
            onPicked: day => popover.pickDay(day)
        }

        TextLabel {
            objectName: "rangeZoneNote"
            Layout.fillWidth: true
            text: popover.display.zoneNote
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
}
