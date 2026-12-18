// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Templates as T

// What the harness's self-test drives: a button, a field that counts keys,
// a window shortcut, controls whose states the accessibility dump shows, a
// name that needs escaping, a timer, a popup, and the module's singleton.
// Its controls are Templates (no text items of their own) and its Text is
// plain, as the harness requires of every text item (decision S10).
Item {
    id: probe

    required property string title

    property int clicks: 0
    property int lastKey: 0
    property int keys: 0
    property int shortcuts: 0
    property bool timerFired: false

    width: 320
    height: 200

    T.Button {
        objectName: "button"
        x: 10
        y: 10
        width: 120
        height: 40
        focusPolicy: Qt.NoFocus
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
        Accessible.focusable: true

        Keys.onPressed: event => {
            probe.lastKey = event.key;
            probe.keys += 1;
            event.accepted = true;
        }
    }

    T.CheckBox {
        x: 150
        y: 10
        focusPolicy: Qt.NoFocus
        checked: true
        text: "Check me"
    }

    T.Button {
        x: 150
        y: 80
        enabled: false
        text: "Disabled"
    }

    Text {
        x: 150
        y: 150
        text: "quoted"
        textFormat: Text.PlainText
        Accessible.role: Accessible.StaticText
        Accessible.name: "Say \"hi\"\nthen \\ leave"
    }

    Shortcut {
        sequence: "Ctrl+K"
        onActivated: probe.shortcuts += 1
    }

    Timer {
        interval: 1
        running: true
        onTriggered: probe.timerFired = true
    }

    Popup {
        objectName: "popup"

        Rectangle {
            objectName: "popupContent"
            width: 10
            height: 10
        }
    }

    Component.onCompleted: ProbeCounter.loads += 1
}
