// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// How far a gauge can be from a run's station, in whole meters. Told with Enter
// or as the focus leaves, when the user has typed another text; what is no such
// number changes nothing, and the field has the one before again.
AmountField {
    id: limit

    required property int tolerance

    signal typed(string meters)

    function take() {
        if (limit.field.text !== limit.value)
            limit.typed(limit.field.text);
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
