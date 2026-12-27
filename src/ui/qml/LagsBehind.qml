// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// Draws an item `lag` pixels above its place, which its layout keeps: for what
// stands under the plots while the card grows (CardGrowth.plotsLag).
Translate {
    required property int lag

    y: -lag
}
