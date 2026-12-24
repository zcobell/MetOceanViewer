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

    // The fewest logical pixels, no fraction, that hold `length` and are whole
    // device pixels too: what an item with a `layer` needs to be drawn pixel
    // for pixel, since Qt gives the layer's texture and the place it is shown
    // whole logical sizes. At 1.5 that is an even number. A ratio for which no
    // number up to 120 more does is left with the length rounded up.
    function whole(length: real, ratio: real): int {
        const first = Math.ceil(length);
        for (let n = first; n < first + 120; ++n) {
            if (Math.abs(n * ratio - Math.round(n * ratio)) < 0.001)
                return n;
        }
        return first;
    }
}
