// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

// Fixture of qml_plain_text's twin: a tree the gate accepts.

import QtQuick
import QtQuick.Controls.Basic as Basic
import MetOceanViewer.Design

Item {
    TextLabel {
        text: "Text { Label {"
    }

    NumberLabel {
        text: "42"
    }

    Basic.Pane {
        ToolTip {
            text: "a house tooltip"
        }
    }
}
