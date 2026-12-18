// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import QtQuick.Templates as T

// A card (docs/gui-design.md §6.4): a rounded surface with an outline and
// the card shadow (Tokens.elevationCard), its content inside its padding.
// A Pane, so a click on it never reaches the map under it, and a pane to
// screen readers, named by its Accessible.name. Solid for now; G8 lets
// the map show through Tokens.surface.
//
//     Card { Accessible.name: qsTr("Details"); ColumnLayout { ... } }
T.Pane {
    id: card

    implicitWidth: Math.max(card.implicitBackgroundWidth + card.leftInset + card.rightInset, card.implicitContentWidth + card.leftPadding + card.rightPadding)
    implicitHeight: Math.max(card.implicitBackgroundHeight + card.topInset + card.bottomInset, card.implicitContentHeight + card.topPadding + card.bottomPadding)
    padding: Tokens.space4

    background: RaisedSurface {
        elevation: Tokens.elevationCard
    }
}
