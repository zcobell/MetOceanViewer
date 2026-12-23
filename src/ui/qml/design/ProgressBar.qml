// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// A progress bar (docs/gui-design.md §6.4). Determinate, the accent fill
// is `value` between `from` and `to`; indeterminate (the work's progress
// is not known), a runner crosses the track and starts again. The runner's
// path is bound to the track's width, so it crosses a track laid out
// after it started (a row that was 0 wide at first) and one that is
// resized. Not focusable; `label` names it to screen readers.
T.ProgressBar {
    id: control

    // What is under way: the bar's accessible name.
    required property string label

    implicitWidth: Math.max(control.implicitBackgroundWidth + control.leftInset + control.rightInset, control.implicitContentWidth + control.leftPadding + control.rightPadding)
    implicitHeight: Math.max(control.implicitBackgroundHeight + control.topInset + control.bottomInset, control.implicitContentHeight + control.topPadding + control.bottomPadding)

    Accessible.role: Accessible.ProgressBar
    Accessible.name: control.label

    background: Rectangle {
        implicitWidth: Tokens.progressBarWidth
        implicitHeight: Tokens.progressBarHeight
        radius: height / 2
        color: Tokens.surfaceHover
    }

    contentItem: Item {
        id: track

        implicitWidth: Tokens.progressBarWidth
        implicitHeight: Tokens.progressBarHeight
        clip: true

        Rectangle {
            objectName: "fill"
            visible: !control.indeterminate
            x: control.mirrored ? track.width - width : 0
            width: track.width * control.position
            height: track.height
            radius: height / 2
            color: Tokens.accent
        }

        Rectangle {
            id: runner

            // How far across the runner is, 0 (just left of the track) to
            // 1 (just past its end).
            property real phase: 0

            objectName: "runner"
            visible: control.indeterminate
            width: track.width / 3
            height: track.height
            radius: height / 2
            x: -runner.width + runner.phase * (track.width + runner.width)
            color: Tokens.accent

            NumberAnimation on phase {
                running: control.indeterminate && control.visible
                from: 0
                to: 1
                duration: Tokens.progressRunDuration
                loops: Animation.Infinite
            }
        }
    }
}
