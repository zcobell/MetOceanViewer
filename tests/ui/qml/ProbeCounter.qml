// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma Singleton

import QtQml

// Counts HarnessProbe loads in one engine: with a fresh engine per harness
// every harness sees 1.
QtObject {
    property int loads: 0
}
