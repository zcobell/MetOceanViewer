// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T
import MetOceanViewer
import MetOceanViewer.Design

// What of the fetched range a zoomed chart shows, and the way back to all of it
// (docs/chart-design.md §7.1, D119): "Showing Dec 21, 06:00 to Dec 22, 02:00 ·
// Reset". "Showing" is left out where there is no room for it.
//
// No tab stop: the chart is one, and its key 0 does the same (§7.5).
T.AbstractButton {
    id: pill

    // The window shown.
    required property chartWindow shownWindow
    required property real maximumWidth

    readonly property string sentence: qsTr("Showing %1").arg(pill.shownWindow.text)
    // What stands beside the window's text.
    readonly property real besides: pill.leftPadding + pill.rightPadding + dot.implicitWidth + reset.implicitWidth + 2 * words.spacing

    text: qsTr("Showing %1, reset").arg(pill.shownWindow.fullText)
    implicitWidth: Math.min(Math.ceil(words.implicitWidth) + pill.leftPadding + pill.rightPadding, pill.maximumWidth)
    implicitHeight: Tokens.chartPillHeight
    horizontalPadding: Tokens.space3
    focusPolicy: Qt.NoFocus

    TextMetrics {
        id: sentenceMetrics

        font: windowText.font
        text: pill.sentence
    }

    contentItem: Row {
        id: words

        spacing: Tokens.space1

        NumberLabel {
            id: windowText

            objectName: "zoomPillText"
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(implicitWidth, pill.maximumWidth - pill.besides)
            text: Math.ceil(sentenceMetrics.advanceWidth) + pill.besides <= pill.maximumWidth ? pill.sentence : pill.shownWindow.text
            font.pixelSize: Tokens.captionSize
            // The button carries the name.
            Accessible.ignored: true
        }

        TextLabel {
            id: dot

            anchors.verticalCenter: parent.verticalCenter
            text: "·"
            color: Tokens.textSecondary
            font.pixelSize: Tokens.captionSize
            Accessible.ignored: true
        }

        TextLabel {
            id: reset

            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Reset")
            color: Tokens.textAccent
            font.pixelSize: Tokens.captionSize
            font.weight: Tokens.weightSemiBold
            Accessible.ignored: true
        }
    }

    background: RaisedSurface {
        // The button takes the presses, and the wheel is the chart's.
        enabled: false
        elevation: Tokens.elevationCard
        color: Tokens.surfaceSolid
        radius: height / 2

        StateLayer {
            button: pill
            color: Tokens.textPrimary
            radius: parent.radius
        }
    }
}
