// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Controls.Basic

// What the harness's self-test drives: a button, a field that counts keys,
// a timer, and the module's singleton.
Item {
    id: probe

    required property string title

    property int clicks: 0
    property int lastKey: 0
    property int keys: 0
    property bool timerFired: false

    width: 320
    height: 200

    Button {
        objectName: "button"
        x: 10
        y: 10
        width: 120
        height: 40
        text: probe.title
        onClicked: probe.clicks += 1
    }

    Rectangle {
        objectName: "keyField"
        x: 10
        y: 80
        width: 120
        height: 40
        focus: true
        color: "white"
        Accessible.role: Accessible.EditableText
        Accessible.name: "Key field"

        Keys.onPressed: event => {
            probe.lastKey = event.key;
            probe.keys += 1;
            event.accepted = true;
        }
    }

    Timer {
        interval: 1
        running: true
        onTriggered: probe.timerFired = true
    }

    Component.onCompleted: ProbeCounter.loads += 1
}
