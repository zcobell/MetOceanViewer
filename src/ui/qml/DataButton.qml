// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T
import MetOceanViewer.Design

// The button that opens and closes the drawer (docs/gui-design.md §6.6, decision
// 164). Closed, it is all the drawer shows: an icon over its caption. Open, the
// same button is the panel's header: the icon filled, with the title beside it.
// On the way it goes with the drawer's `motion`. It is there in both, so it never
// loses the focus, and it keeps its name; its description says whether the panel
// is open, and what the badge at its icon counts, the project layers.
T.AbstractButton {
    id: control

    required property DrawerMotion motion
    // The number of project layers.
    required property int projects

    // The icon's and the caption's color, and the hover and press feedback's.
    readonly property color foreground: control.motion.open ? Tokens.textAccent : Tokens.textSecondary
    readonly property real openWidth: 2 * control.padding + control.contentItem.implicitWidth

    // A length on its way from the closed button's to the open one's.
    function between(closed: real, open: real): real {
        return closed + (open - closed) * control.motion.growth;
    }

    implicitWidth: control.between(Tokens.dataButtonWidth, control.openWidth)
    implicitHeight: control.between(Tokens.dataButtonHeight, Tokens.controlHeight)
    padding: Tokens.space2
    verticalPadding: 0
    text: qsTr("Data")
    // Click focus on every platform, as Button.
    focusPolicy: Qt.StrongFocus

    Accessible.description: {
        const state = control.motion.open ? qsTr("expanded") : qsTr("collapsed");
        if (control.projects === 0)
            return state;
        return `${state}, ${control.projects === 1 ? qsTr("1 project layer") : qsTr("%1 project layers").arg(control.projects)}`;
    }

    // A key held down presses once, as Button's.
    Keys.onReturnPressed: event => {
        if (!event.isAutoRepeat)
            control.click();
    }
    Keys.onEnterPressed: event => {
        if (!event.isAutoRepeat)
            control.click();
    }
    Keys.onSpacePressed: event => event.accepted = event.isAutoRepeat
    Keys.onReleased: event => event.accepted = event.key === Qt.Key_Space && event.isAutoRepeat

    contentItem: Item {
        implicitWidth: icon.implicitWidth + Tokens.dataTitleGap + title.implicitWidth

        Icon {
            id: icon

            // In the middle of the closed button.
            x: control.between((Tokens.dataButtonWidth - icon.width) / 2 - control.padding, 0)
            y: control.between((Tokens.dataButtonHeight - icon.height - Tokens.space1 - caption.height) / 2, (Tokens.controlHeight - icon.height) / 2)
            glyph: Icons.database
            filled: control.motion.open
            color: control.foreground

            CountBadge {
                count: control.projects
            }
        }

        TextLabel {
            id: caption

            objectName: "dataCaption"
            anchors.horizontalCenter: icon.horizontalCenter
            anchors.top: icon.bottom
            anchors.topMargin: Tokens.space1
            visible: opacity > 0
            opacity: 1 - control.motion.growth
            text: control.text
            color: control.foreground
            font.pixelSize: Tokens.captionSize
            font.weight: Tokens.weightMedium
            // The button carries the name.
            Accessible.ignored: true
        }

        TextLabel {
            id: title

            objectName: "panelTitle"
            x: icon.implicitWidth + Tokens.dataTitleGap
            anchors.verticalCenter: icon.verticalCenter
            visible: opacity > 0
            opacity: control.motion.pageOpacity
            text: control.text
            font.pixelSize: Tokens.titleSize
            font.weight: Tokens.weightSemiBold
            Accessible.ignored: true
        }
    }

    background: Rectangle {
        radius: Tokens.radiusMedium
        color: "transparent"

        StateLayer {
            button: control
            color: control.foreground
            radius: parent.radius
        }

        FocusRing {
            visible: control.visualFocus
            radius: parent.radius
        }
    }
}
