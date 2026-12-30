// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The Details bar (docs/gui-design.md §4.7; decisions 118 and 119), pinned
// under the station's header: what is fetched and shown, in view before,
// during and after the fetch, and kept when the fetch fails.
// - Parameter: the station's products, series or columns, grouped and
//   filterable, each with its code, unit and sublocation (D37). A USGS
//   site's waits for its series list; a project station's file shows
//   every series, so it has none and names the one that is read first.
// - Datum: CO-OPS only; off, with the reason, while the product takes
//   none.
// - Range: the window of data fetched (RangePopover); off for a project
//   station.
// A field with nothing to offer stays in its place, drawn off, and says
// why in its tooltip and to screen readers. Under them, why the range's
// first days have no data here, when the provider keeps no such days (a
// range carried over from another station), and what was chosen that a new
// station list no longer offers. Another station closes what is
// open: it was for the last one.
ColumnLayout {
    id: bar

    required property Query query
    required property DisplaySetting display
    // What is shown, for a station that offers no parameters to choose from.
    property string shownName: ""

    spacing: Tokens.space1

    Connections {
        target: bar.query

        function onStationChanged() {
            parameter.dismiss();
            datum.dismiss();
            range.dismiss();
        }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: Tokens.space2

        MenuField {
            id: parameter

            objectName: "parameterField"
            // It takes what Datum and Range leave.
            Layout.fillWidth: true
            Layout.minimumWidth: 120
            Layout.preferredWidth: implicitWidth
            label: qsTr("Parameter")
            // The glyph stands for the label, the room for a longer name.
            glyph: Icons.show_chart
            model: bar.query.productMenu
            busy: bar.query.seriesPending
            unavailableReason: bar.query.productMenu.total === 0 ? bar.query.parameterNote : ""
            // An NDBC station shows the first column it reports until one is
            // chosen.
            text: parameter.busy ? qsTr("Loading…") : bar.query.productMenu.total === 0 ? bar.shownName || qsTr("None") : bar.query.productMenu.chosenLabel || qsTr("Automatic")
            detail: bar.query.productMenu.chosenDetail
            filterable: bar.query.productMenu.total > 8
            filterPlaceholder: qsTr("Filter %n parameters", "", bar.query.productMenu.total)
            popupMinimumWidth: bar.width
            onActivated: row => bar.query.chooseProduct(row)
        }

        MenuField {
            id: datum

            objectName: "datumField"
            visible: bar.query.datumMenu.total > 0
            Layout.minimumWidth: implicitWidth
            Layout.maximumWidth: implicitWidth
            label: qsTr("Datum")
            model: bar.query.datumMenu
            text: bar.query.datumMenu.chosenLabel
            detail: bar.query.datumMenu.chosenDetail
            unavailableReason: bar.query.datumApplies ? "" : bar.query.datumNote
            filterable: false
            popupMinimumWidth: 240
            onActivated: row => bar.query.chooseDatum(row)
        }

        RangeButton {
            id: range

            range: bar.query
            displaySetting: bar.display
        }
    }

    TextLabel {
        objectName: "goneNote"
        Layout.fillWidth: true
        visible: text !== ""
        text: bar.query.goneNote
        color: Tokens.textSecondary
        font.pixelSize: Tokens.captionSize
        wrapMode: Text.WordWrap
    }

    TextLabel {
        objectName: "rangeLimitNote"
        Layout.fillWidth: true
        visible: text !== ""
        text: bar.query.rangeLimitNote
        color: Tokens.textSecondary
        font.pixelSize: Tokens.captionSize
        wrapMode: Text.WordWrap
    }
}
