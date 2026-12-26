// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// One compared station (CompareMembers.qml; docs/chart-design.md §7.3): its
// letter, its name, where its line comes from, the highest value and when; or
// why it has no line, with Cancel while it loads, Retry when that can help, and
// Show when its values are of other days, which sets the range to them; then the
// eye, which shows or hides its line, and the cross, which takes it out.
// `compact`, for two columns, has the value, or the reason, under the name, and
// an icon for Retry and Show.
//
// A click highlights the station, a double click opens its Details. The list is
// one Tab stop: the eye takes no focus, and screen readers get the row, named
// with all that it says.
Item {
    id: row

    // ComparePanel's roles.
    required property int index
    required property int swatch
    required property string letter
    required property string name
    required property bool shown
    required property int kind
    required property string detail
    required property string peak
    required property string peakTime
    required property string stateText
    required property string note
    required property int action
    required property bool highlighted
    required property string sentence
    // The model, which acts.
    required property ComparePanel panel
    property bool compact: false
    // The keyboard's current row, and whether a click made it so.
    property bool current: false
    property bool pointerFocus: false

    readonly property bool problem: row.kind === ComparePanel.Problem
    // It has no line to see, for now or at all.
    readonly property bool dimmed: !row.shown || row.kind === ComparePanel.NoLine
    readonly property bool actionOffered: row.action !== ComparePanel.NoAction
    readonly property string actionText: row.action === ComparePanel.Retry ? qsTr("Retry") : row.action === ComparePanel.ShowRange ? qsTr("Show") : qsTr("Cancel")
    // What it does, for who does not see the row beside it.
    readonly property string actionName: row.action === ComparePanel.ShowRange ? qsTr("Show the days of %1").arg(row.name) : qsTr("%1, %2").arg(row.actionText).arg(row.name)

    // The row was clicked: the list makes it the current one.
    signal activated

    function act() {
        switch (row.action) {
        case ComparePanel.Retry:
            row.panel.retry(row.index);
            break;
        case ComparePanel.Cancel:
            row.panel.cancel(row.index);
            break;
        case ComparePanel.ShowRange:
            row.panel.showRange(row.index);
            break;
        }
    }

    // The button that had the focus goes with what it offered: the row has it.
    onActionOfferedChanged: {
        if (!row.actionOffered && (button.activeFocus || smallButton.activeFocus))
            row.forceActiveFocus(Qt.TabFocusReason);
    }

    objectName: `compareRow${row.index}`
    implicitHeight: content.implicitHeight + 2 * Tokens.space1

    Accessible.role: Accessible.ListItem
    Accessible.name: row.sentence
    Accessible.selected: row.current
    Accessible.checkable: true
    Accessible.checked: row.shown
    Accessible.onToggleAction: row.panel.setShown(row.index, !row.shown)
    Accessible.onPressAction: row.panel.toggleHighlight(row.index)

    Rectangle {
        objectName: "compareRowBackground"
        anchors.fill: parent
        radius: Tokens.radiusSmall
        color: row.highlighted ? Tokens.accentSoft : pointer.containsMouse ? Tokens.surfaceHover : row.compact ? Tokens.surfaceSunken : "transparent"
        border.color: Tokens.seriesColor(row.swatch, row.letter)
        border.width: row.highlighted ? Tokens.outlineWidth : 0

        FocusRing {
            visible: row.activeFocus && !row.pointerFocus
            radius: parent.radius
        }
    }

    // Under the row's content, so that the buttons take their own clicks.
    MouseArea {
        id: pointer

        objectName: "compareRowArea"
        anchors.fill: parent
        hoverEnabled: true
        Accessible.ignored: true
        onClicked: {
            row.activated();
            row.panel.toggleHighlight(row.index);
        }
        onDoubleClicked: row.panel.openDetails(row.index)
    }

    RowLayout {
        id: content

        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: Tokens.space1
        anchors.verticalCenter: parent.verticalCenter
        spacing: Tokens.space2

        LetterDisc {
            Layout.rightMargin: Tokens.space1
            swatch: row.swatch
            letter: row.letter
            size: Tokens.memberDiscSize
            opacity: row.dimmed ? Tokens.disabledOpacity : 1
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 0

            TextLabel {
                objectName: "compareName"
                Layout.fillWidth: true
                text: row.name
                color: row.dimmed ? Tokens.textSecondary : Tokens.textPrimary
                font.weight: Tokens.weightMedium
                // The row carries it all.
                Accessible.ignored: true
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: Tokens.space1

                Icon {
                    visible: row.problem
                    glyph: Icons.warning
                    size: Tokens.captionSize + 2
                    color: Tokens.danger
                }

                TextLabel {
                    objectName: "compareDetail"
                    Layout.fillWidth: true
                    visible: !peakHere.visible
                    // A problem names its source itself.
                    text: row.stateText === "" ? row.detail : row.problem || row.compact ? row.stateText : qsTr("%1 · %2").arg(row.detail).arg(row.stateText)
                    color: Tokens.textSecondary
                    font.pixelSize: Tokens.captionSize
                    Accessible.ignored: true
                }

                NumberLabel {
                    id: peakHere

                    objectName: "comparePeakHere"
                    Layout.fillWidth: true
                    visible: row.compact && row.peak !== ""
                    text: row.peak
                    color: row.dimmed ? Tokens.textSecondary : Tokens.textPrimary
                    font.pixelSize: Tokens.labelSize
                    font.weight: Tokens.weightSemiBold
                    Accessible.ignored: true
                }
            }

            TextLabel {
                objectName: "compareNote"
                Layout.fillWidth: true
                visible: row.note !== ""
                text: row.note
                color: Tokens.textSecondary
                font.pixelSize: Tokens.captionSize
                font.italic: true
                wrapMode: row.compact ? Text.NoWrap : Text.WordWrap
                Accessible.ignored: true
            }
        }

        ColumnLayout {
            visible: !row.compact && row.peak !== ""
            spacing: 0

            NumberLabel {
                objectName: "comparePeak"
                Layout.alignment: Qt.AlignRight
                text: row.peak
                color: row.dimmed ? Tokens.textSecondary : Tokens.textPrimary
                font.weight: Tokens.weightSemiBold
                Accessible.ignored: true
            }

            NumberLabel {
                objectName: "comparePeakTime"
                Layout.alignment: Qt.AlignRight
                text: qsTr("peak %1").arg(row.peakTime)
                color: Tokens.textSecondary
                font.pixelSize: Tokens.captionSize
                Accessible.ignored: true
            }
        }

        // Retry, Cancel and Show are the only parts that the Tab key stops at
        // beside the list, and only in the current row. Shift Tab leads back to
        // the row: the list, the tab stop before, would give the focus to what
        // had it last, this button.
        Button {
            id: button

            objectName: "compareAction"
            visible: !row.compact && row.actionOffered
            variant: Button.Quiet
            text: row.actionText
            focusPolicy: row.current ? Qt.StrongFocus : Qt.NoFocus
            Accessible.name: row.actionName
            onClicked: row.act()
            Keys.onBacktabPressed: row.forceActiveFocus(Qt.BacktabFocusReason)
        }

        IconButton {
            id: smallButton

            objectName: "compareSmallAction"
            visible: row.compact && (row.action === ComparePanel.Retry || row.action === ComparePanel.ShowRange)
            Layout.preferredWidth: Tokens.compactButtonWidth
            glyph: row.action === ComparePanel.Retry ? Icons.refresh : Icons.calendar_today
            text: row.actionName
            focusPolicy: row.current ? Qt.StrongFocus : Qt.NoFocus
            onClicked: row.act()
            Keys.onBacktabPressed: row.forceActiveFocus(Qt.BacktabFocusReason)
        }

        IconButton {
            id: eye

            objectName: "compareEye"
            Layout.preferredWidth: row.compact ? Tokens.compactButtonWidth : implicitWidth
            Layout.rightMargin: -Tokens.space2
            checkable: true
            focusPolicy: Qt.NoFocus
            glyph: row.shown ? Icons.visibility : Icons.visibility_off
            text: qsTr("Show the line of %1").arg(row.name)
            // The row can be toggled.
            Accessible.ignored: true
            onToggled: row.panel.setShown(row.index, eye.checked)

            // Not a plain binding, which a click would break.
            Binding {
                eye.checked: row.shown
            }
        }

        IconButton {
            objectName: "compareRemove"
            Layout.preferredWidth: row.compact ? Tokens.compactButtonWidth : implicitWidth
            focusPolicy: Qt.NoFocus
            glyph: Icons.close
            text: qsTr("Remove %1 from compare").arg(row.name)
            onClicked: row.panel.remove(row.index)
        }
    }
}
