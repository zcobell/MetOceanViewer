// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer
import MetOceanViewer.Design

// The button that saves the scatter plot of a layer of high-water marks, or its
// marks, as a file. The formats are its menu: unlike a chart's there is nothing
// else to choose.
IconButton {
    id: button

    required property HwmPlotPanel panel

    // Save the plot in this format, one of HwmExport.PlotFormat.
    signal plotRequested(int format)
    // Save the marks as CSV.
    signal marksRequested

    glyph: Icons.download
    text: qsTr("Export")
    onClicked: menu.toggle()

    Menu {
        id: menu

        objectName: "hwmExportMenu"
        y: parent.height + Tokens.space1
        // Its right edge under the button's, inside the window.
        x: parent.width - menu.width

        MenuRow {
            objectName: "exportPlotPng"
            glyph: Icons.image
            text: qsTr("Plot as PNG image…")
            enabled: button.panel.lines.plotted
            onTriggered: button.plotRequested(HwmExport.Png)
        }
        MenuRow {
            objectName: "exportPlotPdf"
            glyph: Icons.picture_as_pdf
            text: qsTr("Plot as PDF…")
            enabled: button.panel.lines.plotted
            onTriggered: button.plotRequested(HwmExport.Pdf)
        }
        MenuSeparator {}
        MenuRow {
            objectName: "exportMarks"
            glyph: Icons.table
            text: qsTr("Marks as CSV…")
            onTriggered: button.marksRequested()
        }
    }
}
