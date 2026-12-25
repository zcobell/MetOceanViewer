// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The export dialog (docs/chart-design.md §7.4): the Details chart's data as a
// file, or the chart as an image. It asks for the format, which series and which
// time range, then for a place to save it: Export takes the chart as it is at the press
// (Export::propose) and closes the dialog, and the Shell has Main.qml open the
// save dialog (saveRequested). A toast tells how it ended.
//
// A format that cannot hold what is chosen is disabled and says why
// (Export::refusal). That is asked again when a choice changes, and when the
// chart does: a fetch can land while the dialog is open.
//
// One file is written at a time. Opened meanwhile, the dialog shows that, with
// Cancel; the next export can be chosen but not started. Closing the dialog
// cancels nothing.
//
// An image is of the chart as shown: series and range are then fixed at that,
// and disabled. The compare set (C29) is one more choice above the formats.
DialogFrame {
    id: dialog

    required property Export exporter
    required property Details details

    // The user's format, which `format` gives back when it fits again.
    property int wantedFormat: 0
    property int series: Export.Shown
    property int range: Export.Fetched

    // Counted up when the chart changed, for `refusals` to ask again.
    property int chartRevision: 0
    // Per format why it cannot hold what is chosen; "" when it can.
    readonly property list<string> refusals: dialog.askRefusals(dialog.chartRevision)
    // The format chosen: the user's, or while that one is refused the first of
    // data that is not. So the list does not rest on a disabled row, which the
    // keyboard could not leave. An image never stands in: it would take away
    // the choice of series and range that the refusal comes from.
    readonly property int format: {
        if (dialog.refusals[dialog.wantedFormat] === "")
            return dialog.wantedFormat;
        const possible = dialog.refusals.findIndex((why, i) => why === "" && !dialog.formats[i].isImage);
        return possible < 0 ? dialog.wantedFormat : possible;
    }

    // The chart as an image: its series and range are those shown. Not while it
    // is refused: another series or range can be the way to a file then.
    readonly property bool imageChosen: dialog.formats[dialog.format].isImage && dialog.refusals[dialog.format] === ""

    // Save the proposal: open the save dialog on `file`, with `nameFilter`.
    signal saveRequested(file: url, nameFilter: string)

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
            caption: qsTr("The chart as shown, for a screen or a slide")
            nameFilter: qsTr("PNG image (%1)").arg("*.png")
            isImage: true
        },
        FileFormat {
            format: Export.Pdf
            name: qsTr("PDF")
            glyph: Icons.picture_as_pdf
            caption: qsTr("The chart as shown, on a page to print")
            nameFilter: qsTr("PDF (%1)").arg("*.pdf")
            isImage: true
        }
    ]

    // `revision` is only what makes the binding ask again.
    function askRefusals(revision: int): list<string> {
        return dialog.formats.map(f => dialog.exporter.refusal(f.format, dialog.series, dialog.range));
    }

    function exportNow() {
        const chosen = dialog.formats[dialog.format];
        const file = dialog.exporter.propose(chosen.format, dialog.series, dialog.range);
        // Refused after all: say why.
        if (file.toString() === "") {
            dialog.chartRevision += 1;
            return;
        }
        dialog.close();
        dialog.saveRequested(file, chosen.nameFilter);
    }

    objectName: "exportDialog"
    title: qsTr("Export data")
    subtitle: dialog.details.stationName
    glyph: Icons.ios_share

    onAboutToShow: dialog.chartRevision += 1

    Connections {
        target: dialog.details.chart
        // A closed dialog asks when it opens, not at every step of a pan.
        enabled: dialog.visible

        function onContentChanged() {
            dialog.chartRevision += 1;
        }
        function onVisibilityChanged() {
            dialog.chartRevision += 1;
        }
        function onViewportChanged() {
            dialog.chartRevision += 1;
        }
    }

    buttons: Button {
        objectName: "exportButton"
        variant: Button.Primary
        text: qsTr("Export…")
        enabled: !dialog.exporter.busy && dialog.refusals[dialog.format] === ""
        onClicked: dialog.exportNow()
    }

    ColumnLayout {
        id: choices

        objectName: "exportBody"
        spacing: Tokens.space4

        ChoiceList {
            id: formatList

            objectName: "formatList"
            Layout.fillWidth: true
            Layout.preferredWidth: 440
            Accessible.name: qsTr("Format")
            currentIndex: dialog.format
            onActivated: index => dialog.wantedFormat = index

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

        RowLayout {
            Layout.fillWidth: true

            TextLabel {
                Layout.fillWidth: true
                text: qsTr("Series")
                // The control beside it carries the name.
                Accessible.ignored: true
            }

            SegmentedControl {
                objectName: "seriesControl"
                Accessible.name: qsTr("Series")
                // In Export.Series' order.
                model: [qsTr("Shown"), qsTr("All")]
                enabled: !dialog.imageChosen
                currentIndex: dialog.imageChosen ? Export.Shown : dialog.series
                onActivated: index => dialog.series = index
            }
        }

        RowLayout {
            Layout.fillWidth: true

            TextLabel {
                Layout.fillWidth: true
                text: qsTr("Time range")
                Accessible.ignored: true
            }

            SegmentedControl {
                objectName: "rangeControl"
                Accessible.name: qsTr("Time range")
                // In Export.Range's order.
                model: [qsTr("Full record"), qsTr("Visible window")]
                enabled: !dialog.imageChosen
                currentIndex: dialog.imageChosen ? Export.Window : dialog.range
                onActivated: index => dialog.range = index
            }
        }

        RowLayout {
            id: saving

            // Cancel was pressed, and the export has not ended yet.
            property bool stopping: false

            objectName: "savingRow"
            Layout.fillWidth: true
            visible: dialog.exporter.busy
            spacing: Tokens.space3

            ColumnLayout {
                Layout.fillWidth: true
                spacing: Tokens.space1

                TextLabel {
                    id: savingText

                    Layout.fillWidth: true
                    text: saving.stopping ? qsTr("Cancelling the export…") : qsTr("Saving an export")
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
                enabled: !saving.stopping
                onClicked: {
                    saving.stopping = true;
                    dialog.exporter.cancel();
                }
            }

            Connections {
                target: dialog.exporter

                function onBusyChanged() {
                    saving.stopping = false;
                }
            }

            // Cancel goes with the focus on it.
            FocusReturn {
                area: saving
                fallback: formatList
            }
        }
    }
}
