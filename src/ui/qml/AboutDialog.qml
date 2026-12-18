// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T
import MetOceanViewer.Design

// Placeholder About box. The version comes from project(VERSION) through
// QCoreApplication::applicationVersion (mov::ui::set_application_metadata),
// which QtQuick exposes as Application.version. A Templates Dialog with
// house text and a house Close button: the Basic Dialog makes its own
// title Label even when the header is replaced, and that Label shows
// markup (decision S10). G4c moves it into DialogFrame and ModalHost.
T.Dialog {
    id: dialog

    anchors.centerIn: T.Overlay.overlay
    implicitWidth: Math.max(dialog.implicitBackgroundWidth + dialog.leftInset + dialog.rightInset, dialog.implicitContentWidth + dialog.leftPadding + dialog.rightPadding, dialog.implicitHeaderWidth, dialog.implicitFooterWidth)
    implicitHeight: Math.max(dialog.implicitBackgroundHeight + dialog.topInset + dialog.bottomInset, dialog.implicitContentHeight + dialog.topPadding + dialog.bottomPadding + dialog.implicitHeaderHeight + dialog.implicitFooterHeight)
    modal: true
    title: qsTr("About %1").arg(Application.displayName)
    padding: Tokens.space4

    header: TextLabel {
        padding: Tokens.space4
        bottomPadding: 0
        text: dialog.title
        font.pixelSize: Tokens.titleSize
        font.weight: Tokens.weightSemiBold
    }

    TextLabel {
        text: qsTr("Version %1").arg(Application.version)
    }

    footer: Item {
        implicitWidth: closeButton.implicitWidth + 2 * Tokens.space4
        implicitHeight: closeButton.implicitHeight + Tokens.space4

        Button {
            id: closeButton

            anchors.right: parent.right
            anchors.top: parent.top
            anchors.rightMargin: Tokens.space4
            text: qsTr("Close")
            onClicked: dialog.close()
        }
    }

    background: Rectangle {
        radius: Tokens.radiusLarge
        color: Tokens.surfaceSolid
        border.color: Tokens.outline
        border.width: Tokens.outlineWidth
    }

    T.Overlay.modal: Rectangle {
        color: Tokens.scrim
    }
}
