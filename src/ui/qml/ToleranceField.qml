// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// How far a gauge can be from a run's station, in whole meters. Taken with Enter
// or as the focus leaves; what is no such number is not taken, and the field
// has the one before again.
AmountField {
    id: limit

    required property int tolerance
    required property int least
    required property int most

    signal chosen(int meters)

    function take() {
        const typed = limit.field.text.trim();
        const meters = Number(typed);
        if (typed !== "" && Number.isInteger(meters) && meters >= limit.least && meters <= limit.most) {
            if (meters !== limit.tolerance)
                limit.chosen(meters);
        }
        limit.field.text = Qt.binding(() => limit.value);
    }

    label: qsTr("Look for gauges within")
    unit: "m"
    value: `${limit.tolerance}`
    onAccepted: limit.take()

    readonly property Connections leaving: Connections {
        target: limit.field

        function onActiveFocusChanged() {
            if (!limit.field.activeFocus)
                limit.take();
        }
    }
}
