// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

import QtQuick

// A number in the house style (docs/gui-design.md §6.1, §6.4): a TextLabel
// whose digits are tabular (Inter's `tnum`), so a column of values, or a
// value that changes, keeps its width.
TextLabel {
    font.features: ({
            "tnum": 1
        })
}
