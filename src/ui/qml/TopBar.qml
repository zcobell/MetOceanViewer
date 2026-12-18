// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Controls.Basic as Basic
import QtQuick.Layouts
import MetOceanViewer.Design

// Placeholder top bar, floating over the map. A Pane, so clicks on it do not
// reach the map underneath.
Basic.Pane {
    id: bar

    signal aboutRequested

    padding: Tokens.space1
    leftPadding: Tokens.space4
    background: Rectangle {
        color: Tokens.surface
        border.color: Tokens.outline
        radius: Tokens.radiusMedium
    }

    RowLayout {
        anchors.fill: parent
        spacing: Tokens.space2

        TextLabel {
            text: Application.displayName
            font.weight: Tokens.weightSemiBold
        }

        Item {
            Layout.fillWidth: true
        }

        Button {
            variant: Button.Quiet
            text: qsTr("About")
            onClicked: bar.aboutRequested()
        }
    }
}
