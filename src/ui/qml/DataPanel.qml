// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The Data tab (docs/gui-design.md §6.6): "Projects" first, a ProjectRow per
// project layer and the drop zone (large while there is none, a line after
// them), then "Observation networks" (decision 113): its heading with the
// network count and Collapse all, a filter over the country, network and
// type names with a line saying what it matches, and the network tree. A
// drop lands anywhere in the window (AddDataDropArea); the zone says so.
// The Add data button is the tab's footer, pinned under the page
// (Shell.qml, SidePanel's footers).
ColumnLayout {
    id: panel

    required property NetworkTreeListModel networks
    required property ProjectLayerListModel projectLayers

    // A dialog is wanted for the project layer in `row`.
    signal renameRequested(int row, string name)
    signal unitsRequested(int row)
    signal shiftRequested(int row)

    readonly property bool hasProjects: panel.projectLayers.count > 0

    // Each part sets its distance from the one over it.
    spacing: 0

    SectionHeading {
        Layout.preferredHeight: Tokens.space5
        verticalAlignment: Text.AlignVCenter
        text: qsTr("Projects")
    }

    ColumnLayout {
        id: projects

        // The menu button of the row that took the place of the one that went
        // last, or of the last row. Set as a row goes: the focus drops before the
        // Repeater tells of its count.
        property Item successor: null

        Layout.fillWidth: true
        visible: panel.hasProjects
        spacing: 0

        Repeater {
            id: projectRows

            model: panel.projectLayers
            onItemRemoved: index => projects.successor = (projectRows.itemAt(Math.min(index, projectRows.count - 1)) as ProjectRow)?.menuButton ?? null

            delegate: ProjectRow {
                id: project

                Layout.topMargin: Tokens.space1
                layers: panel.projectLayers
                onRenameRequested: panel.renameRequested(project.index, project.name)
                onUnitsRequested: panel.unitsRequested(project.index)
                onShiftRequested: panel.shiftRequested(project.index)
            }
        }
    }

    // A removed row had the focus: the one in its place has it, or the last.
    readonly property FocusReturn rowsFocus: FocusReturn {
        area: projects
        fallback: projects.successor ?? filter
    }

    // The drop zone: the empty state, or a line after the rows. Taller only
    // for a text that needs it.
    Rectangle {
        objectName: "dropZone"
        Layout.fillWidth: true
        Layout.topMargin: panel.hasProjects ? Tokens.space2 : Tokens.space1
        implicitHeight: panel.hasProjects ? Math.max(Tokens.dropLineHeight, dropLine.implicitHeight + 2 * Tokens.space2) : Math.max(Tokens.dropZoneHeight, dropHint.implicitHeight + 2 * Tokens.space1)
        radius: Tokens.radiusMedium
        color: panel.hasProjects ? "transparent" : Tokens.surfaceSunken

        DashedOutline {
            radius: parent.radius
        }

        TextLabel {
            id: dropLine

            anchors.centerIn: parent
            width: parent.width - 2 * Tokens.space4
            visible: panel.hasProjects
            horizontalAlignment: Text.AlignHCenter
            text: qsTr("Drop more files here or anywhere on the map")
            color: Tokens.textSecondary
            font.pixelSize: Tokens.labelSize
            wrapMode: Text.Wrap
        }

        ColumnLayout {
            id: dropHint

            anchors.centerIn: parent
            visible: !panel.hasProjects
            width: parent.width - 2 * Tokens.space4
            spacing: Tokens.space1 / 2

            Icon {
                Layout.alignment: Qt.AlignHCenter
                glyph: Icons.upload_file
            }

            TextLabel {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Bring your own data")
                font.weight: Tokens.weightSemiBold
            }

            TextLabel {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: qsTr("Station netCDF and IMEDS files. Drop them here or anywhere on the map.")
                color: Tokens.textSecondary
                font.pixelSize: Tokens.labelSize
                wrapMode: Text.Wrap
            }
        }
    }

    Rectangle {
        Layout.fillWidth: true
        Layout.topMargin: Tokens.space4
        implicitHeight: Tokens.outlineWidth
        color: Tokens.divider
    }

    RowLayout {
        Layout.fillWidth: true
        Layout.topMargin: Tokens.space2
        spacing: Tokens.space2

        SectionHeading {
            Layout.fillWidth: true
            text: qsTr("Observation networks")
        }

        TextLabel {
            objectName: "networkCount"
            text: panel.networks.filtering ? qsTr("filtered") : panel.networks.networkCount === 1 ? qsTr("1 network") : qsTr("%1 networks").arg(panel.networks.networkCount)
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
        }

        IconButton {
            objectName: "collapseAllButton"
            // Over the eyes.
            Layout.rightMargin: (Tokens.switchTrackWidth - Tokens.controlHeight) / 2
            glyph: Icons.unfold_less
            text: qsTr("Collapse all")
            onClicked: panel.networks.collapseAll()
        }
    }

    SearchField {
        id: filter

        objectName: "networkFilter"
        Layout.fillWidth: true
        Layout.topMargin: Tokens.space1
        // Far more than any name; a paste cannot be a book.
        maximumLength: 100
        placeholderText: panel.networks.countryLevel ? qsTr("Filter countries, networks and types") : qsTr("Filter networks and types")
        onTextChanged: {
            if (filter.text !== panel.networks.filter)
                panel.networks.filter = filter.text;
        }
        // Down moves into the list.
        Keys.onDownPressed: tree.enter()

        // The model's filter, cleared elsewhere (Esc in the tree).
        Binding {
            filter.text: panel.networks.filter
        }
    }

    // What the filter matches, and the keys; or that nothing does.
    TextLabel {
        objectName: "filterCaption"
        Layout.fillWidth: true
        Layout.topMargin: Tokens.space2
        visible: panel.networks.filtering
        text: panel.networks.nothingMatches ? panel.networks.filterCaption : panel.networks.filterCaption + "\n" + qsTr("↓ moves into the list · Esc clears")
        color: Tokens.textSecondary
        font.pixelSize: Tokens.captionSize
        wrapMode: Text.Wrap
    }

    Button {
        objectName: "clearFilterButton"
        Layout.topMargin: Tokens.space2
        visible: panel.networks.nothingMatches
        variant: Button.Quiet
        text: qsTr("Clear")
        onClicked: {
            panel.networks.filter = "";
            filter.forceActiveFocus(Qt.TabFocusReason);
        }
    }

    NetworkTree {
        id: tree

        objectName: "networkTree"
        Layout.fillWidth: true
        Layout.topMargin: Tokens.space2
        rows: panel.networks
        onTyped: text => {
            filter.forceActiveFocus(Qt.ShortcutFocusReason);
            filter.insert(filter.length, text);
        }
    }
}
