// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import MetOceanViewer.Design

// The gauges that a run's station can be compared with, to choose one of or
// none; how far one can be; and whether a water level is compared with the
// predicted tide. What is chosen applies at once.
Popover {
    id: popover

    required property PairPicker picker

    padding: Tokens.space3
    onOpened: gauges.forceActiveFocus(popover.byKeyboard ? Qt.TabFocusReason : Qt.PopupFocusReason)

    contentItem: ColumnLayout {
        spacing: Tokens.space3

        PickerField {
            objectName: "pairRun"
            Layout.fillWidth: true
            visible: popover.picker.runNames.length > 1
            Accessible.name: qsTr("Run")
            model: popover.picker.runNames
            currentIndex: popover.picker.run
            onActivated: index => popover.picker.run = index
        }

        // Many gauges scroll.
        FocusScroller {
            Layout.fillWidth: true
            Layout.preferredWidth: Tokens.stationListWidth
            Layout.preferredHeight: Math.min(implicitHeight, 5 * Tokens.stationRowHeight)
            Layout.margins: -room

            ChoiceList {
                id: gauges

                objectName: "pairGauges"
                Layout.fillWidth: true
                currentIndex: popover.picker.chosen
                Accessible.name: qsTr("Compare with")
                onActivated: index => popover.picker.choose(index)

                Repeater {
                    model: popover.picker

                    delegate: ChoiceRow {
                        required property int index
                        required property string label
                        required property string detail

                        objectName: `pairGauge${index}`
                        glyph: index === gauges.count - 1 ? Icons.close : Icons.waves
                        text: label
                        caption: detail
                    }
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: Tokens.outlineWidth
            color: Tokens.divider
        }

        CheckBox {
            id: tide

            objectName: "pairAgainstTide"
            visible: popover.picker.tideOffered
            text: qsTr("Compare with the predicted tide")
            onToggled: popover.picker.againstTide = tide.checked

            // Not a plain binding, which a click would break.
            Binding {
                tide.checked: popover.picker.againstTide
            }
        }

        ToleranceField {
            objectName: "pairTolerance"
            Layout.fillWidth: true
            hint: qsTr("In this session")
            tolerance: popover.picker.tolerance
            least: popover.picker.minTolerance
            most: popover.picker.maxTolerance
            onChosen: meters => popover.picker.tolerance = meters
        }
    }
}
