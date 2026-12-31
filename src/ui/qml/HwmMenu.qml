// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// The menu of the row of a layer of high-water marks: its scatter
// plot, its name and its classes; its marks as a file; then Zoom to and Remove. Its marks have the
// colors of their classes, and it is no series: ProjectMenu is for stations.
Menu {
    id: menu

    // The row's values (ProjectLayerListModel's roles).
    required property int row
    required property bool canZoom
    required property ProjectLayerListModel layers

    // One of ProjectMenu.LayerAction is wanted for the layer.
    signal actionRequested(int action)
    signal removeRequested

    MenuRow {
        objectName: "scatterPlot"
        glyph: Icons.scatter_plot
        text: qsTr("Scatter plot")
        onTriggered: menu.actionRequested(ProjectMenu.ScatterPlot)
    }
    MenuSeparator {}
    MenuRow {
        objectName: "rename"
        glyph: Icons.edit
        text: qsTr("Rename…")
        onTriggered: menu.actionRequested(ProjectMenu.Rename)
    }
    MenuRow {
        objectName: "classes"
        glyph: Icons.palette
        text: qsTr("Classes…")
        onTriggered: menu.actionRequested(ProjectMenu.Classes)
    }
    MenuSeparator {}
    MenuRow {
        objectName: "exportMarks"
        glyph: Icons.download
        text: qsTr("Export marks as CSV…")
        onTriggered: menu.actionRequested(ProjectMenu.ExportMarks)
    }
    MenuRow {
        objectName: "zoomTo"
        glyph: Icons.recenter
        text: qsTr("Zoom to")
        enabled: menu.canZoom
        onTriggered: menu.layers.zoomTo(menu.row)
    }
    MenuSeparator {}
    MenuRow {
        objectName: "remove"
        glyph: Icons.close
        text: qsTr("Remove")
        onTriggered: menu.removeRequested()
    }
}
