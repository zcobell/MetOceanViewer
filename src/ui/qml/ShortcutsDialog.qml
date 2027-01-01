// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// Help's "Keyboard shortcuts" (decision 101): every enabled command with
// keys, and its keys as the platform writes them. Built from the shell's
// commands (ShellActions.all), so it lists what the keys do now; a command
// not built yet is left out with its keys. Then the keys of the chart, the map,
// the compared stations' list, the chart's table and the scatter plot, which
// work while that has the focus (chart/ChartKeys.qml and chart/ChartTable.qml;
// StationMap.qml's mapKey; CompareMembers.qml; ScatterPlot.qml): they are no
// commands, so they are listed here, as those five read them.
DialogFrame {
    id: dialog

    required property ShellActions actions
    // What each of mapKey's keys does, and the keys. Keep it in step with
    // mapKey in StationMap.qml.
    readonly property var mapKeys: [
        {
            text: qsTr("Pan the map"),
            keys: qsTr("Arrow keys")
        },
        {
            text: qsTr("Zoom in or out"),
            keys: "+ -"
        },
        {
            text: qsTr("Reset the view"),
            keys: qsTr("Home")
        }
    ]
    // The same of the chart's, in step with ChartKeys.qml.
    readonly property var chartKeys: [
        {
            text: qsTr("Move the crosshair"),
            keys: "← →"
        },
        {
            text: qsTr("Move it by a time step"),
            keys: qsTr("Shift+← →")
        },
        {
            text: qsTr("Remove it"),
            keys: qsTr("Esc")
        },
        {
            text: qsTr("Zoom in or out"),
            keys: "+ -"
        },
        {
            text: qsTr("Show the whole range"),
            keys: "0"
        },
        {
            text: qsTr("Pan by half the window"),
            keys: qsTr("Page Up, Page Down")
        },
        {
            text: qsTr("Go to the start or end"),
            keys: qsTr("Home, End")
        },
        {
            text: qsTr("Expand the chart"),
            keys: qsTr("Enter")
        },
        {
            text: qsTr("Scroll the expanded chart"),
            keys: "↑ ↓"
        }
    ]
    // The same of the table's, in step with ChartTable.qml.
    readonly property var tableKeys: [
        {
            text: qsTr("Go to another row"),
            keys: qsTr("↑ ↓, Page Up, Page Down")
        },
        {
            text: qsTr("Go to the first or last row"),
            keys: qsTr("Home, End")
        },
        {
            text: qsTr("Scroll the columns"),
            keys: "← →"
        },
        {
            text: qsTr("Zoom as on the chart"),
            keys: "+ - 0"
        }
    ]

    // The same of the table of all stations, in step with StationsTable.qml.
    readonly property var stationsKeys: [
        {
            text: qsTr("Go to another station"),
            keys: qsTr("↑ ↓, Page Up, Page Down")
        },
        {
            text: qsTr("Select it, or show it"),
            keys: qsTr("Space, Enter")
        },
        {
            text: qsTr("Sort, on the headings"),
            keys: qsTr("← →, Enter")
        }
    ]

    // The same of the compared stations' list, in step with CompareMembers.qml.
    readonly property var compareKeys: [
        {
            text: qsTr("Show or hide its line"),
            keys: qsTr("Space")
        },
        {
            text: qsTr("Highlight it"),
            keys: qsTr("Enter")
        },
        {
            text: qsTr("Open its details"),
            keys: Qt.platform.os === "osx" ? "⌘ Enter" : "Ctrl+Enter"
        },
        {
            text: qsTr("Remove it"),
            keys: qsTr("Delete, Backspace")
        }
    ]

    // The same of the scatter plot's, in step with ScatterPlot.qml.
    readonly property var plotKeys: [
        {
            text: qsTr("Go from mark to mark"),
            keys: qsTr("Arrow keys")
        },
        {
            text: qsTr("Go to the lowest or highest"),
            keys: qsTr("Home, End")
        },
        {
            text: qsTr("Show the mark's card"),
            keys: qsTr("Enter")
        }
    ]

    title: qsTr("Keyboard shortcuts")
    glyph: Icons.keyboard

    // The keys of one part of the window, under its name.
    component KeySection: ColumnLayout {
        id: section

        required property string heading
        required property var keyRows

        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        spacing: Tokens.space2

        TextLabel {
            text: section.heading
            font.weight: Tokens.weightSemiBold
        }

        Repeater {
            model: section.keyRows

            delegate: ShortcutRow {
                required property var modelData

                text: modelData.text
                keys: modelData.keys
            }
        }
    }

    // A row: what the keys do, then the keys on a key cap, as the search
    // field shows its own.
    component ShortcutRow: RowLayout {
        id: shortcutRow

        required property string text
        required property string keys

        Layout.fillWidth: true
        spacing: Tokens.space4

        TextLabel {
            Layout.fillWidth: true
            text: shortcutRow.text
        }

        Rectangle {
            implicitWidth: keyCap.implicitWidth + 2 * Tokens.space2
            implicitHeight: keyCap.implicitHeight + 2 * Tokens.space1
            radius: Tokens.radiusSmall
            color: Tokens.surfaceSolid
            border.color: Tokens.outlineStrong
            border.width: Tokens.outlineWidth

            TextLabel {
                id: keyCap

                anchors.centerIn: parent
                text: shortcutRow.keys
                color: Tokens.textSecondary
                font.weight: Tokens.weightSemiBold
            }
        }
    }

    // In three columns: in two they are taller than the smallest window.
    RowLayout {
        objectName: "shortcutList"
        spacing: Tokens.space5

        ColumnLayout {
            Layout.alignment: Qt.AlignTop
            spacing: Tokens.space2

            Repeater {
                model: dialog.actions.all.filter(command => command.enabled && command.keys !== "")

                delegate: ShortcutRow {
                    required property Command modelData

                    text: modelData.text
                    keys: modelData.keysText
                }
            }

            KeySection {
                Layout.topMargin: Tokens.space2
                heading: qsTr("On the map")
                keyRows: dialog.mapKeys
            }
        }

        ColumnLayout {
            Layout.alignment: Qt.AlignTop
            spacing: Tokens.space2

            KeySection {
                heading: qsTr("On the chart")
                keyRows: dialog.chartKeys
            }

            KeySection {
                Layout.topMargin: Tokens.space2
                heading: qsTr("In the table of all stations")
                keyRows: dialog.stationsKeys
            }
        }

        ColumnLayout {
            Layout.alignment: Qt.AlignTop
            spacing: Tokens.space2

            KeySection {
                heading: qsTr("On a compared station")
                keyRows: dialog.compareKeys
            }

            KeySection {
                Layout.topMargin: Tokens.space2
                heading: qsTr("On the chart's table")
                keyRows: dialog.tableKeys
            }

            KeySection {
                Layout.topMargin: Tokens.space2
                heading: qsTr("On a scatter plot")
                keyRows: dialog.plotKeys
            }
        }
    }
}
