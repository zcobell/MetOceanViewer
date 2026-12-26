// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick
import MetOceanViewer.Design

// The icon beside a message about a station's data, in Details and in a
// compared station's row: red only for a failure (Details.Severity).
Icon {
    id: icon

    required property int severity

    glyph: icon.severity === Details.Info ? Icons.info : Icons.warning
    color: icon.severity === Details.Failure ? Tokens.danger : Tokens.textSecondary
}
