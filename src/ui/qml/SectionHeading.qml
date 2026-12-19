// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// A section's heading in a panel (docs/gui-design.md §6.6): an overline,
// upper case and tracked, in the secondary text color. A heading to screen
// readers.
//
//     SectionHeading { text: qsTr("Projects") }
TextLabel {
    color: Tokens.textSecondary
    font.pixelSize: Tokens.overlineSize
    font.weight: Tokens.weightSemiBold
    font.capitalization: Font.AllUppercase
    font.letterSpacing: Tokens.overlineTracking

    Accessible.role: Accessible.Heading
}
