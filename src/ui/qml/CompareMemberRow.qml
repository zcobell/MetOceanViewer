// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import MetOceanViewer.Design

// One compared station (CompareMembers.qml; docs/chart-design.md §7.3): its
// letter, its name, where its line comes from, the highest value and when.
// Without a line it has the reason instead, and a button for what can be done:
// Cancel while it loads, Retry when that can help, Load for data that were held back, and "Show its days" when its
// values are of other days, which sets the range to those. At the end are the
// eye, which shows or hides its line (filled while it shows, struck while it is
// hidden), and the cross, which takes the station out. `compact`, for two
// columns, has the value, or the reason, under the name, and an icon for the
// button.
//
// There is one button for the three, so it keeps the focus as a Retry becomes a
// Cancel. When the button goes while it has the focus, the row takes the focus
// (buttonGone).
//
// A click highlights the station; a double click opens its Details, and leaves
// the highlight as it was. The list is one Tab stop: the eye takes no focus, and
// screen readers get the row, named with all that it says.
Item {
    id: row

    // ComparePanel's roles.
    required property int index
    required property chartColor seriesColor
    required property string name
    required property bool shown
    required property int kind
    required property int severity
    required property string detail
    required property string peak
    required property string peakTime
    required property string against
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
    readonly property string actionText: row.action === ComparePanel.Retry ? qsTr("Retry") : row.action === ComparePanel.Load ? qsTr("Load") : row.action === ComparePanel.ShowRange ? qsTr("Show its days") : qsTr("Cancel")
    // What it does, for who does not see the row beside it.
    readonly property string actionName: row.action === ComparePanel.ShowRange ? qsTr("Show the days of %1: changes the range of all stations").arg(row.name) : qsTr("%1, %2").arg(row.actionText).arg(row.name)

    // What the tooltip says: a narrow row cuts its reason short.
    readonly property string hint: row.compact && row.stateText !== "" ? row.stateText : qsTr("Click to highlight, double-click for Details")

    // The row was clicked: the list makes it the current one.
    signal activated

    // Takes the station out, as the cross does.
    function remove() {
        motion.remove();
    }
    // Its button went away with the focus: the list gives it to the row.
    // `byKeyboard`: the button's ring showed.
    signal buttonGone(bool byKeyboard)

    // `button` was shown or hidden, itself or with all of the row.
    function followFocus(button: T.AbstractButton) {
        if (!button.visible && button.activeFocus && row.visible)
            row.buttonGone(button.visualFocus);
    }

    function act() {
        switch (row.action) {
        case ComparePanel.Retry:
        case ComparePanel.Load:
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
        border.color: Tokens.seriesColor(row.seriesColor)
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
        onDoubleClicked: {
            // Its first click was a click.
            row.panel.takeBackHighlight();
            row.panel.openDetails(row.index);
        }

        ToolTip {
            text: row.hint
            visible: pointer.containsMouse && !pointer.pressed
        }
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
            letter: row.seriesColor.letter
            ink: Tokens.seriesColor(row.seriesColor)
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

                SeverityIcon {
                    objectName: "compareSeverity"
                    visible: row.problem
                    severity: row.severity
                    size: Tokens.captionSize + 2
                }

                TextLabel {
                    objectName: "compareDetail"
                    Layout.fillWidth: true
                    visible: !peakHere.visible
                    text: row.compact && row.stateText !== "" ? row.stateText : row.detail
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

            // The peak against that of the highlighted station.
            NumberLabel {
                objectName: "compareAgainst"
                Layout.fillWidth: true
                visible: row.against !== ""
                text: row.against
                color: Tokens.textSecondary
                font.pixelSize: Tokens.captionSize
                wrapMode: row.compact ? Text.NoWrap : Text.WordWrap
                Accessible.ignored: true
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
                text: row.peakTime
                color: Tokens.textSecondary
                font.pixelSize: Tokens.captionSize
                Accessible.ignored: true
            }
        }

        // Retry, Cancel and "Show its days" are the only parts that the Tab key
        // stops at beside the list, and only in the current row. Shift Tab leads
        // back to the row: the list, the tab stop before, would give the focus
        // to what had it last, this button.
        Button {
            id: button

            objectName: "compareAction"
            visible: !row.compact && row.actionOffered
            variant: Button.Quiet
            text: row.actionText
            focusPolicy: row.current ? Qt.StrongFocus : Qt.NoFocus
            Accessible.name: row.actionName
            onVisibleChanged: row.followFocus(button)
            onClicked: row.act()
            Keys.onBacktabPressed: row.forceActiveFocus(Qt.BacktabFocusReason)
        }

        IconButton {
            id: smallButton

            objectName: "compareSmallAction"
            visible: row.compact && row.actionOffered
            Layout.preferredWidth: Tokens.compactButtonWidth
            glyph: row.action === ComparePanel.Retry ? Icons.refresh : row.action === ComparePanel.Load ? Icons.download : row.action === ComparePanel.ShowRange ? Icons.calendar_today : Icons.stop_circle
            text: row.actionName
            focusPolicy: row.current ? Qt.StrongFocus : Qt.NoFocus
            onVisibleChanged: row.followFocus(smallButton)
            onClicked: row.act()
            Keys.onBacktabPressed: row.forceActiveFocus(Qt.BacktabFocusReason)
        }

        IconButton {
            id: eye

            objectName: "compareEye"
            Layout.preferredWidth: row.compact ? Tokens.compactButtonWidth : implicitWidth
            Layout.rightMargin: -Tokens.space2
            checkable: true
            fillsWhenChecked: true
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
            onClicked: row.remove()
        }
    }

    RowMotion {
        id: motion

        item: row
        onRemoved: row.panel.remove(row.index)
    }
}
