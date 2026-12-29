// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// The foot of a dialog that changes as the user enters something: what comes of
// it, or, in the color of a danger, why nothing does. Nothing is shown when both
// are empty. A screen reader hears a problem as it comes up, not at every key.
Rectangle {
    id: line

    // Why it cannot be applied; empty when it can.
    required property string problem
    property string outcome: ""
    // The dialog is open: a problem is only told to someone who is there.
    required property bool live

    readonly property bool isProblem: line.problem !== ""
    onProblemChanged: {
        if (line.live && line.problem !== "")
            text.Accessible.announce(line.problem, Accessible.AnnouncementPoliteness.Polite);
    }

    visible: text.text !== ""
    implicitHeight: text.implicitHeight + 2 * Tokens.space3
    radius: Tokens.radiusMedium
    color: line.isProblem ? Tokens.dangerSoft : Tokens.surfaceSunken

    TextLabel {
        id: text

        objectName: "outcome"
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: Tokens.space3
        anchors.verticalCenter: parent.verticalCenter
        text: line.isProblem ? line.problem : line.outcome
        color: line.isProblem ? Tokens.danger : Tokens.textSecondary
        font.pixelSize: Tokens.labelSize
        wrapMode: Text.Wrap
    }
}
