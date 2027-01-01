// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// "Compare all stations" of a run (AllStations): the time to compare and how
// many downloads that takes, the table of what came (StationsTable), and how far
// it is. Nothing is downloaded before Compare is pressed. Closing it ends what
// is under way; what came is there again when it opens.
DialogFrame {
    id: dialog

    required property AllStations stations

    function compareAll(run: layerKey) {
        dialog.stations.open(run);
        if (dialog.stations.active)
            dialog.open();
    }

    // Shows the station of `row` on the map and in Details, which the dialog
    // hides. The table is there again when it opens.
    function showStation(row: int) {
        dialog.stations.select(row);
        dialog.close();
    }

    // Save the table as a file.
    signal exportRequested

    objectName: "allStationsDialog"
    title: dialog.stations.title
    subtitle: dialog.stations.subtitle
    glyph: Icons.compare_arrows
    bodyPadding: 0
    width: (dialog.parent?.width ?? 0) - 2 * dialog.margins
    height: (dialog.parent?.height ?? 0) - 2 * dialog.margins

    onOpened: start.forceActiveFocus(Qt.PopupFocusReason)
    onClosed: dialog.stations.close()

    headerControls: Button {
        objectName: "exportStationsButton"
        glyph: Icons.download
        text: qsTr("Export CSV…")
        enabled: dialog.stations.canExport
        onClicked: dialog.exportRequested()
    }

    // The run is gone, or another session is open.
    readonly property Connections followed: Connections {
        target: dialog.stations

        function onActiveChanged() {
            if (!dialog.stations.active)
                dialog.close();
        }
    }
    // The job has ended.
    readonly property bool runs: dialog.stations.running
    onRunsChanged: {
        if (!dialog.runs)
            status.Accessible.announce(status.text);
        Qt.callLater(dialog.keepFocus);
    }

    // The fields go off while it compares, and the button when it can do
    // nothing. Whatever had the focus then gives it to what the user needs next:
    // no key would reach the dialog otherwise, Escape neither. Once all are
    // compared that is the table: another press of the same key would download
    // everything again.
    function keepFocus() {
        const item = dialog.contentItem.Window.activeFocusItem;
        const is_over = item === start && !dialog.runs && dialog.stations.compared && !dialog.stations.hasWork;
        if (!dialog.opened || !dialog.activeFocus || (!is_over && item?.enabled && item.activeFocusOnTab))
            return;
        if (start.enabled && !is_over)
            QuietFocus.give(start, start.focusReason);
        else
            table.takeFocus(start.focusReason);
    }

    component TimeField: CalendarField {
        implicitWidth: Tokens.timeFieldWidth
        Layout.preferredWidth: Tokens.timeFieldWidth
        enabled: !dialog.stations.running
        invalid: errorText !== ""
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: Tokens.space4
            Layout.leftMargin: Tokens.space6
            Layout.rightMargin: Tokens.space6
            spacing: Tokens.space3

            FormLabel {
                text: qsTr("Compare from")
            }
            TimeField {
                id: from

                objectName: "compareFrom"
                Accessible.name: qsTr("Compare from, %1").arg(dialog.stations.zone)
                errorText: dialog.stations.fromProblem
                helpText: hint.text
                onTextEdited: dialog.stations.fromText = from.text
                onCalendarRequested: from.toggleCalendar(dialog.stations.fromDay(), dialog.stations.today())
                onPicked: day => dialog.stations.setFromDay(day)
                onAccepted: start.pressForWork()

                // Not a plain binding, which typing would break.
                Binding {
                    from.text: dialog.stations.fromText
                }
            }
            FormLabel {
                text: qsTr("to")
            }
            TimeField {
                id: to

                objectName: "compareTo"
                Accessible.name: qsTr("Compare to, %1").arg(dialog.stations.zone)
                errorText: dialog.stations.toProblem
                onTextEdited: dialog.stations.toText = to.text
                onCalendarRequested: to.toggleCalendar(dialog.stations.toDay(), dialog.stations.today())
                onPicked: day => dialog.stations.setToDay(day)
                onAccepted: start.pressForWork()

                Binding {
                    to.text: dialog.stations.toText
                }
            }
            TextLabel {
                id: hint

                readonly property string problem: dialog.stations.fromProblem !== "" ? dialog.stations.fromProblem : dialog.stations.toProblem

                objectName: "compareHint"
                Layout.fillWidth: true
                // A problem takes two lines rather than lose its end.
                wrapMode: Text.Wrap
                maximumLineCount: 2
                elide: Text.ElideRight
                text: hint.problem !== "" ? hint.problem : qsTr("Leave out the run’s first days, while it settles.")
                color: hint.problem !== "" ? Tokens.danger : Tokens.textSecondary
                font.pixelSize: Tokens.captionSize
                // The fields say it.
                Accessible.ignored: true
            }

            TextLabel {
                objectName: "downloadsText"
                visible: text !== ""
                text: dialog.stations.downloadsText
                color: Tokens.textSecondary
                font.pixelSize: Tokens.captionSize
            }
            ProgressBar {
                objectName: "stationsProgress"
                Layout.preferredWidth: implicitWidth
                visible: dialog.stations.running
                label: qsTr("Comparing all stations")
                value: dialog.stations.progress
            }
            // One button, which keeps the focus as the work begins and ends.
            Button {
                id: start

                function press() {
                    if (!dialog.stations.running && dialog.stations.canStart)
                        dialog.stations.start();
                }

                // Enter in a field downloads nothing that is here.
                function pressForWork() {
                    if (dialog.stations.hasWork)
                        start.press();
                }

                objectName: "compareButton"
                variant: dialog.stations.running ? Button.Quiet : dialog.stations.compared ? Button.Secondary : Button.Primary
                glyph: dialog.stations.running ? "" : dialog.stations.compared ? Icons.refresh : Icons.compare_arrows
                text: dialog.stations.running ? qsTr("Cancel") : dialog.stations.startText
                Accessible.description: dialog.stations.running ? "" : dialog.stations.downloadsText
                enabled: dialog.stations.running || dialog.stations.canStart
                onEnabledChanged: Qt.callLater(dialog.keepFocus)
                onClicked: dialog.stations.running ? dialog.stations.cancel() : start.press()
            }
        }

        StationsTable {
            id: table

            objectName: "stationsTable"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: Tokens.space4
            Layout.rightMargin: Tokens.space2
            rows: dialog.stations.table
            comparing: dialog.stations.running
            onSelected: row => dialog.stations.select(row)
            onShowRequested: row => dialog.showStation(row)
            onWayOutRequested: row => dialog.stations.takeWayOut(row)

            TextLabel {
                objectName: "stationsEmpty"
                anchors.centerIn: parent
                width: Math.min(Math.ceil(implicitWidth), parent.width)
                visible: text !== ""
                text: dialog.stations.emptyText
                color: Tokens.textSecondary
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: Tokens.space4
            Layout.leftMargin: Tokens.space6
            Layout.rightMargin: Tokens.space6
            spacing: Tokens.space2

            Icon {
                objectName: "stationsDone"
                visible: dialog.stations.finished
                glyph: Icons.check_circle
                filled: true
                color: Tokens.positive
            }
            TextLabel {
                id: status

                objectName: "stationsStatus"
                text: dialog.stations.statusText
                color: Tokens.textSecondary
                font.pixelSize: Tokens.captionSize
            }
            // What is to say of the peak of the current row.
            TextLabel {
                id: note

                objectName: "stationNote"
                Layout.fillWidth: true
                text: table.currentNote
                color: Tokens.textSecondary
                font.pixelSize: Tokens.captionSize
                horizontalAlignment: Text.AlignRight
                wrapMode: Text.Wrap
                maximumLineCount: 2
                elide: Text.ElideRight
            }
            Button {
                objectName: "showStationButton"
                text: qsTr("Show station")
                enabled: table.currentRow >= 0
                onClicked: dialog.showStation(table.currentRow)
            }
        }
    }
}
