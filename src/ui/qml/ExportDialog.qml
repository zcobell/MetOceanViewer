// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import MetOceanViewer.Design

// The export dialog (docs/chart-design.md §7.4): the data of the Details chart
// or of the comparison as a file, or that chart as an image. It asks for which of
// the two while there are both, for the format, which series and which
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
// Under the formats it names the compared stations that the file would not have,
// and why (Export::leftOut).
//
// An image is of the chart as shown: series and range are then fixed at that,
// and disabled.
DialogFrame {
    id: dialog

    required property Export exporter
    required property Details details
    // The comparison's chart, null while no station is compared, and what the
    // dialog calls the comparison.
    property Chart comparison: null
    property string comparisonName: ""
    // Compare is what the user looks at: its scope is the first choice then.
    property bool comparing: false

    // The scope chosen, and the one there is: with one alone nothing is asked.
    property int wantedScope: Export.Station
    readonly property bool scopeAsked: dialog.comparison !== null && dialog.details.hasChart
    readonly property int scope: dialog.scopeAsked ? dialog.wantedScope : dialog.comparison !== null ? Export.Comparison : Export.Station
    readonly property Chart scopeChart: dialog.scope === Export.Comparison ? dialog.comparison : dialog.details.chart

    // The user's format, a row of `formats`, which `chosenRow` gives back when
    // it fits again.
    property int wantedRow: 0
    property int series: Export.Shown
    property int range: Export.Fetched

    // Counted up when the chart changed, for `refusals` and `leftOut` to ask again.
    property int chartRevision: 0
    // Per format why it cannot hold what is chosen; "" when it can.
    readonly property list<string> refusals: dialog.askRefusals(dialog.chartRevision)
    // The compared stations that a file of the chosen format would not have.
    readonly property list<string> leftOut: dialog.askLeftOut(dialog.chartRevision)
    // The row of the format chosen: the user's, or while that one is refused the first of
    // data that is not. So the list does not rest on a disabled row, which the
    // keyboard could not leave. An image never stands in: it would take away
    // the choice of series and range that the refusal comes from.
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
            caption: qsTr("The shown series in the visible window, for a screen or a slide")
            nameFilter: qsTr("PNG image (%1)").arg("*.png")
            isImage: true
        },
        FileFormat {
            format: Export.Pdf
            name: qsTr("PDF")
            glyph: Icons.picture_as_pdf
            caption: qsTr("The shown series in the visible window, on a page to print, in light colors")
            nameFilter: qsTr("PDF (%1)").arg("*.pdf")
            isImage: true
        }
    ]

    // `revision` is only what makes the binding ask again.
    function askRefusals(revision: int): list<string> {
        return dialog.formats.map(f => dialog.exporter.refusal(dialog.scope, f.format, dialog.series, dialog.range));
    }

    function askLeftOut(revision: int): list<string> {
        return dialog.exporter.leftOut(dialog.scope, dialog.formats[dialog.chosenRow].format, dialog.series, dialog.range);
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
    subtitle: dialog.scope === Export.Comparison ? dialog.comparisonName : dialog.details.stationName
    glyph: Icons.ios_share
    // The choices scroll from edge to edge.
    bodyPadding: 0

    onAboutToShow: {
        dialog.wantedScope = dialog.comparing ? Export.Comparison : Export.Station;
        dialog.chartRevision += 1;
    }

    Connections {
        target: dialog.exporter
        enabled: dialog.visible

        function onComparisonChanged() {
            dialog.chartRevision += 1;
        }
    }

    Connections {
        target: dialog.scopeChart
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
        enabled: !dialog.exporter.busy && dialog.refusals[dialog.chosenRow] === ""
        onClicked: dialog.exportNow()
    }

    ColumnLayout {
        id: body

        objectName: "exportBody"
        width: parent ? parent.width : implicitWidth
        height: parent ? parent.height : implicitHeight
        spacing: 0

        // The choices, which scroll where the window is too low for them. The
        // export under way stays in view below.
        Flickable {
            id: scroller

            // Scrolls `item`, inside the content, into view.
            function reveal(item: Item) {
                const top = item.mapToItem(scroller.contentItem, 0, 0).y - Tokens.space1;
                const bottom = top + item.height + 2 * Tokens.space1;
                if (top < scroller.contentY)
                    scroller.contentY = top;
                else if (bottom > scroller.contentY + scroller.height)
                    scroller.contentY = bottom - scroller.height;
            }

            objectName: "exportChoices"
            Layout.fillWidth: true
            Layout.fillHeight: true
            implicitWidth: choices.implicitWidth + 2 * Tokens.space6
            implicitHeight: scroller.contentHeight
            contentWidth: width
            contentHeight: choices.implicitHeight + Tokens.space6 + (dialog.exporter.busy ? Tokens.space3 : Tokens.space6)
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            interactive: scroller.contentHeight > scroller.height
            T.ScrollIndicator.vertical: ScrollMark {}

            Connections {
                target: body.Window.window

                function onActiveFocusItemChanged() {
                    const focused = body.Window.activeFocusItem;
                    if (focused && ItemTree.encloses(choices, focused))
                        scroller.reveal(focused);
                }
            }

            ColumnLayout {
                id: choices

                x: Tokens.space6
                y: Tokens.space6
                width: scroller.width - 2 * Tokens.space6
                spacing: Tokens.space4

                RowLayout {
                    Layout.fillWidth: true
                    visible: dialog.scopeAsked
                    spacing: Tokens.space2

                    TextLabel {
                        text: qsTr("Export")
                        Accessible.ignored: true
                    }

                    SegmentedControl {
                        objectName: "scopeControl"
                        Accessible.name: qsTr("What to export")
                        // In Export.Scope's order.
                        model: [qsTr("Selected station"), qsTr("Comparison")]
                        currentIndex: dialog.scope
                        onActivated: index => dialog.wantedScope = index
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
                    visible: dialog.leftOut.length > 0
                    spacing: Tokens.space1

                    Repeater {
                        model: dialog.leftOut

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
                        model: [qsTr("Shown"), qsTr("All")]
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
            visible: dialog.exporter.busy
            spacing: Tokens.space3

            ColumnLayout {
                Layout.fillWidth: true
                spacing: Tokens.space1

                TextLabel {
                    id: savingText

                    Layout.fillWidth: true
                    // The toast's words (mov/app/export_words.hpp).
                    text: dialog.exporter.saving ? qsTr("Exporting…") : qsTr("Cancelling…")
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
                enabled: dialog.exporter.saving
                onClicked: dialog.exporter.cancel()
            }

            // Cancel goes with the focus on it.
            FocusReturn {
                area: saving
                fallback: formatList
            }
        }
    }
}
