// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQml.Models
import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The units line under a chart's title ("m above MLLW") with its menu (decision
// 120): Metric or English, and the system's zone, UTC or the named zone set
// last. Each edits the one units and zone setting (DisplaySetting), as Settings
// › Units & time does; "All time zones…" asks for that page
// (settingsRequested). Its text is the line; without one it does not show.
UnitsButton {
    id: unitsButton

    required property DisplaySetting displaySetting
    // The zone as the chart's time axis names it: data of a summer have the
    // summer's name in winter too. Empty before the chart is drawn.
    property string chartZone: ""

    // Settings is wanted at `section`.
    signal settingsRequested(string section)

    Layout.minimumWidth: unitsButton.leastWidth
    Layout.maximumWidth: parent.width
    visible: unitsButton.text !== ""
    zoneName: unitsButton.displaySetting.zoneName
    zoneAbbreviation: unitsButton.chartZone || unitsButton.displaySetting.zoneAbbreviation
    onClicked: unitsMenu.toggle()

    Menu {
        id: unitsMenu

        objectName: "unitsMenu"
        y: unitsButton.height + Tokens.space1

        // The units come first, the zones between the separators: each row is
        // put in its place.
        function indexOf(row: Item): int {
            for (let i = 0; i < unitsMenu.count; ++i) {
                if (unitsMenu.itemAt(i) === row)
                    return i;
            }
            return unitsMenu.count;
        }

        MenuSeparator {
            id: beforeZones
        }
        MenuSeparator {}
        MenuRow {
            objectName: "unitsAllZones"
            glyph: Icons.settings
            text: qsTr("All time zones…")
            onTriggered: unitsButton.settingsRequested("units")
        }

        Instantiator {
            model: unitsButton.displaySetting.unitNames

            delegate: MenuRow {
                id: unitRow

                required property int index
                required property string modelData

                objectName: `units${unitRow.modelData}`
                checkable: true
                checked: unitsButton.displaySetting.unitIndex === unitRow.index
                text: unitRow.modelData
                // The trigger toggled the check: the setting says.
                onTriggered: {
                    unitsButton.displaySetting.chooseUnits(unitRow.index);
                    unitRow.checked = Qt.binding(() => unitsButton.displaySetting.unitIndex === unitRow.index);
                }
            }

            onObjectAdded: (index, row) => unitsMenu.insertItem(index, row as MenuRow)
            onObjectRemoved: (index, row) => unitsMenu.removeItem(row as MenuRow)
        }

        // The zones: the system's, UTC and the one set last.
        Instantiator {
            model: unitsButton.displaySetting.quickZoneNames

            delegate: MenuRow {
                id: zoneRow

                required property int index
                required property string modelData

                checkable: true
                checked: unitsButton.displaySetting.quickZoneIndex === zoneRow.index
                text: zoneRow.modelData
                onTriggered: {
                    unitsButton.displaySetting.chooseQuickZone(zoneRow.index);
                    zoneRow.checked = Qt.binding(() => unitsButton.displaySetting.quickZoneIndex === zoneRow.index);
                }
            }

            onObjectAdded: (index, row) => unitsMenu.insertItem(unitsMenu.indexOf(beforeZones) + 1 + index, row as MenuRow)
            onObjectRemoved: (index, row) => unitsMenu.removeItem(row as MenuRow)
        }
    }
}
