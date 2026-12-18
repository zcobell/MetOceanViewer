// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Fixture of qml_plain_text's twin: imports of Qt's styled controls and
// the attached ToolTip, outside the design directory.
// import QtQuick.Controls (a comment: allowed)

import QtQuick
import QtQuick.Controls // rejected: unqualified
import QtQuick.Controls.Basic 2.15 // rejected: unqualified, with a version
import QtQuick.Controls.Basic as Basic
import QtQuick.Controls.Material 2.15 as Material
import QtQuick.Templates as T
import QtQuick.ControlsLike
import MetOceanViewer.Design

Item {
    property string quoted: "ToolTip.text: import QtQuick.Controls"

    Basic.Pane {
        ToolTip.text: "rejected: attached"
        Basic.ToolTip.visible: true // rejected: attached, qualified
    }

    ToolTip {
        text: "allowed: a house tooltip"
    }

    Component.onCompleted: ToolTip.show("rejected: attached") // rejected
}
