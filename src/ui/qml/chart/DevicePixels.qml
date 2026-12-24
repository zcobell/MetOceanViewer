// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Zach Cobell

pragma Singleton

import QtQuick

// Where a thin line has to stand so that every line of its kind looks the
// same: on whole device pixels. `ratio` is the caller's
// Screen.devicePixelRatio, which need not be whole.
//
// Places count from the plot's corner, so they are on device pixels in the
// window only if that corner is: ChartView rounds its gutter with `up` for
// that, and the view itself has to stand on one.
QtObject {
    // `length` in whole device pixels: at least it (for room), or nearest to
    // it and at least one (for a line's thickness).
    function up(length: real, ratio: real): real {
        return Math.ceil(length * ratio) / ratio;
    }
    function thickness(length: real, ratio: real): real {
        return Math.max(1, Math.round(length * ratio)) / ratio;
    }

    // The left or top edge of a line of that thickness centred on `center`,
    // or as near to it as the pixels allow.
    function edge(center: real, thickness: real, ratio: real): real {
        return Math.round((center - thickness / 2) * ratio) / ratio;
    }
}
