// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The export dialog (docs/chart-design.md §7.4): the data of the Details chart
// or of the comparison as a file, or that chart as an image. It asks for which
// of the two when there are both, for the format, which series and which time
// range, then for a place to save it: at the press Export gives the chart as it
// is to the FileSaver (Export::propose), the dialog closes, and the Shell has
// Main.qml open the save dialog (saveRequested). A toast tells how it ended.
//
// It opens on what the card shows, and stays there until the user chooses the
// other: a station whose data land, or fail to, changes only what can be done.
//
// A format that cannot hold what is chosen is disabled and says why
// (Export::refusal). That is asked again when a choice changes, and when
// Export says that its source did: a fetch can land while the dialog is open.
//
// One file is written at a time. Opened meanwhile, the dialog shows that, with
// Cancel; the next export can be chosen but not started. Closing the dialog
// cancels nothing. It shows a file under way whatever that is of: a layer's
// marks or their plot too, which are not among its choices.
//
// Under the formats it names the compared stations that the file would not have,
// and why (Export::leftOut), and those with predictions for observations
// (Export::standIns); and the series that it would not have, being computed
// (Export::computed). A screen reader hears it when it changes, and at Export.
//
// An image is of the chart as shown: series and range are then fixed at that,
// and disabled.
DialogFrame {
    id: dialog

    required property Export exporter
    required property FileSaver saver
    required property Details details
    // The comparison's chart, null while no station is compared, and what the
    // dialog calls the comparison.
    property Chart compareChart: null
    property string compareName: ""
    // Compare is what the user looks at: its scope is the first choice then.
    property bool comparing: false

    // What can be exported, in the control's order.
    readonly property list<ExportScope> scopes: [
        ExportScope {
            scope: Export.Station
            label: qsTr("Selected station")
            name: dialog.details.stationName
            // Also while it loads or has failed: its refusals say so.
            chart: dialog.details.stationId === "" ? null : dialog.details.chart
            series: [qsTr("Shown"), qsTr("All")]
        },
        ExportScope {
            scope: Export.Compare
            label: qsTr("Comparison")
            name: dialog.compareName
            chart: dialog.compareChart
            // All of a comparison are its hidden stations too, and what the
            // measure does not show.
            series: [qsTr("As shown"), qsTr("Everything fetched")]
        }
    ]
    // The row of the one chosen. Only opening the dialog and the user set it.
    property int scopeRow: 0
    readonly property ExportScope chosenScope: dialog.scopes[dialog.scopeRow]
    readonly property int scope: dialog.chosenScope.scope

    // The user's format, a row of `formats`, which `chosenRow` gives back when
    // it fits again.
    property int wantedRow: 0
    property int series: Export.Shown
    property int range: Export.Whole

    // Counted up when the source changed, for the lines below to ask again.
    property int sourceRevision: 0
    // Per format why it cannot hold what is chosen; "" when it can.
    readonly property list<string> refusals: dialog.askRefusals(dialog.sourceRevision)
    // The compared stations that a file of the chosen format would not have, and
    // those that it has with predictions for observations.
    readonly property list<string> leftOut: dialog.askLeftOut(dialog.sourceRevision)
    readonly property string standIns: dialog.askStandIns(dialog.sourceRevision)
    // The computed series that it would not have.
    readonly property list<string> computed: dialog.askComputed(dialog.sourceRevision)
    // The series that it would have otherwise than their source gave them.
    readonly property list<string> altered: dialog.askAltered(dialog.sourceRevision)
    // All in short, for a screen reader; "" when the file is what is asked for.
    readonly property string remarks: [dialog.counted(dialog.leftOut.length, qsTr("1 station is not in this file"), qsTr("%1 stations are not in this file")), dialog.standIns, dialog.counted(dialog.computed.length, qsTr("1 computed series is not in this file"), qsTr("%1 computed series are not in this file")), dialog.counted(dialog.altered.length, qsTr("1 series has your changes"), qsTr("%1 series have your changes"))].filter(said => said !== "").join(". ")
    // The row of the format chosen: the user's, or while that one is refused
    // the first of data that is not. So the list does not rest on a disabled
    // row, which the keyboard could not leave. An image never stands in: it
    // would take away the choice of series and range that the refusal comes
    // from.
    readonly property int chosenRow: {
        if (dialog.refusals[dialog.wantedRow] === "")
            return dialog.wantedRow;
        const possible = dialog.refusals.findIndex((why, i) => why === "" && !dialog.formats[i].isImage);
        return possible < 0 ? dialog.wantedRow : possible;
    }

    // Series and range do not apply to an image: it is of the shown series in the
    // visible window. Not while it is refused: another series or range can be the
    // way to a file then.
    readonly property bool choicesFixed: dialog.formats[dialog.chosenRow].isImage && dialog.refusals[dialog.chosenRow] === ""

    // Where the focus goes when what had it is gone.
    readonly property Item firstField: formatList

    // Save the proposal: open the save dialog on `file`, with `nameFilter`.
    signal saveRequested(file: url, nameFilter: string)

    component ExportScope: QtObject {
        required property int scope
        required property string label
        // What is exported, for the dialog's subtitle.
        required property string name
        // null when there is nothing of it to choose.
        required property Chart chart
        // The labels of Export.Series, in its order.
        required property list<string> series
    }

    component FileFormat: QtObject {
        required property int format
        required property string name
        required property string glyph
        // What the file holds and is for.
        required property string caption
        // The save dialog's: the same suffix as the proposed file's.
        required property string nameFilter
        property bool isImage: false
    }

    readonly property list<FileFormat> formats: [
        FileFormat {
            format: Export.Csv
            name: qsTr("CSV")
            glyph: Icons.table
            caption: qsTr("A table with one row per sample, times in UTC")
            nameFilter: qsTr("CSV (%1)").arg("*.csv")
        },
        FileFormat {
            format: Export.Imeds
            name: qsTr("IMEDS")
            glyph: Icons.description
            caption: qsTr("One series per station, for model skill tools")
            nameFilter: qsTr("IMEDS (%1)").arg("*.imeds")
        },
        FileFormat {
            format: Export.StationNetcdf
            name: qsTr("Station netCDF")
            glyph: Icons.dataset
            caption: qsTr("CF time series with units and datum; opens here again")
            nameFilter: qsTr("Station netCDF (%1)").arg("*.nc")
        },
        FileFormat {
            format: Export.Png
            name: qsTr("PNG image")
            glyph: Icons.image
            caption: qsTr("What the chart shows now, %1, for a screen or a slide").arg(dialog.layoutName)
            nameFilter: qsTr("PNG image (%1)").arg("*.png")
            isImage: true
        },
        FileFormat {
            format: Export.Pdf
            name: qsTr("PDF")
            glyph: Icons.picture_as_pdf
            caption: qsTr("What the chart shows now, %1, on a page to print, in light colors").arg(dialog.layoutName)
            nameFilter: qsTr("PDF (%1)").arg("*.pdf")
            isImage: true
        }
    ]

    readonly property string layoutName: dialog.chosenScope.chart?.imageStacked ? qsTr("stacked") : qsTr("overlaid")

    // `revision` is only what makes the binding ask again.
    function askRefusals(revision: int): list<string> {
        return dialog.formats.map(f => dialog.exporter.refusal(dialog.scope, f.format, dialog.series, dialog.range));
    }

    function askLeftOut(revision: int): list<string> {
        return dialog.exporter.leftOut(dialog.scope, dialog.formats[dialog.chosenRow].format, dialog.series, dialog.range);
    }

    function askStandIns(revision: int): string {
        return dialog.exporter.standIns(dialog.scope, dialog.formats[dialog.chosenRow].format, dialog.series, dialog.range);
    }

    function askComputed(revision: int): list<string> {
        return dialog.exporter.computed(dialog.scope, dialog.formats[dialog.chosenRow].format, dialog.series, dialog.range);
    }

    function askAltered(revision: int): list<string> {
        return dialog.exporter.altered(dialog.scope, dialog.formats[dialog.chosenRow].format, dialog.series, dialog.range);
    }

    // `one`, or `several` with their number in it; "" for none.
    function counted(count: int, one: string, several: string): string {
        return count === 0 ? "" : count === 1 ? one : several.arg(count);
    }

    function exportNow() {
        const chosen = dialog.formats[dialog.chosenRow];
        const file = dialog.exporter.propose(dialog.scope, chosen.format, dialog.series, dialog.range);
        // The button is enabled only for what is not refused, so this is a
        // fault of the dialog's.
        if (file.toString() === "") {
            console.warn(`Export: ${chosen.name} was refused after it was offered`);
            return;
        }
        dialog.close();
        dialog.saveRequested(file, chosen.nameFilter);
    }

    objectName: "exportDialog"
    title: qsTr("Export")
    subtitle: dialog.chosenScope.name
    glyph: Icons.ios_share
    // The choices scroll from edge to edge.
    bodyPadding: 0

    onAboutToShow: {
        const shown = dialog.comparing ? Export.Compare : Export.Station;
        const row = dialog.scopes.findIndex(s => s.scope === shown && s.chart !== null);
        // The other one's, when the card has none.
        dialog.scopeRow = row >= 0 ? row : Math.max(0, dialog.scopes.findIndex(s => s.chart !== null));
        dialog.sourceRevision += 1;
    }
    onRemarksChanged: {
        if (dialog.opened)
            formatList.Accessible.announce(dialog.remarks !== "" ? dialog.remarks : dialog.scope === Export.Compare ? qsTr("Every station is in this file") : qsTr("Every series is in this file"), Accessible.AnnouncementPoliteness.Polite);
    }

    Connections {
        target: dialog.exporter
        // A closed dialog asks when it opens, not at every step of a pan.
        enabled: dialog.visible

        function onSourceChanged(scope: int) {
            if (scope === dialog.scope)
                dialog.sourceRevision += 1;
        }
    }

    buttons: Button {
        objectName: "exportButton"
        variant: Button.Primary
        text: qsTr("Export…")
        Accessible.description: dialog.remarks
        enabled: !dialog.saver.busy && !dialog.saver.pending && dialog.refusals[dialog.chosenRow] === ""
        onClicked: dialog.exportNow()
    }

    ColumnLayout {
        objectName: "exportBody"
        width: parent ? parent.width : implicitWidth
        height: parent ? parent.height : implicitHeight
        spacing: 0

        // The choices, which scroll where the window is too low for them. The
        // export under way stays in view below.
        FocusScroller {
            objectName: "exportChoices"
            Layout.fillWidth: true
            Layout.fillHeight: true
            room: Tokens.space6
            roomBelow: dialog.saver.busy ? Tokens.space3 : Tokens.space6

            ColumnLayout {
                Layout.fillWidth: true
                spacing: Tokens.space4

                RowLayout {
                    Layout.fillWidth: true
                    // There is another to choose.
                    visible: dialog.scopes.some((s, row) => s.chart !== null && row !== dialog.scopeRow)
                    spacing: Tokens.space2

                    TextLabel {
                        text: qsTr("What")
                        Accessible.ignored: true
                    }

                    SegmentedControl {
                        objectName: "scopeControl"
                        Accessible.name: qsTr("What to export")
                        model: dialog.scopes.map(s => s.label)
                        currentIndex: dialog.scopeRow
                        onActivated: index => dialog.scopeRow = index
                    }
                }

                ChoiceList {
                    id: formatList

                    objectName: "formatList"
                    Layout.fillWidth: true
                    Layout.preferredWidth: 440
                    Accessible.name: qsTr("Format")
                    currentIndex: dialog.chosenRow
                    onActivated: index => dialog.wantedRow = index

                    Repeater {
                        model: dialog.formats

                        ChoiceRow {
                            required property int index
                            required property FileFormat modelData

                            readonly property string refusal: dialog.refusals[index]

                            glyph: modelData.glyph
                            text: modelData.name
                            caption: refusal === "" ? modelData.caption : refusal
                            enabled: refusal === ""
                        }
                    }
                }

                // Above the choices below it: what the user may have to go back
                // for, before the button.
                ColumnLayout {
                    objectName: "leftOutList"
                    Layout.fillWidth: true
                    // The formats set the dialog's width, not these.
                    Layout.preferredWidth: 0
                    visible: dialog.leftOut.length + dialog.computed.length > 0
                    spacing: Tokens.space1
                    Accessible.role: Accessible.Grouping
                    Accessible.name: qsTr("Not in this file")

                    TextLabel {
                        Layout.fillWidth: true
                        text: qsTr("Not in this file:")
                        font.pixelSize: Tokens.labelSize
                        // The group's name.
                        Accessible.ignored: true
                    }

                    Repeater {
                        model: [...dialog.leftOut, ...dialog.computed]

                        TextLabel {
                            required property string modelData

                            Layout.fillWidth: true
                            text: modelData
                            color: Tokens.textSecondary
                            font.pixelSize: Tokens.labelSize
                            wrapMode: Text.Wrap
                        }
                    }
                }

                ColumnLayout {
                    objectName: "alteredList"
                    Layout.fillWidth: true
                    Layout.preferredWidth: 0
                    visible: dialog.altered.length > 0
                    spacing: Tokens.space1
                    Accessible.role: Accessible.Grouping
                    Accessible.name: qsTr("In this file with your changes")

                    TextLabel {
                        Layout.fillWidth: true
                        text: qsTr("In this file with your changes:")
                        font.pixelSize: Tokens.labelSize
                        // The group's name.
                        Accessible.ignored: true
                    }

                    Repeater {
                        model: dialog.altered

                        TextLabel {
                            required property string modelData

                            Layout.fillWidth: true
                            text: modelData
                            color: Tokens.textSecondary
                            font.pixelSize: Tokens.labelSize
                            wrapMode: Text.Wrap
                        }
                    }
                }

                TextLabel {
                    objectName: "standInsLabel"
                    Layout.fillWidth: true
                    Layout.preferredWidth: 0
                    visible: dialog.standIns !== ""
                    text: dialog.standIns
                    color: Tokens.textSecondary
                    font.pixelSize: Tokens.labelSize
                    wrapMode: Text.Wrap
                }

                // Both on one line: five formats leave little of a low window.
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Tokens.space2

                    TextLabel {
                        text: qsTr("Series")
                        // The control beside it carries the name.
                        Accessible.ignored: true
                    }

                    SegmentedControl {
                        objectName: "seriesControl"
                        Accessible.name: qsTr("Series")
                        // In Export.Series' order.
                        model: dialog.chosenScope.series
                        enabled: !dialog.choicesFixed
                        currentIndex: dialog.choicesFixed ? Export.Shown : dialog.series
                        onActivated: index => dialog.series = index
                    }

                    Item {
                        Layout.fillWidth: true
                        implicitWidth: Tokens.space2
                    }

                    TextLabel {
                        text: qsTr("Time range")
                        Accessible.ignored: true
                    }

                    SegmentedControl {
                        objectName: "rangeControl"
                        Accessible.name: qsTr("Time range")
                        // In Export.Range's order.
                        model: [qsTr("Whole chart"), qsTr("Visible window")]
                        enabled: !dialog.choicesFixed
                        currentIndex: dialog.choicesFixed ? Export.Window : dialog.range
                        onActivated: index => dialog.range = index
                    }
                }
            }
        }

        RowLayout {
            id: saving

            objectName: "savingRow"
            Layout.fillWidth: true
            Layout.margins: Tokens.space6
            Layout.topMargin: 0
            visible: dialog.saver.busy
            spacing: Tokens.space3

            ColumnLayout {
                Layout.fillWidth: true
                spacing: Tokens.space1

                TextLabel {
                    id: savingText

                    Layout.fillWidth: true
                    // The toast's words (mov/app/export_words.hpp).
                    text: dialog.saver.saving ? qsTr("Exporting…") : qsTr("Cancelling…")
                    color: Tokens.textSecondary
                    font.pixelSize: Tokens.labelSize
                    // The bar carries it.
                    Accessible.ignored: true
                }

                // Indeterminate: the writers report no progress.
                ProgressBar {
                    Layout.fillWidth: true
                    indeterminate: true
                    label: savingText.text
                }
            }

            Button {
                objectName: "cancelExportButton"
                variant: Button.Quiet
                text: qsTr("Cancel export")
                enabled: dialog.saver.saving
                onClicked: dialog.saver.cancel()
            }

            // Cancel goes with the focus on it.
            FocusReturn {
                area: saving
                fallback: formatList
            }
        }
    }
}
