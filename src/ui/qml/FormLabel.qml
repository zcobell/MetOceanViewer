// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// The words over or before a field of a form. The field carries them as its
// Accessible.name, so a screen reader hears them once.
TextLabel {
    color: Tokens.textSecondary
    font.pixelSize: Tokens.labelSize
    Accessible.ignored: true
}
